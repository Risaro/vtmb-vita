// Linux host runner for tools/vita_benchmark/model_host.py. Same serialized
// point and constraint fixtures for the PE, both translations and the C hook.
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum { CASES = 32, POINTS = 64, EDGES = 192 };
struct fixture {
    float initial[POINTS][4];
    uint32_t header[16];
    uint32_t edge[EDGES][4];
};
_Static_assert(sizeof(struct fixture) == 4160, "input layout");
static struct fixture cases[CASES];
static float points[POINTS][4];
static uint32_t self[32];

#ifdef __i386__
#include <fpu_control.h>
extern void __attribute__((thiscall)) pe_solver(void *obj, void *header);

static void run(struct fixture *f)
{
    pe_solver(self, f->header);
}
#else
#include "llasm_cpu.h"
static uint32_t stack[32];
void nat_guest_return(void *p) { (void)p; }
void bl_simd_trap(void *p, unsigned pc) { (void)p; (void)pc; abort(); }
extern void guest(void *);
extern int bl_model_fast(void *);
static _cpu state;

static void run(struct fixture *f)
{
    stack[30] = (uintptr_t)nat_guest_return;
    stack[31] = (uintptr_t)f->header;
    state._esp = (uintptr_t)&stack[30];
    state._ecx = (uintptr_t)self;
#ifdef NATIVE
    if (!bl_model_fast(&state)) abort();
#else
    guest(&state);
#endif
    assert(state._esp == (uintptr_t)(stack + 32));
}
#endif

static uint64_t now_ns(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts)) abort();
    return (uint64_t)ts.tv_sec * 1000000000 + ts.tv_nsec;
}

int main(int argc, char **argv)
{
    if (argc != 3 || fread(cases, sizeof cases, 1, stdin) != 1) return 1;
    unsigned loops = atoi(argv[1]);
    if (loops < 1 || loops > 4096) return 1;
    for (unsigned i = 0; i < CASES; ++i) {
        struct fixture *f = &cases[i];
        if (f->header[6] != EDGES || f->header[8] != 64) return 1;
        for (unsigned j = 0; j < EDGES; ++j)
            if ((f->edge[j][0] >> 16) >= POINTS || (f->edge[j][0] & 65535) >= POINTS) return 1;
    }
#ifdef __i386__
    fpu_control_t cw;
    _FPU_GETCW(cw);
    cw &= ~_FPU_EXTENDED;
    switch (atoi(argv[2])) {
        case 24: cw |= _FPU_SINGLE; break;
        case 53: cw |= _FPU_DOUBLE; break;
        case 64: cw |= _FPU_EXTENDED; break;
        default: return 1;
    }
    _FPU_SETCW(cw);
#endif
    self[12] = (uintptr_t)points;
    uint64_t start = 0;
    for (unsigned n = 0; n <= loops; ++n) {
        if (n == 1) start = now_ns();
        for (unsigned i = 0; i < CASES; ++i) {
            memcpy(points, cases[i].initial, sizeof points);
            self[17] = 0xfedcba98;
            run(&cases[i]);
            assert(self[17] == 0xfedc0000);
            // Emit the full output of the warmup before starting the timer.
            if (!n && fwrite(points, sizeof points, 1, stdout) != 1) return 1;
        }
    }
    uint64_t elapsed = now_ns() - start;
    return fwrite(&elapsed, sizeof elapsed, 1, stdout) != 1;
}
