// Linux stand, modules built with X87_REGS=check: every register the SSA build would keep across a call is compared
// with the one the callee left. Reports each (caller, register) once; BL_REGS_REPORT=1 prints the number of checks.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
static uint64_t checks, wrong;
static void report(void) { fprintf(stderr, "[regs] %llu comparisons, %llu wrong\n", (unsigned long long)checks, (unsigned long long)wrong); }
void bl_regs_check(void *vcpu, uint32_t fn, uint32_t callee, uint32_t tag, uint32_t expect)
{
    static const char *const name[] = {"eax", "ecx", "edx", "ebx", "esp", "ebp", "esi", "edi", "flags"};
    static uint64_t seen[65536];
    uint32_t f = tag & 255, got = ((uint32_t *)vcpu)[f];
    if (!checks++) atexit(report);
    if (__builtin_expect(got == expect, 1)) return;
    wrong++;
    uint64_t key = (uint64_t)fn << 8 | f | 1ull << 60;
    uint32_t h = (uint32_t)((key * 0x9E3779B97F4A7C15ull) >> 48);
    while (seen[h] && seen[h] != key) h = (h + 1) & 65535;
    if (seen[h]) return;
    seen[h] = key;
    fprintf(stderr, "[regs] caller %#x callee %#x %s: expected %#x, got %#x\n", fn, callee, name[f], expect, got);
}
