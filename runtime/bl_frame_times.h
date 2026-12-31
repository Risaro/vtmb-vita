// Intervals between presents, in microseconds. The PC stand samples the
// game thread after warmup. GXM samples the render thread with stats enabled.
#pragma once
#include <stdlib.h>
#include "plat/plat.h"

enum { BL_FRAME_WINDOW = 240 };

static inline int bl_time_order(const void *a, const void *b)
{
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return (x > y) - (x < y);
}

static inline void bl_frame_sample(const char *source, uint64_t now)
{
    static uint64_t previous, samples[BL_FRAME_WINDOW], sum;
    static unsigned n, slow;
    static int started;
    if (started && now >= previous) {
        uint64_t us = now - previous;
        samples[n++] = us;
        sum += us;
        slow += us > 1000000 / 60;
        if (n == BL_FRAME_WINDOW) {
            qsort(samples, n, sizeof samples[0], bl_time_order);
            plat_log("[budget] %s %u frames, %.1f fps, p95 %.2f ms, p99 %.2f ms, max %.2f ms, over 16.67 ms %u/%u",
                     source, n, sum ? 1000000.0 * n / sum : 0.0, samples[(95 * n + 99) / 100 - 1] / 1000.0,
                     samples[(99 * n + 99) / 100 - 1] / 1000.0, samples[n - 1] / 1000.0, slow, n);
            sum = n = slow = 0;
        }
    }
    started = 1;
    previous = now;
}
