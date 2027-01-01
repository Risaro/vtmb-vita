#pragma once
#include <stdint.h>
#include <stdio.h>
#include "plat.h"

// Render-thread only. Batch writes to avoid flushing log.txt every present.
// Frame 1 has no predecessor and is recorded with interval zero.
static inline void gxm_bench_sample(unsigned frame_no, uint64_t now, uint64_t draw_sum,
                                    unsigned draws, unsigned triangles, uint64_t swap)
{
    static uint64_t last, previous_draw;
    static char rows[1920];
    static size_t used;
    uint64_t dt = last ? now - last : 0;
    int n = snprintf(rows + used, sizeof rows - used, " %llu,%llu,%u,%u,%llu",
                     (unsigned long long)dt, (unsigned long long)(draw_sum - previous_draw),
                     draws, triangles, (unsigned long long)swap);
    if (n > 0 && (size_t)n < sizeof rows - used) used += (size_t)n;
    else { plat_log("[bench] overflow %u", frame_no); used = 0; }
    last = now;
    previous_draw = frame_no % 60 ? draw_sum : 0;
    if (frame_no % 30 == 0) {
        plat_log("[bench] %u%s", frame_no, rows);
        used = 0;
    }
}
