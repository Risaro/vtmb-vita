#include "d3d9_pack.h"
#include "plat.h"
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
                uint32_t dx = 0;
                for (uint32_t i = 0; i < m; i++, p += bytes) {
                    uint8_t *out = j->dst + (offset + dx) * bytes;
                    if (bytes == 8) memcpy(out, p, 8);
                    else memcpy(out, p, 16);
                    dx = (dx - mask) & mask;
                }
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
// One producer (the GXM thread). Helpers sleep between uploads. They never
// call graphics APIs or access the game's mutable D3D objects.
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t start = PTHREAD_COND_INITIALIZER, done = PTHREAD_COND_INITIALIZER;
static unsigned workers, generation, pending;
static const struct pack_job *current;
static struct helper { unsigned core, index; } helpers[2];

static void *pack_worker(void *arg)
{
    const struct helper *h = arg;
    plat_vita_pin("texture", h->core);
    unsigned last = 0;
    pthread_mutex_lock(&lock);
    for (;;) {
        while (generation == last) pthread_cond_wait(&start, &lock);
        last = generation;
        const struct pack_job *j = current;
        uint32_t begin = h->index * j->height / (workers + 1);
        uint32_t end = (h->index + 1) * j->height / (workers + 1);
        pthread_mutex_unlock(&lock);
        rows(j, begin, end);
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
    if (workers || !plat_gameos_active || !(enabled ? atoi(enabled) : plat_gameos_fast)) return workers;
    pthread_attr_t attr;
    if (pthread_attr_init(&attr)) return 0;
    pthread_attr_setstacksize(&attr, 128u << 10);
    for (unsigned core = 2; core <= 8; core <<= 2) {
        if (!(plat_gameos_cpus & core)) continue;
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
    if (workers && j->height >= 12 && (uint64_t)j->width * j->height * bytes >= (128u << 10)) {
        pthread_mutex_lock(&lock);
        current = j;
        pending = workers;
        generation++;
        pthread_cond_broadcast(&start);
        pthread_mutex_unlock(&lock);
        rows(j, workers * j->height / (workers + 1), j->height);
        pthread_mutex_lock(&lock);
        while (pending) pthread_cond_wait(&done, &lock);
        current = NULL;
        pthread_mutex_unlock(&lock);
        return;
    }
#endif
    rows(j, 0, j->height);
}
