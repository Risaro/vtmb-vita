// The D3D9 renderer on sceGxm (BL_GXM=1; docs/GXM_PLAN.md). Runs on the render thread (d3d9_render_mt.c).
//
// Memory: one CDRAM pool for textures, static buffers and render targets, freed blocks reused once the GPU is past
// the frames that saw them; a ring of fenced segments for what a frame writes (uniforms, copied vertices). Shaders:
// d3d9_glsl.c -> d3d9_cg.c -> vitashark, the result kept on the card by its text's hash.
//
// Clip space and rows are the GL renderer's: y negated in the shader, row 0 the top, z in -w..w.
#ifdef BL_VITA
#include <psp2/display.h>
#include <psp2/gxm.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/io/stat.h>
#include <malloc.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vitashark.h>

#include "bl_vm.h"
#include "bl_mspace.h"
#include "d3d9_tex_budget.h"
#include "d3d9_buffer_store.h"
#include "d3d9_keyboard.h"
#include "bl_frame_times.h"
#include "d3d9_cg.h"
#include "d3d9_bench.h"
#include "d3d9_scale.h"
#include "d3d9_vconstants.h"
#include "d3d9_warp.h"
#include "d3d9_pose.h"
#include "d3d9_uniform_copy.h"
#include "d3d9_display.h"
#include "d3d9_objects.h"
#include "d3d9_pack.h"
#include "d3d9_rows.h"
#include "d3d9_render_common.h"
#include "d3d9_render_mt.h"
#include "d3d9_gxm_state.h"
#include "plat.h"
#include "plat_input.h"

#define SCREEN_W 960
#define SCREEN_H 544
#define ALIGN(n, a) (((uint32_t)(n) + (a) - 1) & ~((uint32_t)(a) - 1))
#define FOURCC(a, b, c, d) ((uint32_t)(a) | (uint32_t)(b) << 8 | (uint32_t)(c) << 16 | (uint32_t)(d) << 24)
#define GXM(f) \
    do { \
        int r_ = (f); \
        static int said_; \
        if (r_ < 0 && said_++ < 4) plat_log("[gxm] line %d: " #f " -> %08x", __LINE__, r_); \
    } while (0)

static int bench;
static unsigned triangles;
static int ready, frame_stats, pack_constants, reuse_draw_state;
static uint32_t flushes, peak_ring, reused_bindings;
static unsigned long long uniform_bytes;
static struct gxm_state_cache state_cache;
static uint32_t hwnd;
static SceGxmContext *ctx;
static SceGxmShaderPatcher *patcher;
static uint32_t frame = 3;  // being recorded; the GPU has finished the frames up to *fence
static volatile unsigned int *fence;

// --- memory ------------------------------------------------------------------------------------

struct blk { uint8_t *at; uint32_t size; int used, ram; struct blk *prev, *next; };
static uint8_t *pool;
static uint32_t pool_size[3], pool_used[3];  // CDRAM, and what main memory is left for static buffers
static struct blk *blocks[3];
static struct { struct blk *b; uint32_t frame; int early; } *trash;  // early: only a repeated picture (struct scene_list) needs it
static uint32_t ntrash, trash_cap;

static void *map_block(const char *name, uint32_t size, SceKernelMemBlockType type)
{
    size = ALIGN(size, type == SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW ? 256u << 10 : 4096);
    SceUID id = sceKernelAllocMemBlock(name, type, size, NULL);
    void *p = NULL;
    int rc = id < 0 ? id : sceKernelGetMemBlockBase(id, &p);
    if (rc >= 0 && p) rc = sceGxmMapMemory(p, size, SCE_GXM_MEMORY_ATTRIB_RW);
    if (rc < 0 || !p) {
        if (id >= 0) sceKernelFreeMemBlock(id);
        plat_log("[gxm] cannot map %s, %u KiB: %08x", name, size >> 10, (unsigned)rc);
        return NULL;
    }
    return p;
}

static void blk_free(struct blk *b)
{
    b->used = 0, pool_used[b->ram] -= b->size;
    if (b->next && !b->next->used) {
        struct blk *n = b->next;
        b->size += n->size, b->next = n->next;
        if (n->next) n->next->prev = b;
        free(n);
    }
    if (b->prev && !b->prev->used) {
        struct blk *p = b->prev;
        p->size += b->size, p->next = b->next;
        if (b->next) b->next->prev = p;
        free(b);
    }
}

static void take_out_trash(void)
{
    uint32_t n = 0;
    for (uint32_t i = 0; i < ntrash; i++) {
        if ((int32_t)(*fence - trash[i].frame) >= 0) blk_free(trash[i].b);
        else trash[n++] = trash[i];
    }
    ntrash = n;
}

static void gpu_free(struct blk *b)
{
    if (!b) return;
    if (ntrash == trash_cap) trash = realloc(trash, (trash_cap = trash_cap * 2 + 256) * sizeof *trash);
    trash[ntrash].b = b, trash[ntrash].early = 0, trash[ntrash++].frame = frame;
}

static int scene_repeats(uint32_t seen);
static int scene_forget(void);

// The render queue has already drained on object destruction. A static
// buffer or sampled texture last seen by a completed frame can be reused
// immediately, even when the next map loads without a Present.
static void gpu_release(struct blk *b, uint32_t seen)
{
    if (!b) return;
    if (!seen || (int32_t)(*fence - seen) >= 0) {
        if (!scene_repeats(seen)) { blk_free(b); return; }
        gpu_free(b), trash[ntrash - 1].early = 1;
    } else gpu_free(b);
}

static struct blk *gpu_try(uint32_t size, int ram)
{
    struct blk *best = NULL;
    for (struct blk *b = blocks[ram]; b; b = b->next)
        if (!b->used && b->size >= size && (!best || b->size < best->size)) best = b;
    if (!best) return NULL;
    if (best->size > size) {
        struct blk *n = calloc(1, sizeof *n);
        n->at = best->at + size, n->ram = ram, n->size = best->size - size, n->prev = best, n->next = best->next;
        if (n->next) n->next->prev = n;
        best->next = n, best->size = size;
    }
    best->used = 1, pool_used[ram] += size;
    return best;
}

// Old and new maps briefly coexist. A pressure arena may already own
// the spare physical block, so query the kernel and map only on demand.
static void gpu_spare_pool(void)
{
    static int tried;
    if (tried || !bl_heap_compact()) return;
    tried = 1;
    SceKernelFreeMemorySizeInfo fm = { .size = sizeof fm };
    if (sceKernelGetFreeMemorySize(&fm) < 0 || fm.size_phycont < (4 << 20)) return;
    struct blk *b = calloc(1, sizeof *b);
    if (!b) return;
    b->at = map_block("gxm_spare", 3u << 20, SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_RW);
    if (!b->at) { free(b); return; }
    b->ram = 2;
    b->size = pool_size[2] = 3u << 20;
    blocks[2] = b;
    plat_log("[gxm] mapped 3 MiB spare phycont for level transition");
}

static int page_out_buffer(void);

static struct blk *gpu_alloc_in(uint32_t size, int ram)
{
    size = ALIGN(size ? size : 1, 256);
    struct blk *b = gpu_try(size, ram);
    if (!b) take_out_trash(), b = gpu_try(size, ram);
    if (!b) b = gpu_try(size, !ram);
    if (!b && size <= (3u << 20)) {
        if (!blocks[2]) gpu_spare_pool();
        b = gpu_try(size, 2);
    }
    if (!b && scene_forget()) {
        b = gpu_try(size, ram);
        if (!b) b = gpu_try(size, !ram);
    }
    while (!b && page_out_buffer()) {
        b = gpu_try(size, ram);
        if (!b) b = gpu_try(size, !ram);
        if (!b) b = gpu_try(size, 2);
    }
    if (!b) {
        static unsigned long fails;
        if (fails++ < 8 || fails % 500 == 0)
            plat_log("[gxm] out of GPU memory: %u bytes wanted, %u of %u KiB used (%lu times)", size,
                     (pool_used[0] + pool_used[1] + pool_used[2]) >> 10,
                     (pool_size[0] + pool_size[1] + pool_size[2]) >> 10, fails);
    }
    return b;
}
static struct blk *gpu_alloc(uint32_t size) { return gpu_alloc_in(size, 0); }
static void *at(struct blk *b) { return b->at; }

// Same six MiB allocation in both configurations. The fence guarding
// the next segment must follow the actual segment count.
static uint32_t SEG = 2u << 20, segments = 3, segment;
static uint64_t overflow_us, fence_us;
static unsigned fence_waits;
static struct bl_vertex_snapshot last_vertex;
static unsigned saved_uniforms, saved_draws;
static int reuse_constants, specialize, direct_uniforms, link_stages, drawing_points;
static unsigned staging_saved;
static unsigned specialized_draws, eligible_draws;
static struct bl_resolution internal;
static float scene_sx = 1, scene_sy = 1;
static unsigned physical_w, physical_h;
static uint8_t *ring;
static uint32_t ring_at;  // in the current frame's segment
static void flush_all(void);
static void begin(struct obj *color, struct obj *depth);

static void *scratch(uint32_t size)
{
    size = ALIGN(size, 16);
    if (ring_at + size > SEG) {
        flush_all();
        if (size > SEG) return NULL;
    }
    void *p = ring + segment * SEG + ring_at;
    ring_at += size;
    if (frame_stats && ring_at > peak_ring) peak_ring = ring_at;
    return p;
}

static void chip_start(void);

// --- the scene again (BL_WARP) ---
// Between two game frames the last one is drawn again from a list of its draws, with the camera and the poses of a moment
// between the frame before and it (d3d9_pose.h). That is one game frame late, and has nothing to guess or to stretch.
static struct {
    int on, drawn; uint8_t *mem; unsigned slot, seq, slot_seq[3];
    struct gtex *color; struct blk *depth;
    uint32_t w, h; uint16_t gamma[3][256]; int tone;
    unsigned matched, unmatched; uint64_t cpu; unsigned pictures, busy, missing;
} replay;
#define REPLAY_SLOT (768u << 10)
#define REPLAY_SLOTS 3
#define MAX_VIEWS 8
struct view { float c[4][4], eye[3], axis[3], angle, move[3], sx, sy, near; double inv[4][4]; int pair, cut; };
struct scene_list {
    struct rec *r; uint32_t n, cap;
    float (*c)[4]; uint32_t nc, cap_c;  // vertex constants of the draws that can move
    struct view view[MAX_VIEWS]; int views, bad, flat, ready;  // flat: the interface follows
    uint32_t frame, need;  // scratch memory for a picture of it
};
static struct scene_list scenes[3];
static int cur_list;  // being recorded; before it the one being shown, and before that the one its poses start from
#define SHOWN (&scenes[(cur_list + 2) % 3])
#define BEFORE (&scenes[(cur_list + 1) % 3])

static int scene_repeats(uint32_t seen)
{
    const struct scene_list *l = SHOWN;
    return replay.on && l->ready && (int32_t)(seen - l->frame) >= 0;
}

static void replay_wait(void)
{
    if (!replay.seq) return;
    SceGxmNotification last = { fence + 1, replay.seq };
    sceGxmNotificationWait(&last);
}

// Memory is short: gives up the list and what only it holds.
static int scene_forget(void)
{
    struct scene_list *l = SHOWN;
    if (!replay.on || !l->ready) return 0;
    l->ready = 0;
    replay_wait();
    uint32_t n = 0;
    for (uint32_t i = 0; i < ntrash; i++) {
        if (trash[i].early) blk_free(trash[i].b);
        else trash[n++] = trash[i];
    }
    ntrash = n;
    return 1;
}

// BL_GXM_DUMP=<first>:<step>:<count>: those frames' scenes and draws go to gxm_dump.txt, their indices to gxm_dump.bin and the
// text of every program to <hash>.cg in the user directory, for research/claude/agents/gxm_count.py.
static struct { int on; unsigned from, step, count; FILE *text, *bin; } dump;
static void dump_open(void)
{
    const char *e = getenv("BL_GXM_DUMP");
    char path[256];
    if (!e || sscanf(e, "%u:%u:%u", &dump.from, &dump.step, &dump.count) != 3 || !dump.step) return;
    snprintf(path, sizeof path, "%s/gxm_dump.txt", plat_user_dir()), dump.text = fopen(path, "w");
    snprintf(path, sizeof path, "%s/gxm_dump.bin", plat_user_dir()), dump.bin = fopen(path, "wb");
    dump.on = dump.text && dump.bin;
}
static int dumping(void) { return dump.on && frame >= dump.from && frame < dump.from + dump.step * dump.count && (frame - dump.from) % dump.step == 0; }

// --- shaders --------------------------------------------------------------------------------------

struct uniform_slot {
    const SceGxmProgramParameter *p;
    uint32_t offset, floats;
    int native;
};

static struct uniform_slot slot_of(const SceGxmProgramParameter *p)
{
    if (!p) return (struct uniform_slot){0};
    return (struct uniform_slot){p, sceGxmProgramParameterGetResourceIndex(p),
        sceGxmProgramParameterGetArraySize(p) * sceGxmProgramParameterGetComponentCount(p),
        sceGxmProgramParameterGetType(p) == SCE_GXM_PARAMETER_TYPE_F32};
}

struct shader {
    uint64_t hash;
    SceGxmProgram *prog;
    SceGxmShaderPatcherId id;
    uint32_t ubuf;
    struct uniform_slot c, ci, cb, vp, bump, bumpl, fogc, fog, alpha;
    int8_t attr[16], samp[16];  // register or unit, -1 unused
    struct shader *next;
};
static struct shader *shaders[512];
static int nshaders, ncompiled;

static void *host_alloc(void *u, SceSize n) { (void)u; return malloc(n); }
static void host_free(void *u, void *p) { (void)u; free(p); }

static uint64_t hash_text(const char *s)
{
    uint64_t h = 1469598103934665603ull;
    for (; *s; s++) h = (h ^ (uint8_t)*s) * 1099511628211ull;
    return h;
}

static void shark_said(const char *msg, shark_log_level level, int line)
{
    if (level == SHARK_LOG_ERROR) plat_log("[shark] line %d: %s", line, msg);
}

static uint32_t cc_live, cc_peak;
struct cc_header {
    struct cc_header *prev, *next;
    uint32_t bytes, pad;
};
_Static_assert(sizeof(struct cc_header) == 16, "keep compiler buffers aligned");
static struct cc_header *cc_head;

// The compiler wants more than the C heap has left once a map is loaded, and a failed allocation leaves it broken for every
// later shader. Keep its own fixed arena on the render thread. A linear first-fit walk over
// every live compiler object on each allocation made complex shaders stall the entire frame.
#define CC_RESERVE (5u << 20)
static uint8_t *cc_base;
static mspace cc_space;
static void cc_reserve(void)
{
    SceUID id = sceKernelAllocMemBlock("gxm_compiler", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW, CC_RESERVE, NULL);
    void *b = NULL;
    if (id < 0 || sceKernelGetMemBlockBase(id, &b) < 0 || !b) {
        if (id >= 0) sceKernelFreeMemBlock(id);
        plat_log("[gxm] no reserve for the shader compiler: %08x", (unsigned)id);
        return;
    }
    cc_space = create_mspace_with_base(b, CC_RESERVE, 0);
    if (!cc_space) {
        sceKernelFreeMemBlock(id);
        plat_log("[gxm] cannot initialize the shader compiler arena");
        return;
    }
    cc_base = b;
}
static void *cc_malloc(size_t n)
{
    if (n >= 0x7ffffff0u) return NULL;
    // Keep frequent small objects local. Large compiler buffers can exceed
    // 8 MiB together, which starves the C heap used by the renderer itself.
    struct cc_header *p = n >= 2048 ? bl_scratch_alloc(n + 16) : NULL;
    if (!p && cc_space) p = mspace_malloc(cc_space, n + 16);
    if (!p && n < 2048) p = bl_scratch_alloc(n + 16);
    if (!p) {
        plat_log("[gxm] the shader compiler got no memory for %u bytes (%u in use)", (unsigned)n, cc_live);
        return NULL;
    }
    *p = (struct cc_header){ .next = cc_head, .bytes = n };
    if (cc_head) cc_head->prev = p;
    cc_head = p;
    cc_live += n;
    if (cc_live > cc_peak) cc_peak = cc_live;
    return p + 1;
}
static void cc_free(void *p)
{
    if (!p) return;
    struct cc_header *h = (struct cc_header *)p - 1;
    if (h->next) h->next->prev = h->prev;
    if (h->prev) h->prev->next = h->next;
    else cc_head = h->next;
    cc_live -= h->bytes;
    if (cc_space && (uintptr_t)h - (uintptr_t)cc_base < CC_RESERVE) mspace_free(cc_space, h);
    else bl_scratch_free(h);
}

static struct shader *shader_from_cg(const char *cg, int pixel)
{
    uint64_t h = hash_text(cg) * 2 + (uint64_t)pixel;
    for (struct shader *s = shaders[h % 512]; s; s = s->next)
        if (s->hash == h) return s;
    struct shader *s = calloc(1, sizeof *s);
    s->hash = h, s->next = shaders[h % 512], shaders[h % 512] = s;
    char path[256];
    if (dump.on) {
        snprintf(path, sizeof path, "%s/%016llx.cg", plat_user_dir(), (unsigned long long)h);
        FILE *c = fopen(path, "w");
        if (c) fputs(cg, c), fclose(c);
    }
    snprintf(path, sizeof path, "%s/shader_cache_gxm/bl1-%016llx.gxp", plat_user_dir(), (unsigned long long)h);
    FILE *f = fopen(path, "rb");
    if (f) {
        // A power-off during the previous compile can leave a short file. Check
        // the size in the GXP header (vitashark pads the file to four bytes).
        long n = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
        if (n >= 128 && n <= (1 << 20) && fseek(f, 0, SEEK_SET) == 0) {
            SceGxmProgram *prog = memalign(16, (size_t)n);
            if (prog && fread(prog, 1, (size_t)n, f) == (size_t)n && !memcmp(prog, "GXP", 4) &&
                ((sceGxmProgramGetSize(prog) + 3u) & ~3u) == (unsigned)n && sceGxmProgramCheck(prog) >= 0)
                s->prog = prog;
            else free(prog);
        }
        fclose(f);
    }
    if (!s->prog) {
        static int up;
        if (!up) {  // the two places vitaGL looks in
            up = 1;
            shark_set_allocators(cc_malloc, cc_free);
            int r = shark_init(NULL), r2 = r < 0 ? shark_init("ur0:data/external/libshacccg.suprx") : r;
            plat_log("[gxm] shader compiler: %08x %08x", r, r2);
            shark_install_log_cb(shark_said);
            shark_set_warnings_level(SHARK_WARN_SILENT);
        }
        uint32_t size = (uint32_t)strlen(cg);  // in: the text's length, out: the program's
        uint64_t start = plat_us();
        SceGxmProgram *p = shark_compile_shader_extended(cg, &size, pixel ? SHARK_FRAGMENT_SHADER : SHARK_VERTEX_SHADER,
                                                         SHARK_OPT_FAST, SHARK_ENABLE, SHARK_DISABLE, SHARK_ENABLE);
        if (p) {
            s->prog = memalign(16, size);
            if (s->prog) memcpy(s->prog, p, size);
            else plat_log("[gxm] no memory for %u-byte shader", (unsigned)size);
            if ((f = fopen(path, "wb"))) {
                size_t written = fwrite(p, 1, size, f);
                if (fclose(f) || written != size) remove(path);
            }
        } else {
            plat_log("[gxm] %s shader %016llx did not compile (compiler memory %u KiB, stack free %d)", pixel ? "pixel" : "vertex",
                     (unsigned long long)h, cc_peak >> 10, sceKernelGetThreadStackFreeSize(sceKernelGetThreadId()));
            snprintf(path, sizeof path, "%s/gxm_fail.txt", plat_user_dir());
            if ((f = fopen(path, "a"))) fprintf(f, "// ==== %016llx\n%s\n", (unsigned long long)h, cg), fclose(f);
        }
        shark_clear_output();
        // Clearing the output alone leaves compiler allocations live across calls.
        // End the session before reclaiming its remaining blocks. The patcher only
        // ever receives our independent copy of the program.
        if (cc_live >= (1u << 20) || !s->prog) {
            shark_end();
            up = 0;
            while (cc_head) cc_free(cc_head + 1);
        }
        uint64_t ms = (plat_us() - start) / 1000;
        if (frame_stats || ms >= 500)
            plat_log("[gxm] shader %016llx %llu ms, peak %u KiB, live %u KiB",
                     (unsigned long long)h, (unsigned long long)ms, cc_peak >> 10, cc_live >> 10);
        ncompiled++;
    }
    if (!s->prog) return s;
    nshaders++;
    GXM(sceGxmShaderPatcherRegisterProgram(patcher, s->prog, &s->id));
    s->ubuf = sceGxmProgramGetDefaultUniformBufferSize(s->prog);
#define P(n) sceGxmProgramFindParameterByName(s->prog, n)
    s->c = slot_of(P(pixel ? "pc" : "c")), s->ci = slot_of(P(pixel ? "pci" : "ci")), s->cb = slot_of(P(pixel ? "pcb" : "cb")), s->vp = slot_of(P("bl_vp"));
    s->bump = slot_of(P("bl_bump")), s->bumpl = slot_of(P("bl_bumpl")), s->fogc = slot_of(P("bl_fogc")), s->fog = slot_of(P("bl_fog")), s->alpha = slot_of(P("bl_alpha"));
    for (int i = 0; i < 16; i++) {
        char n[8];
        snprintf(n, sizeof n, "a%d", i);
        const SceGxmProgramParameter *a = P(n);
        s->attr[i] = a && sceGxmProgramParameterGetCategory(a) == SCE_GXM_PARAMETER_CATEGORY_ATTRIBUTE
                         ? (int8_t)sceGxmProgramParameterGetResourceIndex(a) : -1;
        snprintf(n, sizeof n, "s%d", i);
        a = P(n);
        s->samp[i] = a && sceGxmProgramParameterGetCategory(a) == SCE_GXM_PARAMETER_CATEGORY_SAMPLER
                         ? (int8_t)sceGxmProgramParameterGetResourceIndex(a) : -1;
    }
    return s;
}

static struct shader *shader_from_glsl(const char *glsl, int pixel)
{
    char *cg = d3d_glsl_to_cg(glsl, pixel);
    struct shader *s = shader_from_cg(cg, pixel);
    free(cg);
    return s;
}

// Shader reflection is immutable. Query the layout once at registration.
static inline void uniform(uint32_t *buf, const struct uniform_slot *slot, const float *v, uint32_t n)
{
    if (!slot->p) return;
    if (n > slot->floats) n = slot->floats;
    if (slot->native) memcpy(buf + slot->offset, v, n * 4);
    else GXM(sceGxmSetUniformDataF(buf, slot->p, 0, n, v));
}

static inline void uniform_int(uint32_t *buf, const struct uniform_slot *slot, const int32_t *v, uint32_t n)
{
    memcpy(buf + slot->offset, v, (n < slot->floats ? n : slot->floats) * 4);
}

static inline void registers(uint32_t *buf, const struct uniform_slot *slot, float values[][4],
                             const struct cg_registers *map, uint32_t n)
{
    if (!slot->p) return;
    if (map->count) {
        n = map->count;
        // Every source >= its destination and the list is strictly increasing.
        if (n != map->extent)
            for (unsigned i = 0; i < n; i++)
                if (map->source[i] != i) memcpy(values[i], values[map->source[i]], 16);
    }
    uniform(buf, slot, values[0], n * 4);
}

// Patched programs: a vertex shader with its layout, a pixel shader with its blending.
struct vprog { const struct shader *vs; uint32_t n; SceGxmVertexAttribute a[16]; SceGxmVertexStream st[17]; uint32_t ns; SceGxmVertexProgram *p; struct vprog *next; };
struct fprog { const struct shader *ps, *vs; uint32_t blend; int abgr; SceGxmFragmentProgram *p; struct fprog *next; };
static struct vprog *vprogs[512];
static struct fprog *fprogs[512];

static SceGxmVertexProgram *vertex_program(const struct shader *vs, const SceGxmVertexAttribute *a, uint32_t n,
                                           const SceGxmVertexStream *st, uint32_t ns)
{
    uint32_t h = (uint32_t)vs->hash;
    for (uint32_t i = 0; i < n; i++) h = (h ^ ((const uint32_t *)&a[i])[0] ^ ((const uint32_t *)&a[i])[1] * 31) * 16777619u;
    for (uint32_t i = 0; i < ns; i++) h = (h ^ *(const uint32_t *)&st[i]) * 16777619u;
    for (struct vprog *v = vprogs[h % 512]; v; v = v->next)
        if (v->vs == vs && v->n == n && v->ns == ns && !memcmp(v->a, a, n * sizeof *a) && !memcmp(v->st, st, ns * sizeof *st)) return v->p;
    struct vprog *v = calloc(1, sizeof *v);
    v->vs = vs, v->n = n, v->ns = ns, v->next = vprogs[h % 512], vprogs[h % 512] = v;
    memcpy(v->a, a, n * sizeof *a), memcpy(v->st, st, ns * sizeof *st);
    GXM(sceGxmShaderPatcherCreateVertexProgram(patcher, vs->id, a, n, st, ns, &v->p));
    return v->p;
}

static SceGxmFragmentProgram *fragment_program(const struct shader *ps, const struct shader *vs, SceGxmBlendInfo bi, int abgr)
{
    uint32_t b, h;
    memcpy(&b, &bi, 4);
    h = ((uint32_t)ps->hash ^ b * 2654435761u ^ (uint32_t)(vs->hash >> 7)) + (uint32_t)abgr;
    for (struct fprog *f = fprogs[h % 512]; f; f = f->next)
        if (f->ps == ps && f->vs == vs && f->blend == b && f->abgr == abgr) return f->p;
    struct fprog *f = calloc(1, sizeof *f);
    f->ps = ps, f->vs = vs, f->blend = b, f->abgr = abgr, f->next = fprogs[h % 512], fprogs[h % 512] = f;
    int plain = bi.colorMask == SCE_GXM_COLOR_MASK_ALL && bi.colorFunc == SCE_GXM_BLEND_FUNC_NONE;
    GXM(sceGxmShaderPatcherCreateFragmentProgram(patcher, ps->id, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,
                                                 SCE_GXM_MULTISAMPLE_NONE, plain ? NULL : &bi, vs->prog, &f->p));
    return f->p;
}

// --- textures -------------------------------------------------------------------------------------------

struct gtex {
    struct blk *mem, *depth;
    SceGxmTexture t, sampled;
    uint32_t sampler_key, map_epoch;
    uint32_t w, h, stride, seen;  // seen: the last frame that drew with it
    int levels, skip, uploaded, rt, cube, valid, packed;
};
struct gbuf {
    struct blk *mem;
    uint32_t seen, size;
    struct gbuf *prev, *next;
    struct buffer_slot slot;
};
static struct gbuf resident = { .prev = &resident, .next = &resident };
static struct buffer_store geometry;
static unsigned stored, restored;
static char geometry_path[256];

static void unlist_buffer(struct gbuf *g)
{
    if (!g->prev) return;
    g->prev->next = g->next;
    g->next->prev = g->prev;
    g->prev = g->next = NULL;
}

static void touch_buffer(struct gbuf *g)
{
    if (resident.next == g) return;
    unlist_buffer(g);
    g->next = resident.next;
    g->prev = &resident;
    g->next->prev = g;
    resident.next = g;
}
static struct gtex white, white_cube;
static uint64_t tex_bytes;
static uint32_t buf_bytes, rt_bytes, nbufs;
static unsigned long uploads;
static uint32_t mesh_jobs, mesh_bytes, mesh_min = 16u << 10;
static uint64_t mesh_wait;

// Cold static geometry has a CPU-readable copy in mapped memory. Only
// recycle it after the GPU fence and a successful backing write. Never
// recycle streams already selected for the pending draw.
static int page_out_buffer(void)
{
    if (!geometry_path[0]) return 0;
    for (struct gbuf *g = resident.prev; g != &resident; g = g->prev) {
        if (g->seen && (frame - g->seen < 3 || (int32_t)(*fence - g->seen) < 0)) continue;
        if (!buffer_save(&geometry, &g->slot, at(g->mem), g->size, geometry_path)) {
            static int warned;
            if (!warned++) plat_log("[geometry] cannot back more buffers on card");
            return 0;
        }
        unlist_buffer(g);
        blk_free(g->mem);
        g->mem = NULL;
        buf_bytes -= g->size;
        if (++stored == 1) plat_log("[geometry] paging inactive static buffers");
        return 1;
    }
    return 0;
}

static int ensure_buffer(struct gbuf *g)
{
    if (!g->mem) {
        struct blk *b = gpu_alloc_in(g->size, 1);
        if (!b) return 0;
        if (!buffer_load(&geometry, &g->slot, at(b))) {
            blk_free(b);
            bl_fatal("cannot restore %u bytes of static geometry", g->size);
        }
        g->mem = b;
        buf_bytes += g->size;
        restored++;
    }
    touch_buffer(g);
    return 1;
}

static struct gtex *gtex_of(struct obj *o)
{
    if (!o->gpu) o->gpu = calloc(1, sizeof(struct gtex));
    return o->gpu;
}

static struct obj *tex_owner(struct obj *o)
{
    return o && o->type == OBJ_SURFACE && o->owner && (o->owner->type == OBJ_TEXTURE || o->owner->type == OBJ_CUBETEXTURE)
               ? o->owner : o;
}

static int dxt_kind(uint32_t f)
{
    switch (f) {
    case FOURCC('D', 'X', 'T', '1'): return 1;
    case FOURCC('D', 'X', 'T', '2'): case FOURCC('D', 'X', 'T', '3'): return 3;
    case FOURCC('D', 'X', 'T', '4'): case FOURCC('D', 'X', 'T', '5'): return 5;
    }
    return 0;
}

static int pot(uint32_t v) { return v && !(v & (v - 1)); }

// The texels of a surface as rows of 4-byte (or 2/1-byte) pixels at dst; returns the GXM format.
static uint32_t bytes_per_pixel(uint32_t f) { return f == 28 || f == 50 ? 1 : f == 23 || f == 24 || f == 25 || f == 26 || f == 30 || f == 51 ? 2 : 4; }
static SceGxmTextureFormat plain_format(uint32_t f)
{
    switch (f) {
    case 21: return SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ARGB;
    case 22: return SCE_GXM_TEXTURE_FORMAT_X8U8U8U8_1RGB;
    case 23: return SCE_GXM_TEXTURE_FORMAT_U5U6U5_RGB;
    case 24: return SCE_GXM_TEXTURE_FORMAT_X1U5U5U5_1RGB;
    case 25: return SCE_GXM_TEXTURE_FORMAT_U1U5U5U5_ARGB;
    case 26: return SCE_GXM_TEXTURE_FORMAT_U4U4U4U4_ARGB;
    case 30: return SCE_GXM_TEXTURE_FORMAT_X4U4U4U4_1RGB;
    case 28: return SCE_GXM_TEXTURE_FORMAT_U8_R000;
    case 50: return SCE_GXM_TEXTURE_FORMAT_U8_1RRR;
    case 51: return SCE_GXM_TEXTURE_FORMAT_U8U8_GRRR;
    default: return SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR;  // converted
    }
}

static void put_rows(uint8_t *dst, uint32_t stride, struct obj *s, const uint8_t *src)
{
    uint32_t f = s->format;
    struct image_rows job = {dst, src, s->width, s->height, stride, s->pitch, f, bytes_per_pixel(f),
                             dxt_kind(f), plain_format(f) == SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR};
    image_run_rows(&job, image_copy_rows);
}

// 32-bit pixels with nothing in their alpha (lightmap pages, skies) take 16 bits.
static int is_opaque(struct obj *s)
{
    if (s->format != 21) return s->format == 20 || s->format == 22;
    struct image_rows job = {.src = bl_g2h(s->mem), .w = s->width, .h = s->height, .pitch = s->pitch, .bpp = 4};
    image_run_rows(&job, image_alpha_rows);
    return !job.transparent[0] && !job.transparent[1] && !job.transparent[2];
}

static int tex_max(void)
{
    static int v = -1;
    if (v < 0) v = getenv("BL_GXM_TEX_MAX") ? atoi(getenv("BL_GXM_TEX_MAX")) : 128;
    return v;
}

// The largest side of a new texture with smaller levels. They come first when a map loads, then its geometry (37 MB in
// sp_theatre), then what has one size only (lightmap pages of 1 MB in one piece, the interface) and is drawn white without
// its memory: so they get a budget (mips.live), and less when the pools are nearly full.
static struct mip_budget mips;

// What the textures in memory are, by size, format and use: logged the first time one finds no room.
static struct tkind { uint32_t w, h, format, usage, pool, levels, keep, packed, n, bytes; } tkinds[256];
static int ntkinds;
static struct tkind *kind_of(struct obj *o, int packed)
{
    uint32_t keep = o->nsubs && o->subs[0] ? (uint32_t)o->subs[0]->keep_mem : 0;
    for (int i = 0; i < ntkinds; i++) {
        struct tkind *k = &tkinds[i];
        if (k->w == o->width && k->h == o->height && k->format == o->format && k->usage == o->usage && k->pool == o->pool &&
            k->levels == o->levels && k->keep == keep && k->packed == (uint32_t)packed) return k;
    }
    if (ntkinds == 256) return &tkinds[255];
    tkinds[ntkinds] = (struct tkind){ o->width, o->height, o->format, o->usage, o->pool, o->levels, keep, (uint32_t)packed, 0, 0 };
    return &tkinds[ntkinds++];
}
static void list_kinds(void)
{
    for (int k = 0; k < 24; k++) {
        struct tkind *b = NULL;
        for (int i = 0; i < ntkinds; i++) if (!b || tkinds[i].bytes > b->bytes) b = &tkinds[i];
        if (!b || !b->bytes) break;
        plat_log("[gxm] %5u KiB: %u of %ux%u format %u levels %u usage 0x%x pool %u keep %u 16-bit %u", b->bytes >> 10, b->n, b->w, b->h,
                 b->format, b->levels, b->usage, b->pool, b->keep, b->packed);
        b->bytes = 0;
    }
}
static unsigned original[BL_DETAIL_COUNT], allocated[BL_DETAIL_COUNT];

static uint32_t tex_room(const struct obj *o)
{
    uint32_t left = pool_size[0] + pool_size[1] + pool_size[2] - pool_used[0] - pool_used[1] - pool_used[2];
    // With working backing storage, late world and HUD textures may
    // displace up to 8 MiB of static geometry. Preserve a 24 MiB working set.
    if (geometry_path[0] && !geometry.failed && buf_bytes > (24u << 20) && left < (12u << 20)) {
        uint32_t cold = buf_bytes - (24u << 20);
        left += cold < (8u << 20) ? cold : 8u << 20;
    }
    int kind = dxt_kind(o->format);
    unsigned unit = kind && o->type == OBJ_TEXTURE && pot(o->width) && pot(o->height) ? (kind == 1 ? 8 : 16) : 0;
    return map_texture_room(&mips, o->detail, o->width, o->height, pool_size[0], left, unit,
                            getenv("BL_GXM_TEX_MAX") ? (uint32_t)tex_max() : 0,
                            geometry_path[0] && !geometry.failed);
}

static struct gtex *texture_ready(struct obj *o)
{
    struct gtex *t = gtex_of(o);
    if (!t->levels) {
        t->map_epoch = bl_cache_map_epoch();
        mip_begin(&mips, t->map_epoch);
        t->w = o->width, t->h = o->height, t->levels = (int)(o->levels ? o->levels : 1);
        t->rt = (o->usage & 1) != 0, t->cube = o->type == OBJ_CUBETEXTURE;
        if (tex_max() > 0 && !t->rt) {
            uint32_t room = tex_room(o);
            while (t->skip + 1 < t->levels && ((t->w >> t->skip) > room || (t->h >> t->skip) > room)) t->skip++;
            if (frame_stats && o->detail && t->levels > 1)
                plat_log("[detail] class %u %ux%u -> %ux%u", o->detail, t->w, t->h, t->w >> t->skip, t->h >> t->skip);
        }
    }
    if (t->rt) {
        if (!t->mem) {
            t->stride = ALIGN(t->w, 64) * 4, t->levels = 1;
            t->mem = gpu_alloc(t->stride * ALIGN(t->h, 32));
            if (!t->mem) return &white;
            memset(at(t->mem), 0, t->stride * t->h), rt_bytes += t->mem->size;
            GXM(sceGxmTextureInitLinearStrided(&t->t, at(t->mem), SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ARGB, t->w, t->h, t->stride));
            t->uploaded = t->valid = 1;
        }
        return t;
    }
    if (d3d_no_upload) return t->valid ? t : t->cube ? &white_cube : &white;
    int any = !t->uploaded;
    for (uint32_t i = 0; i < o->nsubs && !any; i++) any = o->subs[i] && o->subs[i]->dirty;
    if (!any) return t->valid ? t : t->cube ? &white_cube : &white;
    int faces = t->cube ? 6 : 1, kind = dxt_kind(o->format);
again:;
    uint32_t w = t->w >> t->skip, h = t->h >> t->skip;
    if (!w) w = 1;
    if (!h) h = 1;
    int blocks4 = kind && pot(w) && pot(h) && w >= 4 && h >= 4;
    struct obj *top = (uint32_t)t->skip < o->nsubs ? o->subs[t->skip] : NULL;
    int packed = !kind && !t->cube && top && top->mem && w * h >= 4096 ? is_opaque(top) : t->packed;
    // Large pictures with alpha (menus, the interface: 10 MB in sp_theatre) in 4 bits a channel. Not 512x256: the size of the
    // lightmap pages, where that would show as bands.
    if (!packed && !kind && !t->cube && o->format == 21 && top && top->mem && !top->keep_mem && w * h >= 65536 && !(w == 512 && h == 256)) packed = 2;
    uint32_t unit = kind == 1 ? 8 : 16, bpp = kind ? 4 : packed ? 2 : bytes_per_pixel(o->format);
    int count = t->cube || !blocks4 || o->detail == BL_DETAIL_UI ? 1 : t->levels - t->skip;
    // One allocation: the mip levels one after the other (blocks), or a single level of rows. Cube faces follow each other.
    uint32_t face = 0, off[16];
    if (count > 16) count = 16;
    for (int l = 0; l < count; l++) {
        uint32_t lw = w >> l ? w >> l : 1, lh = h >> l ? h >> l : 1;
        off[l] = face;
        face += blocks4 ? ((lw + 3) / 4) * ((lh + 3) / 4) * unit : ALIGN(lw, 8) * bpp * lh;
    }
    struct blk *mem = t->mem;
    // Drawn by a frame the GPU may still be on: the new contents go to a new place.
    int fresh = !mem || packed != t->packed || (int32_t)(*fence - t->seen) < 0;
    int complete = 1;
    for (int f = 0; f < faces; f++)
        for (int l = 0; l < count; l++) {
            uint32_t i = (uint32_t)(f * t->levels + l + t->skip);
            struct obj *s = i < o->nsubs ? o->subs[i] : NULL;
            if (!s || !s->mem) complete = 0;
        }
    if (fresh) {
        mem = gpu_alloc(face * (uint32_t)faces);
        // No room for it the first time: half the size, if that level is there.
        if (!mem && !t->mem && !t->cube && t->skip + 1 < t->levels && (uint32_t)t->skip + 1 < o->nsubs && o->subs[t->skip + 1] &&
            o->subs[t->skip + 1]->mem) {
            t->skip++;
            goto again;
        }
        if (!mem) {
            static int told;
            if (!told) list_kinds();
            if (told++ < 20) plat_log("[gxm] no room for a %ux%u texture, format %u, %u levels, %u KiB; with levels %u KiB in all", o->width,
                                      o->height, o->format, o->levels, face * (uint32_t)faces >> 10, mips.live >> 10);
            return t->valid ? t : t->cube ? &white_cube : &white;
        }
        if (t->mem && !complete && packed == t->packed) memcpy(at(mem), at(t->mem), face * (uint32_t)faces);
        else if (!t->mem && (!complete || (!blocks4 && (w & 7))))
            memset(at(mem), 0, face * (uint32_t)faces);  // missing levels or row padding
    }
    int droppable = (o->pool == 1 || (o->pool == 0 && !(o->usage & 0x200))) && o->type != OBJ_VOLUMETEXTURE;
    for (int f = 0; f < faces; f++)
        for (int l = 0; l < t->levels; l++) {
            uint32_t i = (uint32_t)(f * t->levels + l);
            struct obj *s = i < o->nsubs ? o->subs[i] : NULL;
            if (!s) continue;
            int gl = l - t->skip;
            if (s->mem && gl >= 0 && gl < count && (s->dirty || !t->uploaded || fresh)) {
                uint8_t *dst = (uint8_t *)at(mem) + face * (uint32_t)f + off[gl];
                const uint8_t *src = bl_g2h(s->mem);
                if (blocks4) {
                    d3d_pack(&(struct pack_job){dst, src, (s->width + 3) / 4, (s->height + 3) / 4,
                                               0, 0, unit == 8 ? PACK_DXT8 : PACK_DXT16});
                } else if (packed) {
                    enum pack_format format = packed == 2 ? PACK_BGRA4444 : s->format == 20 ? PACK_BGR565 : PACK_BGRA565;
                    d3d_pack(&(struct pack_job){dst, src, s->width, s->height, ALIGN(s->width, 8) * 2, s->pitch, format});
                } else put_rows(dst, ALIGN(s->width, 8) * bpp, s, src);
                uploads++;
            }
            if (s->mem || gl < 0 || gl >= count) s->dirty = 0;
            if (droppable && !s->keep_mem) d3d_image_drop(s);
        }
    if (fresh) {
        if (t->mem) tex_bytes -= t->mem->size;
        tex_bytes += mem->size;
        if (!t->mem) { struct tkind *k = kind_of(o, packed); k->n++, k->bytes += mem->size; }
        if (t->levels > 1) {
            uint32_t old = t->mem ? t->mem->size : 0;
            mip_resize(&mips, t->map_epoch, o->detail, old, mem->size);
        }
        int first = !t->mem;
        if (t->mem) gpu_free(t->mem);
        t->mem = mem, t->packed = packed;
        SceGxmTextureFormat fmt = blocks4 ? (kind == 1 ? SCE_GXM_TEXTURE_FORMAT_UBC1_ABGR : kind == 3 ? SCE_GXM_TEXTURE_FORMAT_UBC2_ABGR
                                                                                              : SCE_GXM_TEXTURE_FORMAT_UBC3_ABGR)
                                 : kind ? SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR : packed == 2 ? SCE_GXM_TEXTURE_FORMAT_U4U4U4U4_ARGB : packed ? SCE_GXM_TEXTURE_FORMAT_U5U6U5_RGB : plain_format(o->format);
        int r = t->cube ? sceGxmTextureInitCube(&t->t, at(mem), fmt, w, h, 1)
                : blocks4 ? sceGxmTextureInitSwizzled(&t->t, at(mem), fmt, w, h, (unsigned)count)
                          : sceGxmTextureInitLinear(&t->t, at(mem), fmt, w, h, 1);
        t->valid = r >= 0;
        if (frame_stats && first && t->valid && t->levels > 1 && complete) {
            allocated[o->detail]++;
            if (!t->skip) original[o->detail]++;
        }
        static int said;
        if (r < 0 && said++ < 8) plat_log("[gxm] texture %ux%u format %u levels %d: %08x", w, h, o->format, count, r);
    }
    t->sampler_key = 0;
    t->uploaded = 1, t->stride = (uint32_t)count;
    return t->valid ? t : t->cube ? &white_cube : &white;
}

// Scene-local snapshots of descriptors (a texture may have changed address
// or sampler since its last use). Quads and scene switches invalidate both.
static uint32_t bound_textures, bound_streams;
static SceGxmTexture bound_texture[16];
static const void *bound_stream[17];

static void submit_texture(unsigned unit, const SceGxmTexture *texture)
{
    if (!reuse_draw_state || unit >= 16) {
        GXM(sceGxmSetFragmentTexture(ctx, unit, texture));
        return;
    }
    uint32_t bit = 1u << unit;
    if ((bound_textures & bit) && !memcmp(&bound_texture[unit], texture, sizeof *texture)) {
        if (frame_stats) reused_bindings++;
        return;
    }
    int rc = sceGxmSetFragmentTexture(ctx, unit, texture);
    if (rc < 0) {
        bound_textures &= ~bit;
        GXM(rc);
        return;
    }
    bound_texture[unit] = *texture;
    bound_textures |= bit;
}

static void bind_texture(unsigned unit, struct gtex *t, const uint32_t *ss)
{
    // A texture keeps the last configured descriptor. A new upload clears
    // its key. Refresh GPU lifetime even when the binding is unchanged.
    t->seen = frame;
    uint32_t key = gxm_sampler_key(ss);
    if (t->sampler_key == key) {
        submit_texture(unit, &t->sampled);
        return;
    }
    SceGxmTexture x = t->t;
    static const uint8_t mode[6] = { SCE_GXM_TEXTURE_ADDR_REPEAT, SCE_GXM_TEXTURE_ADDR_REPEAT, SCE_GXM_TEXTURE_ADDR_MIRROR,
                                     SCE_GXM_TEXTURE_ADDR_CLAMP, SCE_GXM_TEXTURE_ADDR_CLAMP, SCE_GXM_TEXTURE_ADDR_CLAMP };
    int u = mode[ss[1] < 6 ? ss[1] : 0], v = mode[ss[2] < 6 ? ss[2] : 0];
    if (t->cube || t->rt || !pot(t->w) || !pot(t->h)) u = v = SCE_GXM_TEXTURE_ADDR_CLAMP;
    sceGxmTextureSetUAddrMode(&x, u), sceGxmTextureSetVAddrMode(&x, v);
    sceGxmTextureSetMagFilter(&x, ss[5] != 1 ? SCE_GXM_TEXTURE_FILTER_LINEAR : SCE_GXM_TEXTURE_FILTER_POINT);
    if (!t->rt) {
        sceGxmTextureSetMinFilter(&x, ss[6] != 1 ? SCE_GXM_TEXTURE_FILTER_LINEAR : SCE_GXM_TEXTURE_FILTER_POINT);
        if (t->stride > 1) {
            if (!ss[7]) sceGxmTextureSetMipmapCount(&x, 1);
            sceGxmTextureSetMipFilter(&x, ss[7] == 2 ? SCE_GXM_TEXTURE_MIP_FILTER_ENABLED : SCE_GXM_TEXTURE_MIP_FILTER_DISABLED);
        }
    }
    t->sampled = x;
    t->sampler_key = key;
    submit_texture(unit, &t->sampled);
}

// --- scenes ---------------------------------------------------------------------------------------------

struct disp { void *base; SceGxmSyncObject *sync; };
#define DISPS 4
static struct disp disp[DISPS];
static struct blk *disp_mem[DISPS];
static int back, ndisp = 2;
// BL_WARP=<n>: between two game frames the last picture is shown again n times a second, turned as the camera turns.
// The world and the finished frame are kept apart: where they differ there is interface, which stays in place.
static struct {
    unsigned hz;
    struct gtex world[2], full;
    int cur, has_world, usable;       // usable: a picture to show again
    float m[2][9], eye[2][3]; int seen[2];  // views of the last two frames, [0] newest; seen: a world was drawn
    struct { float c[4][4]; unsigned draws; } view[6]; int views;  // of the frame being drawn: sky, world, weapon ...
    struct gtex depth[2];             // 1 - depth of the world, packed into three bytes, half size
    int flat, has_depth; float move[3], near, fit;  // eye movement of the last frame; 1 - depth = near / w; part of the height used
    float axis[3], angle;
    uint64_t at, span, due, last;     // time of the newest picture, of a game frame, of the next and the last showing
    unsigned sent, held, shown, fresh, turned, walked; uint64_t worst, cost, since, queue;
} warp;
static _Atomic unsigned warp_flips, warp_done;  // on screen: since the last report, ever
#define WARP_DW (SCREEN_W / 2)
#define WARP_DH (SCREEN_H / 2)
static const struct shader *warp_ps, *warp_vs, *depth_ps;
static struct { uint32_t w, h; SceGxmRenderTarget *rt; } rts[24];
static int nrts;
static int in_scene;
static struct obj *scene_color, *scene_depth;
static uint32_t scene_w, scene_h, nscenes, ndraws;
static const struct shader *quad_vs, *clear_ps, *blit_ps, *display_ps;
static int tone_enabled;
static unsigned frame_scenes;
static struct uniform_slot clear_col;

static SceGxmRenderTarget *render_target(uint32_t w, uint32_t h)
{
    for (int i = 0; i < nrts; i++)
        if (rts[i].w == w && rts[i].h == h) return rts[i].rt;
    if (nrts == 24) {
        sceGxmFinish(ctx);
        for (int i = 0; i < nrts; i++) sceGxmDestroyRenderTarget(rts[i].rt);
        nrts = 0;
    }
    SceGxmRenderTargetParams p;
    memset(&p, 0, sizeof p);
    p.width = (uint16_t)w, p.height = (uint16_t)h, p.scenesPerFrame = 4, p.multisampleMode = SCE_GXM_MULTISAMPLE_NONE;
    p.driverMemBlock = -1;
    SceGxmRenderTarget *rt = NULL;
    GXM(sceGxmCreateRenderTarget(&p, &rt));
    if (rt) rts[nrts].w = w, rts[nrts].h = h, rts[nrts++].rt = rt;
    return rt;
}

static int load_depth = 1;    // BL_GXM_DEPTH_LOAD=1: as before, every scene reads the depth of the one before from memory
static int depth_cleared;     // the next scene starts with a clear of all its depth and stencil

static void end_scene(void)
{
    if (!in_scene) return;
    GXM(sceGxmEndScene(ctx, NULL, NULL));
    in_scene = 0, scene_color = scene_depth = NULL;
}

// Everything recorded so far is drawn and the frame's scratch memory is empty again.
static void flush_all(void)
{
    struct obj *c = scene_color, *d = scene_depth;
    int was = in_scene;
    end_scene();
    uint64_t start = bench ? plat_us() : 0;
    sceGxmFinish(ctx);
    if (bench) overflow_us += plat_us() - start;
    last_vertex.variant = NULL;
    ring_at = 0;
    scenes[cur_list].bad = 1;  // its constants and vertices are overwritten
    flushes++;
    static unsigned long n;
    if (n++ < 5) plat_log("[gxm] a frame filled its %u MB of scratch memory", SEG >> 20);
    if (was) begin(c, d);
}

static struct gtex *target_of(struct obj *surf)
{
    struct obj *o = tex_owner(surf);
    if (o != surf) return texture_ready(o);
    struct gtex *t = gtex_of(surf);
    if (!t->levels) {
        t->rt = 1, t->levels = 1, t->w = surf->width, t->h = surf->height;
        if (surf->owner && surf->owner->type == OBJ_DEVICE && (surf->usage & 1)) {
            if (internal.w && surf->width == 854 && surf->height == 480) t->w = internal.w, t->h = internal.h;
            plat_log("[scale] guest %ux%u, internal %ux%u", surf->width, surf->height, t->w, t->h);
        }
    }
    if (t->mem) return t;
    t->stride = ALIGN(t->w, 64) * 4;
    t->mem = gpu_alloc(t->stride * ALIGN(t->h, 32));
    if (!t->mem) return &white;
    memset(at(t->mem), 0, t->stride * t->h), rt_bytes += t->mem->size;
    GXM(sceGxmTextureInitLinearStrided(&t->t, at(t->mem), SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ARGB, t->w, t->h, t->stride));
    t->uploaded = t->valid = 1;
    return t;
}

static void begin(struct obj *color, struct obj *depth)
{
    if (in_scene && scene_color == color && scene_depth == depth) return;
    end_scene();
    struct gtex *t = target_of(color);
    if (t == &white || !t->mem) return;
    SceGxmColorSurface cs;
    GXM(sceGxmColorSurfaceInit(&cs, SCE_GXM_COLOR_FORMAT_A8R8G8B8, SCE_GXM_COLOR_SURFACE_LINEAR, SCE_GXM_COLOR_SURFACE_SCALE_NONE,
                               SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, t->w, t->h, t->stride / 4, at(t->mem)));
    SceGxmDepthStencilSurface ds;
    int has = 0;
    if (depth && depth->width >= color->width && depth->height >= color->height) {
        struct gtex *d = gtex_of(depth);
        // Shared depth can also be attached to a full-size off-screen RT.
        // Reserve its largest legal stride on its first attachment.
        uint32_t dw = depth->width, dh = depth->height;
        if (internal.w && dw >= 854 && dh >= 480) {
            if (dw < internal.w) dw = internal.w;
            if (dh < internal.h) dh = internal.h;
        }
        dw = ALIGN(dw, 32), dh = ALIGN(dh, 32);
        if (t->w > dw || t->h > dh) { plat_log("[scale] incompatible depth"); return; }
        if (!d->depth && (d->depth = gpu_alloc(dw * dh * 4))) memset(at(d->depth), 0xFF, dw * dh * 4), rt_bytes += d->depth->size;
        if (d->depth) {
            GXM(sceGxmDepthStencilSurfaceInit(&ds, SCE_GXM_DEPTH_STENCIL_FORMAT_S8D24, SCE_GXM_DEPTH_STENCIL_SURFACE_TILED, dw, at(d->depth), NULL));
            if (!depth_cleared) sceGxmDepthStencilSurfaceSetForceLoadMode(&ds, SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_ENABLED);
            sceGxmDepthStencilSurfaceSetForceStoreMode(&ds, SCE_GXM_DEPTH_STENCIL_FORCE_STORE_ENABLED);
            has = 1;
        }
    }
    SceGxmRenderTarget *rt = render_target(t->w, t->h);
    if (!rt) return;
    int r = sceGxmBeginScene(ctx, 0, rt, NULL, NULL, NULL, &cs, has ? &ds : NULL);
    if (r < 0) {
        GXM(r);
        return;
    }
    if (dumping()) fprintf(dump.text, "%u scene %p %ux%u depth %p load %d\n", frame, (void *)color, t->w, t->h, has ? (void *)depth : NULL, !depth_cleared);
    t->seen = frame;
    state_cache.valid = 0;
    bound_textures = bound_streams = 0;
    in_scene = 1, scene_color = color, scene_depth = depth, scene_w = color->width, scene_h = color->height, nscenes++, frame_scenes++;
    physical_w = t->w, physical_h = t->h;
    scene_sx = (float)physical_w / scene_w, scene_sy = (float)physical_h / scene_h;
}

static void viewport(float x, float y, float w, float h, float z0, float z1)
{
    x *= scene_sx, w *= scene_sx, y *= scene_sy, h *= scene_sy;
    sceGxmSetViewport(ctx, x + w / 2, w / 2, y + h / 2, h / 2, (z0 + z1) / 2, (z1 - z0) / 2);
}

static void clip(int32_t x0, int32_t y0, int32_t x1, int32_t y1)
{
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > (int32_t)scene_w) x1 = (int32_t)scene_w;
    if (y1 > (int32_t)scene_h) y1 = (int32_t)scene_h;
    if (x1 > x0 && y1 > y0 && (physical_w != scene_w || physical_h != scene_h)) {
        x0 = bl_edge(x0, scene_w, physical_w), x1 = bl_edge(x1, scene_w, physical_w);
        y0 = bl_edge(y0, scene_h, physical_h), y1 = bl_edge(y1, scene_h, physical_h);
    }
    if (x1 <= x0 || y1 <= y0) sceGxmSetRegionClip(ctx, SCE_GXM_REGION_CLIP_ALL, 0, 0, 0, 0);
    else sceGxmSetRegionClip(ctx, SCE_GXM_REGION_CLIP_OUTSIDE, (unsigned)x0, (unsigned)y0, (unsigned)x1 - 1, (unsigned)y1 - 1);
}

// Reuse the prefix for all small non-indexed draws. Even the old
// four-index quad needed one 256-byte GPU allocation.
#define IDENTITY_COUNT 128u
static const uint16_t *identity_index;
static uint32_t reused_indices, reused_programs;

// A rectangle in clip space with texture coordinates: clears, copies and the screen.
static void quad(const struct shader *ps, SceGxmBlendInfo bi, int abgr, const float q[4], const float uv[4], float z, const float *color)
{
    SceGxmVertexAttribute a[2] = { { 0, 0, SCE_GXM_ATTRIBUTE_FORMAT_F32, 4, (uint16_t)quad_vs->attr[0] },
                                   { 0, 16, SCE_GXM_ATTRIBUTE_FORMAT_F32, 2, (uint16_t)quad_vs->attr[1] } };
    SceGxmVertexStream st = { 24, SCE_GXM_INDEX_SOURCE_INDEX_16BIT };
    SceGxmVertexProgram *vp = vertex_program(quad_vs, a, 2, &st, 1);
    SceGxmFragmentProgram *fp = fragment_program(ps, quad_vs, bi, abgr);
    float *v = scratch(4 * 24);
    if (!vp || !fp || !v) return;
    for (int i = 0; i < 4; i++) {
        v[6 * i] = q[i & 1 ? 2 : 0], v[6 * i + 1] = q[i & 2 ? 3 : 1], v[6 * i + 2] = z, v[6 * i + 3] = 1;
        v[6 * i + 4] = uv[i & 1 ? 2 : 0], v[6 * i + 5] = uv[i & 2 ? 3 : 1];
    }
    sceGxmSetVertexProgram(ctx, vp);
    sceGxmSetFragmentProgram(ctx, fp);
    if (color) {
        uint32_t *u = scratch(ps->ubuf ? ps->ubuf : 16);
        if (!u) return;
        uniform(u, &clear_col, color, 4);
        GXM(sceGxmSetFragmentDefaultUniformBuffer(ctx, u));
    }
    sceGxmSetVertexStream(ctx, 0, v);
    GXM(sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, SCE_GXM_INDEX_FORMAT_U16, identity_index, 4));
}

static const SceGxmBlendInfo opaque = { SCE_GXM_COLOR_MASK_ALL, SCE_GXM_BLEND_FUNC_NONE, SCE_GXM_BLEND_FUNC_NONE,
                                        SCE_GXM_BLEND_FACTOR_ONE, SCE_GXM_BLEND_FACTOR_ZERO, SCE_GXM_BLEND_FACTOR_ONE, SCE_GXM_BLEND_FACTOR_ZERO };

static void plain_state(void)
{
    state_cache.valid = 0;
    bound_textures = bound_streams = 0;
    sceGxmSetCullMode(ctx, SCE_GXM_CULL_NONE);
    sceGxmSetFrontDepthFunc(ctx, SCE_GXM_DEPTH_FUNC_ALWAYS);
    sceGxmSetFrontDepthWriteEnable(ctx, SCE_GXM_DEPTH_WRITE_DISABLED);
    sceGxmSetFrontDepthBias(ctx, 0, 0);
    sceGxmSetFrontStencilFunc(ctx, SCE_GXM_STENCIL_FUNC_ALWAYS, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, 0xFF, 0);
}

enum { REC_DRAW, REC_CLEAR, REC_BLIT };
static int recording;  // a clear or a copy of the game's own, to the screen
static void record_quad(int kind, const int32_t rect[4], uint32_t flags, uint32_t color, float z, uint32_t stencil, const float q[4], const float uv[4]);

static void clear_rect(int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint32_t flags, uint32_t color, float z, uint32_t stencil)
{
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > (int32_t)scene_w) x1 = (int32_t)scene_w;
    if (y1 > (int32_t)scene_h) y1 = (int32_t)scene_h;
    if (x1 <= x0 || y1 <= y0) return;
    if (dumping()) fprintf(dump.text, "%u clear %u %d %d %d %d\n", frame, flags, (int)x0, (int)y0, (int)x1, (int)y1);
    if (recording) record_quad(REC_CLEAR, (const int32_t[4]){ x0, y0, x1, y1 }, flags, color, z, stencil, NULL, NULL);
    plain_state();
    viewport(0, 0, scene_w, scene_h, 0, 1);
    clip(0, 0, (int32_t)scene_w, (int32_t)scene_h);
    if (flags & 2) sceGxmSetFrontDepthWriteEnable(ctx, SCE_GXM_DEPTH_WRITE_ENABLED);
    if (flags & 4) {
        sceGxmSetFrontStencilRef(ctx, stencil & 255);
        sceGxmSetFrontStencilFunc(ctx, SCE_GXM_STENCIL_FUNC_ALWAYS, SCE_GXM_STENCIL_OP_REPLACE, SCE_GXM_STENCIL_OP_REPLACE, SCE_GXM_STENCIL_OP_REPLACE, 0xFF, 0xFF);
    }
    SceGxmBlendInfo bi = opaque;
    if (!(flags & 1)) bi.colorMask = SCE_GXM_COLOR_MASK_NONE;
    float w = (float)scene_w, h = (float)scene_h;
    const float q[4] = { 2 * x0 / w - 1, 2 * y0 / h - 1, 2 * x1 / w - 1, 2 * y1 / h - 1 }, uv[4] = { 0, 0, 1, 1 };
    const float col[4] = { (color >> 16 & 255) / 255.0f, (color >> 8 & 255) / 255.0f, (color & 255) / 255.0f, (color >> 24) / 255.0f };
    quad(clear_ps, bi, 0, q, uv, 2 * z - 1, col);
}

// --- start -------------------------------------------------------------------------------------------------

static void show(const void *data)
{
    const struct disp *d = data;
    SceDisplayFrameBuf fb;
    memset(&fb, 0, sizeof fb);
    fb.size = sizeof fb, fb.base = d->base, fb.pitch = SCREEN_W, fb.width = SCREEN_W, fb.height = SCREEN_H;
    fb.pixelformat = SCE_DISPLAY_PIXELFORMAT_A8B8G8R8;
    sceDisplaySetFrameBuf(&fb, SCE_DISPLAY_SETBUF_NEXTFRAME);
    // The buffer before this one is free only once the console shows this one. Above 60 only an emulator can follow.
    if (warp.hz && warp.hz <= 60) sceDisplayWaitSetFrameBuf();
    atomic_fetch_add_explicit(&warp_flips, 1, memory_order_relaxed);
    atomic_fetch_add_explicit(&warp_done, 1, memory_order_release);
}

static void white_texture(struct gtex *t, int cube)
{
    t->mem = gpu_alloc(8 * 8 * 4 * 6), t->w = t->h = 8, t->levels = 1, t->stride = 1, t->uploaded = t->valid = 1, t->cube = cube;
    memset(at(t->mem), 255, 8 * 8 * 4 * 6);
    if (cube) GXM(sceGxmTextureInitCube(&t->t, at(t->mem), SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, 8, 8, 1));
    else GXM(sceGxmTextureInitLinear(&t->t, at(t->mem), SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, 8, 8, 1));
}

static void *usse_block(const char *name, uint32_t size, int pixel, unsigned int *offset)
{
    size = ALIGN(size, 4096);
    SceUID id = sceKernelAllocMemBlock(name, SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, size, NULL);
    void *p = NULL;
    if (id < 0 || sceKernelGetMemBlockBase(id, &p) < 0) bl_fatal("no memory for %s: %08x", name, id);
    if (pixel) GXM(sceGxmMapFragmentUsseMemory(p, size, offset));
    else GXM(sceGxmMapVertexUsseMemory(p, size, offset));
    return p;
}

void gxm_render_init(uint32_t window)
{
    hwnd = window;
    bench = getenv("BL_BENCH") && atoi(getenv("BL_BENCH"));
    frame_stats = bench || getenv("BL_FRAME_STATS") != NULL;
    if (ready) return;
    dump_open();
    char dir[256];
    snprintf(dir, sizeof dir, "%s/shader_cache_gxm", plat_user_dir());
    sceIoMkdir(dir, 0777);
    const char *paging = getenv("BL_GXM_PAGING");
    if (!paging || atoi(paging)) {
        int n = snprintf(geometry_path, sizeof geometry_path, "%s/geometry_gxm.tmp", plat_user_dir());
        if (n < 0 || (size_t)n >= sizeof geometry_path) geometry_path[0] = 0;
    }
    SceGxmInitializeParams ip;
    memset(&ip, 0, sizeof ip);
    warp.hz = getenv("BL_WARP") ? (unsigned)atoi(getenv("BL_WARP")) : 0;
    if (warp.hz > 1000) warp.hz = 1000;
    warp.flat = getenv("BL_WARP_DEPTH") && !atoi(getenv("BL_WARP_DEPTH"));
    if (warp.hz) ndisp = DISPS;
    ip.displayQueueMaxPendingCount = (unsigned)ndisp - 1, ip.displayQueueCallback = show, ip.displayQueueCallbackDataSize = sizeof(struct disp);
    {
        int mb = getenv("BL_GXM_PB") ? atoi(getenv("BL_GXM_PB")) : 8;  // what the chip keeps of a scene's triangles, MiB
        ip.parameterBufferSize = (unsigned)(mb < 2 ? 2 : mb > 32 ? 32 : mb) << 20;
        plat_log("[gxm] parameter buffer %u MiB", (unsigned)(ip.parameterBufferSize >> 20));
    }
    GXM(sceGxmInitialize(&ip));
    fence = sceGxmGetNotificationRegion();
    *fence = 0;

    const SceKernelMemBlockType ram = SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE;
    SceGxmContextParams cp;
    memset(&cp, 0, sizeof cp);
    unsigned int fu;
    cp.hostMem = malloc(cp.hostMemSize = SCE_GXM_MINIMUM_CONTEXT_HOST_MEM_SIZE);
    cp.vdmRingBufferMem = map_block("gxm_vdm", cp.vdmRingBufferMemSize = 256u << 10, ram);
    cp.vertexRingBufferMem = map_block("gxm_vtx", cp.vertexRingBufferMemSize = 1u << 20, ram);
    cp.fragmentRingBufferMem = map_block("gxm_frag", cp.fragmentRingBufferMemSize = 1u << 20, ram);
    cp.fragmentUsseRingBufferMem = usse_block("gxm_fuse", cp.fragmentUsseRingBufferMemSize = 32u << 10, 1, &fu);
    cp.fragmentUsseRingBufferOffset = fu;
    if (!cp.hostMem || !cp.vdmRingBufferMem || !cp.vertexRingBufferMem || !cp.fragmentRingBufferMem)
        bl_fatal("no memory for GXM context buffers");
    GXM(sceGxmCreateContext(&cp, &ctx));
    if (!ctx) bl_fatal("no GXM context");

    SceGxmShaderPatcherParams sp;
    memset(&sp, 0, sizeof sp);
    sp.hostAllocCallback = host_alloc, sp.hostFreeCallback = host_free;
    sp.bufferMem = map_block("gxm_patch", sp.bufferMemSize = 512u << 10, ram);
    sp.vertexUsseMem = usse_block("gxm_vusse", sp.vertexUsseMemSize = 512u << 10, 0, &sp.vertexUsseOffset);
    sp.fragmentUsseMem = usse_block("gxm_fusse", sp.fragmentUsseMemSize = 1u << 20, 1, &sp.fragmentUsseOffset);
    if (!sp.bufferMem) bl_fatal("no memory for GXM shader patcher");
    GXM(sceGxmShaderPatcherCreate(&sp, &patcher));
    if (!patcher) bl_fatal("no GXM shader patcher");
    // BL_GXM_SPECIALIZE: 0 one pixel program for every fog and alpha test, 1 another without either, 2 one for each.
    specialize = getenv("BL_GXM_SPECIALIZE") ? atoi(getenv("BL_GXM_SPECIALIZE")) : 2;
    // BL_GXM_LINK=0: vertex programs hand over everything, not only what the pixel program reads.
    link_stages = !getenv("BL_GXM_LINK") || atoi(getenv("BL_GXM_LINK"));
    load_depth = getenv("BL_GXM_DEPTH_LOAD") && atoi(getenv("BL_GXM_DEPTH_LOAD"));
    plat_log("[gxm] pixel programs %d, linked %d, depth always loaded %d", specialize, link_stages, load_depth);
    direct_uniforms = getenv("BL_DIRECT_UNIFORMS") && atoi(getenv("BL_DIRECT_UNIFORMS"));
    reuse_constants = getenv("BL_VS_REUSE") && atoi(getenv("BL_VS_REUSE"));
    const char *layout = getenv("BL_RING_MB");
    if (layout && !strcmp(layout, "3")) SEG = 3u << 20, segments = 2;
    replay.on = warp.hz && (!getenv("BL_REPLAY") || atoi(getenv("BL_REPLAY")));
    if (replay.on) SEG = 2u << 20, segments = 3;  // the frame being shown again keeps its own while the next is recorded
    ring = map_block("gxm_ring", segments * SEG, ram);
    static struct gtex replay_color;
    replay.color = &replay_color;
    fence[1] = 0;
    internal = bl_resolution(getenv("BL_INTERNAL_RES"));
    plat_log("[gxm] scratch %u x %u KiB", segments, SEG >> 10);

    if (!ring) bl_fatal("no memory for GXM ring");
    // Query after GXM setup. A failed query must not wrap into a huge pool.
    SceKernelFreeMemorySizeInfo fm = { .size = sizeof fm };
    if (sceKernelGetFreeMemorySize(&fm) < 0 || fm.size_cdram <= (1 << 20))
        bl_fatal("cannot reserve GXM CDRAM");
    uint32_t csize = ((uint32_t)fm.size_cdram - (1u << 20)) & ~((256u << 10) - 1);
    while (csize >= (8u << 20)) {
        pool = map_block("gxm_pool", csize, SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW);
        if (pool) break;
        csize -= 2u << 20;
    }
    if (!pool) bl_fatal("no memory for the GXM renderer");
    blocks[0] = calloc(1, sizeof *blocks[0]);
    blocks[0]->at = pool, blocks[0]->size = pool_size[0] = csize;
    cc_reserve();
    uint32_t rsize = 0;
    if (sceKernelGetFreeMemorySize(&fm) >= 0 && fm.size_user > (5 << 20))
        rsize = ((uint32_t)fm.size_user - (5u << 20)) & ~0xFFFFFu;
    void *rp = rsize ? map_block("gxm_pool_ram", rsize, ram) : NULL;
    if (rp) blocks[1] = calloc(1, sizeof *blocks[1]), blocks[1]->at = rp, blocks[1]->ram = 1, blocks[1]->size = pool_size[1] = rsize;

    for (int i = 0; i < ndisp; i++) {
        disp_mem[i] = gpu_alloc(SCREEN_W * SCREEN_H * 4);
        disp[i].base = at(disp_mem[i]);
        memset(disp[i].base, 0, SCREEN_W * SCREEN_H * 4);
        GXM(sceGxmSyncObjectCreate(&disp[i].sync));
    }
    if (replay.on) {
        struct blk *b = gpu_alloc(REPLAY_SLOT * REPLAY_SLOTS);
        if (b) replay.mem = at(b); else bl_fatal("no memory for BL_REPLAY");
    }
    for (int i = replay.on ? 2 : 0; i < 3 && warp.hz; i++) {
        struct gtex *t = i < 2 ? &warp.world[i] : &warp.full;
        t->mem = gpu_alloc(SCREEN_W * SCREEN_H * 4);
        if (!t->mem) bl_fatal("no memory for BL_WARP");
        t->rt = t->levels = t->uploaded = t->valid = 1, t->w = SCREEN_W, t->h = SCREEN_H, t->stride = SCREEN_W * 4;
        memset(at(t->mem), 0, SCREEN_W * SCREEN_H * 4);
        GXM(sceGxmTextureInitLinearStrided(&t->t, at(t->mem), SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, SCREEN_W, SCREEN_H, SCREEN_W * 4));
    }
    for (int i = 0; i < 2 && warp.hz && !replay.on; i++) {
        struct gtex *t = &warp.depth[i];
        t->mem = gpu_alloc(ALIGN(WARP_DW, 64) * WARP_DH * 4);
        if (!t->mem) bl_fatal("no memory for BL_WARP");
        t->rt = t->levels = t->uploaded = t->valid = 1, t->w = WARP_DW, t->h = WARP_DH, t->stride = ALIGN(WARP_DW, 64) * 4;
        memset(at(t->mem), 0, t->stride * t->h);
        GXM(sceGxmTextureInitLinearStrided(&t->t, at(t->mem), SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, t->w, t->h, t->stride));
    }
    struct blk *qi = gpu_alloc(IDENTITY_COUNT * sizeof(uint16_t));
    if (!qi) bl_fatal("no memory for GXM identity indices");
    for (unsigned i = 0; i < IDENTITY_COUNT; i++) ((uint16_t *)at(qi))[i] = (uint16_t)i;
    const char *reuse = getenv("BL_GXM_REUSE");
    reuse_draw_state = !reuse || atoi(reuse) != 0;
    const char *packed = getenv("BL_GXM_CONSTANTS");
    pack_constants = !packed || atoi(packed) != 0;
    identity_index = at(qi);
    white_texture(&white, 0), white_texture(&white_cube, 1);
    quad_vs = shader_from_glsl("precision highp float;\nattribute vec4 a0;\nattribute vec4 a1;\nvarying vec4 v_t0;\n"
                               "void main() {\n    gl_Position = a0;\n    v_t0 = a1;\n}\n", 0);
    clear_ps = shader_from_glsl("precision highp float;\nuniform vec4 col;\nvoid main() {\n    gl_FragColor = col;\n}\n", 1);
    blit_ps = shader_from_glsl("precision highp float;\nvarying vec4 v_t0;\nuniform sampler2D s0;\n"
                               "void main() {\n    gl_FragColor = texture2D(s0, v_t0.xy);\n}\n", 1);
    if (!quad_vs->prog || !clear_ps->prog || !blit_ps->prog) bl_fatal("the GXM shader compiler does not work (libshacccg.suprx?)");
    const char *tone = getenv("BL_GXM_TONE");
    tone_enabled = !tone || atoi(tone) != 0;
    display_ps = shader_from_glsl("precision highp float;\nvarying vec4 v_t0;\nuniform sampler2D s0;\nuniform sampler2D s1;\n"
        "void main() {\n    vec4 c = texture2D(s0, v_t0.xy);\n"
        "    vec3 uv = c.rgb * (255.0 / 256.0) + vec3(0.5 / 256.0);\n"
        "    gl_FragColor = vec4(texture2D(s1, vec2(uv.x,0.5)).r, texture2D(s1, vec2(uv.y,0.5)).g, "
        "texture2D(s1, vec2(uv.z,0.5)).b, c.a);\n}\n", 1);
    // s0: the world, s1: the finished frame, s2: its world, s3: how near the world is. v_t0.xyz: where the turned camera's pixel
    // lies in the picture, v_t0.w and v_t1.zw: how far the eye has moved, v_t1.xy: the pixel in place. See d3d9_warp.h. The
    // weapon has the nearest tenth of the depth range to itself and stays in place like the interface.
    if (warp.hz) warp_ps = shader_from_glsl("precision highp float;\nvarying vec4 v_t0;\nvarying vec4 v_t1;\nuniform sampler2D s0;\n"
        "uniform sampler2D s1;\nuniform sampler2D s2;\nuniform sampler2D s3;\n"
        "float near(vec2 uv) { return dot(texture2D(s3, uv).rgb, vec3(1.0, 1.0 / 255.0, 1.0 / 65025.0)); }\n"
        "void main() {\n    vec4 f = texture2D(s1, v_t1.xy);\n"
        "    vec3 d = abs(f.rgb - texture2D(s2, v_t1.xy).rgb);\n"
        "    float k = clamp((d.r + d.g + d.b) * 32.0 - 0.5, 0.0, 1.0);\n"
        "    k = max(k, step(0.9, near(v_t1.xy)));\n"
        "    vec3 p = v_t0.xyz;\n    vec3 e = vec3(v_t0.w, v_t1.z, v_t1.w);\n    vec2 uv = p.xy / p.z * 0.5 + 0.5;\n"
        "    float n = near(uv);\n    n = n * step(n, 0.9);\n    vec3 q = p * (1.0 - e.z * n) + e * (p.z * n);\n    uv = q.xy / q.z * 0.5 + 0.5;\n"
        "    n = near(uv);\n    n = n * step(n, 0.9);\n    q = p * (1.0 - e.z * n) + e * (p.z * n);\n    uv = q.xy / q.z * 0.5 + 0.5;\n"
        "    n = near(uv);\n    n = n * step(n, 0.9);\n    q = p * (1.0 - e.z * n) + e * (p.z * n);\n    uv = q.xy / q.z * 0.5 + 0.5;\n"
        "    gl_FragColor = mix(texture2D(s0, uv), f, k);\n}\n", 1);
    if (warp.hz) warp_vs = shader_from_glsl("precision highp float;\nattribute vec4 a0;\nattribute vec4 a1;\nattribute vec4 a2;\n"
        "varying vec4 v_t0;\nvarying vec4 v_t1;\nvoid main() {\n    gl_Position = a0;\n    v_t0 = a1;\n    v_t1 = a2;\n}\n", 0);
    if (warp.hz) depth_ps = shader_from_glsl("precision highp float;\nvarying vec4 v_t0;\nuniform sampler2D s0;\nvoid main() {\n"
        "    float n = clamp(1.0 - texture2D(s0, v_t0.xy).r, 0.0, 0.99999);\n"
        "    vec3 c = fract(n * vec3(1.0, 255.0, 65025.0));\n    c.xy = c.xy - c.yz / 255.0;\n    gl_FragColor = vec4(c, 1.0);\n}\n", 1);
    if (warp.hz && (!warp_ps->prog || !warp_vs->prog || !depth_ps->prog)) bl_fatal("no BL_WARP shader");
    if (warp.hz) plat_log("[warp] %u a second, %d display buffers", warp.hz, ndisp);
    clear_col = slot_of(sceGxmProgramFindParameterByName(clear_ps->prog, "col"));
    if (replay.on) chip_start();
    ready = 1;
    unsigned helpers = d3d_pack_init();
    if (helpers) plat_log("[gxm] upload workers %u", helpers);
    plat_log("[gxm] renderer up: %u KiB of CDRAM, %u KiB of RAM for buffers", pool_size[0] >> 10, pool_size[1] >> 10);
}

void gxm_render_resize(uint32_t width, uint32_t height) { (void)width, (void)height; }
void gxm_render_windowed(int windowed) { (void)windowed; }

// --- draws ------------------------------------------------------------------------------------------------------

static uint8_t blend_factor(uint32_t b)
{
    static const uint8_t m[12] = { SCE_GXM_BLEND_FACTOR_ONE, SCE_GXM_BLEND_FACTOR_ZERO, SCE_GXM_BLEND_FACTOR_ONE,
        SCE_GXM_BLEND_FACTOR_SRC_COLOR, SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_COLOR, SCE_GXM_BLEND_FACTOR_SRC_ALPHA,
        SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, SCE_GXM_BLEND_FACTOR_DST_ALPHA, SCE_GXM_BLEND_FACTOR_ONE_MINUS_DST_ALPHA,
        SCE_GXM_BLEND_FACTOR_DST_COLOR, SCE_GXM_BLEND_FACTOR_ONE_MINUS_DST_COLOR, SCE_GXM_BLEND_FACTOR_SRC_ALPHA_SATURATE };
    return b < 12 ? m[b] : SCE_GXM_BLEND_FACTOR_ONE;
}

static uint8_t blend_func(uint32_t op) { return op >= 1 && op <= 5 ? (uint8_t)op : SCE_GXM_BLEND_FUNC_ADD; }

static SceGxmBlendInfo blending(const uint32_t *rs)
{
    SceGxmBlendInfo b = opaque;
    uint32_t wm = rs[168];  // D3D: R 1, G 2, B 4, A 8
    b.colorMask = (uint8_t)((wm & 1 ? SCE_GXM_COLOR_MASK_R : 0) | (wm & 2 ? SCE_GXM_COLOR_MASK_G : 0) |
                            (wm & 4 ? SCE_GXM_COLOR_MASK_B : 0) | (wm & 8 ? SCE_GXM_COLOR_MASK_A : 0));
    if (!rs[27]) return b;
    uint32_t src = rs[19], dst = rs[20];
    if (src == 12) src = 5, dst = 6;
    if (src == 13) src = 6, dst = 5;
    b.colorFunc = b.alphaFunc = blend_func(rs[171]);
    b.colorSrc = b.alphaSrc = blend_factor(src), b.colorDst = b.alphaDst = blend_factor(dst);
    if (rs[206]) b.alphaFunc = blend_func(rs[209]), b.alphaSrc = blend_factor(rs[207]), b.alphaDst = blend_factor(rs[208]);
    return b;
}

static void apply_state(struct d3d_state *s)
{
    const uint32_t *rs = s->rs;
    static const uint32_t cmp[9] = { 7, 0, 1, 2, 3, 4, 5, 6, 7 };  // D3DCMP to the GXM order
    int depth = s->depth_stencil != NULL;
    unsigned changes = gxm_state_changes(&state_cache, s);
    if (changes & GXM_UPDATE_DEPTH) {
        sceGxmSetFrontDepthFunc(ctx, depth && rs[7] ? (SceGxmDepthFunc)(cmp[rs[23] < 9 ? rs[23] : 8] << 22) : SCE_GXM_DEPTH_FUNC_ALWAYS);
        sceGxmSetFrontDepthWriteEnable(ctx, depth && rs[7] && rs[14] ? SCE_GXM_DEPTH_WRITE_ENABLED : SCE_GXM_DEPTH_WRITE_DISABLED);
    }
    if (changes & GXM_UPDATE_STENCIL) {
        if (depth && rs[52]) {
            static const uint8_t op[9] = { 0, 0, 1, 2, 3, 4, 5, 6, 7 };
#define OP(i) ((SceGxmStencilOp)op[rs[i] < 9 ? rs[i] : 0])
            sceGxmSetFrontStencilRef(ctx, rs[57] & 255);
            sceGxmSetFrontStencilFunc(ctx, (SceGxmStencilFunc)(cmp[rs[56] < 9 ? rs[56] : 8] << 25), OP(53), OP(54), OP(55), (uint8_t)rs[58], (uint8_t)rs[59]);
        } else {
            sceGxmSetFrontStencilFunc(ctx, SCE_GXM_STENCIL_FUNC_ALWAYS, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, 0xFF, 0);
        }
    }
    if (changes & GXM_UPDATE_CULL) {
        sceGxmSetCullMode(ctx, rs[22] == 2 ? SCE_GXM_CULL_CW : rs[22] == 3 ? SCE_GXM_CULL_CCW : SCE_GXM_CULL_NONE);
    }
    if (changes & GXM_UPDATE_BIAS) {
        // The hardware takes -16..15 for both; the game's biases are thousands of depth units.
        float slope = u2f(rs[175]), bias = u2f(rs[195]) * 16777215.0f;
        sceGxmSetFrontDepthBias(ctx, slope < -16 ? -16 : slope > 15 ? 15 : (int)slope, bias < -16 ? -16 : bias > 15 ? 15 : (int)bias);
    }
    if (changes & GXM_UPDATE_VIEW) {
        float x = (float)s->viewport[0], y = (float)s->viewport[1], w = (float)s->viewport[2], h = (float)s->viewport[3];
        viewport(x, y, w, h, u2f(s->viewport[4]), u2f(s->viewport[5]));
    }
    if (!(changes & GXM_UPDATE_CLIP)) return;
    int32_t c[4] = { (int32_t)s->viewport[0], (int32_t)s->viewport[1], (int32_t)(s->viewport[0] + s->viewport[2]), (int32_t)(s->viewport[1] + s->viewport[3]) };
    if (rs[174]) {
        const int32_t *r = (const int32_t *)s->scissor;
        if (r[0] > c[0]) c[0] = r[0];
        if (r[1] > c[1]) c[1] = r[1];
        if (r[2] < c[2]) c[2] = r[2];
        if (r[3] < c[3]) c[3] = r[3];
    }
    clip(c[0], c[1], c[2], c[3]);
}

static int attribute_format(uint8_t type, uint8_t *fmt, uint8_t *n)
{
    static const uint8_t f[17][2] = {
        { SCE_GXM_ATTRIBUTE_FORMAT_F32, 1 }, { SCE_GXM_ATTRIBUTE_FORMAT_F32, 2 }, { SCE_GXM_ATTRIBUTE_FORMAT_F32, 3 },
        { SCE_GXM_ATTRIBUTE_FORMAT_F32, 4 }, { SCE_GXM_ATTRIBUTE_FORMAT_U8N, 4 }, { SCE_GXM_ATTRIBUTE_FORMAT_U8, 4 },
        { SCE_GXM_ATTRIBUTE_FORMAT_S16, 2 }, { SCE_GXM_ATTRIBUTE_FORMAT_S16, 4 }, { SCE_GXM_ATTRIBUTE_FORMAT_U8N, 4 },
        { SCE_GXM_ATTRIBUTE_FORMAT_S16N, 2 }, { SCE_GXM_ATTRIBUTE_FORMAT_S16N, 4 }, { SCE_GXM_ATTRIBUTE_FORMAT_U16N, 2 },
        { SCE_GXM_ATTRIBUTE_FORMAT_U16N, 4 }, { 0, 0 }, { 0, 0 }, { SCE_GXM_ATTRIBUTE_FORMAT_F16, 2 }, { SCE_GXM_ATTRIBUTE_FORMAT_F16, 4 } };
    if (type > 16 || !f[type][1]) return 0;
    *fmt = f[type][0], *n = f[type][1];
    return 1;
}

struct program { uint64_t vs, ps; uint8_t tex_kind[16], projected[16], signed_tex[16]; uint16_t bgra, omit_alpha_fog; uint16_t points, pad; const struct shader *v, *p; int nvc, npc, indexed; struct program *next; struct cg_registers vertex, pixel; };
#define KEY offsetof(struct program, v)
static struct program *programs[1024];
static struct { const struct program *p; const struct d3d_shader_info *info; uint32_t *vu, *pu; uint32_t ns; int code; } last_setup;

// Programs, constants, textures and state for a draw; base/stride: its vertex streams. 0: nothing to draw.
static int setup(struct d3d_state *s, const uint8_t *const base[16], const uint32_t stride[16], int wide)
{
    struct element el[64];
    int nel = d3d_vertex_elements(s, el, 64), match[16];
    struct d3d_shader_info vinfo, pinfo;
    const struct d3d_shader_info *vsi = &vinfo, *psi = &pinfo;
    const uint32_t *vcode = s->vs ? bl_g2h(s->vs->mem) : NULL, *pcode = s->ps ? bl_g2h(s->ps->mem) : NULL;
    struct d3d_ff_vs fv;
    struct d3d_ff_ps fp;
    memset(&fv, 0, sizeof fv), memset(&fp, 0, sizeof fp);
    if (vcode) {
        if (!(vsi = d3d_shader_info_of(0, s->vs->serial, vcode))) return 0;
    } else {
        memset(&vinfo, 0, sizeof vinfo);
        for (int j = 0; j < nel; j++) {
            if (el[j].usage == 9 && el[j].index == 0) fv.positiont = 1;
            if (el[j].usage == 10 && el[j].index < 2) fv.color[el[j].index] = 1;
            if (el[j].usage == 5 && el[j].index < 8) fv.tex_mask |= (uint8_t)(1u << el[j].index);
        }
        vinfo.input_mask = 1, vinfo.input_usage[0] = fv.positiont ? 9 : 0;
        for (int c = 0; c < 2; c++)
            if (fv.color[c]) vinfo.input_mask |= 2u << c, vinfo.input_usage[1 + c] = 10, vinfo.input_index[1 + c] = (uint8_t)c;
        for (int n = 0; n < 8; n++)
            if (fv.tex_mask & (1u << n)) vinfo.input_mask |= 8u << n, vinfo.input_usage[3 + n] = 5, vinfo.input_index[3 + n] = (uint8_t)n;
    }
    if (pcode) {
        if (!(psi = d3d_shader_info_of(1, s->ps->serial, pcode))) return 0;
    } else {
        memset(&pinfo, 0, sizeof pinfo);
        for (int i = 0; i < 8; i++) {
            const uint32_t *t = s->tss[i];
            fp.colorop[i] = (uint8_t)t[1];
            if (fp.colorop[i] <= 1) break;
            fp.colorarg[i][0] = (uint8_t)t[26], fp.colorarg[i][1] = (uint8_t)t[2], fp.colorarg[i][2] = (uint8_t)t[3];
            fp.alphaop[i] = (uint8_t)t[4];
            fp.alphaarg[i][0] = (uint8_t)t[27], fp.alphaarg[i][1] = (uint8_t)t[5], fp.alphaarg[i][2] = (uint8_t)t[6];
            fp.resultarg[i] = (uint8_t)t[28], fp.texcoord[i] = (uint8_t)(t[11] & 7);
        }
        fp.specular = s->rs[29] != 0;
        pinfo.pixel = 1, pinfo.major = 1, pinfo.sampler_mask = d3d_ff_ps_samplers(&fp);
    }
    struct program k;
    memset(&k, 0, KEY);
    if (!s->rs[28] && (!s->rs[15] || s->rs[25] == 8)) {
        k.omit_alpha_fog = specialize != 0;
        if (bench) eligible_draws++;
    } else if (specialize > 1) {
        uint32_t func = s->rs[15] ? s->rs[25] : 8, table = s->rs[35];
        if (func >= 1 && func <= 8)
            k.omit_alpha_fog = (uint16_t)(D3D_TAIL_OWN | (!s->rs[28] ? 0 : table == 3 ? 2 : table == 1 ? 3 : table == 2 ? 4 : 1) << 4 | func);
    }
    k.points = (uint16_t)(link_stages && drawing_points);
    k.vs = vcode ? s->vs->serial : (1ull << 63) | (uint64_t)d3d_ff_vs_index(&fv);
    k.ps = pcode ? s->ps->serial : (1ull << 63) | (uint64_t)d3d_ff_ps_index(&fp);
    for (int i = 0; i < 16; i++) {
        match[i] = -1;
        if (!(vsi->input_mask & (1u << i))) continue;
        for (int j = 0; j < nel; j++)
            if (el[j].usage == vsi->input_usage[i] && el[j].index == vsi->input_index[i]) match[i] = j;
        if (match[i] >= 0 && el[match[i]].type == 4) k.bgra |= (uint16_t)(1u << i);
    }
    for (uint32_t i = 0; i < 16; i++) {
        if (!(psi->sampler_mask & (1u << i))) continue;
        struct obj *t = s->texture[i];
        k.tex_kind[i] = (uint8_t)(psi->sampler_type[i] ? psi->sampler_type[i] : t && t->type == OBJ_CUBETEXTURE ? D3D_TEX_CUBE : D3D_TEX_2D);
        if (t && (t->format == 60 || t->format == 63)) k.signed_tex[i] = 1;
        if (psi->major == 1 && i < 8 && (s->tss[i][24] & 256)) k.projected[i] = (uint8_t)((s->tss[i][24] & 255) == 3 ? 3 : 4);
    }
    uint32_t h = 2166136261u;
    for (uint32_t i = 0; i < KEY / 4; i++) h = (h ^ ((const uint32_t *)&k)[i]) * 16777619u;
    h = (h ^ h >> 15) % 1024;
    struct program *p = programs[h];
    while (p && memcmp(p, &k, KEY)) p = p->next;
    if (!p) {
        p = calloc(1, sizeof *p);
        if (!p) return 0;
        memcpy(p, &k, KEY);
        p->next = programs[h], programs[h] = p;
        struct d3d_shader_variant vv, pv;
        memset(&vv, 0, sizeof vv), memset(&pv, 0, sizeof pv);
        pv.omit_alpha_fog = (uint8_t)k.omit_alpha_fog;
        memcpy(pv.tex_kind, k.tex_kind, 16), memcpy(pv.projected, k.projected, 16), memcpy(pv.signed_tex, k.signed_tex, 16);
        vv.input_kind[0] = (uint8_t)(k.bgra & 0xff), vv.input_kind[1] = (uint8_t)(k.bgra >> 8);
        const struct shader_src *vt = d3d_shader_text(k.vs, &vv, vcode, NULL, &fv, 0), *pt = d3d_shader_text(k.ps, &pv, pcode, &fp, NULL, 1);
        if (vt->text && pt->text) {
            char *text = d3d_swizzle_colors(strdup(vt->text), k.bgra), *vc = d3d_glsl_to_cg(text, 0), *pc = d3d_glsl_to_cg(pt->text, 1);
            // vs_1_1 has 96 registers: an index past them is the program's mistake, and 160 more cost every skinned draw 2.5 KiB.
            char *decl = vt->relative && vt->info.major < 2 ? strstr(vc, "uniform vec4 c[256];") : NULL;
            if (decl) memcpy(decl, "uniform vec4 c[ 96];", 20), p->indexed = 96;
            if (pack_constants) {
                if (!vt->relative) d3d_cg_pack(vc, 0, &p->vertex);
                if (!pt->relative) d3d_cg_pack(pc, 1, &p->pixel);
            }
            struct cg_link link;
            char *lv = NULL, *lp = NULL;
            if (link_stages) d3d_cg_reads(pc, &link), lv = d3d_cg_link(vc, 0, &link, k.points), lp = d3d_cg_link(pc, 1, &link, 0);
            if (lv && lp) {
                p->v = shader_from_cg(lv, 0), p->p = shader_from_cg(lp, 1);
                if (!p->v->prog || !p->p->prog) p->v = p->p = NULL;
            }
            if (!p->v) p->v = shader_from_cg(vc, 0), p->p = shader_from_cg(pc, 1);
            free(text), free(vc), free(pc), free(lv), free(lp);
        }
        if (vt->relative && !p->indexed) p->indexed = 256;
        p->nvc = vt->relative ? p->indexed : d3d_highest_const(&vt->info, 256), p->npc = pt->relative ? 224 : d3d_highest_const(&pt->info, 224);
        if (p->vertex.count) p->nvc = p->vertex.extent;
        if (p->pixel.count) p->npc = p->pixel.extent;
        if (p->nvc < 4) p->nvc = 4;
        if (p->npc < 1) p->npc = 1;
    }
    if (!p->v || !p->p || !p->v->prog || !p->p->prog) return 0;
    const struct shader *vs = p->v, *ps = p->p;
    if (bench) specialized_draws += k.omit_alpha_fog;

    // The vertex layout: one GXM stream for each D3D stream used, and one of zeros for inputs with nothing bound.
    SceGxmVertexAttribute a[16];
    SceGxmVertexStream st[17];
    const void *data[17];
    int slot[17];
    uint32_t na = 0, ns = 0;
    memset(a, 0, sizeof a), memset(st, 0, sizeof st), memset(slot, -1, sizeof slot);
    for (int i = 0; i < 16; i++) {
        if (vs->attr[i] < 0) continue;
        uint8_t fmt = SCE_GXM_ATTRIBUTE_FORMAT_F32, n = 4;
        int from = 16;
        uint16_t off = 0;
        if (match[i] >= 0 && base[el[match[i]].stream & 15] && attribute_format(el[match[i]].type, &fmt, &n))
            from = el[match[i]].stream & 15, off = el[match[i]].offset;
        if (slot[from] < 0) {
            static const float *zeros;
            if (from == 16 && !zeros) {
                struct blk *z = gpu_alloc(64);
                if (!z) return 0;
                memset(at(z), 0, 64), zeros = at(z);
            }
            slot[from] = (int)ns, st[ns].stride = (uint16_t)(from == 16 ? 0 : stride[from]);
            st[ns].indexSource = wide ? SCE_GXM_INDEX_SOURCE_INDEX_32BIT : SCE_GXM_INDEX_SOURCE_INDEX_16BIT, data[ns++] = from == 16 ? (const void *)zeros : base[from];
        }
        a[na].streamIndex = (uint16_t)slot[from], a[na].offset = off, a[na].format = fmt, a[na].componentCount = n, a[na++].regIndex = (uint16_t)vs->attr[i];
    }
    SceGxmVertexProgram *vp = vertex_program(vs, a, na, st, ns);
    SceGxmFragmentProgram *fpr = fragment_program(ps, vs, blending(s->rs), 0);
    if (!vp || !fpr) return 0;

    int cacheable = reuse_constants && vcode && !vs->ci.p && !vs->cb.p && vs->ubuf >= 512;
    uint32_t *vu = cacheable ? bl_vertex_hit(&last_vertex, p, s->viewport, s->vs_f, p->nvc) : NULL;
    int hit = vu != NULL;
    if (!hit) vu = scratch(vs->ubuf ? vs->ubuf : 16);
    uint32_t *pu = scratch(ps->ubuf ? ps->ubuf : 16);
    if (!vu || !pu || !in_scene) return 0;
    if (frame_stats) {
        uniform_bytes += (hit ? 0 : vs->ubuf) + ps->ubuf;
        if (hit) saved_uniforms += vs->ubuf, saved_draws++;
    }
    static float vc[256][4], pc[224][4];
    if (!hit) {
        float ix = s->viewport[2] ? 1.0f / s->viewport[2] : 0, iy = s->viewport[3] ? 1.0f / s->viewport[3] : 0;
        unsigned vbytes = direct_uniforms && vcode && vs->c.native ?
            bl_uniform_copy(vu, vs->ubuf, vs->c.offset, vs->c.floats, s->vs_f,
                            p->nvc, &p->vertex, vsi) : 0;
        if (vbytes) {
            if (bench) staging_saved += vbytes;
        } else {
            memcpy(vc, s->vs_f, 16 * (size_t)p->nvc);
            for (int i = 0; i < vsi->ndefs; i++)
                if (vsi->defs[i].reg < 256) memcpy(vc[vsi->defs[i].reg], vsi->defs[i].value, 16);
            if (!vcode) {
                if (fv.positiont) {
                    vc[0][0] = (float)s->viewport[0], vc[0][1] = (float)s->viewport[1], vc[0][2] = ix, vc[0][3] = iy;
                } else {
                    float m[16], t[16];
                    d3d_mat_mul((const float *)s->transform[24], (const float *)s->transform[2], t);
                    d3d_mat_mul(t, (const float *)s->transform[3], m);
                    for (int j = 0; j < 4; j++)
                        for (int i = 0; i < 4; i++) vc[j][i] = m[4 * i + j];
                }
            }
            registers(vu, &vs->c, vc, &p->vertex, (uint32_t)p->nvc);
        }
        uniform(vu, &vs->vp, (const float[4]){ ix, iy, -1, 0 }, 4);
        if (vs->ci.p) {
            int32_t v[16][4];
            memcpy(v, s->vs_i, sizeof v);
            for (int i = 0; i < vsi->ndefis; i++)
                if (vsi->defis[i].reg < 16) memcpy(v[vsi->defis[i].reg], vsi->defis[i].value, 16);
            uniform_int(vu, &vs->ci, &v[0][0], 64);
        }
        if (vs->cb.p) {
            float v[16];
            for (int i = 0; i < 16; i++) v[i] = s->vs_b[i] != 0;
            for (int i = 0; i < vsi->ndefbs; i++)
                if (vsi->defbs[i].reg < 16) v[vsi->defbs[i].reg] = vsi->defbs[i].value != 0;
            uniform(vu, &vs->cb, v, 16);
        }
        if (cacheable) bl_vertex_save(&last_vertex, p, s->viewport, s->vs_f, p->nvc, vu);
    }
    const uint32_t *rs = s->rs;
    unsigned pbytes = direct_uniforms && pcode && ps->c.native ?
        bl_uniform_copy(pu, ps->ubuf, ps->c.offset, ps->c.floats, s->ps_f,
                        p->npc, &p->pixel, psi) : 0;
    if (pbytes) {
        if (bench) staging_saved += pbytes;
    } else {
        memcpy(pc, s->ps_f, 16 * (size_t)p->npc);
        for (int i = 0; i < psi->ndefs; i++)
            if (psi->defs[i].reg < 224) memcpy(pc[psi->defs[i].reg], psi->defs[i].value, 16);
        if (!pcode) {
            uint32_t f = rs[60];
            pc[0][0] = (f >> 16 & 255) / 255.0f, pc[0][1] = (f >> 8 & 255) / 255.0f, pc[0][2] = (f & 255) / 255.0f, pc[0][3] = (f >> 24) / 255.0f;
        }
        registers(pu, &ps->c, pc, &p->pixel, (uint32_t)p->npc);
    }
    if (ps->ci.p) {
        int32_t v[16][4];
        memcpy(v, s->ps_i, sizeof v);
        for (int i = 0; i < psi->ndefis; i++)
            if (psi->defis[i].reg < 16) memcpy(v[psi->defis[i].reg], psi->defis[i].value, 16);
        uniform_int(pu, &ps->ci, &v[0][0], 64);
    }
    if (ps->cb.p) {
        float v[16];
        for (int i = 0; i < 16; i++) v[i] = s->ps_b[i] != 0;
        uniform(pu, &ps->cb, v, 16);
    }
    if (ps->bump.p || ps->bumpl.p) {
        float be[8][4], bl[8][4];
        for (int i = 0; i < 8; i++) {
            for (int j = 0; j < 4; j++) be[i][j] = u2f(s->tss[i][7 + j]);
            bl[i][0] = u2f(s->tss[i][22]), bl[i][1] = u2f(s->tss[i][23]), bl[i][2] = bl[i][3] = 0;
        }
        uniform(pu, &ps->bump, &be[0][0], 32), uniform(pu, &ps->bumpl, &bl[0][0], 32);
    }
    uniform(pu, &ps->alpha, (const float[4]){ (rs[24] & 255) / 255.0f, (float)(rs[15] ? rs[25] : 8), 0, 0 }, 4);
    if (rs[28]) {
        uint32_t c = rs[34], table = rs[35];
        uniform(pu, &ps->fogc, (const float[4]){ (c >> 16 & 255) / 255.0f, (c >> 8 & 255) / 255.0f, (c & 255) / 255.0f, 1 }, 4);
        uniform(pu, &ps->fog, (const float[4]){ u2f(rs[36]), u2f(rs[37]), u2f(rs[38]), table == 3 ? 2 : table == 1 ? 3 : table == 2 ? 4 : 1 }, 4);
    } else {
        uniform(pu, &ps->fogc, (const float[4]){ 0, 0, 0, 0 }, 4), uniform(pu, &ps->fog, (const float[4]){ 0, 1, 0, 0 }, 4);
    }
    for (int i = 0; i < 16; i++) {
        if (ps->samp[i] < 0) continue;
        struct obj *t = s->texture[i];
        int cube = k.tex_kind[i] == D3D_TEX_CUBE;
        struct gtex *g = t && (t->type == OBJ_TEXTURE || t->type == OBJ_CUBETEXTURE || t->type == OBJ_VOLUMETEXTURE) ? texture_ready(t) : cube ? &white_cube : &white;
        if (g->cube != cube) g = cube ? &white_cube : &white;
        bind_texture((unsigned)ps->samp[i], g, s->ss[i]);
    }
    if (!reuse_draw_state || gxm_programs_changed(&state_cache, vp, fpr)) {
        sceGxmSetVertexProgram(ctx, vp);
        sceGxmSetFragmentProgram(ctx, fpr);
    } else if (frame_stats) reused_programs++;
    if (vs->ubuf) GXM(sceGxmSetVertexDefaultUniformBuffer(ctx, vu));
    if (ps->ubuf) GXM(sceGxmSetFragmentDefaultUniformBuffer(ctx, pu));
    for (uint32_t i = 0; i < ns; i++) {
        uint32_t bit = 1u << i;
        if (reuse_draw_state && (bound_streams & bit) && bound_stream[i] == data[i]) {
            if (frame_stats) reused_bindings++;
            continue;
        }
        int rc = sceGxmSetVertexStream(ctx, i, data[i]);
        if (rc < 0) {
            bound_streams &= ~bit;
            GXM(rc);
        } else {
            bound_stream[i] = data[i];
            bound_streams |= bit;
        }
    }
    apply_state(s);
    last_setup.p = p, last_setup.info = vsi, last_setup.vu = vu, last_setup.pu = pu, last_setup.ns = ns, last_setup.code = vcode != NULL;
    return 1;
}

static SceGxmPrimitiveType prim(uint32_t type, uint32_t count, uint32_t *verts)
{
    switch (type) {
    case 1: *verts = count; return SCE_GXM_PRIMITIVE_POINTS;
    case 2: *verts = count * 2; return SCE_GXM_PRIMITIVE_LINES;
    case 5: *verts = count + 2; return SCE_GXM_PRIMITIVE_TRIANGLE_STRIP;
    case 6: *verts = count + 2; return SCE_GXM_PRIMITIVE_TRIANGLE_FAN;
    default: *verts = count * 3; return SCE_GXM_PRIMITIVE_TRIANGLES;
    }
}

static unsigned long frames;
static uint64_t draw_us;
static struct {
    uint64_t us, vs, ps;
    unsigned frame, type, count;
} max_draw;

static inline void measure_draw(const struct d3d_state *s, uint64_t start, uint32_t type, uint32_t count)
{
    uint64_t elapsed = plat_us() - start;
    draw_us += elapsed;
    if (bench && elapsed > max_draw.us) {
        max_draw.us = elapsed;
        max_draw.vs = s->vs ? s->vs->serial : 0;
        max_draw.ps = s->ps ? s->ps->serial : 0;
        max_draw.frame = (unsigned)frames + 1;
        max_draw.type = type;
        max_draw.count = count;
    }
}

// The cameras of this frame: c8..c11 hold the view-projection of Source's vertex shaders.
static void warp_view(const struct d3d_state *s)
{
    const float (*c)[4] = (const float (*)[4])s->vs_f[8];
    for (int i = 0; i < warp.views; i++)
        if (!memcmp(warp.view[i].c, c, 64)) { warp.view[i].draws++; return; }
    float w = c[3][0] * c[3][0] + c[3][1] * c[3][1] + c[3][2] * c[3][2];
    if (!(w > 0.98f && w < 1.02f) || u2f(s->viewport[4]) != 0 || u2f(s->viewport[5]) != 1) return;  // orthographic, other constants, the weapon
    if (warp.views < 6) memcpy(warp.view[warp.views].c, c, 64), warp.view[warp.views++].draws = 1;
}

// The world's camera. 0: none this frame.
static int warp_main_view(float m[9], float eye[3])
{
    int best = -1;
    float near = 0;
    for (int i = 0; i < warp.views; i++) {
        // z = a w - b, so 1 - z / w = b / w but for the distance of the far plane. The sky is a model at 1/16 of the size with
        // a near plane as much closer; late in a street it has more draws than the world.
        const float (*c)[4] = (const float (*)[4])warp.view[i].c;
        float a = (c[2][0] * c[3][0] + c[2][1] * c[3][1] + c[2][2] * c[3][2]) / (c[3][0] * c[3][0] + c[3][1] * c[3][1] + c[3][2] * c[3][2]), b = a * c[3][3] - c[2][3];
        if (!(b > 0.01f && b < 100)) continue;
        if (best < 0 || b > near * 2 || (b > near * 0.5f && warp.view[i].draws > warp.view[best].draws)) best = i, near = b;
    }
    warp.views = 0;
    if (best < 0) return 0;
    const float (*c)[4] = (const float (*)[4])warp.view[best].c;
    for (int i = 0; i < 3; i++) memcpy(m + 3 * i, c[i == 2 ? 3 : i], 12);
    const float t[3] = { c[0][3], c[1][3], c[3][3] };
    if (!warp_eye(m, t, eye)) return 0;
    // The difference of large numbers: smoothed.
    warp.near = warp.near > 0 && fabsf(near - warp.near) < warp.near * 0.5f ? warp.near + (near - warp.near) * 0.05f : near;
    return 1;
}

static void dump_draw(const struct d3d_state *s, SceGxmPrimitiveType mode, int wide, const void *ix, uint32_t verts)
{
    const uint32_t *rs = s->rs;
    const struct program *p = last_setup.p;
    fprintf(dump.text, "%u draw mode %x verts %u at %ld wide %d vs %016llx ps %016llx blend %u test %u fog %u z %u%u%u mask %u bones %d verts-in", frame,
            (unsigned)mode, verts, ftell(dump.bin), wide, (unsigned long long)p->v->hash, (unsigned long long)p->p->hash, rs[27],
            rs[15] ? rs[25] : 8, rs[28], rs[7], rs[14], rs[23], rs[168], p->indexed);
    for (uint32_t i = 0; i < last_setup.ns; i++) {
        const uint8_t *d = bound_stream[i];
        fprintf(dump.text, " %s:%p", d >= pool && d < pool + pool_size[0] ? "cdram" : d >= ring && d < ring + segments * SEG ? "ring" : "ram", (const void *)d);
    }
    fprintf(dump.text, " strides");
    for (int i = 0; i < 16; i++) if (s->stream[i]) fprintf(dump.text, " %u", s->stream_stride[i]);
    fputc('\n', dump.text);
    static uint8_t part[4096];  // the emulator cannot write a file straight from memory it guards
    for (uint32_t at = 0, n = verts * (wide ? 4 : 2); at < n; at += sizeof part) {
        uint32_t k = n - at < sizeof part ? n - at : sizeof part;
        memcpy(part, (const uint8_t *)ix + at, k), fwrite(part, 1, k, dump.bin);
    }
}

static const uint8_t rec_rs[] = { 7, 14, 22, 23, 52, 53, 54, 55, 56, 57, 58, 59, 174, 175, 195 };
struct rec {
    uint8_t kind, ntex, ns, depth; int8_t view; uint8_t wide, moves, used, blend, cut;
    const struct program *p; const struct d3d_shader_info *info;
    const void *vp, *fp, *ix; uint32_t *vu, *pu;
    SceGxmPrimitiveType mode; uint32_t verts;
    uint32_t rs[sizeof rec_rs], viewport[6], scissor[4];
    uint32_t c, nc;              // its constants, from row 0
    int32_t match;               // the same draw of the frame before, or -1
    float model[12];             // what c4..c7 hold besides the camera
    uint8_t unit[16]; SceGxmTexture tex[16]; const void *stream[17];
    struct { int32_t r[4]; uint32_t flags, color, stencil; float z, q[4], uv[4]; } quad;
};

static struct rec *new_rec(void)
{
    struct scene_list *l = &scenes[cur_list];
    if (l->bad) return NULL;
    if (l->n == l->cap) {
        uint32_t cap = l->cap ? l->cap * 2 : 128;
        struct rec *r = cap <= 2048 ? realloc(l->r, cap * sizeof *r) : NULL;
        if (!r) { l->bad = 1; return NULL; }
        l->r = r, l->cap = cap;
    }
    struct rec *r = &l->r[l->n++];
    memset(r, 0, offsetof(struct rec, unit));
    r->view = -1, r->match = -1;
    return r;
}

static int in_ring(const void *p) { return (const uint8_t *)p >= ring && (const uint8_t *)p < ring + segments * SEG; }

// The camera of a draw: c8..c11 hold the view-projection of Source's vertex shaders. -1: orthographic, or other constants.
static int view_of(struct scene_list *l, const uint32_t f[][4])
{
    for (int i = l->views - 1; i >= 0; i--)
        if (!memcmp(l->view[i].c, f[8], 64)) return i;
    struct view v;
    memset(&v, 0, sizeof v);
    memcpy(v.c, f[8], 64);
    float w = pose_dot(v.c[3], v.c[3]);
    if (!(w > 0.98f && w < 1.02f) || l->views == MAX_VIEWS || !pose_invert(v.c, v.inv)) return -1;
    float m[9];
    for (int i = 0; i < 3; i++) memcpy(m + 3 * i, v.c[i == 2 ? 3 : i], 12);
    const float t[3] = { v.c[0][3], v.c[1][3], v.c[3][3] };
    if (!warp_eye(m, t, v.eye)) return -1;
    v.sx = pose_dot(v.c[0], v.c[0]), v.sy = pose_dot(v.c[1], v.c[1]);
    v.near = pose_dot(v.c[2], v.c[3]) / w * v.c[3][3] - v.c[2][3], v.pair = -1;
    l->view[l->views] = v;
    return l->views++;
}

static void record_draw(const struct d3d_state *s, SceGxmPrimitiveType mode, int wide, const void *ix, uint32_t verts)
{
    struct scene_list *l = &scenes[cur_list];
    static const uint32_t *last_need;
    struct rec *r = new_rec();
    if (!r) return;
    r->kind = REC_DRAW, r->p = last_setup.p, r->info = last_setup.info, r->vu = last_setup.vu, r->pu = last_setup.pu;
    r->vp = state_cache.vertex, r->fp = state_cache.fragment, r->mode = mode, r->wide = (uint8_t)wide, r->ix = ix, r->verts = verts;
    r->depth = s->depth_stencil != NULL, r->blend = s->rs[27] != 0, r->cut = s->rs[15] != 0;
    for (unsigned i = 0; i < sizeof rec_rs; i++) r->rs[i] = s->rs[rec_rs[i]];
    memcpy(r->viewport, s->viewport, sizeof r->viewport), memcpy(r->scissor, s->scissor, sizeof r->scissor);
    for (int i = 0; i < 16; i++)
        if (r->p->p->samp[i] >= 0) r->unit[r->ntex] = (uint8_t)r->p->p->samp[i], r->tex[r->ntex++] = bound_texture[r->p->p->samp[i]];
    r->ns = (uint8_t)last_setup.ns;
    memcpy(r->stream, bound_stream, r->ns * sizeof *r->stream);
    const struct shader *vs = r->p->v;
    if (!l->flat && !last_setup.code && vs->c.native && r->p->nvc >= 4 && vs->ubuf >= 64) {
        // No program of its own: the camera comes as the four rows the fixed function gets.
        float m[4][4];
        memcpy(m, r->vu + vs->c.offset, sizeof m);
        for (int i = l->views - 1; i >= 0; i--)
            if (pose_near(m, l->view[i].c)) { r->view = (int8_t)i, r->moves = 4, l->need += ALIGN(vs->ubuf, 16); break; }
        return;
    }
    if (l->flat || !last_setup.code || !vs->c.native || vs->ci.p || vs->cb.p || r->p->nvc < 12) return;
    if ((r->view = (int8_t)view_of(l, s->vs_f)) < 0) return;
    r->nc = (uint32_t)r->p->nvc;
    if (l->nc + r->nc > l->cap_c) {
        uint32_t cap = l->cap_c ? l->cap_c * 2 : 8192;
        void *c = cap <= 131072 ? realloc(l->c, cap * 16) : NULL;
        if (!c) { l->bad = 1; return; }
        l->c = c, l->cap_c = cap;
    }
    r->c = l->nc, l->nc += r->nc;
    if (r->vu != last_need) l->need += ALIGN(vs->ubuf, 16), last_need = r->vu;
    float (*c)[4] = l->c + r->c;
    memcpy(c, s->vs_f, 16 * (size_t)r->nc);
    if (r->p->indexed && r->nc >= 51) r->moves = 2;
    if (!pose_near(c + 4, c + 8) && pose_dot(c[7], c[7]) > 0) {
        float m[4][4];
        pose_mul(l->view[r->view].inv, c + 4, m);
        memcpy(r->model, m, sizeof r->model), r->moves |= 1;
    }
}

static void record_quad(int kind, const int32_t rect[4], uint32_t flags, uint32_t color, float z, uint32_t stencil, const float q[4], const float uv[4])
{
    struct rec *r = new_rec();
    if (!r) return;
    r->kind = (uint8_t)kind;
    if (rect) memcpy(r->quad.r, rect, 16);
    r->quad.flags = flags, r->quad.color = color, r->quad.z = z, r->quad.stencil = stencil;
    if (q) memcpy(r->quad.q, q, 16), memcpy(r->quad.uv, uv, 16), r->tex[0] = bound_texture[0];
}

static const float *place_of(const struct scene_list *l, const struct rec *r) { return r->moves & 2 ? l->c[r->c + 48] : r->model; }

// The list of the finished frame gets its counterparts in the one before.
static void scene_finish(uint32_t of)
{
    struct scene_list *l = &scenes[cur_list], *b = SHOWN;
    l->ready = !l->bad && l->views > 0, l->frame = of;
    replay.drawn = 0;
    for (int i = 0; i < l->views; i++) {
        struct view *v = &l->view[i];
        float best = 1e30f;
        for (int j = 0; j < b->views && b->ready; j++) {
            const struct view *o = &b->view[j];
            float d = 0;
            if (fabsf(o->sx - v->sx) > v->sx * 0.02f || fabsf(o->sy - v->sy) > v->sy * 0.02f || fabsf(o->near - v->near) > fabsf(v->near) * 0.5f) continue;
            for (int k = 0; k < 3; k++) d += (v->eye[k] - o->eye[k]) * (v->eye[k] - o->eye[k]);
            if (d < best) best = d, v->pair = j;
        }
        v->cut = 1;
        if (v->pair < 0 || best > 80 * 80) continue;
        const struct view *o = &b->view[v->pair];
        float m[2][9], far = 0;
        for (int k = 0; k < 9; k++) {
            m[0][k] = o->c[k / 3 == 2 ? 3 : k / 3][k % 3], m[1][k] = v->c[k / 3 == 2 ? 3 : k / 3][k % 3];
            far += fabsf(m[0][k] - m[1][k]);
        }
        if (!warp_turn(m[0], m[1], v->axis, &v->angle)) {
            v->angle = 0;
            if (far > 1e-3f) continue;
        }
        for (int k = 0; k < 3; k++) v->move[k] = v->eye[k] - o->eye[k];
        v->cut = 0;
    }
    if (l->ready && b->ready)
        for (uint32_t i = 0; i < l->n; i++) {
            struct rec *r = &l->r[i];
            if (r->kind != REC_DRAW || !(r->moves & 3)) continue;
            const float *at0 = place_of(l, r);
            float best = 64 * 64;
            for (uint32_t j = 0; j < b->n; j++) {
                const struct rec *o = &b->r[j];
                if (o->kind != REC_DRAW || o->used || o->moves != r->moves || o->p != r->p || o->verts != r->verts || o->view != l->view[r->view].pair) continue;
                if (o->ix != r->ix && !(in_ring(o->ix) && in_ring(r->ix))) continue;
                if (o->stream[0] != r->stream[0] && !(in_ring(o->stream[0]) && in_ring(r->stream[0]))) continue;
                const float *at1 = place_of(b, o);
                float x = at0[3] - at1[3], y = at0[7] - at1[7], z = at0[11] - at1[11], d = x * x + y * y + z * z;
                // A texture may be the next of an animation (water), but the same one is the likelier.
                if (r->ntex && memcmp(&o->tex[0], &r->tex[0], sizeof r->tex[0])) d += 1000;
                if (d < best) best = d, r->match = (int32_t)j;
            }
            if (r->match >= 0) b->r[r->match].used = 1, replay.matched++;
            else replay.unmatched++;
        }
    cur_list = (cur_list + 1) % 3;
    struct scene_list *n = &scenes[cur_list];
    n->n = n->nc = 0, n->views = n->bad = n->flat = n->ready = 0, n->need = 0;
}

// Scratch memory of the picture being drawn.
static uint8_t *slot_at;
static uint32_t slot_used;
static void *slot_take(uint32_t size)
{
    size = ALIGN(size ? size : 16, 16);
    if (slot_used + size > REPLAY_SLOT) return NULL;
    slot_used += size;
    return slot_at + slot_used - size;
}

// Passes over one surface meet in depth though the game rounds their cameras differently: what it gave, and the same change for all.
static void turn_rows(float rows[4][4], const float was[4][4], const float now[4][4])
{
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) rows[i][j] += now[i][j] - was[i][j];
}

// A draw's vertex constants at moment t (0: the frame before, 1: this one).
static uint32_t *moved_constants(const struct scene_list *l, const struct scene_list *b, const struct rec *r, float vp[4][4], const float eye[3], float t)
{
    static float c[256][4];
    const struct shader *vs = r->p->v;
    if (r->moves == 4) {
        uint32_t *to = slot_take(vs->ubuf);
        if (!to) return NULL;
        memcpy(to, r->vu, vs->ubuf);
        turn_rows((float (*)[4])(to + vs->c.offset), l->view[r->view].c, vp);
        return to;
    }
    const struct rec *o = r->match >= 0 && b->ready ? &b->r[r->match] : NULL;
    uint32_t *to = slot_take(vs->ubuf);
    if (!to) return NULL;
    memcpy(c, l->c + r->c, 16 * (size_t)r->nc);
    memcpy(c[2], eye, 12);
    float was[4][4];
    memcpy(was, c + 4, sizeof was);
    if (r->moves & 1) {
        float m[12];
        if (o) pose_bone(o->model, r->model, t, m); else memcpy(m, r->model, sizeof m);
        // As a difference from what the game computed: a model's place found back from floats is off by a tenth of a unit.
        float now[4][4], made[4][4];
        pose_model(vp, m, now), pose_model((float (*)[4])l->view[r->view].c, r->model, made);
        for (int i = 0; i < 16; i++) c[4 + i / 4][i % 4] += now[i / 4][i % 4] - made[i / 4][i % 4];
    } else if (pose_dot(c[7], c[7]) > 0) turn_rows(c + 4, l->view[r->view].c, vp);
    memcpy(c + 8, vp, 64);
    if (r->nc >= 15)  // model to view: the same rows without the lens
        for (int i = 0; i < 3; i++) {
            const float *w = was[i == 2 ? 3 : i], *n = c[4 + (i == 2 ? 3 : i)];
            float k = pose_dot(c[12 + i], w) / (pose_dot(w, w) + 1e-20f);
            if (fabsf(c[12 + i][0] - k * w[0]) + fabsf(c[12 + i][1] - k * w[1]) + fabsf(c[12 + i][2] - k * w[2]) > 0.01f) break;
            for (int j = 0; j < 4; j++) c[12 + i][j] = k * n[j];
        }
    if (r->moves & 2 && o) {
        const float *p0 = b->c[o->c + 48], *p1 = l->c[r->c + 48];
        for (uint32_t i = 48; i + 3 <= r->nc && i + 3 <= o->nc; i += 3, p0 += 12, p1 += 12)
            if (memcmp(p0, p1, 48)) pose_bone(p0, p1, t, c[i]);
    }
    const struct cg_registers *map = &r->p->vertex;
    uint32_t *dst = to + vs->c.offset, n = map->count ? map->count : r->nc;
    if (n > vs->c.floats / 4) n = vs->c.floats / 4;
    if (map->count && map->count != map->extent)
        for (uint32_t i = 0; i < n; i++) memcpy(dst + 4 * i, c[map->source[i]], 16);
    else {
        memcpy(dst, c, 16 * (size_t)n);
        for (int i = 0; i < r->info->ndefs; i++)
            if (r->info->defs[i].reg < n) memcpy(dst + 4 * r->info->defs[i].reg, r->info->defs[i].value, 16);
    }
    uniform(to, &vs->vp, (const float[4]){ r->viewport[2] ? 1.0f / r->viewport[2] : 0, r->viewport[3] ? 1.0f / r->viewport[3] : 0, -1, 0 }, 4);
    return to;
}

// BL_GPU_TEST=1: how long the graphics chip takes for a repeated picture, its vertices and its pixels, and what of the scene that is
// for: every two seconds another part is left out. Only pictures sent to an idle chip are timed.
enum { PART_ALL, PART_NO_PIXELS, PART_NO_BLEND, PART_NO_CUTOUT, PART_NO_BONES, PART_NO_MODELS, PART_NO_WORLD, PART_OPAQUE_ONLY, PART_NO_TEXTURES, PARTS };
static const char *const part_name[PARTS] = { "all", "no pixels", "no blending", "no cutouts", "no skinned models", "no models", "models only", "neither blending nor cutouts", "white textures" };
static struct { int on, part; SceUID sem; volatile int busy; uint64_t sent, vertex, pixel; unsigned n, seq, tris, draws; uint64_t since; } chip;

static int chip_thread(SceSize n, void *arg)
{
    (void)n, (void)arg;
    for (;;) {
        sceKernelWaitSema(chip.sem, 1, NULL);
        SceGxmNotification v = { fence + 2, chip.seq }, p = { fence + 1, chip.seq };
        sceGxmNotificationWait(&v);
        uint64_t a = plat_us();
        sceGxmNotificationWait(&p);
        uint64_t b = plat_us();
        chip.vertex += a - chip.sent, chip.pixel += b - a, chip.n++;
        atomic_thread_fence(memory_order_release);
        chip.busy = 0;
    }
    return 0;
}

static void chip_start(void)
{
    chip.on = getenv("BL_GPU_TEST") ? atoi(getenv("BL_GPU_TEST")) : 0;
    if (!chip.on) return;
    fence[2] = 0;
    chip.sem = sceKernelCreateSema("chip", 0, 0, 1, NULL);
    SceUID t = sceKernelCreateThread("chip", chip_thread, 0x10000100 - 20, 0x4000, 0, 0, NULL);
    if (chip.sem < 0 || t < 0 || sceKernelStartThread(t, 0, NULL) < 0) chip.on = 0;
    plat_log("[chip] timing %s", chip.on ? "on" : "failed");
}

static int chip_skips(const struct rec *r)
{
    int model = (r->moves & 3) != 0;
    switch (chip.part) {
    case PART_NO_BLEND: return r->blend;
    case PART_NO_CUTOUT: return r->cut;
    case PART_OPAQUE_ONLY: return r->blend || r->cut;
    case PART_NO_BONES: return (r->moves & 2) != 0;
    case PART_NO_MODELS: return model;
    case PART_NO_WORLD: return !model;
    }
    return 0;
}

// Draws the scene as it was at moment t between the last two frames, into replay.color. 0: it cannot be done now.
static uint32_t replay_limit = ~0u;
static int replay_scene(float t)
{
    struct scene_list *l = SHOWN, *b = BEFORE;
    unsigned k = replay.slot;
    if (!l->ready || (replay.slot_seq[k] && (int)(fence[1] - replay.slot_seq[k]) < 0)) { replay.busy++; return 0; }
    slot_at = replay.mem + k * REPLAY_SLOT, slot_used = 0;
    if (l->need > REPLAY_SLOT) t = 1, replay.missing++;  // the frame itself: better a step than a hole
    float vp[MAX_VIEWS][4][4], eye[MAX_VIEWS][3];
    for (int i = 0; i < l->views; i++) {
        struct view *v = &l->view[i];
        float s = v->cut ? 0 : t - 1, move[3];
        for (int j = 0; j < 3; j++) move[j] = v->move[j] * s, eye[i][j] = v->eye[j] + move[j];
        if (s < 0) pose_camera(v->c, v->eye, v->axis, v->angle * s, move, vp[i]);
        else memcpy(vp[i], v->c, 64);
    }
    SceGxmColorSurface cs;
    SceGxmDepthStencilSurface ds;
    struct gtex *to = replay.color;
    GXM(sceGxmColorSurfaceInit(&cs, SCE_GXM_COLOR_FORMAT_A8R8G8B8, SCE_GXM_COLOR_SURFACE_LINEAR, SCE_GXM_COLOR_SURFACE_SCALE_NONE,
                               SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, to->w, to->h, to->stride / 4, at(to->mem)));
    GXM(sceGxmDepthStencilSurfaceInit(&ds, SCE_GXM_DEPTH_STENCIL_FORMAT_S8D24, SCE_GXM_DEPTH_STENCIL_SURFACE_TILED, ALIGN(to->w, 32), at(replay.depth), NULL));
    if (sceGxmBeginScene(ctx, 0, render_target(to->w, to->h), NULL, NULL, NULL, &cs, &ds) < 0) return 0;
    in_scene = 1, scene_w = replay.w, scene_h = replay.h, physical_w = to->w, physical_h = to->h;
    scene_sx = (float)physical_w / scene_w, scene_sy = (float)physical_h / scene_h;
    state_cache.valid = 0, bound_textures = bound_streams = 0;
    static struct d3d_state st;  // only what apply_state reads
    const uint32_t *from = NULL;
    uint32_t *copy = NULL;
    unsigned tris = 0, drawn = 0;
    static int test_color = -1;
    if (test_color < 0) test_color = getenv("BL_REPLAY_HOLES") != NULL;
    if (test_color) clear_rect(0, 0, (int)scene_w, (int)scene_h, 1, 0xFFFF00FF, 0, 0);
    for (uint32_t i = 0; i < l->n && i < replay_limit; i++) {
        struct rec *r = &l->r[i];
        if (r->kind == REC_CLEAR) {
            clear_rect(r->quad.r[0], r->quad.r[1], r->quad.r[2], r->quad.r[3], r->quad.flags, r->quad.color, r->quad.z, r->quad.stencil);
            continue;
        }
        if (r->kind == REC_BLIT) {
            plain_state();
            viewport(0, 0, (float)scene_w, (float)scene_h, 0, 1);
            clip(0, 0, (int32_t)scene_w, (int32_t)scene_h);
            submit_texture(0, &r->tex[0]);
            quad(blit_ps, opaque, 0, r->quad.q, r->quad.uv, 0, NULL);
            continue;
        }
        if (chip.on && chip_skips(r)) continue;
        uint32_t *vu = r->vu;
        if (r->view >= 0 && t < 1) {
            // Passes over the same surfaces share their constants.
            if (from != r->vu || !copy) copy = moved_constants(l, b, r, vp[r->view], eye[r->view], t), from = r->vu;
            if (!(vu = copy)) { replay.missing++; continue; }
        }
        for (int j = 0; j < r->ntex; j++) submit_texture(r->unit[j], chip.part == PART_NO_TEXTURES ? &white.t : &r->tex[j]);
        if (gxm_programs_changed(&state_cache, r->vp, r->fp))
            sceGxmSetVertexProgram(ctx, r->vp), sceGxmSetFragmentProgram(ctx, r->fp);
        if (r->p->v->ubuf) sceGxmSetVertexDefaultUniformBuffer(ctx, vu);
        if (r->p->p->ubuf) sceGxmSetFragmentDefaultUniformBuffer(ctx, r->pu);
        for (uint32_t j = 0; j < r->ns; j++)
            if (!(bound_streams & 1u << j) || bound_stream[j] != r->stream[j])
                sceGxmSetVertexStream(ctx, j, r->stream[j]), bound_stream[j] = r->stream[j], bound_streams |= 1u << j;
        for (unsigned j = 0; j < sizeof rec_rs; j++) st.rs[rec_rs[j]] = r->rs[j];
        memcpy(st.viewport, r->viewport, sizeof r->viewport), memcpy(st.scissor, r->scissor, sizeof r->scissor);
        st.depth_stencil = r->depth ? (void *)&st : NULL;
        apply_state(&st);
        if (chip.part == PART_NO_PIXELS) clip(0, 0, 32, 32);
        if (chip.on) tris += r->mode == SCE_GXM_PRIMITIVE_TRIANGLES ? r->verts / 3 : r->verts > 2 ? r->verts - 2 : 0, drawn++;
        sceGxmDraw(ctx, r->mode, r->wide ? SCE_GXM_INDEX_FORMAT_U32 : SCE_GXM_INDEX_FORMAT_U16, r->ix, r->verts);
    }
    int idle = chip.on && !chip.busy && fence[1] == replay.seq && (int32_t)(*fence - (frame - 1)) >= 0;
    SceGxmNotification done = { fence + 1, ++replay.seq }, vertices = { fence + 2, replay.seq };
    GXM(sceGxmEndScene(ctx, chip.on ? &vertices : NULL, &done));
    if (idle) {
        chip.busy = 1, chip.seq = replay.seq, chip.sent = plat_us(), chip.tris = tris, chip.draws = drawn;
        sceKernelSignalSema(chip.sem, 1);
    }
    if (chip.on && !chip.busy && plat_us() - chip.since > 2000000) {
        if (chip.n) plat_log("[chip] %-28s vertices %.2f ms, pixels %.2f ms; %u draws, %u triangles, %u timed", part_name[chip.part], chip.vertex / 1000.0 / chip.n,
                             chip.pixel / 1000.0 / chip.n, chip.draws, chip.tris, chip.n);
        chip.n = 0, chip.vertex = chip.pixel = 0, chip.since = plat_us(), chip.part = (chip.part + 1) % PARTS;
    }
    in_scene = 0, scene_color = scene_depth = NULL;
    state_cache.valid = 0, bound_textures = bound_streams = 0;
    replay.slot_seq[k] = replay.seq, replay.slot = (k + 1) % REPLAY_SLOTS;
    return 1;
}

// idx: guest or ring memory (copied), or NULL with ib_gpu; no indices at all: 0, 1, 2...
static void draw(struct d3d_state *s, uint32_t type, uint32_t count, const uint8_t *const base[16], const uint32_t stride[16],
                 const uint8_t *idx, const uint8_t *ib_gpu, int wide, const struct mesh_copy *mesh)
{
    uint32_t verts;
    SceGxmPrimitiveType mode = prim(type, count, &verts);
    if (type == 3) return;  // line strips: GXM has none, the game draws none
    // setup only binds stream addresses. Overlap the largest queued
    // vertex copy with shader patching, uniforms and texture bindings.
    int parallel = mesh && mesh->bytes && d3d_mesh_begin(mesh);
    if (!parallel && mesh && mesh->bytes) memcpy(mesh->dst, mesh->src, mesh->bytes);
    if (warp.hz && !replay.on && s->vs && scene_depth && scene_color == s->back_buffer) warp_view(s);
    drawing_points = type == 1;
    int ok = setup(s, base, stride, wide);
    if (parallel) {
        uint64_t t = plat_us();
        d3d_mesh_join();
        mesh_wait += plat_us() - t;
        mesh_bytes += mesh->bytes;
        mesh_jobs++;
    }
    if (!ok) return;
    const void *ix = ib_gpu;
    if (reuse_draw_state && !ix && !idx && !wide && verts <= IDENTITY_COUNT) {
        ix = identity_index;
        if (frame_stats) reused_indices++;
    }
    if (!ix) {
        uint32_t n = verts * (wide ? 4 : 2);
        uint8_t *c = scratch(n);
        if (!c || !in_scene) return;
        if (idx) memcpy(c, idx, n);
        else for (uint32_t i = 0; i < verts; i++) ((uint16_t *)c)[i] = (uint16_t)i;
        ix = c;
    }
    // BL_GXM_TRACE=<n>: the first n draws with a world's render state go to trace.txt before they are sent.
    static int trace = -1;
    static FILE *tf;
    if (trace < 0) trace = getenv("BL_GXM_TRACE") ? atoi(getenv("BL_GXM_TRACE")) : 0;
    if (trace > 0 && s->vs) {
        char path[256];
        snprintf(path, sizeof path, "%s/trace.txt", plat_user_dir());
        if (!tf) tf = fopen(path, "w");
        if (tf) fprintf(tf, "%u draw %u type %u verts %u wide %d vs %llu ps %llu target %ux%u depth %d ring %u\n", frame, ndraws, type, verts, wide,
                        (unsigned long long)s->vs->serial, (unsigned long long)(s->ps ? s->ps->serial : 0), scene_w, scene_h, s->depth_stencil != NULL, ring_at), fflush(tf);
        trace--;
    }
    GXM(sceGxmDraw(ctx, mode, wide ? SCE_GXM_INDEX_FORMAT_U32 : SCE_GXM_INDEX_FORMAT_U16, ix, verts));
    ndraws++;
    if (dumping()) dump_draw(s, mode, wide, ix, verts);
    if (replay.on && scene_color == s->back_buffer) record_draw(s, mode, wide, ix, verts);
    if (bench && type >= 4 && type <= 6) triangles += count;
}

static const uint8_t *copied(const uint8_t *from, uint32_t n)
{
    uint8_t *p = scratch(n);
    if (p) memcpy(p, from, n);
    return p;
}

// A draw must not run out of scratch halfway: what flush_all reuses would still be its own.
static void need(uint32_t bytes) { if (ring_at + bytes + (24u << 10) > SEG) flush_all(); }

void gxm_render_draw(struct d3d_state *s, uint32_t type, int32_t base_vertex, uint32_t min_index, uint32_t nverts,
                     uint32_t start, uint32_t count, int indexed, uint32_t unused0, uint32_t unused1)
{
    (void)unused0, (void)unused1;
    if (!ready || !count || !s->render_target[0]) return;
    uint64_t t0 = frame_stats ? plat_us() : 0;
    begin(s->render_target[0], s->depth_stencil);
    if (!in_scene) return;
    uint32_t verts, first = indexed ? min_index : 0, size = 0;
    prim(type, count, &verts);
    uint32_t nv = indexed ? nverts : verts;
    // Only transient CPU streams are copied to the ring. Static world
    // geometry already lives in mapped memory, including restored buffers.
    for (int i = 0; i < 16; i++)
        if (s->stream[i] && (d3d_draw_data ? d3d_draw_data->stream[i] != NULL : s->stream[i]->mem != 0))
            size += ALIGN(nv * s->stream_stride[i] + 64, 16);
    need(size + verts * 4);
    struct mesh_copy mesh = {0};
    const uint8_t *base[16] = { 0 };
    for (int i = 0; i < 16; i++) {
        struct obj *b = s->stream[i];
        if (!b) continue;
        uint32_t stride = s->stream_stride[i], len = stride ? nv * stride : 64;
        int64_t off = (int64_t)s->stream_offset[i] + (int64_t)base_vertex * stride;
        const uint8_t *live = d3d_draw_data ? d3d_draw_data->stream[i] : b->mem ? (const uint8_t *)bl_g2h(b->mem) + off : NULL;
        if (live) {
            const uint8_t *src = live + (size_t)first * stride;
            uint8_t *c = scratch(len);
            if (!c) return;
            if (d3d_draw_data && len >= mesh_min && len > mesh.bytes) {
                if (mesh.bytes) memcpy(mesh.dst, mesh.src, mesh.bytes);
                mesh = (struct mesh_copy){c, src, len};
            } else memcpy(c, src, len);
            base[i] = c - (size_t)first * stride;
        } else if (b->gpu) {
            struct gbuf *g = b->gpu;
            int64_t from = off + (int64_t)first * stride;
            if (from < 0 || (stride && from + (int64_t)(nv - 1) * stride >= (int64_t)b->size)) {
                static unsigned long bad;
                if (bad++ < 8) plat_log("[gxm] a draw past its vertex buffer: %lld + %u * %u of %u", (long long)from, nv, stride, b->size);
                return;
            }
            if (!ensure_buffer(g)) return;
            g->seen = frame, base[i] = (const uint8_t *)at(g->mem) + off;
        }
    }
    const uint8_t *idx = NULL, *ibg = NULL;
    int wide = 0;
    if (indexed) {
        struct obj *ib = s->indices;
        if (!ib) return;
        wide = ib->format == 102;
        uint32_t off = start * (wide ? 4u : 2u);
        idx = d3d_draw_data ? d3d_draw_data->indices : ib->mem ? (const uint8_t *)bl_g2h(ib->mem) + off : NULL;
        if (!idx) {
            struct gbuf *g = ib->gpu;
            if (!g || off + verts * (wide ? 4u : 2u) > ib->size) return;
            if (!ensure_buffer(g)) return;
            g->seen = frame, ibg = (const uint8_t *)at(g->mem) + off;
        }
    }
    draw(s, type, count, base, s->stream_stride, idx, ibg, wide, &mesh);
    if (frame_stats) measure_draw(s, t0, type, count);
}

void gxm_render_draw_up(struct d3d_state *s, uint32_t type, uint32_t min_index, uint32_t nverts, uint32_t count,
                        uint32_t indices, uint32_t index_format, uint32_t data, uint32_t stride)
{
    if (!ready || !count || !s->render_target[0]) return;
    uint64_t t0 = frame_stats ? plat_us() : 0;
    begin(s->render_target[0], s->depth_stencil);
    if (!in_scene) return;
    uint32_t verts;
    prim(type, count, &verts);
    uint32_t nv = indices ? min_index + nverts : verts;
    need(nv * stride + verts * 4);
    const uint8_t *base[16] = { copied(bl_g2h(data), nv * stride) };
    uint32_t strides[16] = { stride };
    if (base[0]) draw(s, type, count, base, strides, indices ? bl_g2h(indices) : NULL, NULL, indices && index_format == 102, NULL);
    if (frame_stats) measure_draw(s, t0, type, count);
}

void gxm_render_clear(struct d3d_state *s, uint32_t count, uint32_t rects, uint32_t flags, uint32_t color, float z,
                      uint32_t stencil)
{
    if (!ready || !s->render_target[0]) return;
    const struct obj *rt = s->render_target[0], *ds = s->depth_stencil;
    depth_cleared = !load_depth && ds && (flags & 6) == 6 && !(count && rects) && !s->viewport[0] && !s->viewport[1] && s->viewport[2] >= rt->width &&
                    s->viewport[3] >= rt->height && rt->width >= ds->width && rt->height >= ds->height;
    begin(s->render_target[0], s->depth_stencil);
    depth_cleared = 0;
    if (!in_scene) return;
    if (!s->depth_stencil) flags &= 1;
    if (!(flags & 7)) return;
    recording = replay.on && scene_color == s->back_buffer;
    int32_t vx = (int32_t)s->viewport[0], vy = (int32_t)s->viewport[1], vr = vx + (int32_t)s->viewport[2], vb = vy + (int32_t)s->viewport[3];
    if (!count || !rects) clear_rect(vx, vy, vr, vb, flags, color, z, stencil);
    else
        for (uint32_t i = 0; i < count; i++) {
            const int32_t *r = bl_g2h(rects + 16 * i);
            clear_rect(r[0] > vx ? r[0] : vx, r[1] > vy ? r[1] : vy, r[2] < vr ? r[2] : vr, r[3] < vb ? r[3] : vb, flags, color, z, stencil);
        }
    recording = 0;
}

static int is_screen(const struct obj *o) { return o->type == OBJ_SURFACE && o->owner && o->owner->type == OBJ_DEVICE && (o->usage & 1) && !(o->format >= 70 && o->format <= 83); }

void gxm_render_color_fill(struct obj *surf, uint32_t rect, uint32_t color)
{
    if (!ready || !surf) return;
    begin(surf, NULL);
    if (!in_scene) return;
    int32_t r[4] = { 0, 0, (int32_t)surf->width, (int32_t)surf->height };
    if (rect) memcpy(r, bl_g2h(rect), 16);
    recording = replay.on && is_screen(surf);
    clear_rect(r[0], r[1], r[2], r[3], 1, color, 0, 0);
    recording = 0;
}

static const uint32_t smooth[14] = { 0, 3, 3, 0, 0, 2, 2, 0 }, nearest[14] = { 0, 3, 3, 0, 0, 1, 1, 0 };

void gxm_render_stretch(struct obj *src, uint32_t src_rect, struct obj *dst, uint32_t dst_rect, uint32_t filter)
{
    if (!ready || !src || !dst || (src->format >= 70 && src->format <= 83)) return;
    struct obj *o = tex_owner(src);
    struct gtex *t = o->type == OBJ_TEXTURE ? texture_ready(o) : target_of(src);
    if (o == src && src->mem && src->dirty && t->mem && t != &white) {  // a plain surface: its pixels, as the target's rows
        bl_copy_scaled(at(t->mem), t->stride, t->w, t->h, bl_g2h(src->mem), src->pitch, src->width, src->height);
        src->dirty = 0;
    }
    int32_t sr[4] = { 0, 0, (int32_t)src->width, (int32_t)src->height }, dr[4] = { 0, 0, (int32_t)dst->width, (int32_t)dst->height };
    if (src_rect) memcpy(sr, bl_g2h(src_rect), 16);
    if (dst_rect) memcpy(dr, bl_g2h(dst_rect), 16);
    begin(dst, NULL);
    if (!in_scene) return;
    float w = (float)dst->width, h = (float)dst->height, sw = (float)src->width, sh = (float)src->height;
    const float q[4] = { 2 * dr[0] / w - 1, 2 * dr[1] / h - 1, 2 * dr[2] / w - 1, 2 * dr[3] / h - 1 };
    const float uv[4] = { sr[0] / sw, sr[1] / sh, sr[2] / sw, sr[3] / sh };
    plain_state();
    viewport(0, 0, w, h, 0, 1);
    clip(0, 0, (int32_t)scene_w, (int32_t)scene_h);
    bind_texture(0, t, filter != 1 ? smooth : nearest);
    if (dumping()) fprintf(dump.text, "%u copy %p %p\n", frame, (void *)o, (void *)dst);
    if (replay.on && is_screen(dst)) record_quad(REC_BLIT, NULL, 0, 0, 0, 0, q, uv);
    quad(blit_ps, opaque, 0, q, uv, 0, NULL);
}

void gxm_render_read_back(struct obj *rt)
{
    if (!ready || !rt || !rt->mem) return;
    struct gtex *t = target_of(rt);
    if (!t->mem || t == &white) return;
    end_scene();
    sceGxmFinish(ctx);
    bl_copy_scaled(bl_g2h(rt->mem), rt->pitch, rt->width, rt->height, at(t->mem), t->stride, t->w, t->h);
}

// --- frame --------------------------------------------------------------------------------------------------------

// BL_GXM_SHOT=<n>: every n'th frame the shown picture goes to shot.raw in the user directory (960x544 RGBA).
static void shot(void)
{
    static int every = -1;
    if (every < 0) every = getenv("BL_GXM_SHOT") ? atoi(getenv("BL_GXM_SHOT")) : 0;
    if (!every || frame % (uint32_t)every) return;
    sceGxmFinish(ctx);
    char path[256];
    snprintf(path, sizeof path, "%s/shot.raw", plat_user_dir());
    FILE *f = fopen(path, "wb");
    if (!f) return;
    // Some I/O implementations cannot read directly from mapped CDRAM.
    uint8_t rows[SCREEN_W * 4 * 4];
    for (unsigned y = 0; y < SCREEN_H; y += 4) {
        memcpy(rows, (uint8_t *)disp[back].base + y * SCREEN_W * 4, sizeof rows);
        if (fwrite(rows, 1, sizeof rows, f) != sizeof rows) break;
    }
    fclose(f);
}

// Upload each frame's table into its own fenced ring segment. The GPU
// may still be sampling the previous table during a fade or settings change.
static const struct shader *display_program(const uint16_t gamma[3][256], int tone)
{
    if (!gamma || !display_ps->prog || display_ps->samp[0] < 0 || display_ps->samp[1] < 0) return blit_ps;
    static uint16_t last[3][256];
    static uint8_t lut[256][4];
    static int previous = -1, apply;
    if (previous != tone || memcmp(last, gamma, sizeof last)) {
        memcpy(last, gamma, sizeof last);
        apply = bl_display_lut(lut, last, tone);
        previous = tone;
        static int logged;
        if (frame_stats && logged++ < 10)
            plat_log("[display] tone %d, ramp %u/%u/%u, output %u/%u/%u", tone,
                     last[0][32], last[0][128], last[0][255], lut[32][0], lut[128][0], lut[255][0]);
    }
    if (!apply || ring_at + sizeof lut + 256 > SEG) return blit_ps;
    void *p = scratch(sizeof lut);
    SceGxmTexture curve;
    if (!p || sceGxmTextureInitLinear(&curve, p, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, 256, 1, 1) < 0)
        return blit_ps;
    memcpy(p, lut, sizeof lut);
    sceGxmTextureSetUAddrMode(&curve, SCE_GXM_TEXTURE_ADDR_CLAMP);
    sceGxmTextureSetVAddrMode(&curve, SCE_GXM_TEXTURE_ADDR_CLAMP);
    sceGxmTextureSetMinFilter(&curve, SCE_GXM_TEXTURE_FILTER_LINEAR);
    sceGxmTextureSetMagFilter(&curve, SCE_GXM_TEXTURE_FILTER_LINEAR);
    GXM(sceGxmSetFragmentTexture(ctx, (unsigned)display_ps->samp[1], &curve));
    return display_ps;
}

static void paint(struct gtex *t, uint32_t w, uint32_t h, const uint16_t gamma[3][256], int tone, unsigned keys, void *to, SceGxmSyncObject *sync,
                  const SceGxmNotification *done)
{
    SceGxmColorSurface cs;
    GXM(sceGxmColorSurfaceInit(&cs, SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR, SCE_GXM_COLOR_SURFACE_SCALE_NONE,
                               SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, SCREEN_W, SCREEN_H, SCREEN_W, to));
    GXM(sceGxmBeginScene(ctx, 0, render_target(SCREEN_W, SCREEN_H), NULL, NULL, sync, &cs, NULL));
    state_cache.valid = 0;
    bound_textures = bound_streams = 0;
    in_scene = 1, scene_w = physical_w = SCREEN_W, scene_h = physical_h = SCREEN_H;
    scene_sx = scene_sy = 1;
    clear_rect(0, 0, SCREEN_W, SCREEN_H, 1, 0xFF000000u, 0, 0);
    if (t && t->mem) {
        float sx = (float)SCREEN_W / w, sy = (float)SCREEN_H / h, sc = sx < sy ? sx : sy, x = w * sc / SCREEN_W, y = h * sc / SCREEN_H;
        const float q[4] = { -x, -y, x, y }, uv[4] = { 0, 0, 1, 1 };
        const struct shader *ps = display_program(gamma, tone);
        bind_texture(ps == blit_ps ? 0u : (unsigned)ps->samp[0], t, smooth);
        quad(ps, opaque, 1, q, uv, 0, NULL);
    }
    if ((keys & KB_ACTIVE) && ring_at + 480*120*4 + 512 <= SEG) {
        uint32_t *pixels = scratch(480*120*4);
        SceGxmTexture keyboard;
        if (pixels && sceGxmTextureInitLinear(&keyboard, pixels, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, 480, 120, 1) >= 0) {
            kb_draw(pixels, keys);
            sceGxmTextureSetMinFilter(&keyboard, SCE_GXM_TEXTURE_FILTER_POINT);
            sceGxmTextureSetMagFilter(&keyboard, SCE_GXM_TEXTURE_FILTER_POINT);
            GXM(sceGxmSetFragmentTexture(ctx, 0, &keyboard));
            float y = keys & KB_TOP ? -1.0f : 1.0f - 480.0f / SCREEN_H;
            const float q[] = {-1, y, 1, y + 480.0f / SCREEN_H}, uv[] = {0, 0, 1, 1};
            quad(blit_ps, opaque, 1, q, uv, 0, NULL);
        }
    }
    GXM(sceGxmEndScene(ctx, NULL, done));
    in_scene = 0, scene_color = scene_depth = NULL;
    if (sync) sceGxmPadHeartbeat(&cs, sync);
}

static void flip(void)
{
    int old = back ? back - 1 : ndisp - 1;
    GXM(sceGxmDisplayQueueAddEntry(disp[old].sync, disp[back].sync, &disp[back]));
    back = back + 1 == ndisp ? 0 : back + 1;
}

static void warp_draw(float t);

// Shows the kept picture as the camera sees it now.
static void warp_show(uint64_t now)
{
    if (ring_at + 8192 > SEG) return;
    float t = warp.span ? (float)(now - warp.at) / (float)warp.span : 0;
    if (replay.on) {
        t = warp.span ? (float)(now - warp.at + 1000000 / warp.hz) / (float)warp.span : 1;
        if (t > 1 || !SHOWN->ready) t = 1;
        if (replay.drawn) {  // this frame's last picture is on the screen already
            warp.due = now + 1000000 / warp.hz;
            return;
        }
        int keys = atomic_load_explicit(&vita_keyboard, memory_order_relaxed) & KB_ACTIVE;
        if (!keys && SHOWN->ready && replay.color->mem && replay_scene(t)) {
            paint(replay.color, replay.w, replay.h, (const uint16_t (*)[256])replay.gamma, replay.tone, 0, disp[back].base, disp[back].sync, NULL);
            replay.pictures++;
        } else if (!keys && SHOWN->ready && warp.span && t < 1) {
            warp.due = now + 1000;
            return;
        } else warp_draw(0), t = 1;
        replay.drawn = t >= 1;
        replay.cpu += plat_us() - now;
    } else warp_draw(t > 1.25f ? 1.25f : t);
    shot();
    uint64_t queued = plat_us();
    flip();
    warp.sent++;
    warp.queue += plat_us() - queued;
    last_vertex.variant = NULL;
    state_cache.valid = 0;
    if (warp.last && now - warp.last > warp.worst) warp.worst = now - warp.last;
    warp.last = now, warp.due = (warp.due + 1000000 / warp.hz > now ? warp.due : now) + 1000000 / warp.hz;
    warp.shown++;
    uint64_t end = plat_us();
    warp.cost += end - now;
    if (!warp.since) warp.since = now;
    if (end - warp.since >= 2000000) {
        float s = (float)(end - warp.since) / 1e6f;
        plat_log("[warp] eye %.1f %.1f %.1f move %.2f %.2f %.2f near %.3f angle %.4f world %d depth %d held %u walked %.1f", warp.eye[0][0], warp.eye[0][1],
                 warp.eye[0][2], warp.move[0], warp.move[1], warp.move[2], warp.near, warp.angle, warp.has_world, warp.has_depth, warp.held, warp.walked / s);
        if (replay.on) {
            const struct scene_list *l = SHOWN;
            plat_log("[replay] %.1f scenes a second, %.2f ms each; %u draws, %u views, %u moving matched, %u not; %u waits, %u too large, %u KiB scratch", replay.pictures / s,
                     replay.pictures ? replay.cpu / 1000.0 / replay.pictures : 0, l->n, (unsigned)l->views, replay.matched, replay.unmatched, replay.busy, replay.missing, l->need >> 10);
            replay.pictures = replay.matched = replay.unmatched = replay.busy = replay.missing = 0, replay.cpu = 0;
        }
        warp.walked = 0;
        warp.held = 0;
        plat_log("[warp] %.1f pictures a second, %.1f on screen, %.1f of them new; %.1f turned, longest gap %.1f ms, %.2f ms each, %.2f in the queue", warp.shown / s,
                 atomic_exchange(&warp_flips, 0) / s, warp.fresh / s, warp.turned / s, warp.worst / 1000.0, warp.cost / 1000.0 / warp.shown, warp.queue / 1000.0 / warp.shown);
        warp.shown = warp.fresh = warp.turned = 0, warp.worst = warp.cost = warp.queue = 0, warp.since = end;
    }
}

// The render thread has nothing to do, or is between two draws: microseconds until the next picture, 0 without BL_WARP.
unsigned gxm_render_idle(void)
{
    if (!warp.hz || !ready || !warp.usable) return 0;
    uint64_t now = plat_us();
    // A full display queue would stop this thread, and with it the game's own draws: look again a little later.
    if (now >= warp.due && warp.sent - atomic_load_explicit(&warp_done, memory_order_acquire) >= (unsigned)ndisp - 2) {
        warp.held++;
        return 200;
    }
    if (now >= warp.due) {
        struct obj *c = scene_color, *d = scene_depth;
        int was = in_scene;
        end_scene();
        warp_show(now);
        if (was) begin(c, d);
        now = plat_us();
    }
    return warp.due > now ? (unsigned)(warp.due - now) : 1;
}

// Keeps how near the world is, laid out like the kept pictures.
static int depth_copy(struct d3d_state *s, struct obj *bb)
{
    struct obj *o = s->depth_stencil ? s->depth_stencil : s->auto_depth;
    struct gtex *d = o ? gtex_of(o) : NULL, *to = &warp.depth[warp.cur ^ 1];
    if (!d || !d->depth || ring_at + 1024 > SEG) return 0;
    uint32_t dw = o->width, dh = o->height;  // as in begin()
    if (internal.w && dw >= 854 && dh >= 480) {
        if (dw < internal.w) dw = internal.w;
        if (dh < internal.h) dh = internal.h;
    }
    dw = ALIGN(dw, 32), dh = ALIGN(dh, 32);
    struct gtex *c = target_of(bb);
    SceGxmTexture x;
    int rc = sceGxmTextureInitTiled(&x, at(d->depth), SCE_GXM_TEXTURE_FORMAT_X8U24_SD, dw, dh, 1);
    if (rc < 0) { GXM(rc); return 0; }
    sceGxmTextureSetMinFilter(&x, SCE_GXM_TEXTURE_FILTER_POINT), sceGxmTextureSetMagFilter(&x, SCE_GXM_TEXTURE_FILTER_POINT);
    sceGxmTextureSetUAddrMode(&x, SCE_GXM_TEXTURE_ADDR_CLAMP), sceGxmTextureSetVAddrMode(&x, SCE_GXM_TEXTURE_ADDR_CLAMP);
    SceGxmColorSurface cs;
    GXM(sceGxmColorSurfaceInit(&cs, SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR, SCE_GXM_COLOR_SURFACE_SCALE_NONE,
                               SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, WARP_DW, WARP_DH, to->stride / 4, at(to->mem)));
    GXM(sceGxmBeginScene(ctx, 0, render_target(WARP_DW, WARP_DH), NULL, NULL, NULL, &cs, NULL));
    in_scene = 1, scene_w = physical_w = WARP_DW, scene_h = physical_h = WARP_DH, scene_sx = scene_sy = 1;
    clear_rect(0, 0, WARP_DW, WARP_DH, 1, 0, 0, 0);
    float sx = (float)SCREEN_W / bb->width, sy = (float)SCREEN_H / bb->height, sc = sx < sy ? sx : sy;
    float w = bb->width * sc / SCREEN_W, h = bb->height * sc / SCREEN_H;
    const float q[4] = { -w, -h, w, h }, uv[4] = { 0, 0, (float)c->w / dw, (float)c->h / dh };
    GXM(sceGxmSetFragmentTexture(ctx, (unsigned)depth_ps->samp[0], &x));
    quad(depth_ps, opaque, 1, q, uv, 0, NULL);
    GXM(sceGxmEndScene(ctx, NULL, NULL));
    in_scene = 0, scene_color = scene_depth = NULL;
    bound_textures = 0;
    return 1;
}

// The world is finished, the interface comes next (bl_hud.c).
void gxm_render_world_done(struct d3d_state *s)
{
    struct obj *bb = s->back_buffer;
    if (replay.on) scenes[cur_list].flat = 1;
    if (!warp.hz || replay.on || !ready || !bb || warp.has_world == 2) return;
    struct obj *c = scene_color, *d = scene_depth;
    int was = in_scene;
    end_scene();
    need(0);
    paint(target_of(bb), bb->width, bb->height, s->gamma, tone_enabled && frame_scenes > 1, 0, at(warp.world[warp.cur ^ 1].mem), NULL, NULL);
    warp.has_world = 2;  // of the frame being drawn
    warp.has_depth = !warp.flat && depth_copy(s, bb) ? 2 : 0;
    last_vertex.variant = NULL;
    if (was) begin(c, d);
}

// Draws the kept picture with the camera turned `t` of a game frame further.
static void warp_draw(float t)
{
    float h[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
    int turned = warp.has_world && warp.angle > 0 && t > 0 && warp_map(warp.m[0], warp.axis, warp.angle * t, h);
    float e[3] = { 0, 0, 0 }, far2 = warp.move[0] * warp.move[0] + warp.move[1] * warp.move[1] + warp.move[2] * warp.move[2];
    if (warp.has_world && far2 > 1e-3f && t > 0 && warp.near > 0) {
        const float by[3] = { warp.move[0] * t, warp.move[1] * t, warp.move[2] * t };
        warp_shift(warp.m[0], by, e);
        for (int i = 0; i < 3; i++) e[i] /= warp.near;
        turned = 1, warp.walked++;
    }
    struct gtex *full = &warp.full, *world = &warp.world[warp.cur];
    SceGxmColorSurface cs;
    GXM(sceGxmColorSurfaceInit(&cs, SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR, SCE_GXM_COLOR_SURFACE_SCALE_NONE,
                               SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, SCREEN_W, SCREEN_H, SCREEN_W, disp[back].base));
    GXM(sceGxmBeginScene(ctx, 0, render_target(SCREEN_W, SCREEN_H), NULL, NULL, disp[back].sync, &cs, NULL));
    in_scene = 1, scene_w = physical_w = SCREEN_W, scene_h = physical_h = SCREEN_H, scene_sx = scene_sy = 1;
    plain_state();
    viewport(0, 0, SCREEN_W, SCREEN_H, 0, 1);
    clip(0, 0, SCREEN_W, SCREEN_H);
    if (!turned) {
        const float q[4] = { -1, -1, 1, 1 }, uv[4] = { 0, 0, 1, 1 };
        bind_texture(0, full, nearest);
        quad(blit_ps, opaque, 1, q, uv, 0, NULL);
    } else {
        SceGxmVertexAttribute a[3];
        for (int i = 0; i < 3; i++) a[i] = (SceGxmVertexAttribute){ 0, (uint16_t)(16 * i), SCE_GXM_ATTRIBUTE_FORMAT_F32, 4, (uint16_t)warp_vs->attr[i] };
        SceGxmVertexStream st = { 48, SCE_GXM_INDEX_SOURCE_INDEX_16BIT };
        SceGxmVertexProgram *vp = vertex_program(warp_vs, a, 3, &st, 1);
        SceGxmFragmentProgram *fp = fragment_program(warp_ps, warp_vs, opaque, 1);
        float *v = scratch(4 * 48);
        if (vp && fp && v) {
            for (int i = 0; i < 4; i++, v += 12) {
                // The screen's y runs down, clip space's up, and the game's picture has a bar above and below it (fit).
                float x = i & 1 ? 1 : -1, y = i & 2 ? 1 : -1, u = -y / warp.fit;
                v[0] = x, v[1] = y, v[2] = 0, v[3] = 1;
                v[4] = h[0] * x + h[1] * u + h[2], v[5] = -warp.fit * (h[3] * x + h[4] * u + h[5]), v[6] = h[6] * x + h[7] * u + h[8], v[7] = e[0];
                v[8] = (x + 1) / 2, v[9] = (y + 1) / 2, v[10] = -warp.fit * e[1], v[11] = e[2];
            }
            sceGxmSetVertexProgram(ctx, vp), sceGxmSetFragmentProgram(ctx, fp);
            bind_texture((unsigned)warp_ps->samp[0], world, smooth);
            bind_texture((unsigned)warp_ps->samp[1], full, nearest);
            bind_texture((unsigned)warp_ps->samp[2], world, nearest);
            bind_texture((unsigned)warp_ps->samp[3], &warp.depth[warp.cur], nearest);
            sceGxmSetVertexStream(ctx, 0, v - 48);
            GXM(sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, SCE_GXM_INDEX_FORMAT_U16, identity_index, 4));
            warp.turned++;
        }
    }
    GXM(sceGxmEndScene(ctx, NULL, NULL));
    in_scene = 0, scene_color = scene_depth = NULL;
    sceGxmPadHeartbeat(&cs, disp[back].sync);
}

static void warp_dump(const char *name, const void *mem)
{
    char path[96];
    sceGxmFinish(ctx);
    snprintf(path, sizeof path, "ux0:data/vtmb/warp_%lu_%s.raw", (unsigned long)frame, name);
    FILE *f = fopen(path, "wb");
    if (!f) return;
    static uint8_t row[SCREEN_W * 4];  // the emulator cannot write a file straight from memory it guards
    for (int y = 0; y < SCREEN_H; y++) memcpy(row, (const uint8_t *)mem + y * sizeof row, sizeof row), fwrite(row, 1, sizeof row, f);
    fclose(f);
}

// BL_WARP_TEST=<frame>: eight times from there, the old picture, the picture predicted for now, the same with the movement that
// really happened, and (from to_screen) the real frame. compare.py measures them. The emulator needs surface sync.
static int warp_test(void)
{
    static int from = -1;
    if (from < 0) from = getenv("BL_WARP_TEST") ? atoi(getenv("BL_WARP_TEST")) : 0;
    if (!from || (int)frame < from || (int)frame >= from + 8 * 15 || (frame - from) % 15 || !warp.usable || !warp.has_world || ring_at + 8192 > SEG) return 0;
    sceGxmFinish(ctx), sceGxmDisplayQueueFinish();
    warp_dump("old", at(warp.full.mem));
    warp_draw(1), warp_dump("predicted", disp[back].base);
    float m[9], eye[3], axis[3], angle = warp.angle, move[3], near = warp.near;
    int views = warp.views;
    memcpy(axis, warp.axis, sizeof axis), memcpy(move, warp.move, sizeof move);
    if (warp_main_view(m, eye)) {
        if (!warp_turn(warp.m[0], m, warp.axis, &warp.angle)) warp.angle = 0;
        for (int i = 0; i < 3; i++) warp.move[i] = eye[i] - warp.eye[0][i];
        plat_log("[warp] test %lu: turn %.4f, predicted %.4f; move %.2f %.2f %.2f, predicted %.2f %.2f %.2f", (unsigned long)frame, warp.angle, angle,
                 warp.move[0], warp.move[1], warp.move[2], move[0], move[1], move[2]);
        warp_draw(1), warp_dump("known", disp[back].base);
    }
    warp.views = views, warp.angle = angle, warp.near = near;
    memcpy(warp.axis, axis, sizeof axis), memcpy(warp.move, move, sizeof move);
    return 1;
}

// BL_REPLAY_PIXEL=<frame>:<x>:<y>: which draws change that pixel, half way and at the end.
static void replay_pixel(void)
{
    unsigned f, x, y;
    const char *e = getenv("BL_REPLAY_PIXEL");
    if (!e || sscanf(e, "%u:%u:%u", &f, &x, &y) != 3 || f != frame) return;
    const struct scene_list *l = SHOWN;
    for (int half = 0; half < 2; half++) {
        uint32_t was = 0;
        for (uint32_t i = 0; i <= l->n; i++) {
            uint32_t is;
            replay_limit = i;
            uint32_t ring_was = ring_at;
            replay_wait();
            if (!replay_scene(half ? 0.5f : 1)) continue;
            replay_wait(), sceGxmFinish(ctx), ring_at = ring_was;
            memcpy(&is, (const uint8_t *)at(replay.color->mem) + y * replay.color->stride + x * 4, 4);
            if (i && is != was) {
                const struct rec *r = &l->r[i - 1];
                if (r->kind != REC_DRAW) plat_log("[pixel] %s %u: %08x clear or copy", half ? "half" : "end", i - 1, (unsigned)is);
                else plat_log("[pixel] %s %u: %08x vs %llx ps %llx verts %u view %d moves %d match %d; z %u write %u func %u bias %g %g range %g %g", half ? "half" : "end", i - 1, (unsigned)is, (unsigned long long)r->p->vs,
                              (unsigned long long)r->p->ps, r->verts, r->view, r->moves, (int)r->match, r->rs[0], r->rs[1], r->rs[3], u2f(r->rs[13]), u2f(r->rs[14]), u2f(r->viewport[4]), u2f(r->viewport[5]));
            }
            was = is;
        }
    }
    replay_limit = ~0u;
}

// BL_WARP_TEST: the constants made for moment 1 must be the game's own.
static void replay_check(void)
{
    const struct scene_list *l = SHOWN, *b = BEFORE;
    replay_wait();
    unsigned bad = 0, all = 0;
    uint64_t seen_by[1] = { 0 }, listed[64]; unsigned nl = 0;
    for (uint32_t i = 0; i < l->n; i++) {  // what is not moved with the camera, and why
        const struct rec *r = &l->r[i];
        if (r->kind != REC_DRAW || r->view >= 0) continue;
        unsigned k = 0;
        while (k < nl && listed[k] != r->p->vs) k++;
        if (k < nl || nl == 64) continue;
        listed[nl++] = r->p->vs;
        const float *c = (const float *)r->vu + r->p->v->c.offset;
        plat_log("[replay] still: draw %u of %u vs %llx verts %u nvc %d native %d ints %d bools %d rows %u: %g %g %g %g", i, l->n, (unsigned long long)r->p->vs, r->verts, r->p->nvc,
                 r->p->v->c.native, r->p->v->ci.p != NULL, r->p->v->cb.p != NULL, r->p->vertex.count, c[0], c[1], c[2], c[3]);
    }
    for (uint32_t i = 0; i < l->n; i++) {
        const struct rec *r = &l->r[i];
        if (r->kind != REC_DRAW || r->view < 0) continue;
        struct view v = l->view[r->view];
        slot_at = replay.mem, slot_used = 0, all++;
        const uint32_t *n = moved_constants(l, b, r, v.c, v.eye, 1);
        const struct shader *vs = r->p->v;
        for (uint32_t j = 0; n && j < vs->ubuf / 4; j++) {
            float x = u2f(n[j]), y = u2f(r->vu[j]), e = fabsf(x - y);
            uint32_t row = (j - vs->c.offset) / 4, src = r->p->vertex.count && row < r->p->vertex.count ? r->p->vertex.source[row] : row;
            if (e <= 0.02f + 1e-3f * fabsf(y) || n[j] == r->vu[j] || src >= r->nc || j < vs->c.offset) continue;
            if (bad < 64 && seen_by[i & 0] == r->p->vs) break;
            seen_by[0] = r->p->vs;
            if (bad++ < 12) plat_log("[replay] draw %u vs %llx verts %u view %d moves %d: c%u.%u %g, made %g", i, (unsigned long long)r->p->vs, r->verts, r->view, r->moves, src, (j - vs->c.offset) % 4, y, x);
            break;
        }
    }
    plat_log("[replay] %u of %u draws with other constants", bad, all);
    for (int i = 0; i < l->views; i++) {
        const struct view *v = &l->view[i];
        unsigned n = 0, ff = 0;
        for (uint32_t j = 0; j < l->n; j++) n += l->r[j].view == i, ff += l->r[j].view == i && l->r[j].moves == 4;
        plat_log("[replay] view %d: %u draws (%u without a program), pair %d cut %d, near %.3f lens %.3f %.3f, turn %.4f, move %.2f %.2f %.2f, eye %.1f %.1f %.1f", i, n, ff, v->pair, v->cut, v->near, v->sx, v->sy,
                 v->angle, v->move[0], v->move[1], v->move[2], v->eye[0], v->eye[1], v->eye[2]);
    }
}

// Memory for the repeated scene, like the game's own picture.
static void replay_target(const struct gtex *like, uint32_t w, uint32_t h)
{
    struct gtex *c = replay.color;
    replay_wait();
    if (c->mem) gpu_free(c->mem), gpu_free(replay.depth);
    c->rt = c->levels = c->uploaded = c->valid = 1, c->sampler_key = 0;
    c->w = like->w, c->h = like->h, c->stride = like->stride, replay.w = w, replay.h = h;
    c->mem = gpu_alloc(c->stride * ALIGN(c->h, 32)), replay.depth = c->mem ? gpu_alloc(ALIGN(c->w, 32) * ALIGN(c->h, 32) * 4) : NULL;
    if (!replay.depth) {
        if (c->mem) gpu_free(c->mem);
        c->mem = NULL;
        plat_log("[replay] no memory");
        return;
    }
    memset(at(c->mem), 0, c->mem->size);
    GXM(sceGxmTextureInitLinearStrided(&c->t, at(c->mem), SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ARGB, c->w, c->h, c->stride));
    plat_log("[replay] the scene is drawn again at %ux%u", c->w, c->h);
}

static void to_screen(struct gtex *t, uint32_t w, uint32_t h, const uint16_t gamma[3][256])
{
    end_scene();
    // Avoid a ring flush inside the display scene, which has no D3D
    // object to resume. Include the optional native-screen keyboard.
    unsigned keys = atomic_load_explicit(&vita_keyboard, memory_order_relaxed);
    need((keys & KB_ACTIVE) ? 480*120*4 : 0);
    int tone = tone_enabled && frame_scenes > 1;
    frame_scenes = 0;
    SceGxmNotification done = { fence, frame };
    if (!warp.hz) {
        paint(t, w, h, gamma, tone, keys, disp[back].base, disp[back].sync, &done);
        shot();
        flip();
    } else {
        int test = replay.on ? 0 : warp_test();
        static int from = -1;
        if (from < 0) from = getenv("BL_WARP_TEST") ? atoi(getenv("BL_WARP_TEST")) : 0;
        if (replay.on && from && (int)frame >= from && (int)frame < from + 8 * 15 && !((frame - from) % 15)) test = 2, warp_dump("old", at(warp.full.mem));
        if (replay.on) {
            if (w != replay.w || h != replay.h || !gamma) scenes[cur_list].bad = 1;
            if (gamma) memcpy(replay.gamma, gamma, sizeof replay.gamma);
            if (t && t != &white && t->mem && gamma && (!replay.color->mem || replay.color->w != t->w || replay.color->h != t->h)) replay_target(t, w, h);
            replay.tone = tone;
            scene_finish(frame);
        }
        warp.cur ^= 1;
        paint(t, w, h, gamma, tone, keys, at(warp.full.mem), NULL, &done);
        if (test) warp_dump("real", at(warp.full.mem));
        if (test == 2 && SHOWN->ready) {
            replay_check(), replay_pixel();
            // At 0 and 1 the scene drawn again must be the two frames themselves.
            for (int i = 0; i < 3; i++) {
                replay_wait();
                if (!replay_scene(i * 0.5f)) continue;
                paint(replay.color, w, h, gamma, tone, 0, disp[back].base, disp[back].sync, NULL);
                warp_dump(i == 0 ? "replay0" : i == 1 ? "replayh" : "replay1", disp[back].base);
            }
        }
        uint64_t now = plat_us();
        uint64_t last = warp.at ? now - warp.at : 0;  // frames vary: half of it from the ones before, unless the pace has changed
        warp.span = replay.on && warp.span && last < warp.span * 2 && last > warp.span / 2 ? (warp.span + last) / 2 : last, warp.at = now;
        memcpy(warp.m[1], warp.m[0], sizeof warp.m[0]), warp.seen[1] = warp.seen[0];
        memcpy(warp.eye[1], warp.eye[0], sizeof warp.eye[0]);
        warp.seen[0] = warp_main_view(warp.m[0], warp.eye[0]);
        warp.fit = (float)h * ((float)SCREEN_W / w < (float)SCREEN_H / h ? (float)SCREEN_W / w : (float)SCREEN_H / h) / SCREEN_H;
        warp.has_world = warp.has_world == 2 && warp.seen[0];
        if (!warp.has_world || !warp.seen[1] || !warp_turn(warp.m[1], warp.m[0], warp.axis, &warp.angle)) warp.angle = 0;
        float far2 = 0;
        for (int i = 0; i < 3; i++) warp.move[i] = warp.eye[0][i] - warp.eye[1][i], far2 += warp.move[i] * warp.move[i];
        if (!warp.has_world || !warp.seen[1] || warp.has_depth != 2 || !(far2 < 80 * 80)) memset(warp.move, 0, sizeof warp.move);  // a teleport
        warp.has_depth = warp.has_depth == 2;
        warp.usable = 1, warp.fresh++;
        warp.due = now;  // next thing gxm_render_idle does
    }
    if (dumping()) fflush(dump.text), fflush(dump.bin);
    frame++;
    if (frame == 4 || frame == 60 || frame == 240 || frame == 600)
        plat_log("[startup] submitted frame %lu", (unsigned long)frame);
    if (++segment == segments) segment = 0;
    // The first slots have no previous user. Frame numbering starts at 3.
    static unsigned primed;
    if (primed < segments) ++primed;
    if (primed == segments && (int32_t)(*fence - (frame - segments + replay.on)) < 0) {
        uint64_t start = bench ? plat_us() : 0;
        sceGxmFinish(ctx);
        if (bench) fence_us += plat_us() - start, fence_waits++;
    }
    if (mesh_jobs >= 120) {
        if (frame_stats) plat_log("[mesh] %u draws, %u KiB on helpers, %.2f ms total join, threshold %u KiB",
                                  mesh_jobs, mesh_bytes >> 10, mesh_wait / 1000.0, mesh_min >> 10);
        // Back off when scheduling costs more than copying at 512 MiB/s.
        if (mesh_wait > mesh_bytes / 537u && mesh_min < SEG) mesh_min *= 2;
        mesh_wait = mesh_bytes = mesh_jobs = 0;
    }
    last_vertex.variant = NULL;
    ring_at = 0;
    take_out_trash();
}

void gxm_render_present(struct d3d_state *s)
{
    if (!ready) return;
    bl_cache_present();
    // A few load milestones even with the expensive frame profiler off.
    // Count from the map switch, independent of how long the main menu ran.
    static uint32_t epoch, previous_draws, load_frames;
    uint32_t map = bl_cache_map_epoch(), draws = ndraws - previous_draws;
    if (map != epoch) epoch = map, load_frames = 0;
    if (map && load_frames < 240) {
        ++load_frames;
        if (load_frames == 1 || !(load_frames % 30) || draws >= 64)
            plat_log("[load] frame %u at %u ms, %u draws, %u KiB textures, %u KiB buffers",
                     load_frames, (unsigned)plat_ms(), draws, (unsigned)(tex_bytes >> 10), buf_bytes >> 10);
        if (draws >= 64) load_frames = 240;
    }
    previous_draws = ndraws;
    struct obj *bb = s->back_buffer;
    uint64_t t0 = frame_stats ? plat_us() : 0;
    static uint64_t swap_us, last;
    to_screen(bb ? target_of(bb) : NULL, bb ? bb->width : 1, bb ? bb->height : 1, s->gamma);
    uint64_t now = frame_stats ? plat_us() : 0;
    if (frame_stats) bl_frame_sample("gxm", now);
    swap_us += now - t0;
    if (bench) {
        gxm_bench_sample((unsigned)frames + 1, now, draw_us, draws, triangles, now - t0);
        triangles = 0;
    }
    if (frame_stats && ++frames % 60 == 0) {
        double ms = last ? (now - last) / 60000.0 : 0;
        last = now;
        plat_log("[gxm] frame %lu: %.1f ms/frame (%.1f fps), %.0f draws, %.1f scenes; draw %.1f ms, present %.1f ms; %u + %u KiB used: textures %u, buffers %u (%u), targets %u, waiting %u; "
                 "%lu uploads, %d shaders (%d compiled now)", frames, ms, ms > 0 ? 1000.0 / ms : 0.0, ndraws / 60.0, nscenes / 60.0, draw_us / 60000.0,
                 swap_us / 60000.0, pool_used[0] >> 10, (pool_used[1] + pool_used[2]) >> 10, (unsigned)(tex_bytes >> 10), buf_bytes >> 10, nbufs, rt_bytes >> 10, ntrash, uploads, nshaders, ncompiled);
        plat_log("[scratch] %u flushes, %u KiB peak, %u KiB uniforms/frame, %u bindings reused",
                 flushes, peak_ring >> 10, (unsigned)(uniform_bytes / (60 * 1024)), reused_bindings);
        if (bench) {
            if (max_draw.us) {
                plat_log("[drawmax] frame %u us %llu type %u count %u vs %llu ps %llu",
                         max_draw.frame, (unsigned long long)max_draw.us, max_draw.type, max_draw.count,
                         (unsigned long long)max_draw.vs, (unsigned long long)max_draw.ps);
                max_draw.us = 0;
            }
            plat_log("[shader] %u specialized, %u eligible", specialized_draws, eligible_draws);
            specialized_draws = eligible_draws = 0;
            plat_log("[uniform] reused %u buffers, saved %u KiB", saved_draws, saved_uniforms >> 10);
            saved_uniforms = saved_draws = 0;
            if (direct_uniforms) plat_log("[uniform] avoided %u staging bytes", staging_saved);
            staging_saved = 0;
            plat_log("[sync] overflow %llu us, segment %u waits %llu us",
                     (unsigned long long)overflow_us, fence_waits, (unsigned long long)fence_us);
            overflow_us = fence_us = fence_waits = 0;
        }
        flushes = peak_ring = reused_bindings = 0;
        uniform_bytes = 0;
        plat_log("[reuse] %u index ranges, %u program pairs in %u draws", reused_indices, reused_programs, ndraws);
        if (frames % 600 == 0) {
            if (stored) plat_log("[geometry] %u evicted, %u restored, %u KiB backed", stored, restored, geometry.live >> 10);
            plat_log("[texture] native/total mip uploads: world %u/%u, model %u/%u, face %u/%u, UI %u/%u, beam %u/%u, cast %u/%u, doors %u/%u, surfaces %u/%u, props %u/%u; live %u KiB",
                     original[0], allocated[0], original[1], allocated[1], original[2], allocated[2],
                     original[3], allocated[3], original[4], allocated[4], original[5], allocated[5],
                     original[6], allocated[6], original[7], allocated[7],
                     original[8], allocated[8], mips.live >> 10);
            SceKernelFreeMemorySizeInfo fm = { .size = sizeof fm };
            if (sceKernelGetFreeMemorySize(&fm) >= 0)
                plat_log("[mem] newlib used %u KiB, kernel free user %u KiB, CDRAM %u KiB, phycont %u KiB",
                         (unsigned)(mallinfo().uordblks >> 10), (unsigned)(fm.size_user >> 10),
                         (unsigned)(fm.size_cdram >> 10), (unsigned)(fm.size_phycont >> 10));
        }
        reused_indices = reused_programs = 0;
        previous_draws = ndraws = nscenes = 0, draw_us = swap_us = 0, uploads = 0;
    }
    if (!d3d_render_threaded) pin_frame(hwnd);
}

void gxm_render_present_pixels(const void *pixels, uint32_t w, uint32_t h, int bottom_up, const int32_t src_rect[4],
                               const int32_t dst_rect[4])
{
    (void)src_rect, (void)dst_rect;
    if (!ready || !pixels || !w || !h) return;
    struct gtex t;
    memset(&t, 0, sizeof t);
    t.w = w, t.h = h, t.rt = 1, t.stride = ALIGN(w, 8) * 4;
    if (!(t.mem = gpu_alloc(t.stride * h))) return;
    for (uint32_t y = 0; y < h; y++)
        memcpy((uint8_t *)at(t.mem) + y * t.stride, (const uint8_t *)pixels + (size_t)(bottom_up ? h - 1 - y : y) * w * 4, w * 4);
    GXM(sceGxmTextureInitLinearStrided(&t.t, at(t.mem), SCE_GXM_TEXTURE_FORMAT_X8U8U8U8_1RGB, w, h, t.stride));
    to_screen(&t, w, h, NULL);
    gpu_free(t.mem);
    if (!d3d_render_threaded) pin_frame(hwnd);
}

void gxm_image_changed(struct obj *s)
{
    if (!s) return;
    s->dirty = 1;
    struct obj *o = tex_owner(s);
    if (!ready || o == s || (o->usage & 1) || !(o->pool == 1 || (o->pool == 0 && !(o->usage & 0x200)))) return;
    if (s->keep_mem && o->gpu && ((struct gtex *)o->gpu)->uploaded) return;
    texture_ready(o);
}

void gxm_buffer_changed(struct obj *b)
{
    if (!ready || !b || !b->mem || (b->usage & 0x200) || b->pool == 2) return;
    struct gbuf *g = b->gpu;
    const uint8_t *src = bl_g2h(b->mem);
    if (!g) {
        struct blk *m = gpu_alloc_in(b->size, 1);
        if (!m) return;  // stays in guest memory: copied for each draw
        g = b->gpu = calloc(1, sizeof *g);
        g->size = b->size;
        g->mem = m, buf_bytes += b->size, nbufs++;
        touch_buffer(g);
        memcpy(at(m), src, b->size);
    } else {
        if (!ensure_buffer(g)) bl_fatal("cannot update static geometry");
        buffer_discard(&geometry, &g->slot);
        if ((int32_t)(*fence - g->seen) < 0 || (g->seen && scene_repeats(g->seen))) {
            struct blk *m = gpu_alloc_in(b->size, 1);
            if (m) memcpy(at(m), at(g->mem), b->size), gpu_free(g->mem), g->mem = m;
        }
        memcpy((uint8_t *)at(g->mem) + b->lock_off, src + b->lock_off, b->lock_len);
    }
    extern uint64_t d3d_buffer_bytes;
    bl_guest_free(b->mem);
    b->mem = 0, d3d_buffer_bytes -= b->size;
}

void gxm_render_free(struct obj *o)
{
    if (!o->gpu) return;
    if (o == scene_color || o == scene_depth || (scene_color && tex_owner(scene_color) == o)) end_scene();
    if (o->type == OBJ_VERTEXBUFFER || o->type == OBJ_INDEXBUFFER) {
        struct gbuf *g = o->gpu;
        unlist_buffer(g);
        buffer_discard(&geometry, &g->slot);
        if (g->mem) buf_bytes -= o->size;
        gpu_release(g->mem, g->seen);
        nbufs--;
    } else if (o->type == OBJ_SURFACE || o->type == OBJ_TEXTURE || o->type == OBJ_CUBETEXTURE || o->type == OBJ_VOLUMETEXTURE) {
        struct gtex *t = o->gpu;
        if (t->mem && !t->rt) {
            tex_bytes -= t->mem->size;
            if (t->levels > 1) {
                mip_resize(&mips, t->map_epoch, o->detail, t->mem->size, 0);
            }
        }
        if (t->rt && t->mem) rt_bytes -= t->mem->size;
        if (t->depth) rt_bytes -= t->depth->size;
        if (t->rt || o->type == OBJ_SURFACE) gpu_free(t->mem);
        else gpu_release(t->mem, t->seen);
        gpu_free(t->depth);
    } else {
        return;
    }
    free(o->gpu);
    o->gpu = NULL;
}
void gxm_render_shader_created(struct obj *shader) { (void)shader; }
void gxm_render_forget(struct obj *o) { (void)o; }
#endif
