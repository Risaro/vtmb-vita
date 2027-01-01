// What stands behind the walls is not drawn. The client collects the things to draw leaf by leaf
// (IClientLeafSystem::CollateRenderablesInLeaf, slot 13); here each new entry's box is tested against a small picture of the
// map's large opaque walls (third_party/opensk/occ_neon.c, files made by tools/map_occluders.py) and dropped when nothing of it
// can be seen. Dropped entries cost neither bones, lighting, draw calls nor the graphics chip's time.
//   BL_OCCLUDE=0       off
//   BL_OCCLUDE_TRIS=n  walls drawn per view, in triangles (1200)
//   BL_FAR_PX=n        also drops what is smaller than n pixels; 0, the default: nothing
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bl_phase.h"
#include "bl_vm.h"
#include "llasm_cpu.h"
#include "plat.h"
#include "../third_party/opensk/occ_neon.h"

extern char client_CreateInterface[];
extern void bl_occlude_collate(void *cpu);

struct wall { float n[3], d, c[3], r, area; uint16_t first, count; };
static struct wall *walls;
static uint32_t nwalls;
static float *verts;
static char loaded[64], wanted[64];

static struct {
    float eye[3], fwd[3], right[3], up[3], tx, ty, vp[16];
    int valid, drawn;        // set by the client's Render; the walls drawn for it
    uint32_t frame;
} view;
static int on = -1, most_tris, ready;
static float far_px;
static uint32_t original;    // the collating function of the client
static const float *render_eye;  // the eye of the view being collected: the sky and reflections have their own
static struct { uint32_t views, tested, hidden, off, small, kept, other, tris; uint64_t us, test_us; } stat;

// The map being loaded (bl_kernel32.c).
void bl_occlude_map(const char *path)
{
    const char *s = path, *e;
    for (const char *p = path; *p; p++) if (*p == '/' || *p == '\\') s = p + 1;
    e = strrchr(s, '.');
    snprintf(wanted, sizeof wanted, "%.*s", e ? (int)(e - s) : (int)strlen(s), s);
    for (char *p = wanted; *p; p++) if (*p >= 'A' && *p <= 'Z') *p |= 32;
}

static void load(void)
{
    if (!strcmp(wanted, loaded)) return;
    strcpy(loaded, wanted);
    free(walls), free(verts), walls = NULL, verts = NULL, nwalls = 0;
    char path[256];
    FILE *f = NULL;
    snprintf(path, sizeof path, "%s/occ/%s.occ", plat_user_dir(), loaded);
    f = fopen(path, "rb");
#ifdef BL_VITA
    if (!f) snprintf(path, sizeof path, "app0:occ/%s.occ", loaded), f = fopen(path, "rb");
#endif
    uint32_t h[4];
    if (f && fread(h, 16, 1, f) == 1 && !memcmp(h, "OCC1", 4) && h[1] <= 8192 && h[2] < 65536) {
        walls = malloc(h[1] * sizeof *walls + 4), verts = malloc(h[2] * 12 + 4);
        if (walls && verts && fread(walls, sizeof *walls, h[1], f) == h[1] && fread(verts, 12, h[2], f) == h[2]) nwalls = h[1];
        for (uint32_t i = 0; i < nwalls; i++)
            if (walls[i].count < 3 || walls[i].count > 64 || walls[i].first + walls[i].count > h[2]) nwalls = 0;
    }
    if (f) fclose(f);
    plat_log("[occlude] %s: %u walls", loaded, nwalls);
}

static float dot(const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

// Draws the walls that hide the most for their triangles.
static void draw_walls(void)
{
    static uint16_t pick[8192];
    static uint8_t level[8192];
    unsigned in[32] = { 0 };
    uint32_t n = 0;
    float kx = sqrtf(1 + view.tx * view.tx), ky = sqrtf(1 + view.ty * view.ty);
    uint64_t t0 = plat_us();
    for (uint32_t i = 0; i < nwalls; i++) {
        const struct wall *w = &walls[i];
        float front = dot(w->n, view.eye) - w->d;
        if (front <= 1) continue;
        float v[3] = { w->c[0] - view.eye[0], w->c[1] - view.eye[1], w->c[2] - view.eye[2] };
        float z = dot(v, view.fwd);
        if (z < -w->r || fabsf(dot(v, view.right)) - z * view.tx > w->r * kx || fabsf(dot(v, view.up)) - z * view.ty > w->r * ky) continue;
        float dd = dot(v, v), near = w->r * 0.5f;
        if (dd < near * near) dd = near * near;
        float score = w->area * front / (dd * sqrtf(dd) * (float)(w->count - 2));  // solid angle for a triangle
        union { float f; int32_t i; } u = { score };
        int l = ((u.i >> 23) - 127) + 20;  // powers of two
        l = l < 0 ? 0 : l > 31 ? 31 : l;
        pick[n] = (uint16_t)i, level[n++] = (uint8_t)l, in[l] += w->count - 2u;
    }
    int least = 31;
    for (unsigned sum = in[31]; least > 0 && (sum += in[least - 1]) <= (unsigned)most_tris;) least--;
    osk_occ_neon_begin(view.vp, view.eye, 2.0f);
    static const uint16_t fan[62 * 3] = {
#define T(i) 0, i + 1, i + 2
#define T8(i) T(i), T(i + 1), T(i + 2), T(i + 3), T(i + 4), T(i + 5), T(i + 6), T(i + 7)
        T8(0), T8(8), T8(16), T8(24), T8(32), T8(40), T8(48), T(56), T(57), T(58), T(59), T(60), T(61)
    };
    for (uint32_t i = 0; i < n; i++)
        if (level[i] >= least) {
            const struct wall *w = &walls[pick[i]];
            stat.tris += osk_occ_neon_add_mesh(NULL, verts + 3 * w->first, w->count, fan, w->count - 2u);
        }
    osk_occ_neon_finish();
    stat.views++, stat.us += plat_us() - t0;
}

// Hidden in the picture before too: the scene is drawn again at moments between the two.
#define SEEN 4096
static struct { uint32_t what, frame; } gone[SEEN];
static int stays_hidden(uint32_t what, uint32_t salt)
{
    uint32_t i = (what >> 4 ^ what >> 14 ^ salt) % SEEN, was = gone[i].frame;
    int same = gone[i].what == what;
    gone[i].what = what, gone[i].frame = view.frame;
    return same && (was == view.frame || was == view.frame - 1);
}

static int out_of_sight(const float *box)
{
    float mn[3], mx[3], c[3], big = 0;
    for (int i = 0; i < 3; i++) {
        float s = box[3 + i] - box[i];
        if (!(s >= 0 && s < 20000)) return 0;
        if (s > big) big = s;
    }
    if (big < 1) return 0;
    for (int i = 0; i < 3; i++) mn[i] = box[i] - 12, mx[i] = box[3 + i] + 12, c[i] = (mn[i] + mx[i]) * 0.5f - view.eye[i];
    float e[3] = { (mx[0] - mn[0]) * 0.5f, (mx[1] - mn[1]) * 0.5f, (mx[2] - mn[2]) * 0.5f };
    float z = dot(c, view.fwd), dd = dot(c, c);
    if (far_px > 0 && dd > 600 * 600 && big * 417 < far_px * sqrtf(dd)) return 3;
#define REACH(a) (fabsf(a[0]) * e[0] + fabsf(a[1]) * e[1] + fabsf(a[2]) * e[2])
    float rz = REACH(view.fwd);
    if (z < -rz) return 2;
    if (fabsf(dot(c, view.right)) - REACH(view.right) > (z + rz) * view.tx || fabsf(dot(c, view.up)) - REACH(view.up) > (z + rz) * view.ty) return 2;
    return nwalls && osk_occ_neon_test_aabb(mn, mx);
}

// --- what each thing costs (BL_OCCLUDE_COST=<first view>:<views>) ---
// The object gets a copy of its class's table with slot 9 (DrawModel) replaced; the word two before the table is the original.
extern void bl_occlude_draw(void *cpu);
unsigned bl_profile_draw_serial(void);
#define CLASSES 64
#define SLOTS 48
static struct { uint32_t from, copy; } classes[CLASSES];
static int nclasses, cost_from = -1, cost_views;
struct cost { char name[72]; uint64_t us; unsigned calls, draws; float far; };
static struct cost cost[256];
static int ncost, depth;

static void take_class(uint32_t what)
{
    uint32_t *at = bl_g2h(what), from = *at;
    for (int i = 0; i < nclasses; i++) {
        if (classes[i].copy == from) return;
        if (classes[i].from == from) { *at = classes[i].copy; return; }
    }
    if (nclasses == CLASSES) return;
    uint32_t copy = bl_guest_malloc((SLOTS + 4) * 4), *t = bl_g2h(copy);
    memcpy(t + 3, (uint32_t *)bl_g2h(from) - 1, (SLOTS + 1) * 4);
    t[2] = from, t[4 + 9] = bl_h2g((void *)bl_occlude_draw);
    classes[nclasses].from = from, classes[nclasses++].copy = copy + 16;
    *at = copy + 16;
}

void bl_occlude_draw_c(void *vcpu)
{
    _cpu *cpu = vcpu;
    uint32_t a[2], self = ecx, *t = bl_g2h(*(uint32_t *)bl_g2h(self)), old = ((uint32_t *)bl_g2h(t[-2]))[9];
    memcpy(a, (uint32_t *)REG2PTR(esp) + 1, sizeof a);
    uint64_t t0 = plat_us();
    unsigned d0 = bl_profile_draw_serial();
    depth++;
    eax = bl_call_guest(cpu, old, BL_THISCALL, self, 2, a);
    if (--depth || (int)view.frame < cost_from || (int)view.frame >= cost_from + cost_views) return;
    uint64_t us = plat_us() - t0;
    uint32_t result = eax, m = bl_call_guest(cpu, t[8], BL_THISCALL, self, 0, NULL);
    eax = result;
    char name[72], other[16];
    snprintf(other, sizeof other, "class %x", t[-2]);
    snprintf(name, sizeof name, "%s", m ? (char *)bl_g2h(m) : other);
    int i = 0;
    while (i < ncost && strcmp(cost[i].name, name)) i++;
    if (i == ncost) { if (ncost == 256) return; strcpy(cost[ncost++].name, name); }
    cost[i].us += us, cost[i].calls++, cost[i].draws += bl_profile_draw_serial() - d0;
}

static void cost_report(void)
{
    uint64_t sum = 0;
    unsigned draws = 0;
    for (int i = 0; i < ncost; i++) sum += cost[i].us, draws += cost[i].draws;
    plat_log("[cost] %.2f ms and %.1f draws a view in %d kinds", sum / 1000.0 / cost_views, (float)draws / cost_views, ncost);
    for (int i = 0; i < ncost; i++)
        plat_log("[cost] %.3f ms %.1f calls %.1f draws %s", cost[i].us / 1000.0 / cost_views, (float)cost[i].calls / cost_views, (float)cost[i].draws / cost_views, cost[i].name);
}

struct entry { uint32_t what; uint16_t leaf, flags; uint32_t box; };
struct list { struct entry e[6][0x1000]; int32_t n[6]; };

void bl_occlude_collate_c(void *vcpu)
{
    _cpu *cpu = vcpu;
    uint32_t a[4], self = ecx;
    memcpy(a, (uint32_t *)REG2PTR(esp) + 1, sizeof a);
    struct list *l = bl_g2h(*(uint32_t *)bl_g2h(a[3]));
    int32_t was[6];
    memcpy(was, l->n, sizeof was);
    eax = bl_call_guest(cpu, original, BL_THISCALL, self, 4, a);
    if (bl_phases) for (int g = 0; g < 6; g++) bl_phase_things += (unsigned)(l->n[g] - was[g]);
    if (!view.valid) return;
    float off = fabsf(render_eye[0] - view.eye[0]) + fabsf(render_eye[1] - view.eye[1]) + fabsf(render_eye[2] - view.eye[2]);
    if (!(off < 0.5f)) { stat.other++; return; }
    if (!view.drawn) load(), draw_walls(), view.drawn = 1;
    static int dump = -1;
    if (dump < 0) dump = getenv("BL_OCCLUDE_DUMP") ? atoi(getenv("BL_OCCLUDE_DUMP")) : 0;
    uint64_t t0 = plat_us();
    for (int g = 0; g < 6; g++) {
        int32_t to = was[g];
        for (int32_t i = was[g]; i < l->n[g]; i++) {
            struct entry *e = &l->e[g][i];
            int why = e->box ? out_of_sight(bl_g2h(e->box)) : 0;
            stat.tested++;
            if (dump && view.frame == (uint32_t)dump && e->box) {  // BL_OCCLUDE_DUMP=<view>: what is in it
                const float *b = bl_g2h(e->box);
                float x = (b[0] + b[3]) / 2 - view.eye[0], y = (b[1] + b[4]) / 2 - view.eye[1], z = (b[2] + b[5]) / 2 - view.eye[2];
                uint32_t m = bl_call_guest(cpu, ((uint32_t *)bl_g2h(*(uint32_t *)bl_g2h(e->what)))[8], BL_THISCALL, e->what, 0, NULL);
                plat_log("[thing] group %d why %d far %.0f size %.0f %.0f %.0f flags %x %.80s", g, why, sqrtf(x * x + y * y + z * z), b[3] - b[0], b[4] - b[1],
                         b[5] - b[2], e->flags, m ? (char *)bl_g2h(m) : "-");
            }
            if (why && stays_hidden(e->what, (uint32_t)g)) {
                if (why == 3) stat.small++; else if (why == 2) stat.off++; else stat.hidden++;
                continue;
            }
            if (cost_views) take_class(e->what);
            l->e[g][to++] = *e, stat.kept++;
        }
        bl_phase_things -= (unsigned)(l->n[g] - to), l->n[g] = to;
    }
    stat.test_us += plat_us() - t0;
}

// Puts collate() in the client's table. The table itself is read only: the object gets a copy.
static void attach(_cpu *cpu)
{
    ready = 1;
    uint32_t args[2] = { bl_guest_malloc(32), 0 };
    strcpy(bl_g2h(args[0]), "ClientLeafSystem001");
    uint32_t it = bl_call_guest(cpu, bl_h2g(client_CreateInterface), BL_CDECL, 0, 2, args);
    if (!it) { plat_log("[occlude] no leaf system"); on = 0; return; }
    const uint32_t *table = bl_g2h(*(uint32_t *)bl_g2h(it));
    uint32_t copy = bl_guest_malloc(32 * 4), *t = bl_g2h(copy);
    memcpy(t, table - 1, 27 * 4);  // what it is, then its 24 functions
    original = t[1 + 13], t[1 + 13] = bl_h2g((void *)bl_occlude_collate);
    *(uint32_t *)bl_g2h(it) = copy + 4;
    // Both lie in the client's data: 104CEE10 the leaf system, 10618F7C the origin of the view being drawn.
    render_eye = bl_g2h(it + (0x10618F7C - 0x104CEE10));
    plat_log("[occlude] on, %d triangles of walls, %.1f pixels", most_tris, far_px);
}

// The client is about to draw a view from here (bl_client.c). angles: pitch, yaw, roll; fov: across, in degrees.
void bl_occlude_view(void *cpu, const float *origin, const float *angles, float fov)
{
    if (on < 0) {
        on = getenv("BL_OCCLUDE") ? atoi(getenv("BL_OCCLUDE")) : 1;
        most_tris = getenv("BL_OCCLUDE_TRIS") ? atoi(getenv("BL_OCCLUDE_TRIS")) : 1200;
        far_px = getenv("BL_FAR_PX") ? (float)atof(getenv("BL_FAR_PX")) : 0;
    }
    if (!on) return;
    if (!ready) {
        attach(cpu);
        const char *c = getenv("BL_OCCLUDE_COST");
        if (c) cost_from = atoi(c), cost_views = strchr(c, ':') ? atoi(strchr(c, ':') + 1) : 30;
    }
    if (cost_views && (int)view.frame == cost_from + cost_views) cost_report();
    memcpy(view.eye, origin, 12);
    float p = angles[0] * (float)M_PI / 180, y = angles[1] * (float)M_PI / 180, r = angles[2] * (float)M_PI / 180;
    float sp = sinf(p), cp = cosf(p), sy = sinf(y), cy = cosf(y), sr = sinf(r), cr = cosf(r);
    const float f[3] = { cp * cy, cp * sy, -sp }, ri[3] = { -sr * sp * cy + cr * sy, -sr * sp * sy - cr * cy, -sr * cp };
    const float u[3] = { cr * sp * cy + sr * sy, cr * sp * sy - sr * cy, cr * cp };
    memcpy(view.fwd, f, 12), memcpy(view.right, ri, 12), memcpy(view.up, u, 12);
    view.valid = fov > 5 && fov < 150, view.drawn = 0, view.frame++;
    if (view.valid) {
        view.tx = tanf(fov * (float)M_PI / 360) * 1.05f, view.ty = view.tx * 0.75f;  // the game's pictures are 4:3, cut later
        memset(view.vp, 0, sizeof view.vp);
        for (int i = 0; i < 3; i++) view.vp[i] = ri[i] / view.tx, view.vp[4 + i] = u[i] / view.ty, view.vp[12 + i] = f[i];
        view.vp[3] = -dot(ri, origin) / view.tx, view.vp[7] = -dot(u, origin) / view.ty, view.vp[15] = -dot(f, origin);
    }
    if (view.frame % 120 == 0) {
        float n = 120;
        plat_log("[occlude] a frame: %.1f tested, %.1f behind walls, %.1f beside the view, %.1f too small, %.1f drawn; %.1f leaves of other views; "
                 "walls %.0f triangles, %.2f ms, tests %.2f ms", stat.tested / n, stat.hidden / n, stat.off / n, stat.small / n, stat.kept / n, stat.other / n,
                 stat.tris / n, stat.us / 1000.0 / n, stat.test_us / 1000.0 / n);
        memset(&stat, 0, sizeof stat);
    }
}
