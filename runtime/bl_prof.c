// BL_PROF=1: where the game thread spends its time, on the machine itself.
//
// Code built with X87_PROF=1 (tools/x87) writes the running function's address to the cpu's spare field; a thread
// on another core reads it about 1000 times a second and logs the most frequent ones every BL_PROF_SECS seconds.
// bl_prof_frame (each present) logs the main thread's hardware counters. Values below 64 are the runtime's marks.
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "bl_prof.h"
#ifdef BL_CALL_TIME
void bl_calltime_frame(void);
#endif
#include "bl_vm.h"
#include "llasm_cpu.h"
#include "plat.h"
#ifdef BL_VITA
#include <psp2/kernel/threadmgr.h>
#include <psp2/perf.h>
#include <psp2/power.h>
#endif

#define SLOTS 16384
static struct { uint32_t at, n; } hist[SLOTS];
static _cpu *volatile game_cpu;
static uint32_t total;

static int by_count(const void *a, const void *b)
{
    uint32_t x = ((const uint32_t *)a)[1], y = ((const uint32_t *)b)[1];
    return x < y ? 1 : x > y ? -1 : 0;
}

static void dump(void)
{
    qsort(hist, SLOTS, sizeof hist[0], by_count);
    plat_log("[prof] %u samples, base %p", (unsigned)total, (void *)bl_prof_frame);
    char line[256];
    int at = 0;
    for (int i = 0; i < 160 && hist[i].n; i++) {
        at += snprintf(line + at, sizeof line - (size_t)at, " %x:%u", (unsigned)hist[i].at, (unsigned)hist[i].n);
        if (at > 200) plat_log("[prof]%s", line), at = 0;
    }
    if (at) plat_log("[prof]%s", line);
    memset(hist, 0, sizeof hist);
    total = 0;
}

static void *sampler(void *arg)
{
    (void)arg;
#ifdef BL_VITA
    sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), SCE_KERNEL_CPU_MASK_USER_2);
    sceKernelChangeThreadPriority(sceKernelGetThreadId(), 64);
#endif
    const char *e = getenv("BL_PROF_SECS");
    uint64_t every = (uint64_t)(e ? atoi(e) : 20) * 1000000, next = plat_us() + every;
    for (;;) {
        usleep(900);
        uint32_t w = (uint32_t)*(volatile uint64_t *)&game_cpu->_reserved1;
        uint32_t h = (w >> 2) * 2654435761u >> 18;
        while (hist[h].n && hist[h].at != w) h = (h + 1) % SLOTS;
        hist[h].at = w, hist[h].n++;
        if (++total > 0 && plat_us() > next) dump(), next = plat_us() + every;
    }
    return NULL;
}

uint32_t bl_prof_mark(uint32_t id)
{
    if (!game_cpu || bl_thread_cpu != game_cpu) return 0;
    uint32_t was = (uint32_t)game_cpu->_reserved1;
    *(volatile uint32_t *)&game_cpu->_reserved1 = id;
    return was;
}

void bl_prof_frame(void)
{
#ifdef BL_CALL_TIME
    bl_calltime_frame();
#endif
    static int on = -1;
    static unsigned frames;
    if (on < 0) {
        on = getenv("BL_PROF") && atoi(getenv("BL_PROF"));
        if (on) {
            game_cpu = bl_thread_cpu;
            pthread_t t;
            pthread_create(&t, NULL, sampler, NULL);
        }
    }
    if (!on || ++frames % 60) return;
#ifdef BL_VITA
    static int pmu = -1;  // BL_PMU=1: the counters; retail firmware seems to kill the process for it
    if (pmu < 0) pmu = getenv("BL_PMU") && atoi(getenv("BL_PMU"));
    if (!pmu) return;
    static const uint8_t ev[6] = { SCE_PERF_ARM_PMON_CYCLE_COUNT, SCE_PERF_ARM_PMON_INST_RENAME, SCE_PERF_ARM_PMON_ICACHE_STALL,
                                   SCE_PERF_ARM_PMON_DCACHE_STALL, SCE_PERF_ARM_PMON_BRANCH_MISPREDICT, SCE_PERF_ARM_PMON_MAINTLB_STALL };
    SceUInt32 v[6] = { 0 };
    int r = 0;
    scePerfArmPmonStop(SCE_PERF_ARM_PMON_THREAD_ID_SELF);
    for (int i = 0; i < 6; i++) r |= scePerfArmPmonGetCounterValue(SCE_PERF_ARM_PMON_THREAD_ID_SELF, (SceUInt32)i, &v[i]);
    plat_log("[pmu] %d per frame, thousands: cycles %u, instructions %u, i-cache stall %u, d-cache stall %u, mispredicted %u, tlb stall %u; ARM %d MHz", r,
             (unsigned)(v[0] / 60000), (unsigned)(v[1] / 60000), (unsigned)(v[2] / 60000), (unsigned)(v[3] / 60000),
             (unsigned)(v[4] / 60000), (unsigned)(v[5] / 60000), scePowerGetArmClockFrequency());
    scePerfArmPmonReset(SCE_PERF_ARM_PMON_THREAD_ID_SELF);
    for (int i = 0; i < 6; i++) scePerfArmPmonSelectEvent(SCE_PERF_ARM_PMON_THREAD_ID_SELF, (SceUInt32)i, ev[i]);
    scePerfArmPmonStart(SCE_PERF_ARM_PMON_THREAD_ID_SELF);
#endif
}
