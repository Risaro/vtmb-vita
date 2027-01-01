#pragma once
#include <stdint.h>

struct bl_phase_window {
    double elapsed[6];
    unsigned frames, invalid;
};

static inline void bl_phase_add(struct bl_phase_window *w, const double *old, const double *now)
{
    double edge[] = {old[0], old[2], old[3], old[4], now[5], now[8], now[0]};
    if (!(edge[0] > 0 && edge[6] > edge[0] && edge[6]-edge[0] < 60)) {
        w->invalid++;
        return;
    }
    for (unsigned i=0; i<6; i++) {
        if (!(edge[i+1] >= edge[i])) {
            w->invalid++;
            return;
        }
    }
    for (unsigned i=0; i<6; i++) w->elapsed[i] += edge[i+1]-edge[i];
    w->frames++;
}

#ifdef BL_ARCH_BENCH
void bl_arch_frame(unsigned present, const double *old, const double *now);
void bl_arch_worker(unsigned present);
extern unsigned bl_arch_sample;
extern uint64_t bl_arch_model_us;
extern unsigned bl_arch_models;
#endif
