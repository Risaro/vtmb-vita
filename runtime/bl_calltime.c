// CALL_TIME=1 builds: how long the guest functions of calltime.def take on the game thread, with and without the ones inside
// them. BL_CALLTIME=<frame>[:<frames>] logs one table of milliseconds a frame (default: frames 360 to 480).
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "bl_vm.h"
#include "llasm_cpu.h"
#include "plat.h"

enum {
#define H(m, a, n) F_##a,
#include "calltime.def"
#undef H
    COUNT
};
static const char *names[COUNT] = {
#define H(m, a, n) #a " " #n,
#include "calltime.def"
#undef H
};
static struct { uint64_t all, self; uint32_t calls, in; } t[COUNT];
static struct { uint64_t from, inside; } stack[64];
static int depth, on;
static _cpu *game;
static unsigned frame, from = 360, frames = 120;
static uint64_t begun;
extern void nat_guest_return(void *cpu);

static void timed(_cpu *cpu, int f, void (*orig)(_cpu *))
{
    if (!on || cpu != game || depth == 64) { orig(cpu); return; }
    uint32_t *sp = REG2PTR(esp), back = *sp;  // the function goes on with its caller unless it returns to C
    *sp = bl_h2g((void *)nat_guest_return);
    int d = depth++;
    t[f].in++;
    stack[d].inside = 0, stack[d].from = plat_us();
    orig(cpu);
    uint64_t us = plat_us() - stack[d].from;
    depth = d;
    t[f].self += us - stack[d].inside, t[f].calls++;
    if (!--t[f].in) t[f].all += us;
    if (d) stack[d - 1].inside += us;
    if (back != bl_h2g((void *)nat_guest_return)) ((void (*)(_cpu *))bl_g2h(back))(cpu);
}

#define H(m, a, n) \
    extern void m##_##a##_orig(_cpu *cpu); \
    void m##_##a(_cpu *cpu) { timed(cpu, F_##a, m##_##a##_orig); }
#include "calltime.def"
#undef H

// Each present, which is inside the frame: open calls are carried over.
void bl_calltime_frame(void)
{
    static int set;
    if (!set) {
        const char *e = getenv("BL_CALLTIME");
        set = 1;
        if (e) from = (unsigned)atoi(e), e = strchr(e, ':'), frames = e ? (unsigned)atoi(e + 1) : 120;
    }
    frame++;
    if (frame == from) game = bl_thread_cpu, on = 1, begun = plat_us();
    if (frame != from + frames) return;
    on = 0;
    plat_log("[calltime] frames %u to %u, %.2f ms a frame; all, self, calls a frame", from, frame, (plat_us() - begun) / 1000.0 / frames);
    for (int i = 0; i < COUNT; i++)
        if (t[i].calls) plat_log("[calltime] %8.3f %8.3f %7.1f %s", t[i].all / 1000.0 / frames, t[i].self / 1000.0 / frames, (float)t[i].calls / frames, names[i]);
}
