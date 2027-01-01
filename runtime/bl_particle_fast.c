// CPU46 engine loc_200CE380. Keep wrapping, due keyframes and RNG in
// translated code. This leaf only advances life and existing tracks.
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "llasm_cpu.h"

extern void nat_guest_return(void *cpu);

struct track { float value, slope, end; };
struct pair_track { float x, y, dx, dy, end; };
struct emitter { uint32_t reserved; struct pair_track tracks[19]; };
struct particle {
    uint32_t reserved, definition, padding[2];
    int32_t next;
    uint32_t mask;
    uint16_t first, end;
    float life, rate;
    uint32_t flags;
    uint8_t pad2[0x9c-0x28];
    struct track tracks[18];
    uint8_t pad3[0x1a4-0x9c-18*12];
    uint32_t emitters;
};

_Static_assert(offsetof(struct particle, tracks) == 0x9c, "track offset");
_Static_assert(offsetof(struct particle, emitters) == 0x1a4, "emitter offset");
_Static_assert(sizeof(struct emitter) == 0x180, "emitter stride");

static inline float advance(float v, float slope, float step)
{
    // Match the VFP double multiply and add, then one rounding to float.
    double product = (double)step * (double)slope;
#if defined(__arm__) && defined(__VFP_FP__) && !defined(__SOFTFP__)
    // GCC selects VMLA with v as accumulator even with contraction off.
    // VMLA selects the wrong NaN payload if both inputs to the add are NaN.
    double sum;
    __asm__("vadd.f64 %P0, %P1, %P2" : "=w"(sum) : "w"(product), "w"((double)v));
    return (float)sum;
#else
    return (float)(product + (double)v);
#endif
}

static inline uint32_t bits(float v)
{
    uint32_t word;
    memcpy(&word, &v, sizeof word);
    return word;
}

int bl_particle_fast(void *vcpu)
{
    _cpu *cpu = vcpu;
    if (esp & 3u) return 0;
    uint32_t *args = REG2PTR(esp);
    // A translated return to a continuation needs the original tail call.
    if (args[0] != (uint32_t)(uintptr_t)nat_guest_return || (args[1] & 3u)) return 0;
    struct particle *p = REG2PTR(args[1]);
    float dt;
    memcpy(&dt, args+2, sizeof dt);
    float old = p->life, delta = dt * p->rate;
    float now = delta + old;
    uint32_t flags = p->flags;
    if (!isfinite(now) || (now > 1.f && (flags & 4))) return 0;

    uint32_t def = p->definition;
    if (def & 3u) return 0;
    const int32_t *d = REG2PTR(def);
    int32_t count = d[0xc4/4];
    if (count > 0 && (p->emitters & 3u)) return 0;
    int32_t next = p->next;
    int future = next < d[0xb0/4];
    uint32_t keys = 0;
    if (future) {
        if (next < 0 || next > INT32_MAX/28) return 0;
        keys = (uint32_t)d[0xa4/4];
        float when;
        memcpy(&when, REG2PTR(keys + (uint32_t)next * 28 + 8), 4);
        if (!(when > now)) return 0;
    }

    // From here no fallback is allowed. Reproduce the translated frame,
    // including the last scratch writes below the restored guest ESP.
    uint32_t *frame = REG2PTR(((esp-4) & ~7u)-48);
    unsigned limit = (flags & 2) ? 10 : 18;
    args[-1] = ebp;
    frame[0] = edi;
    frame[1] = esi;
    frame[2] = ebx;
    frame[4] = frame[10] = bits(now);
    frame[6] = bits(old);
    frame[7] = bits(delta);
    frame[9] = limit;
    p->life = now;
    if (now > 1.f) p->flags = flags | 0x20;

    // CPU46 materializes only ZF and PF in this region. The final tested
    // track determines PF unless a pending key comparison supersedes it.
    uint32_t saved = (eflags & ~(ZF|PF)) | ((flags & 2) ? 0 : ZF);
    unsigned parity = now > 1.f;
    unsigned first = p->first, stop = p->end < limit ? p->end : limit;
    uint32_t cx = first, dx = limit;
    if (first < stop) {
        uint32_t active = 0;
        uint32_t pending = p->mask & ((1u << stop)-1) & (~0u << first);
        frame[10] = p->mask;
        while (pending) {
            unsigned i = (unsigned)__builtin_ctz(pending);
            pending &= pending-1;
            struct track *t = &p->tracks[i];
            float step = t->end;
            parity = !(old < step);
            if (!parity) {
                if (step > now) {
                    active |= 1u << i;
                    step = delta;
                } else step -= old;
                t->value = advance(t->value, t->slope, step);
            }
            frame[5] = bits(step);
        }
        p->mask = active;
        p->first = active ? __builtin_ctz(active) : limit;
        p->end = active ? 32 - __builtin_clz(active) : 0;
        cx = stop;
        dx = 1u << (stop-1);
    }
    if (count > 0) {
        struct emitter *e = REG2PTR(p->emitters);
        for (int32_t j = 0; j < count; ++j) {
            for (unsigned i = 0; i < 19; ++i) {
                struct pair_track *t = &e[j].tracks[i];
                float step = t->end;
                parity = !(old < step);
                if (!parity) {
                    step = step > now ? delta : step-old;
                    t->x = advance(t->x, t->dx, step);
                    t->y = advance(t->y, t->dy, step);
                }
                frame[5] = bits(step);
            }
        }
        cx = p->emitters + (uint32_t)count * sizeof(*e) + 20;
        dx = cx-4;
        frame[8] = cx;
        frame[10] = 0;
    }

    eax = future ? (def & 0xffff0000u) | (cpu->_st_top << 11) : def;
    ecx = future ? keys : cx;
    edx = future ? (uint32_t)next * 28 : dx;
    eflags = saved | ((future || parity) ? PF : 0);
    esp += 12;  // pop return address and two arguments (ret 8)
    return 1;
}
