#include "bl_arch_bench.h"
#include "plat.h"
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>

unsigned bl_arch_sample;
uint64_t bl_arch_model_us;
unsigned bl_arch_models;

static void thread_sample(const char *lane, unsigned frame)
{
    SceKernelThreadInfo info = {.size = sizeof info};
    int rc = sceKernelGetThreadInfo(sceKernelGetThreadId(), &info);
    plat_log("[arch-thread] %s %u rc=%d clocks=%llu mask=%x cpu=%d switches=%u",
             lane, frame, rc, (unsigned long long)info.runClocks, (unsigned)info.currentCpuAffinityMask,
             info.currentCpuId, info.threadPreemptCount);
}

void bl_arch_worker(unsigned present)
{
    thread_sample("render",present);
}

void bl_arch_frame(unsigned present, const double *old, const double *now)
{
    static struct bl_phase_window w;
    static unsigned samples;
    bl_phase_add(&w,old,now);
    samples += bl_arch_sample;
#ifdef BL_SCENE_BENCH
    extern void bl_scene_frame(unsigned);
    bl_scene_frame(present);
#endif
    if (present % 60 == 0) {
        const double *v = w.elapsed;
        plat_log("[arch] last=%u n=%u invalid=%u input=%llu server=%llu client=%llu screen=%llu audio=%llu tail=%llu",
                 present-1,w.frames,w.invalid,
                 (unsigned long long)(v[0]*1e6), (unsigned long long)(v[1]*1e6),
                 (unsigned long long)(v[2]*1e6), (unsigned long long)(v[3]*1e6),
                 (unsigned long long)(v[4]*1e6), (unsigned long long)(v[5]*1e6));
        plat_log("[arch-model] last=%u frames=%u calls=%u us=%llu", present, samples,
                 bl_arch_models, (unsigned long long)bl_arch_model_us);
        thread_sample("game",present);
        plat_log("[arch-power] %u arm=%d gpu=%d bus=%d ac=%d battery=%d", present,
                 scePowerGetArmClockFrequency(),scePowerGetGpuClockFrequency(),
                 scePowerGetBusClockFrequency(),scePowerIsPowerOnline(),scePowerGetBatteryLifePercent());
        w=(struct bl_phase_window){0};
        bl_arch_models = samples = 0;
        bl_arch_model_us = 0;
    }
    bl_arch_sample = (present % 15 == (present/60*7+3)%15);
}
