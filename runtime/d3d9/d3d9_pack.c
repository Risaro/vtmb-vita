#include "d3d9_pack.h"
#include "bl_bulk.h"
#include "plat.h"
#ifdef __ARM_NEON
#include <arm_neon.h>
#endif
#include <stdlib.h>
#include <string.h>
#ifdef BL_GAMEOS
#include <pthread.h>
#endif

static uint32_t spread(uint32_t v)
{
    v = (v | v << 8) & 0x00FF00FF, v = (v | v << 4) & 0x0F0F0F0F, v = (v | v << 2) & 0x33333333;
    return (v | v << 1) & 0x55555555;
}

// Advance in bytes so the inner loop never multiplies a Morton index.
// The two callers specialize the block size. Neither buffer needs vector alignment.
static inline void pack_blocks(uint8_t *dst, const uint8_t *src, uint32_t count,
                               uint32_t mask, uint32_t bytes)
{
    mask *= bytes;
    for (uint32_t dx = 0, i = 0; i < count; i++, src += bytes) {
#ifdef __ARM_NEON
        if (bytes == 8) vst1_u8(dst + dx, vld1_u8(src));
        else vst1q_u8(dst + dx, vld1q_u8(src));
#else
        memcpy(dst + dx, src, bytes);
#endif
        dx = (dx - mask) & mask;
    }
}

static void rows(const struct pack_job *j, uint32_t begin, uint32_t end)
{
    uint32_t w = j->width;
    if (j->format == PACK_DXT8 || j->format == PACK_DXT16) {
        // Powers of two, Morton order inside squares with y in the low bit.
        // Stepping x advances the odd bits only, then moves to the next square.
        uint32_t m = w < j->height ? w : j->height;
        uint32_t bytes = j->format == PACK_DXT8 ? 8 : 16;
        uint32_t mask = spread(m - 1) << 1;
        const uint8_t *p = j->src + begin * w * bytes;
        for (uint32_t y = begin; y < end; y++) {
            uint32_t offset = (y & ~(m - 1)) * m + spread(y & (m - 1));
            for (uint32_t x = 0; x < w; x += m, offset += m * m) {
                uint8_t *dst = j->dst + offset * bytes;
                if (bytes == 8) pack_blocks(dst, p, m, mask, 8);
                else pack_blocks(dst, p, m, mask, 16);
                p += m * bytes;
            }
        }
        return;
    }
    for (uint32_t y = begin; y < end; y++) {
        const uint8_t *p = j->src + y * j->pitch;
        uint16_t *out = (uint16_t *)(j->dst + y * j->stride);
        if (j->format == PACK_BGRA4444) {
            for (uint32_t x = 0; x < w; x++, p += 4)
                out[x] = (uint16_t)((p[3] * 15 + 127) / 255 << 12 | (p[2] * 15 + 127) / 255 << 8 |
                                    (p[1] * 15 + 127) / 255 << 4 | (p[0] * 15 + 127) / 255);
        } else {
            uint32_t n = j->format == PACK_BGR565 ? 3 : 4;
            for (uint32_t x = 0; x < w; x++, p += n)
                out[x] = (uint16_t)((p[2] >> 3) << 11 | (p[1] >> 2) << 5 | p[0] >> 3);
        }
    }
}

#ifdef BL_GAMEOS
// Producers never wait for another job to make room. The worker slot is
// reserved until the owning producer joins, including its own part of the task.
// No worker calls guest code or graphics APIs.
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
// Each helper owns its wakeup. A fast helper returning to wait cannot
// consume a signal still intended for the other core.
static pthread_cond_t start[2] = {PTHREAD_COND_INITIALIZER, PTHREAD_COND_INITIALIZER};
static pthread_cond_t done = PTHREAD_COND_INITIALIZER;
static unsigned workers, generation, pending;
static const struct pack_job *current;
static const struct mesh_copy *mesh;
static int mesh_enabled, textures_enabled, bulk_enabled;
#ifdef BL_VITA
static unsigned parallel_jobs;
#endif
static bl_part_fn task;
static void *context;

static int reserve(void)
{
    pthread_mutex_lock(&lock);
    if (!current && !mesh && !task) return 1;
    pthread_mutex_unlock(&lock);
    return 0;
}

static void launch(void)
{
    pending = workers;
    generation++;
    for (unsigned i = 0; i < workers; ++i) pthread_cond_signal(&start[i]);
    pthread_mutex_unlock(&lock);
}

static void join_job(void)
{
    pthread_mutex_lock(&lock);
    while (pending) pthread_cond_wait(&done, &lock);
    current = NULL;
    mesh = NULL;
    task = NULL;
    context = NULL;
    pthread_mutex_unlock(&lock);
}

static struct helper { unsigned core, index; } helpers[2];

static void *pack_worker(void *arg)
{
    const struct helper *h = arg;
    plat_vita_pin("bulk", h->core);
    unsigned last = 0;
    pthread_mutex_lock(&lock);
    for (;;) {
        while (generation == last) pthread_cond_wait(&start[h->index], &lock);
        last = generation;
        const struct pack_job *j = current;
        const struct mesh_copy *m = mesh;
        bl_part_fn fn = task;
        void *ctx = context;
        unsigned index = h->index, count = workers;
        pthread_mutex_unlock(&lock);
        if (fn) {
            fn(ctx, index, count + 1);
        } else if (m) {
            // Split on cache lines and leave any partial line to the last worker.
            uint32_t part = (m->bytes / count) & ~63u;
            uint32_t off = index * part;
            memcpy(m->dst + off, m->src + off, index + 1 == count ? m->bytes - off : part);
        } else {
            rows(j, index * j->height / (count + 1), (index + 1) * j->height / (count + 1));
        }
        pthread_mutex_lock(&lock);
        if (--pending == 0) pthread_cond_signal(&done);
    }
    return NULL;
}
#endif

unsigned d3d_pack_init(void)
{
#ifdef BL_GAMEOS
    const char *enabled = getenv("BL_TEX_WORKERS");
    if (workers) return workers;
    const char *opt = getenv("BL_MESH_WORKERS");
    textures_enabled = plat_gameos_active && (enabled ? atoi(enabled) : plat_gameos_fast);
    mesh_enabled = opt && atoi(opt);
    const char *bulk = getenv("BL_BULK_WORKERS");
    bulk_enabled = bulk ? atoi(bulk) : textures_enabled;
    if (!textures_enabled && !mesh_enabled && !bulk_enabled) return 0;
    unsigned allowed = plat_gameos_active ? plat_gameos_cpus : 2u;
    pthread_attr_t attr;
    if (pthread_attr_init(&attr)) return 0;
    pthread_attr_setstacksize(&attr, 128u << 10);
    for (unsigned core = 2; core <= 8; core <<= 2) {
        if (!(allowed & core)) continue;
        helpers[workers] = (struct helper){ core, workers };
        pthread_t thread;
        if (!pthread_create(&thread, &attr, pack_worker, &helpers[workers])) {
            pthread_detach(thread);
            workers++;
        }
    }
    pthread_attr_destroy(&attr);
    return workers;
#else
    return 0;
#endif
}

void d3d_pack(const struct pack_job *j)
{
#ifdef BL_GAMEOS
    // Do small mips inline. Each worker gets at least a few dozen KiB.
    uint32_t bytes = j->format == PACK_DXT8 ? 8 : j->format == PACK_DXT16 ? 16 : 2;
    if (workers && textures_enabled && j->height >= 12 && (uint64_t)j->width * j->height * bytes >= (128u << 10) && reserve()) {
        current = j;
        launch();
        rows(j, workers * j->height / (workers + 1), j->height);
        join_job();
        return;
    }
#endif
    rows(j, 0, j->height);
}

int d3d_mesh_begin(const struct mesh_copy *job)
{
#ifdef BL_GAMEOS
    if (!workers || !mesh_enabled || job->bytes < (16u << 10) || !reserve()) return 0;
    mesh = job;
    launch();
    return 1;
#else
    (void)job;
    return 0;
#endif
}

void d3d_mesh_join(void)
{
#ifdef BL_GAMEOS
    if (mesh) join_job();
#endif
}

#ifdef BL_GAMEOS
unsigned bl_parallel_parts(bl_part_fn fn, void *arg)
{
    if (!bulk_enabled || !workers || !reserve()) return 0;
#ifdef BL_VITA
    unsigned jobs = ++parallel_jobs;
#endif
    task = fn;
    context = arg;
    launch();
    fn(arg, workers, workers + 1);
    join_job();
#ifdef BL_VITA
    if (jobs == 1 || jobs == 100 || jobs == 1000)
        plat_log("[bulk] %u parallel jobs across %u CPUs", jobs, workers + 1);
#endif
    return workers + 1;
}

struct bulk_op { uint8_t *dst; const uint8_t *src; uint32_t bytes, fill; };
static void bulk_part(void *opaque, unsigned index, unsigned parts)
{
    const struct bulk_op *op = opaque;
    uint32_t span = (op->bytes / parts) & ~63u;
    uint32_t begin = index * span, n = index + 1 == parts ? op->bytes - begin : span;
    uint8_t *d = op->dst + begin;
    if (op->src) memcpy(d, op->src + begin, n);
    else if (!op->fill) memset(d, 0, n);
    else for (uint32_t i = 0; i < n; i += 4) memcpy(d + i, &op->fill, 4);
}

int bl_bulk_split(void *dst, const void *src, uint32_t bytes, uint32_t fill)
{
    if (bytes < (128u << 10) || (!src && (bytes & 3))) return 0;
    struct bulk_op op = {dst, src, bytes, fill};
    return bl_parallel_parts(bulk_part, &op) != 0;
}
#endif
