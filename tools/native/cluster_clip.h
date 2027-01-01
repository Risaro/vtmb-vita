// Offline experiment for engine loc_200305E0. Only proves a swept brush miss.
// A false result must always continue into the original clipper.
#pragma once
#include <math.h>
#include <stdint.h>

struct clip_plane {
    float n[3], dist;
    uint32_t bevel;
};

struct clip_query {
    float start[3], end[3], mins[3], maxs[3];
    int point;
};

struct clip_prefix {
    float dist[6];
    uint32_t bevels;
};

static inline int clip_prepare(struct clip_prefix *p, const struct clip_plane *s, unsigned count)
{
    if (count < 6) return 0;
    p->bevels = 0;
    for (unsigned i = 0; i < 6; i++) {
        for (unsigned k = 0; k < 3; k++) {
            float required = k != i / 2 ? 0.f : (i & 1) ? 1.f : -1.f;
            if (s[i].n[k] != required) return 0;
        }
        if (!isfinite(s[i].dist)) return 0;
        p->dist[i] = s[i].dist;
        if (s[i].bevel) p->bevels |= 1u << i;
    }
    return 1;
}

// Check once per sweep. Infinity or NaN multiplied by a zero component
// in the original dot product must not turn into a spurious rejection.
static inline int clip_finite(const struct clip_query *q)
{
    for (unsigned i = 0; i < 3; i++)
        if (!isfinite(q->start[i]) || !isfinite(q->end[i]) ||
            !isfinite(q->mins[i]) || !isfinite(q->maxs[i])) return 0;
    return 1;
}

// Only for validated prefixes and finite queries, with normal IEEE rounding.
// Axial dot products reduce to signed coordinates. Preserve the float rounding
// of the expanded distance before comparing either endpoint. Both signs of
// zero remain on the plane. Bevel planes apply only to swept boxes.
static inline int clip_miss(const struct clip_prefix *p, const struct clip_query *q)
{
    uint32_t skip = q->point ? p->bevels : 0;
    for (unsigned k = 0; k < 3; k++, skip >>= 2) {
        float a = q->start[k], b = q->end[k];
        float lo = -p->dist[2*k], hi = p->dist[2*k+1];
        if (!q->point) {
            lo -= q->maxs[k];
            hi -= q->mins[k];
        }
        if (!(skip & 1) && a < lo && b < lo) return 1;
        if (!(skip & 2) && a > hi && b > hi) return 1;
    }
    return 0;
}
