// TRACE=1 builds (tools/hook_elf.py trace): where the game thread is, by call path, in Vita3K or on the Vita.
//
// After linking, the tool puts a branch in the first instruction of every function of the chosen modules. The branch
// leads to a few instructions in bl_trace_area, which note the function on a second stack here and replace its
// return address. A thread bumps a counter a thousand times a second; the next note adds the ticks that went by
// to the path that was running. BL_TRACE=<from>:<to> chooses the frames.
//
// No floating-point register may be touched here: they carry arguments and results of the functions watched.
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "plat.h"

#define AREA 1310720
#define NODES 60000
#define DEPTH 400

__asm__(".text\n.align 4\n.global bl_trace_area\nbl_trace_area: .space 1310720\n"
        ".global bl_trace_common\nbl_trace_common:\n"
        "push {r0-r4, lr}\n mov r0, r12\n add r1, sp, #32\n ldr r2, [sp, #28]\n bl bl_trace_enter\n"
        "cmp r0, #0\n strne r0, [sp, #28]\n"
        "pop {r0-r4, r12}\n add sp, sp, #4\n pop {lr}\n bx r12\n"
        ".global bl_trace_return\nbl_trace_return:\n"
        "push {r0-r3}\n add r0, sp, #16\n bl bl_trace_leave\n mov lr, r0\n pop {r0-r3}\n bx lr\n");
extern char bl_trace_return[], bl_trace_area[];

static struct { uint32_t fn, lr, sp; } stack[DEPTH];
static struct node { uint32_t fn, child, next, ticks; } *nodes;
static uint32_t depth, nnodes, *calls, last, lost, game;
static volatile uint32_t active, tick;

static inline uint32_t self(void)
{
    uint32_t t;
    __asm__("mrc p15, 0, %0, c13, c0, 3" : "=r"(t));
    return t;
}

__attribute__((optimize("no-tree-vectorize"), noinline)) static void sample(uint32_t now)
{
    uint32_t at = 0;
    for (uint32_t i = 0; i < depth; i++) {
        uint32_t c = nodes[at].child;
        while (c && nodes[c].fn != stack[i].fn) c = nodes[c].next;
        if (!c) {
            if (nnodes == NODES) { lost++; break; }
            c = nnodes++;
            nodes[c].fn = stack[i].fn, nodes[c].next = nodes[at].child, nodes[at].child = c;
        }
        at = c;
    }
    nodes[at].ticks += now - last;
    last = now;
}

__attribute__((optimize("no-tree-vectorize"), used)) uint32_t bl_trace_enter(uint32_t fn, uint32_t sp, uint32_t lr)
{
    if (!active || self() != game) return 0;
    uint32_t now = tick;
    if (now != last) sample(now);
    while (depth && stack[depth - 1].sp < sp) depth--;
    if (depth == DEPTH) { lost++; return 0; }
    calls[fn]++;
    stack[depth].fn = fn, stack[depth].sp = sp, stack[depth].lr = lr;
    depth++;
    return (uint32_t)bl_trace_return;
}

__attribute__((optimize("no-tree-vectorize"), used)) uint32_t bl_trace_leave(uint32_t sp)
{
    uint32_t now = tick;
    if (now != last && active) sample(now);
    while (depth && stack[depth - 1].sp < sp) depth--;
    return stack[--depth].lr;
}

static void *clock_thread(void *arg)
{
    (void)arg;
    uint64_t at = plat_us();
    while (active) {
        usleep(500);
        uint64_t now = plat_us();
        tick += (uint32_t)((now - at) / 250);  // a tick is 0.25 ms, counted by the clock: sleeps are late
        at += (now - at) / 250 * 250;
    }
    return NULL;
}

static void print(uint32_t n, int level)
{
    for (uint32_t c = nodes[n].child; c; c = nodes[c].next) {
        plat_log("[trace] %d %u %u", level, (unsigned)nodes[c].fn, (unsigned)nodes[c].ticks);
        print(c, level + 1);
    }
}

// Each Present, on the game thread.
void bl_trace_frame(void)
{
    static unsigned frame, from, to;
    static pthread_t t;
    static uint64_t start;
    if (!frame++) {
        const char *e = getenv("BL_TRACE");
        if (!e || sscanf(e, "%u:%u", &from, &to) != 2) from = to = 0;
    }
    if (!from) return;
    if (frame == from) {
        nodes = calloc(NODES, sizeof *nodes), calls = calloc(65536, 4);
        nnodes = 1, depth = 0, last = tick = 0, game = self();
        if (!nodes || !calls) { from = 0; return; }
        start = plat_us();
        active = 1;
        pthread_create(&t, NULL, clock_thread, NULL);
    } else if (frame == to) {
        active = 0;
        pthread_join(t, NULL);
        plat_log("[trace] frames %u us %llu nodes %u lost %u ticks %u", to - from, (unsigned long long)(plat_us() - start), nnodes, lost, last);
        print(0, 0);
        for (unsigned i = 0; i < 65536; i++)
            if (calls[i]) plat_log("[trace-calls] %u %u", i, (unsigned)calls[i]);
        plat_log("[trace] end");
    }
}
