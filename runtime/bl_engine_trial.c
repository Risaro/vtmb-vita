#include "plat.h"
#include <stdatomic.h>
#include <stdlib.h>

int bl_particle_kernel(void *cpu);
int bl_model_kernel(void *cpu);

static _Atomic unsigned enabled, counting;
static _Atomic unsigned tried[2], hits[2];

void bl_engine_trial_frame(unsigned frame)
{
    if (frame == 0) {
        const char *s = getenv("BL_ENGINE_TRIAL");
        unsigned flags = s && s[0] >= '0' && s[0] <= '3' && !s[1] ? s[0]-'0' : 0;
        atomic_store(&enabled,flags);
    } else if (frame == 270) {
        atomic_store(&counting,1);
    } else if (frame == 300) {
        atomic_store(&counting,0);
        plat_log("[engine-trial] mask %u particle %u/%u model %u/%u", atomic_load(&enabled),
                 atomic_load(&hits[0]),atomic_load(&tried[0]),atomic_load(&hits[1]),atomic_load(&tried[1]));
    }
}

static inline int dispatch(void *cpu, unsigned slot, int (*kernel)(void *))
{
    if (!(atomic_load_explicit(&enabled,memory_order_relaxed) & (1u << slot))) return 0;
    int taken = kernel(cpu);
    if (atomic_load_explicit(&counting,memory_order_relaxed)) {
        atomic_fetch_add_explicit(&tried[slot],1,memory_order_relaxed);
        if (taken) atomic_fetch_add_explicit(&hits[slot],1,memory_order_relaxed);
    }
    return taken;
}

int bl_particle_fast(void *cpu) { return dispatch(cpu,0,bl_particle_kernel); }
int bl_model_fast(void *cpu) { return dispatch(cpu,1,bl_model_kernel); }
