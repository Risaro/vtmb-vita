// PC stand only: plays a script of console commands, to run game code that an idle map does not.
// Link with -Wl,--wrap=pin_frame; PLAY=<file>: a line is a command or "wait <frames>".
#include <stdint.h>
#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>

#include "bl_vm.h"
#include "bl_frame_times.h"
#ifndef STAND_WARMUP
#define STAND_WARMUP 400
#endif
extern char engine_ClientCmdOrig[], client_sec_data[];
void __real_pin_frame(uint32_t w);

void __wrap_pin_frame(uint32_t w)
{
    static FILE *f;
    static int hold = -1;
    static char line[256];
    static long frames;
    frames++;
    __real_pin_frame(w);
    if (frames > STAND_WARMUP) bl_frame_sample("stand", plat_us());
    if (hold < 0) {
        hold = STAND_WARMUP;
        if (getenv("PLAY")) f = fopen(getenv("PLAY"), "r");
    }
    if (!f || hold-- > 0) return;
    hold = 0;
    if (!fgets(line, sizeof line, f)) {
        fprintf(stderr, "[play] end\n");
        exit(0);
    }
    line[strcspn(line, "\n")] = 0;
    // "cov <file>": calls per function since the last one (modules built with X87_COV=1).
    extern struct __attribute__((packed, aligned(4))) { uint32_t name; long n; uint32_t pad; } __start_blcov[] __attribute__((weak)), __stop_blcov[] __attribute__((weak));
    if (!strncmp(line, "cov ", 4)) {
        line[strcspn(line, "\r\n")] = 0;
        FILE *o = fopen(line + 4, "w");
        for (long i = 0; o && __start_blcov + i < __stop_blcov; i++) {
            if (__start_blcov[i].n) fprintf(o, "%ld %s\n", __start_blcov[i].n, (const char *)(uintptr_t)__start_blcov[i].name);
            __start_blcov[i].n = 0;
        }
        if (o) fclose(o);
        return;
    }
    // "cpu <tag>": the main thread's CPU time per frame since the last "cpu" line.
    if (!strncmp(line, "cpu ", 4)) {
        static double t0; static long f0; static long frames_at;
        struct timespec ts; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
        double t = ts.tv_sec * 1e3 + ts.tv_nsec / 1e6;
        frames_at = frames;
        fprintf(stderr, "[cpu] %s: %.2f ms per frame over %ld frames\n", line + 4, frames_at > f0 ? (t - t0) / (frames_at - f0) : 0, frames_at - f0);
        t0 = t, f0 = frames_at;
    } else if (!strncmp(line, "wait ", 5)) hold = atoi(line + 5);
    else if (*line) {
        uint32_t ec = *(uint32_t *)(client_sec_data + (0x104A57D4 - 0x1026E000)), a = (uint32_t)(uintptr_t)line;
        fprintf(stderr, "[play] %s\n", line);
        if (ec && bl_thread_cpu) bl_call_guest(bl_thread_cpu, (uint32_t)(uintptr_t)engine_ClientCmdOrig, BL_THISCALL, ec, 1, &a);
    }
}
