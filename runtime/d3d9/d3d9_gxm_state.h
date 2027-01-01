// Fixed-function state is local to one GXM scene. The clear and blit paths
// also write it directly and must invalidate this snapshot.
#pragma once
#include <string.h>
#include "d3d9_state.h"

struct gxm_state_cache {
    int valid;
    const void *vertex, *fragment;
    uint32_t depth, z, write, func, stencil[8], cull, slope, bias;
    uint32_t viewport[6], scissor[4], clip;
};

// Both programs are immutable for the life of the patcher. Use the
// existing scene invalidation, including the clear and blit paths.
static inline int gxm_programs_changed(struct gxm_state_cache *c, const void *vp, const void *fp)
{
    if (c->valid && c->vertex == vp && c->fragment == fp) return 0;
    c->vertex = vp;
    c->fragment = fp;
    return 1;
}

enum {
    GXM_UPDATE_DEPTH = 1, GXM_UPDATE_STENCIL = 2, GXM_UPDATE_CULL = 4,
    GXM_UPDATE_BIAS = 8, GXM_UPDATE_VIEW = 16, GXM_UPDATE_CLIP = 32
};

static inline unsigned gxm_state_changes(struct gxm_state_cache *c, const struct d3d_state *s)
{
    const uint32_t *r = s->rs;
    uint32_t depth = s->depth_stencil != NULL;
    int reset = !c->valid, attachment = reset || c->depth != depth;
    unsigned mask = 0;
    // apply_state forces ALWAYS/no writes when the depth test is off.
    // Re-enabling a test always picks up the latest deferred registers.
    if (attachment || c->z != r[7] ||
        (depth && r[7] && (c->write != r[14] || c->func != r[23]))) {
        c->z = r[7], c->write = r[14], c->func = r[23];
        mask |= GXM_UPDATE_DEPTH;
    }
    // Avoid a newlib memcmp on every non-stenciled draw on Cortex-A9.
    if (attachment || (depth && (r[52] != c->stencil[0] ||
        (r[52] && memcmp(c->stencil, r + 52, sizeof c->stencil))))) {
        memcpy(c->stencil, r + 52, sizeof c->stencil);
        mask |= GXM_UPDATE_STENCIL;
    }
    if (reset || c->cull != r[22]) {
        c->cull = r[22];
        mask |= GXM_UPDATE_CULL;
    }
    if (reset || c->slope != r[175] || c->bias != r[195]) {
        c->slope = r[175], c->bias = r[195];
        mask |= GXM_UPDATE_BIAS;
    }
    const uint32_t *v = s->viewport, *prev = c->viewport;
    if (reset || prev[0] != v[0] || prev[1] != v[1] || prev[2] != v[2] ||
        prev[3] != v[3] || prev[4] != v[4] || prev[5] != v[5]) {
        memcpy(c->viewport, s->viewport, sizeof c->viewport);
        mask |= GXM_UPDATE_VIEW | GXM_UPDATE_CLIP;
    }
    if (reset || c->clip != r[174] || (r[174] && memcmp(c->scissor, s->scissor, sizeof c->scissor))) {
        c->clip = r[174];
        memcpy(c->scissor, s->scissor, sizeof c->scissor);
        mask |= GXM_UPDATE_CLIP;
    }
    c->depth = depth;
    c->valid = 1;
    return mask;
}

// Zero is reserved for an unconfigured descriptor. Use the same fallback
// address and filter choices as bind_texture(), including unknown D3D values.
static inline uint32_t gxm_sampler_key(const uint32_t *ss)
{
    uint32_t u = ss[1] < 6 ? ss[1] : 0, v = ss[2] < 6 ? ss[2] : 0;
    uint32_t mip = !ss[7] ? 0 : ss[7] == 2 ? 2 : 1;
    return 1024u | u | (v << 3) | ((ss[5] == 1) << 6) | ((ss[6] == 1) << 7) | (mip << 8);
}
