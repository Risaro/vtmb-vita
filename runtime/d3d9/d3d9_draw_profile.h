#pragma once
#include <stdint.h>
#include <string.h>
#include "bl_texture_detail.h"

// One render-thread window. D3D draws only, excluding internal clear and
// blit quads. Each origin, target, color and sampler group sums to draws.
#define DRAW_COUNTERS(X) \
    X(draws) X(errors) X(dp) X(dip) X(up) X(iup) X(tiny) X(back) X(offscreen) \
    X(no_color) X(alpha_only) X(opaque) X(tested) X(blended) \
    X(tex_none) X(tex_default) X(tex_model) X(tex_ui) X(tex_beam) X(tex_world) \
    X(pairs) X(program) X(fixed) X(texture) X(stream) X(uniform) X(contiguous)

struct draw_totals {
    uint64_t submit_us;
#define DRAW_FIELD(name) unsigned name;
    DRAW_COUNTERS(DRAW_FIELD)
#undef DRAW_FIELD
};

struct draw_binding {
    const void *vu, *pu;
    unsigned vs_bytes, ps_bytes;
    unsigned program_changed, fixed_changed, texture_changed, stream_changed;
    unsigned list, wide, detail;
    uint64_t ib_serial;
    uintptr_t next_index;
};

static inline void draw_classify(struct draw_totals *d, const uint32_t *rs, int up, int indexed,
                                  int back, unsigned detail, unsigned triangles)
{
    d->draws++;
    if (up) { if (indexed) d->iup++; else d->up++; }
    else { if (indexed) d->dip++; else d->dp++; }
    if (back) d->back++; else d->offscreen++;
    if (triangles && triangles <= 2) d->tiny++;
    if (!(rs[168] & 15)) d->no_color++;
    else if (!(rs[168] & 7)) d->alpha_only++;
    else if (rs[27]) d->blended++;
    else if (rs[15]) d->tested++;
    else d->opaque++;

    // Sampler 0 resolution hint, not an assertion about guest entities.
    switch (detail) {
    case BL_DETAIL_MODEL: case BL_DETAIL_FACE: case BL_DETAIL_CAST: d->tex_model++; break;
    case BL_DETAIL_UI: d->tex_ui++; break;
    case BL_DETAIL_BEAM: d->tex_beam++; break;
    case BL_DETAIL_DOOR: case BL_DETAIL_INTERIOR: case BL_DETAIL_PROP: d->tex_world++; break;
    case BL_DETAIL_DEFAULT: d->tex_default++; break;
    default: d->tex_none++; break;
    }
}

// Nested counts for immediately adjacent, same-scene indexed triangle
// lists. Only compare uncached scratch bytes once every binding matches.
// Unused uniform padding may rule out a pair. This measures opportunities,
// never authorizes batching or assumes that blending can be reordered.
static inline void draw_pair(struct draw_totals *d, const struct draw_binding *a,
                             const struct draw_binding *b, uintptr_t index)
{
    if (!a->list || !b->list || a->wide != b->wide) return;
    d->pairs++;
    if (b->program_changed) return;
    d->program++;
    if (b->fixed_changed) return;
    d->fixed++;
    if (b->texture_changed) return;
    d->texture++;
    if (b->stream_changed) return;
    d->stream++;
    if (a->vs_bytes != b->vs_bytes || a->ps_bytes != b->ps_bytes ||
        (b->vs_bytes && a->vu != b->vu && memcmp(a->vu, b->vu, b->vs_bytes)) ||
        (b->ps_bytes && a->pu != b->pu && memcmp(a->pu, b->pu, b->ps_bytes))) return;
    d->uniform++;
    if (b->ib_serial && b->ib_serial == a->ib_serial && index == a->next_index) d->contiguous++;
}
