// Offline experiment for the active-track loop of engine 0x200CE380.
// Only call after life update on the non-wrapping path with finite times.
// The caller still owns emitters, keyframe transitions, RNG and x87 status.
#pragma once
#include <stdint.h>

struct beach_track { float value, slope, end; };
struct beach_active { uint32_t mask; uint16_t first, end; };

// Preserve the original separate float delta rounding and double multiply/add.
static inline void beach_advance_tracks(struct beach_active *a, struct beach_track *tracks,
                                        unsigned limit, float old, float now, float delta)
{
    unsigned end = a->end < limit ? a->end : limit;
    if (a->first >= end) return;
    uint32_t pending = a->mask & ((1u << end) - 1) & (~0u << a->first);
    uint32_t active = 0;
    while (pending) {
        unsigned i = (unsigned)__builtin_ctz(pending);
        pending &= pending - 1;
        struct beach_track *t = &tracks[i];
        if (!(old < t->end)) continue;
        float step = delta;
        if (t->end > now) active |= 1u << i;
        else step = t->end - old;
        t->value = (float)((double)step * t->slope + t->value);
    }
    a->mask = active;
    a->first = active ? (uint16_t)__builtin_ctz(active) : (uint16_t)limit;
    a->end = active ? (uint16_t)(32 - __builtin_clz(active)) : 0;
}
