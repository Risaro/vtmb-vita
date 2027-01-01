// A model that stands still gives the same draws in every frame, but for the camera. They are kept here when it is drawn for
// the second time with the same inputs (bl_studio.c makes the key from all of them), and issued later straight from here.
// A draw is kept as the whole of the state the backend reads for it, not as what changed since the draw before: the shader
// API leaves out what is already set, so a difference would depend on what was drawn earlier.
//
// The camera's constants (c2 eye, c4..c7 and c8..c11 projection, c12..c15 view, c16 fog range) are those of the first model
// drawn by the guest in that view and frame. This model and now and then another one are compared with what is kept of them;
// a difference throws everything away.
// BL_PROP_TAPE=0: the guest draws every model; 2: it draws them and each is compared. BL_PROP_KB: memory for the draws.
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#ifdef __ARM_NEON
#include <arm_neon.h>
#endif

#include "d3d9_props.h"
#include "d3d9_render_common.h"
#include "d3d9_render_mt.h"
#include "plat.h"

extern struct d3d_state st;

// The render states the backend reads for a draw with its own shaders.
static const uint8_t states[] = { 7, 14, 15, 19, 20, 22, 23, 24, 25, 27, 28, 29, 34, 35, 36, 37, 38, 52, 53, 54, 55, 56, 57, 58, 59,
                                  60, 168, 171, 174, 175, 195, 206, 207, 208, 209 };
#define NS (sizeof states)
static const uint8_t stage_states[] = { 7, 8, 9, 10, 11, 22, 23, 24 };
#define NT (sizeof stage_states)
#define CAMERA 0x1FFF4u  // c2, c4..c16

struct block { struct block *next; uint32_t hash, n; uint32_t w[]; };  // shared by all draws with the same contents
struct kept {
    uint32_t type, min, nverts, start, count, fvf;
    int32_t base;
    struct obj *vs, *ps, *vdecl, *indices, *stream[4];
    uint32_t offset[4], stride[4];
    uint32_t samplers, vmask[8], pmask[8];
    const struct block *rs, *ss, *vc, *pc;  // render states; textures with their states; constants
    uint8_t moved, old;                     // c4..c7 include the model's matrix; a ps_1_x shader: its stage states too
};
struct tape { struct tape *next; uint64_t key; uint32_t ret, lod; uint16_t n, used; float bone[12]; struct kept d[]; };

#define MAX_DRAWS 32
static struct tape *tapes[512];
static struct block *blocks[512];
static uint64_t seen[1024];
static uint8_t *arena;
static uint32_t at, room;
static int mode = -1;
int d3d_prop_on;  // a model is being watched
static struct { uint64_t key; struct prop_view view; float bone[12]; int n, bad; struct tape *old; struct kept d[MAX_DRAWS]; } now;
static struct { struct prop_view view; uint32_t viewport[6]; struct obj *rt, *ds; uint32_t frame; float c[17][4]; } cam[4];
static uint32_t frame = 1, turn;
static _Atomic int stale;  // an object named in what is kept was freed or rewritten, perhaps by another thread
static struct { unsigned hit, draws, real, kept, plain, flush, diff, full, gone, why[8]; uint64_t us; } count;
static const char *const reasons[8] = { "", "drawn otherwise", "no shader", "dynamic buffer", "many draws", "other camera", "other matrix", "no room" };

static void forget(void)
{
    memset(tapes, 0, sizeof tapes), memset(blocks, 0, sizeof blocks);
    at = 0, count.flush++;
}

static void *take(uint32_t n)
{
    n = (n + 7) & ~7u;
    if (!arena || at + n > room) return NULL;
    at += n;
    return arena + at - n;
}

static uint32_t mix(const uint32_t *w, uint32_t n)
{
    uint32_t h = 2166136261u;
    for (uint32_t i = 0; i < n; i++) h = (h ^ w[i]) * 16777619u, h ^= h >> 15;
    return h;
}

static const struct block *block(const uint32_t *w, uint32_t n)
{
    uint32_t h = mix(w, n);
    struct block **head = &blocks[h % 512];
    for (struct block *b = *head; b; b = b->next)
        if (b->hash == h && b->n == n && !memcmp(b->w, w, n * 4)) return b;
    struct block *b = take(sizeof *b + n * 4);
    if (!b) return NULL;
    b->hash = h, b->n = n, memcpy(b->w, w, n * 4);
    b->next = *head, *head = b;
    return b;
}

// The part of a draw that lives in blocks, in the order put_draw() writes it back.
static uint32_t read_rs(const struct d3d_state *s, uint32_t *w)
{
    for (unsigned i = 0; i < NS; i++) w[i] = s->rs[states[i]];
    return NS;
}
static uint32_t read_ss(const struct d3d_state *s, uint32_t samplers, int old, uint32_t *w)
{
    uint32_t n = 0;
    for (uint32_t m = samplers; m; m &= m - 1) {
        unsigned i = (unsigned)__builtin_ctz(m);
        memcpy(w + n, &s->texture[i], sizeof s->texture[i]), n += sizeof s->texture[i] / 4;
        memcpy(w + n, s->ss[i], sizeof s->ss[i]), n += 14;
        for (unsigned k = 0; old && i < 8 && k < NT; k++) w[n++] = s->tss[i][stage_states[k]];
    }
    return n;
}
static uint32_t read_consts(const uint32_t from[][4], const uint32_t mask[8], uint32_t *w)
{
    uint32_t n = 0;
    for (unsigned g = 0; g < 8; g++)
        for (uint32_t m = mask[g]; m; m &= m - 1, n += 4) memcpy(w + n, from[32 * g + (unsigned)__builtin_ctz(m)], 16);
    return n;
}

// c4..c7 of a model with its own matrix: the camera's rows applied to it, as D3DXMatrixMultiply and a transpose give them.
static void model_rows(const float vp[4][4], const float *b, float out[4][4])
{
    for (int j = 0; j < 4; j++)
        for (int k = 0; k < 4; k++)
            out[j][k] = (float)((double)b[k] * vp[j][0] + (double)b[4 + k] * vp[j][1] + (double)b[8 + k] * vp[j][2] + (k == 3 ? vp[j][3] : 0.0));
}

static int near_rows(const float a[4][4], const float b[4][4])
{
    for (int j = 0; j < 4; j++)
        for (int k = 0; k < 4; k++) {
            float d = a[j][k] - b[j][k], m = a[j][k] < 0 ? -a[j][k] : a[j][k];
            if (!((d < 0 ? -d : d) <= 1e-4f * m + 1e-3f)) return 0;
        }
    return 1;
}

void d3d_prop_spoil(void) { now.bad = 1; }

void d3d_prop_draw(const struct d3d_state *s, uint32_t type, int32_t base, uint32_t min, uint32_t nverts, uint32_t start,
                   uint32_t n, int indexed)
{
    static uint32_t w[1024];
    if (now.bad || !n) return;
    if (!indexed || !nverts || !s->indices || !s->vs || !s->ps) { now.bad = 2; return; }
    if (now.n == MAX_DRAWS) { now.bad = 4; return; }
    const struct d3d_shader_info *v = d3d_shader_info_of(0, s->vs->serial, bl_g2h(s->vs->mem)), *p = d3d_shader_info_of(1, s->ps->serial, bl_g2h(s->ps->mem));
    if (!v || !p) { now.bad = 2; return; }
    struct kept *k = &now.d[now.n];
    memset(k, 0, sizeof *k);
    k->type = type, k->base = base, k->min = min, k->nverts = nverts, k->start = start, k->count = n;
    k->fvf = s->fvf, k->vs = s->vs, k->ps = s->ps, k->vdecl = s->vdecl, k->indices = s->indices;
    if (k->indices->usage & 0x200) now.bad = 3;
    for (int i = 0; i < 16; i++) {
        if (!s->stream[i]) continue;
        if (i >= 4 || (s->stream[i]->usage & 0x200)) { now.bad = 3; return; }
        k->stream[i] = s->stream[i], k->offset[i] = s->stream_offset[i], k->stride[i] = s->stream_stride[i];
    }
    k->samplers = p->sampler_mask & 0xFFFF, k->old = p->major == 1;
    memcpy(k->vmask, v->const_read, sizeof k->vmask), memcpy(k->pmask, p->const_read, sizeof k->pmask);
    k->vmask[0] &= ~CAMERA;
    if (k->vmask[1] >> 16 & 7) k->vmask[1] |= 7u << 16;  // c48..c50, the only matrix
    k->pmask[7] = 0;                                    // 224 registers
    // All of it has one camera, and the next draws will get another one.
    const float (*c)[4] = (const float (*)[4])s->vs_f;
    if (now.n && memcmp(c[8], cam[3].c[8], 128)) now.bad = 5;
    if (!now.n) memcpy(cam[3].c, c, sizeof cam[3].c);  // kept aside until the model is complete
    float rows[4][4];
    k->moved = memcmp(c[4], c[8], 64) != 0;
    if (k->moved && (model_rows(&c[8], now.bone, rows), !near_rows(&c[4], rows))) now.bad = 6;
    if (now.bad) return;
    if (!(k->rs = block(w, read_rs(s, w))) || !(k->ss = block(w, read_ss(s, k->samplers, k->old, w))) ||
        !(k->vc = block(w, read_consts(s->vs_f, k->vmask, w))) || !(k->pc = block(w, read_consts(s->ps_f, k->pmask, w)))) {
        now.bad = 7;
        return;
    }
    now.n++;
}

// --- issuing ---------------------------------------------------------------------------------------

static uint32_t undo[6144];  // one draw changes less than 2048 words
static uint32_t nundo;

static inline int same(const uint32_t *a, const uint32_t *b, uint32_t n)
{
#ifdef __ARM_NEON
    if (n >= 4) {
        uint32x4_t d = vdupq_n_u32(0);
        for (; n >= 4; n -= 4, a += 4, b += 4) d = vorrq_u32(d, veorq_u32(vld1q_u32(a), vld1q_u32(b)));
        uint32x2_t e = vorr_u32(vget_low_u32(d), vget_high_u32(d));
        if (vget_lane_u32(vpmax_u32(e, e), 0)) return 0;
    }
#endif
    while (n--) if (*a++ != *b++) return 0;
    return 1;
}

// Writes n bytes of the state; what was there comes back after the model: the shader API still counts on it.
static inline void put(void *to, const void *from, uint32_t n)
{
    if (same(to, from, n / 4)) return;
    memcpy(undo + nundo, to, n), nundo += n / 4;
    undo[nundo++] = (uint32_t)((uint8_t *)to - (uint8_t *)&st), undo[nundo++] = n;
    memcpy(to, from, n);
    d3d_touch(to, n);
}

static void put_back(void)
{
    while (nundo) {
        uint32_t n = undo[--nundo], off = undo[--nundo];
        nundo -= n / 4;
        memcpy((uint8_t *)&st + off, undo + nundo, n);
        d3d_touch((uint8_t *)&st + off, n);
    }
}

static void put_consts(uint32_t to[][4], const uint32_t mask[8], const uint32_t *w)
{
    for (unsigned g = 0; g < 8; g++)
        for (uint32_t m = mask[g]; m; ) {  // runs of neighbours together
            unsigned i = (unsigned)__builtin_ctz(m), n = m == ~0u ? 32 : (unsigned)__builtin_ctz(~(m >> i));
            put(to[32 * g + i], w, 16 * n);
            w += 4 * n;
            m = i + n >= 32 ? 0 : m & (~0u << (i + n));
        }
}

static void issue(const struct tape *t, const float (*c)[4])
{
    const struct kept *was = NULL;
    for (const struct kept *k = t->d; k < t->d + t->n; was = k++) {
        float rows[4][4];
        if (nundo > 4096) put_back(), was = NULL;
        if (!was) put(st.vs_f[2], c[2], 16), put(st.vs_f[8], c[8], 9 * 16);
        if (!was || was->moved != k->moved) {
            if (k->moved) model_rows(&c[8], t->bone, rows);
            put(st.vs_f[4], k->moved ? rows : &c[8], 64);
        }
        put(&st.vs, &k->vs, sizeof k->vs), put(&st.ps, &k->ps, sizeof k->ps);
        put(&st.vdecl, &k->vdecl, sizeof k->vdecl), put(&st.fvf, &k->fvf, 4), put(&st.indices, &k->indices, sizeof k->indices);
        put(st.stream, k->stream, sizeof k->stream), put(st.stream_offset, k->offset, 16), put(st.stream_stride, k->stride, 16);
        if (!was || was->rs != k->rs)
            for (unsigned i = 0; i < NS; i++) put(&st.rs[states[i]], &k->rs->w[i], 4);
        if (!was || was->ss != k->ss || was->samplers != k->samplers || was->old != k->old) {
            const uint32_t *w = k->ss->w;
            for (uint32_t m = k->samplers; m; m &= m - 1) {
                unsigned i = (unsigned)__builtin_ctz(m);
                put(&st.texture[i], w, sizeof st.texture[i]), w += sizeof st.texture[i] / 4;
                put(st.ss[i], w, sizeof st.ss[i]), w += 14;
                for (unsigned j = 0; k->old && i < 8 && j < NT; j++) put(&st.tss[i][stage_states[j]], w++, 4);
            }
        }
        if (!was || was->vc != k->vc || memcmp(was->vmask, k->vmask, sizeof k->vmask)) put_consts(st.vs_f, k->vmask, k->vc->w);
        if (!was || was->pc != k->pc || memcmp(was->pmask, k->pmask, sizeof k->pmask)) put_consts(st.ps_f, k->pmask, k->pc->w);
        d3d_render_draw(&st, k->type, k->base, k->min, k->nverts, k->start, k->count, 1, 0, 0);
    }
    put_back();
}

// --- keeping ---------------------------------------------------------------------------------------

static struct tape *find(uint64_t key)
{
    for (struct tape *t = tapes[key % 512]; t; t = t->next)
        if (t->key == key) return t;
    return NULL;
}

static int camera_of(const struct prop_view *view)
{
    for (int i = 0; i < 3; i++)
        if (cam[i].frame == frame && cam[i].rt == st.render_target[0] && cam[i].ds == st.depth_stencil &&
            !memcmp(cam[i].viewport, st.viewport, sizeof st.viewport) && !memcmp(&cam[i].view, view, sizeof *view)) return i;
    return -1;
}

enum prop_way d3d_prop_begin(uint64_t key, const struct prop_view *view, const float *bone, uint32_t *ret, uint32_t *lod)
{
    if (mode < 0) {
        const char *e = getenv("BL_PROP_TAPE"), *kb = getenv("BL_PROP_KB");
        mode = e ? atoi(e) : 1;
        room = (kb ? (uint32_t)atoi(kb) : 320) << 10;
        if (mode && !(arena = malloc(room))) mode = 0;
        plat_log("[props] %s, %u KiB", mode == 2 ? "compared" : mode ? "kept" : "off", mode ? room >> 10 : 0);
    }
    if (!mode) return PROP_PLAIN;
    uint64_t t0 = plat_us();
    if (atomic_exchange(&stale, 0)) count.gone++, forget();
    struct tape *t = find(key);
    int c = camera_of(view), check = mode == 2 || c < 0 || ++turn % 128 == 0;
    if (t && !check) {
        issue(t, cam[c].c);
        *ret = t->ret, *lod = t->lod;
        count.hit++, count.draws += t->n, count.us += plat_us() - t0;
        return PROP_DONE;
    }
    if (!t) {
        uint64_t *s = &seen[(key ^ key >> 32) % 1024];
        if (*s != key) {
            *s = key, count.plain++;
            return PROP_PLAIN;
        }
        if (at > room - room / 16) count.full++, forget();
    }
    now.key = key, now.view = *view, now.n = now.bad = 0, now.old = t;
    memcpy(now.bone, bone, sizeof now.bone);
    d3d_prop_on = 1, count.real++;
    return PROP_REAL;
}

static const char *differs(const struct kept *a, const struct kept *b, unsigned *where)
{
    *where = 0;
    if (a->type != b->type || a->base != b->base || a->min != b->min || a->nverts != b->nverts || a->start != b->start || a->count != b->count) return "range";
    if (a->vs != b->vs || a->ps != b->ps || a->vdecl != b->vdecl || a->fvf != b->fvf) return "shader";
    if (a->indices != b->indices || memcmp(a->stream, b->stream, sizeof a->stream) || memcmp(a->offset, b->offset, 32)) return "buffer";
    if (a->moved != b->moved) return "matrix";
    const struct block *x[4] = { a->rs, a->ss, a->vc, a->pc }, *y[4] = { b->rs, b->ss, b->vc, b->pc };
    static const char *const names[4] = { "state", "texture", "vertex constant", "pixel constant" };
    for (int i = 0; i < 4; i++)
        if (x[i] != y[i]) {  // blocks with the same contents are one
            while (*where < x[i]->n && *where < y[i]->n && x[i]->w[*where] == y[i]->w[*where]) ++*where;
            return names[i];
        }
    return NULL;
}

void d3d_prop_end(uint32_t ret, uint32_t lod)
{
    d3d_prop_on = 0;
    if (atomic_load(&stale)) return;  // begin() throws all away
    if (now.bad) {
        count.why[now.bad]++;
        if (now.bad == 7) count.full++, forget();
        else if (now.old) count.diff++, forget();
        return;
    }
    if (now.n) {
        int c = camera_of(&now.view);
        if (c >= 0) {
            if (memcmp(cam[c].c[2], cam[3].c[2], 16) || memcmp(cam[c].c[8], cam[3].c[8], 144)) {
                static int said;
                if (said++ < 8) plat_log("[props] the camera changed within a view");
                memcpy(cam[c].c, cam[3].c, sizeof cam[c].c);
            }
        } else {
            static int next;
            c = next++ % 3;
            memcpy(cam[c].c, cam[3].c, sizeof cam[c].c);
            cam[c].view = now.view, cam[c].frame = frame, cam[c].rt = st.render_target[0], cam[c].ds = st.depth_stencil;
            memcpy(cam[c].viewport, st.viewport, sizeof st.viewport);
        }
    }
    struct tape *t = now.old;
    if (t) {
        const char *why = t->n != now.n || t->ret != ret || t->lod != lod ? "number of draws" : NULL;
        unsigned where = 0, i = 0;
        for (; !why && i < t->n; i++) why = differs(&t->d[i], &now.d[i], &where);
        if (!why) return;
        static int said;
        if (said++ < 40) plat_log("[props] draw %u of a kept model now has another %s (%u)", i, why, where);
        count.diff++;
        forget();
        return;
    }
    if (!(t = take(sizeof *t + (uint32_t)now.n * sizeof t->d[0]))) return;
    t->key = now.key, t->ret = ret, t->lod = lod, t->n = (uint16_t)now.n;
    memcpy(t->bone, now.bone, sizeof t->bone), memcpy(t->d, now.d, (size_t)now.n * sizeof t->d[0]);
    t->next = tapes[now.key % 512], tapes[now.key % 512] = t;
    count.kept++;
    for (int i = 0; i < now.n; i++) {
        const struct kept *k = &now.d[i];
        struct obj *o[8] = { k->vs, k->ps, k->vdecl, k->indices, k->stream[0], k->stream[1], k->stream[2], k->stream[3] };
        for (int j = 0; j < 8; j++) if (o[j]) o[j]->kept = 1;
        const uint32_t *w = k->ss->w;
        for (uint32_t m = k->samplers; m; m &= m - 1) {
            struct obj *tex;
            memcpy(&tex, w, sizeof tex);
            if (tex) tex->kept = 1;
            w += sizeof tex / 4 + 14 + (k->old && __builtin_ctz(m) < 8 ? NT : 0);
        }
    }
}

void d3d_prop_gone(struct obj *o)
{
    if (!o->kept) return;
    o->kept = 0;
    atomic_store(&stale, 1);
}

void d3d_prop_frame(void)
{
    frame++;
    static int said = -1;
    if (said < 0) said = getenv("BL_FRAME_STATS") != NULL;
    if (mode <= 0 || !said || frame % 120) return;
    plat_log("[props] in 120 frames: %u models kept (%u draws, %.2f ms), %u drawn and compared, %u new, %u first seen; emptied %u "
             "(%u differ, %u full, %u freed); %u KiB", count.hit, count.draws, count.us / 1000.0, count.real, count.kept, count.plain, count.flush,
             count.diff, count.full, count.gone, at >> 10);
    for (int i = 1; i < 8; i++) if (count.why[i]) plat_log("[props] not kept, %s: %u", reasons[i], count.why[i]);
    memset(&count, 0, sizeof count);
}
