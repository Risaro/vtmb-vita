// The walls of a map in a small depth picture, and what stands behind them. Shared by runtime/bl_occlude.c and its test on the
// PC, tests/occlude_test.c: nothing here knows the game.
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "../third_party/opensk/occ_neon.h"
#ifdef __ARM_NEON
#include <arm_neon.h>
#include "../third_party/opensk/neon_cmp.h"
#endif

struct wall { float n[3], d, c[3], r, area; uint16_t first, count; };  // as in the file
struct walls4 { float nx[4], ny[4], nz[4], d[4], cx[4], cy[4], cz[4], r[4]; };
static struct walls4 *wall4;
static struct { float area; uint16_t first, count; } *wall_of;
static uint32_t nwalls;
static float *verts;

static struct {
    float eye[3], fwd[3], right[3], up[3], tx, ty, vp[16];
    int valid, drawn;        // set by the client's Render; the walls drawn for it
    uint32_t frame;
} view;

static float dot(const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

// The contents of an .occ file. 0: not one.
static int walls_take(const struct wall *w, uint32_t n, const float *v, uint32_t nv)
{
    free(wall4), free(wall_of), free(verts), wall4 = NULL, wall_of = NULL, verts = NULL, nwalls = 0;
    for (uint32_t i = 0; i < n; i++) if (w[i].count < 3 || w[i].count > 64 || w[i].first + w[i].count > nv) return 0;
    if (!n || posix_memalign((void **)&wall4, 16, (n + 3) / 4 * sizeof *wall4)) return 0;
    wall_of = malloc(n * sizeof *wall_of), verts = malloc(nv * 12 + 4);
    if (!wall_of || !verts) return 0;
    memset(wall4, 0, (n + 3) / 4 * sizeof *wall4);
    for (uint32_t i = 0; i < (n + 3) / 4 * 4; i++) {
        struct walls4 *q = &wall4[i / 4];
        int k = i & 3;
        if (i >= n) { q->d[k] = 1e9f; continue; }  // never looked at from the front
        q->nx[k] = w[i].n[0], q->ny[k] = w[i].n[1], q->nz[k] = w[i].n[2], q->d[k] = w[i].d;
        q->cx[k] = w[i].c[0], q->cy[k] = w[i].c[1], q->cz[k] = w[i].c[2], q->r[k] = w[i].r;
        wall_of[i].area = w[i].area, wall_of[i].first = w[i].first, wall_of[i].count = w[i].count;
    }
    memcpy(verts, v, nv * 12), nwalls = n;
    return 1;
}

static void view_set(const float *origin, const float *angles, float fov)
{
    memcpy(view.eye, origin, 12);
    float p = angles[0] * (float)M_PI / 180, y = angles[1] * (float)M_PI / 180, r = angles[2] * (float)M_PI / 180;
    float sp = sinf(p), cp = cosf(p), sy = sinf(y), cy = cosf(y), sr = sinf(r), cr = cosf(r);
    const float f[3] = { cp * cy, cp * sy, -sp }, ri[3] = { -sr * sp * cy + cr * sy, -sr * sp * sy - cr * cy, -sr * cp };
    const float u[3] = { cr * sp * cy + sr * sy, cr * sp * sy - sr * cy, cr * cp };
    memcpy(view.fwd, f, 12), memcpy(view.right, ri, 12), memcpy(view.up, u, 12);
    view.valid = fov > 5 && fov < 150, view.drawn = 0, view.frame++;
    if (!view.valid) return;
    view.tx = tanf(fov * (float)M_PI / 360) * 1.05f, view.ty = view.tx * 0.75f;  // the game's pictures are 4:3, cut later
    memset(view.vp, 0, sizeof view.vp);
    for (int i = 0; i < 3; i++) view.vp[i] = ri[i] / view.tx, view.vp[4 + i] = u[i] / view.ty, view.vp[12 + i] = f[i];
    view.vp[3] = -dot(ri, origin) / view.tx, view.vp[7] = -dot(u, origin) / view.ty, view.vp[15] = -dot(f, origin);
}

// Draws the walls that hide the most for their triangles, at most `most` triangles. Those that would cover less than about
// `least_px` points of the small picture are left out. Returns the triangles drawn.
static unsigned draw_walls(unsigned most, float least_px)
{
    static uint16_t pick[8192];
    static uint8_t level[8192];
    unsigned in[32] = { 0 }, drawn = 0;
    uint32_t n = 0;
    const float kx = sqrtf(1 + view.tx * view.tx), ky = sqrtf(1 + view.ty * view.ty);
    const float least_angle = least_px * (2 * view.tx / OSK_OCCN_W) * (2 * view.ty / OSK_OCCN_H);
    for (uint32_t i = 0; i < nwalls; i += 4) {
        const struct walls4 *q = &wall4[i / 4];
        float front[4], dd[4];
        uint32_t see = 0;
#ifdef __ARM_NEON
#define V(a) vld1q_f32(q->a)
#define DOT(x, y, z, v) vmlaq_n_f32(vmlaq_n_f32(vmulq_n_f32(x, (v)[0]), y, (v)[1]), z, (v)[2])
        const float32x4_t f = vsubq_f32(DOT(V(nx), V(ny), V(nz), view.eye), V(d));
        const float32x4_t x = vsubq_f32(V(cx), vdupq_n_f32(view.eye[0])), y = vsubq_f32(V(cy), vdupq_n_f32(view.eye[1])), z = vsubq_f32(V(cz), vdupq_n_f32(view.eye[2]));
        const float32x4_t r = V(r), a = DOT(x, y, z, view.fwd), b = vabsq_f32(DOT(x, y, z, view.right)), c = vabsq_f32(DOT(x, y, z, view.up));
        float32x4_t m = vminq_f32(vsubq_f32(f, vdupq_n_f32(1)), vaddq_f32(r, a));
        m = vminq_f32(m, vsubq_f32(vmlaq_n_f32(vmulq_n_f32(r, kx), a, view.tx), b));
        m = vminq_f32(m, vsubq_f32(vmlaq_n_f32(vmulq_n_f32(r, ky), a, view.ty), c));
        const uint16x4_t s = vmovn_u32(osk_vcgtq_f32(m, vdupq_n_f32(0)));
        const uint64_t bits = vget_lane_u64(vreinterpret_u64_u16(s), 0);
        if (!bits) continue;
        see = (uint32_t)(bits & 1) | (uint32_t)(bits >> 15 & 2) | (uint32_t)(bits >> 30 & 4) | (uint32_t)(bits >> 45 & 8);
        vst1q_f32(front, f);
        vst1q_f32(dd, vmaxq_f32(vmlaq_f32(vmlaq_f32(vmulq_f32(x, x), y, y), z, z), vmulq_n_f32(vmulq_f32(r, r), 0.25f)));
#undef V
#undef DOT
#else
        for (int k = 0; k < 4; k++) {
            const float v[3] = { q->cx[k] - view.eye[0], q->cy[k] - view.eye[1], q->cz[k] - view.eye[2] }, r = q->r[k], a = dot(v, view.fwd);
            front[k] = q->nx[k] * view.eye[0] + q->ny[k] * view.eye[1] + q->nz[k] * view.eye[2] - q->d[k];
            dd[k] = dot(v, v) > r * r * 0.25f ? dot(v, v) : r * r * 0.25f;
            if (front[k] > 1 && r + a > 0 && r * kx + a * view.tx > fabsf(dot(v, view.right)) && r * ky + a * view.ty > fabsf(dot(v, view.up))) see |= 1u << k;
        }
#endif
        for (; see; see &= see - 1) {
            const int k = __builtin_ctz(see);
            const unsigned tris = wall_of[i + k].count - 2u;
            const float angle = wall_of[i + k].area * front[k] / (dd[k] * sqrtf(dd[k]));  // of the sphere around the eye
            if (angle < least_angle) continue;
            union { float f; int32_t i; } u = { angle / (float)tris };
            int l = ((u.i >> 23) - 127) + 20;  // powers of two
            l = l < 0 ? 0 : l > 31 ? 31 : l;
            pick[n] = (uint16_t)(i + k), level[n++] = (uint8_t)l, in[l] += tris;
        }
    }
    int least = 31;
    for (unsigned sum = in[31]; least > 0 && (sum += in[least - 1]) <= most;) least--;
    osk_occ_neon_begin(view.vp, view.eye, 2.0f);
    static const uint16_t fan[62 * 3] = {
#define T(i) 0, i + 1, i + 2
#define T8(i) T(i), T(i + 1), T(i + 2), T(i + 3), T(i + 4), T(i + 5), T(i + 6), T(i + 7)
        T8(0), T8(8), T8(16), T8(24), T8(32), T8(40), T8(48), T(56), T(57), T(58), T(59), T(60), T(61)
#undef T8
#undef T
    };
    for (uint32_t i = 0; i < n; i++)
        if (level[i] >= least) drawn += osk_occ_neon_add_mesh(NULL, verts + 3 * wall_of[pick[i]].first, wall_of[pick[i]].count, fan, wall_of[pick[i]].count - 2u);
    osk_occ_neon_finish();
    return drawn;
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

// The tree of the map, as the engine keeps it.
struct node {
    int32_t area, contents;  // -1: a node, else a leaf; 1: solid
    int32_t seen;            // the number of the view's visibility set it belongs to
    float c[3], e[3];        // its box: middle and half sizes
    uint32_t parent, plane, child[2];
    uint16_t first, count;   // the surfaces in its plane
};
#define MOST_HIDDEN 1024
static struct { struct node *n; int32_t seen; } cut[MOST_HIDDEN];
static int ncut;
static unsigned node_tests;

// Takes whole branches that the walls hide out of the visibility set; branches_back() returns them.
static void cut_branches(struct node *n, int32_t set, struct node *(*at)(uint32_t))
{
    struct node *stack[256];
    int top = 0;
    for (;;) {
        if (n->contents != 1 && n->seen == set) {
            const float v[3] = { n->c[0] - view.eye[0], n->c[1] - view.eye[1], n->c[2] - view.eye[2] };
#define REACH(a) (fabsf((a)[0]) * n->e[0] + fabsf((a)[1]) * n->e[1] + fabsf((a)[2]) * n->e[2])
            const float z = dot(v, view.fwd) + REACH(view.fwd);
            // Beside the picture: the game leaves those out itself.
            if (z > 0 && fabsf(dot(v, view.right)) - REACH(view.right) < z * view.tx && fabsf(dot(v, view.up)) - REACH(view.up) < z * view.ty) {
#undef REACH
                int hidden = 0;
                if (z - 2 * (fabsf(view.fwd[0]) * n->e[0] + fabsf(view.fwd[1]) * n->e[1] + fabsf(view.fwd[2]) * n->e[2]) > 2) {
                    float mn[3], mx[3];
                    for (int i = 0; i < 3; i++) mn[i] = n->c[i] - n->e[i] - 2, mx[i] = n->c[i] + n->e[i] + 2;
                    node_tests++, hidden = osk_occ_neon_test_aabb(mn, mx);
                }
                if (hidden) {
                    if (ncut < MOST_HIDDEN && stays_hidden((uint32_t)(uintptr_t)n, 77)) cut[ncut].n = n, cut[ncut++].seen = n->seen;
                } else if (n->contents < 0 && top < 255) {
                    stack[top++] = at(n->child[1]), n = at(n->child[0]);
                    continue;
                }
            }
        }
        if (!top) break;
        n = stack[--top];
    }
    for (int i = 0; i < ncut; i++) cut[i].n->seen = ~set;
}
static void branches_back(void) { while (ncut) ncut--, cut[ncut].n->seen = cut[ncut].seen; }
