#include "bl_tree.h"
#include "plat.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <time.h>

uint64_t plat_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000ull + t.tv_nsec / 1000;
}
void plat_log(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    puts("");
}
void __cyg_profile_func_enter(void *, void *);
void __cyg_profile_func_exit(void *, void *);

int main(void)
{
    setenv("BL_BENCH_MODE", "call_tree", 1);
    bl_tree_register(0);
    bl_tree_frame(360);
    bl_tree_guest_enter((void*)0x1234);
    bl_tree_guest_enter((void*)0x1234);
    __cyg_profile_func_enter((void*)0x5678, NULL);
    usleep(30000);
    __cyg_profile_func_exit((void*)0x5678, NULL);
    bl_tree_guest_leave((void*)0x1234);
    bl_tree_guest_leave((void*)0x1234);
    bl_tree_frame(540);
    return 0;
}
