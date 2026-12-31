// Feed the Vita state cache from draws on the Linux stand. Link alongside
// stand_play.c with the backend wrappers listed in docs/FPS_PLAN.md.
#include <stdio.h>
#include "d3d9_render_mt.h"
#include "d3d9_gxm_state.h"

static struct gxm_state_cache cache;
static struct obj *color, *depth;
static unsigned frames, draws, before, after;

static void observe(const struct d3d_state *s)
{
    if (color != s->render_target[0] || depth != s->depth_stencil) cache.valid = 0;
    color = s->render_target[0];
    depth = s->depth_stencil;
    unsigned m = gxm_state_changes(&cache, s);
    if (frames < 401 || frames >= 641) return;
    unsigned stencil = depth && s->rs[52] ? 2 : 1;
    draws++;
    before += 6 + stencil;
    if (m & GXM_UPDATE_DEPTH) after += 2;
    if (m & GXM_UPDATE_STENCIL) after += stencil;
    after += __builtin_popcount(m & (GXM_UPDATE_CULL | GXM_UPDATE_BIAS | GXM_UPDATE_VIEW | GXM_UPDATE_CLIP));
}

extern __typeof__(be_draw) __real_be_draw;
extern __typeof__(be_draw_up) __real_be_draw_up;
extern __typeof__(be_clear) __real_be_clear;
extern __typeof__(be_stretch) __real_be_stretch;
extern __typeof__(be_color_fill) __real_be_color_fill;
extern __typeof__(be_present) __real_be_present;

void __wrap_be_draw(struct d3d_state *s, uint32_t type, int32_t base, uint32_t min, uint32_t nv,
                    uint32_t start, uint32_t count, int indexed, uint32_t x, uint32_t y)
{
    observe(s);
    __real_be_draw(s, type, base, min, nv, start, count, indexed, x, y);
}

void __wrap_be_draw_up(struct d3d_state *s, uint32_t type, uint32_t min, uint32_t nv, uint32_t count,
                       uint32_t idx, uint32_t format, uint32_t data, uint32_t stride)
{
    observe(s);
    __real_be_draw_up(s, type, min, nv, count, idx, format, data, stride);
}

void __wrap_be_clear(struct d3d_state *s, uint32_t count, uint32_t rects, uint32_t flags, uint32_t rgba, float z, uint32_t stencil)
{
    cache.valid = 0;
    __real_be_clear(s, count, rects, flags, rgba, z, stencil);
}

void __wrap_be_stretch(struct obj *src, uint32_t sr, struct obj *dst, uint32_t dr, uint32_t filter)
{
    cache.valid = 0;
    __real_be_stretch(src, sr, dst, dr, filter);
}

void __wrap_be_color_fill(struct obj *surf, uint32_t rect, uint32_t rgba)
{
    cache.valid = 0;
    __real_be_color_fill(surf, rect, rgba);
}

void __wrap_be_present(struct d3d_state *s)
{
    cache.valid = 0;
    if (++frames == 641)
        fprintf(stderr, "[gxm-model] %u draws over 240 frames, state calls %u -> %u\n", draws, before, after);
    __real_be_present(s);
}
