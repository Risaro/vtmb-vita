// The engine's sweep through the map's BSP tree, native: loc_20030D70 (nodes), loc_20030AA0 (a leaf's brushes and
// displacements), loc_200305E0 (one brush) and loc_200348F0. The displacements themselves stay with the translated code.
// BL_TRACE=0: the translated code; 2: both, compared bit by bit, with the time of each (bl_trace_report).
//
// The translated code computes in double and rounds to float where the original stores a float. Every rounding here stands
// where a store does there, so the results are the same to the bit.
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "bl_vm.h"
#include "llasm_cpu.h"
#include "plat.h"

typedef void guest_fn(_cpu *cpu);
void nat_guest_return(void *cpu);

struct plane { float n[3], dist; uint8_t type, sign, pad[2]; };
struct side { uint32_t plane, surface, bevel; };
struct node { uint32_t plane; int32_t child[2]; };
struct leaf { uint16_t pad[6], first, count; uint32_t disp; };            // 20 bytes
struct brush { uint32_t contents; int32_t sides; uint32_t first, seen[3]; };  // seen: the last trace at each depth
struct result {
    float start[3], end[3], n[3], dist;
    uint8_t type, sign, pad[2];
    float fraction;
    uint32_t contents;
    uint16_t disp;
    uint8_t allsolid, startsolid;
    float left_solid;
    uint32_t surface[2];
    uint32_t more[4];
};
_Static_assert(sizeof(struct plane) == 20 && sizeof(struct leaf) == 20 && sizeof(struct brush) == 24 && sizeof(struct result) == 0x54, "guest layout");
#define SIDES 0x88
#define LEAVES 0x2c0154
#define LEAF_BRUSHES 0x400160
#define BRUSHES 0x42d168

// The engine's variables of the sweep in hand.
extern float loc_203489E8[3], loc_209B2D44[3];  // from, to
extern float loc_203489F8[3], loc_209B0C90[3], loc_209B0D04[3];  // the box: half size, its negative, half size
extern uint8_t loc_203489F4[], loc_209B0D1C[], loc_20348AA4[];  // mark displacements; done; any hit will do
extern uint32_t loc_209B2D20[], loc_209B2D50[], loc_209B2DB0[], loc_209B0CA8[];  // contents; a ray; a displacement was hit; brushes tested
extern int32_t loc_2019BF5C[];  // depth of nested traces
extern uint32_t loc_209B0D10[];  // number of the trace at each depth
extern uint32_t loc_2019BF54[], loc_2019BF58[];  // no surface
extern struct result loc_20348A08;
extern guest_fn loc_20034780, orig_loc_20030D70;
#define T loc_20348A08
#define RAY (loc_209B2D50[0])

static void brush(const uint8_t *bsp, const struct brush *b, int ray)
{
    int sides = b->sides;
    if (!sides) return;
    loc_209B0CA8[0]++;
    const float *from = loc_203489E8, *to = loc_209B2D44, *big = loc_203489F8, *small = loc_209B0C90;
    double fx = from[0], fy = from[1], fz = from[2], tx = to[0], ty = to[1], tz = to[2];
    float enter = -99999.0f, leave = 1.0f;
    int out = 0, starts_out = 0;
    const struct side *s = (const struct side *)(bsp + SIDES) + b->first, *hit = NULL;
    for (const struct side *end = s + (sides > 0 ? sides : 0); s < end; s++) {
        const struct plane *p = bl_g2h(s->plane);
        double x = p->n[0], y = p->n[1], z = p->n[2], dist = p->dist;
        if (ray) {
            if (s->bevel) continue;
        } else {
            double ox = (p->n[0] < 0 ? big : small)[0], oy = (p->n[1] < 0 ? big : small)[1], oz = (p->n[2] < 0 ? big : small)[2];
            dist = (float)(dist - (float)(oz * z + oy * y + ox * x));
        }
        float d1 = (float)(fz * z + fy * y + fx * x - dist), d2 = (float)(tz * z + ty * y + tx * x - dist);
        if (d1 > 0) {
            starts_out = 1;
            if (d2 > 0) return;
        } else {
            if (d2 <= 0) continue;
            out = 1;
        }
        if (d1 > d2) {
            float f = (float)((double)d1 - 0.03125);
            if (f < 0) f = 0;
            f = (float)(f / ((double)d1 - d2));
            if (f > enter) enter = f, hit = s;
        } else {
            float f = (float)(((double)d1 + 0.03125) / ((double)d1 - d2));
            if (f < leave) leave = f;
        }
    }
    if (!starts_out || (ray && (double)T.left_solid - enter > 0)) {
        T.contents = b->contents;
        T.startsolid = 1;
        if (!out) {
            T.allsolid = 1, T.fraction = 0, T.left_solid = 1;
            return;
        }
        if (leave == 1 || !(leave > T.left_solid)) return;
        T.left_solid = leave;
        if (!(T.fraction <= leave)) return;
        T.fraction = 1, T.surface[0] = loc_2019BF54[0], T.surface[1] = loc_2019BF58[0];
        return;
    }
    if (!(enter < leave) || !(enter > -99999.0f) || !(enter < T.fraction)) return;
    if (enter < 0) enter = 0;
    const struct plane *p = bl_g2h(hit->plane);
    T.fraction = enter;
    memcpy(T.n, p, 20);
    memcpy(T.surface, bl_g2h(hit->surface), 8);
    loc_209B2DB0[0] = 0;
    T.contents = b->contents;
}

// loc_200348F0: a displacement hit from behind counts as solid.
static void disp_end(void)
{
    if (!loc_209B2DB0[0]) return;
    const float *a = loc_203489E8, *b = loc_209B2D44;
    float x = (float)((double)b[0] - a[0]), y = (float)((double)b[1] - a[1]), z = (float)((double)b[2] - a[2]);
    if ((double)T.n[2] * z + (double)T.n[0] * x + (double)T.n[1] * y > 0) T.allsolid = T.startsolid = 1;
}

static void leaf(_cpu *cpu, const uint8_t *bsp, int32_t number, float f1, float f2)
{
    int depth = loc_2019BF5C[0], ray = RAY != 0, any = loc_20348AA4[0];
    uint32_t check = loc_209B0D10[depth], contents = loc_209B2D20[0];
    const struct leaf *l = (const struct leaf *)(bsp + LEAVES) + number;
    const uint16_t *which = (const uint16_t *)(bsp + LEAF_BRUSHES) + l->first;
    for (int i = 0, n = l->count; i < n; i++) {
        struct brush *b = (struct brush *)(bsp + BRUSHES) + which[i];
        uint32_t *seen = (uint32_t *)((uint8_t *)b + 12) + depth;
        if (*seen == check) continue;
        *seen = check;
        if (!(b->contents & contents)) continue;
        brush(bsp, b, ray);
        if (any) {
            if (T.fraction < 1) { loc_209B0D1C[0] = 1; return; }
        } else if (T.fraction == 0) return;
    }
    if (T.startsolid || !l->disp) return;
    uint32_t head = l->disp, at = head;
    do {
        const uint32_t *link = bl_g2h(at);
        at = link[4] == head ? 0 : link[4];
        uint32_t disp = link[0], *d = bl_g2h(disp), *seen = (uint32_t *)((uint8_t *)d + 0x68) + depth;
        if (*seen == check) continue;
        if (loc_203489F4[0]) *seen = check;
        if (!(d[0x3c / 4] & contents)) continue;
        uint32_t a[10] = { bl_h2g((void *)nat_guest_return), disp, bl_h2g(loc_203489E8), bl_h2g(loc_209B2D44), bl_h2g(loc_209B0C90), bl_h2g(loc_203489F8), 0, 0,
                           bl_h2g(&T), RAY == 1 };
        memcpy(a + 6, &f1, 4), memcpy(a + 7, &f2, 4);
        esp -= sizeof a;
        memcpy(REG2PTR(esp), a, sizeof a);
        loc_20034780(cpu);
        esp += sizeof a - 4;
        if (any) {
            if (T.fraction < 1) { loc_209B0D1C[0] = 1; break; }
        } else if (T.fraction == 0) break;
    } while (at);
    disp_end();
}

static void walk(_cpu *cpu, const uint8_t *bsp, int32_t num, float f1, float f2, const float *p1, const float *p2)
{
    if (T.fraction <= f1) return;
    const struct node *nodes = bl_g2h(*(const uint32_t *)bsp), *n;
    const float *half = loc_209B0D04;
    int ray = RAY != 0;
    float t1, t2, off;
    for (;;) {
        if (num < 0) { leaf(cpu, bsp, -1 - num, f1, f2); return; }
        n = nodes + num;
        const struct plane *p = bl_g2h(n->plane);
        double dist = p->dist;
        if (p->type < 3) {
            t1 = (float)(p1[p->type] - dist), t2 = (float)(p2[p->type] - dist), off = half[p->type];
        } else {
            double x = p->n[0], y = p->n[1], z = p->n[2];
            t1 = (float)(p1[2] * z + p1[1] * y + p1[0] * x - dist);
            t2 = (float)(p2[2] * z + p2[1] * y + p2[0] * x - dist);
            off = ray ? 0 : (float)(fabs(half[0] * x) + fabs(half[2] * z) + fabs(half[1] * y));
        }
        if (t1 > off && t2 > off) num = n->child[0];
        else if (t1 < -off && t2 < -off) num = n->child[1];
        else break;
    }
    int side = 0;
    float near = 1, far = 0;
    if (t1 < t2) {
        side = 1;
        float one = (float)(1.0 / ((double)t1 - t2));
        far = (float)(((double)off + t1 + 0.03125) * one);
        near = (float)(((double)t1 - off - 0.03125) * one);
    } else if (t1 > t2) {
        float one = (float)(1.0 / ((double)t1 - t2));
        far = (float)(((double)t1 - off - 0.03125) * one);
        near = (float)(((double)off + t1 + 0.03125) * one);
    }
    if (near > 1) near = 1; else if (near < 0) near = 0;
    float length = (float)((double)f2 - f1), mid[3];
    for (int i = 0; i < 3; i++) mid[i] = (float)(((double)p2[i] - p1[i]) * near + p1[i]);
    walk(cpu, bsp, n->child[side], f1, (float)((double)length * near + f1), p1, mid);
    if (loc_209B0D1C[0]) return;
    if (far > 1) far = 1; else if (far < 0) far = 0;
    for (int i = 0; i < 3; i++) mid[i] = (float)(((double)p2[i] - p1[i]) * far + p1[i]);
    walk(cpu, bsp, n->child[side ^ 1], (float)((double)length * far + f1), f2, mid, p2);
}

static int mode = -1, inside;
static struct { unsigned n, bad; uint64_t old_us, new_us; } cmp;

static void ret(_cpu *cpu, uint32_t args)
{
    uint32_t to = *(uint32_t *)REG2PTR(esp);
    esp += 4 + args;
    ((guest_fn *)REG2PTR(to))(cpu);
}

// ecx the map, edx the node; the two fractions, the two points.
void loc_20030D70(_cpu *cpu)
{
    if (__builtin_expect(mode < 0, 0)) {
        mode = getenv("BL_TRACE") ? atoi(getenv("BL_TRACE")) : 1;
        plat_log("[trace] native %d", mode);
    }
    if (!mode || inside) { orig_loc_20030D70(cpu); return; }
    struct { float f1, f2; uint32_t p1, p2; } a;
    memcpy(&a, REG2PTR(esp + 4), sizeof a);
    const uint8_t *bsp = REG2PTR(ecx);
    int32_t num = (int32_t)edx;
    if (mode != 2) {
        walk(cpu, bsp, num, a.f1, a.f2, bl_g2h(a.p1), bl_g2h(a.p2));
        ret(cpu, 16);
        return;
    }
    // Both on the same state. The marks of the tested brushes are those of the trace's number: the second run gets a new one.
    struct result first = T, was;
    uint8_t done = loc_209B0D1C[0], was_done;
    uint32_t disp = loc_209B2DB0[0], was_disp, brushes = loc_209B0CA8[0], was_brushes, back = *(uint32_t *)REG2PTR(esp);
    *(uint32_t *)REG2PTR(esp) = bl_h2g((void *)nat_guest_return);
    uint64_t t0 = plat_us();
    inside = 1, orig_loc_20030D70(cpu), inside = 0;
    uint64_t t1 = plat_us();
    was = T, was_done = loc_209B0D1C[0], was_disp = loc_209B2DB0[0], was_brushes = loc_209B0CA8[0] - brushes;
    T = first, loc_209B0D1C[0] = done, loc_209B2DB0[0] = disp, loc_209B0CA8[0] = brushes;
    loc_209B0D10[loc_2019BF5C[0]]++;
    uint64_t t2 = plat_us();
    walk(cpu, bsp, num, a.f1, a.f2, bl_g2h(a.p1), bl_g2h(a.p2));
    cmp.new_us += plat_us() - t2, cmp.old_us += t1 - t0, cmp.n++;
    if (memcmp(&was, &T, sizeof T) || was_done != loc_209B0D1C[0] || was_disp != loc_209B2DB0[0] || was_brushes != loc_209B0CA8[0] - brushes) {
        if (cmp.bad++ < 20)
            plat_log("[trace] differs: fraction %a %a, left %a %a, solid %d%d %d%d, done %d %d, disp %u %u, brushes %u %u, box %g %g %g", (double)was.fraction,
                     (double)T.fraction, (double)was.left_solid, (double)T.left_solid, was.allsolid, was.startsolid, T.allsolid, T.startsolid, was_done,
                     loc_209B0D1C[0], (unsigned)was_disp, (unsigned)loc_209B2DB0[0], (unsigned)was_brushes, (unsigned)(loc_209B0CA8[0] - brushes),
                     (double)loc_203489F8[0], (double)loc_203489F8[1], (double)loc_203489F8[2]);
        T = was, loc_209B0D1C[0] = was_done, loc_209B2DB0[0] = was_disp;
    }
    ((guest_fn *)REG2PTR(back))(cpu);  // the original took the arguments off
}

void bl_trace_report(unsigned pictures)
{
    if (mode == 2 && cmp.n)
        plat_log("[trace] %u sweeps compared, %u differ; a picture: %.1f sweeps, %.3f ms translated, %.3f ms native", cmp.n, cmp.bad, (float)cmp.n / pictures,
                 cmp.old_us / 1000.0 / pictures, cmp.new_us / 1000.0 / pictures);
    memset(&cmp, 0, sizeof cmp);
}
