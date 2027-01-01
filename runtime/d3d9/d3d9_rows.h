#pragma once
#include "bl_bulk.h"
#include "d3d9_dxt.h"
#include "d3d9_render_common.h"

struct image_rows {
    uint8_t *dst;
    const uint8_t *src;
    uint32_t w, h, stride, pitch, format, bpp;
    int kind, convert;
    unsigned transparent[3];  // caller and at most two helpers
};

static inline void image_copy_rows(void *ptr, unsigned i, unsigned n)
{
    const struct image_rows *j = ptr;
    if (j->kind) {
        uint32_t blocks = (j->h + 3) / 4;
        uint32_t first = blocks * i / n, end = blocks * (i + 1) / n;
        if (first == end) return;
        size_t pitch = ((j->w + 3) / 4) * (j->kind == 1 ? 8u : 16u);
        uint32_t bottom = end == blocks ? j->h : end * 4;
        d3d_dxt_rows(j->src + first * pitch, j->dst + first * 4 * j->stride,
                     j->w, bottom - first * 4, j->kind, j->stride);
        return;
    }
    for (uint32_t y = j->h * i / n; y < j->h * (i + 1) / n; y++) {
        const uint8_t *src = j->src + y * j->pitch;
        uint8_t *dst = j->dst + y * j->stride;
        if (j->convert) d3d_convert_row(j->format, src, dst, j->w);
        else memcpy(dst, src, j->w * j->bpp);
    }
}

static inline void image_alpha_rows(void *ptr, unsigned i, unsigned n)
{
    struct image_rows *j = ptr;
    for (uint32_t y = j->h * i / n; y < j->h * (i + 1) / n; y++) {
        const uint8_t *p = j->src + y * j->pitch;
        for (uint32_t x = 0; x < j->w; ++x)
            if (p[4*x+3] < 240) {
                j->transparent[i] = 1;
                return;
            }
    }
}

static inline void image_run_rows(struct image_rows *j, bl_part_fn fn)
{
#ifdef BL_GAMEOS
    uint32_t bytes = j->kind || j->convert ? 4 : j->bpp;
    if (j->h >= 12 && (uint64_t)j->w * j->h * bytes >= (128u << 10) && bl_parallel_parts(fn, j)) return;
#endif
    fn(j, 0, 1);
}
