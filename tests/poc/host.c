// PoC host for a recompiled 32-bit x86 DLL on 32-bit ARM: no pointer offset,
// guest address == host address. Calls each export and prints the results so they
// can be compared with the same DLL run natively (tests/poc/ref_x86.c).
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "llasm_cpu.h"

void c_testdll_DllEntry(void *);
void c_testdll_t__switch(void *);
void c_testdll_t__float(void *);
void c_testdll_t__int64(void *);
void c_testdll_t__callback(void *);
void c_testdll_t__name(void *);
void c_testdll_t__string(void *);

static _cpu *cpu_state;

void poc_host_log_c(uint32_t msg, uint32_t value)
{
    printf("  host_log(\"%s\", %d)\n", (const char *)(uintptr_t)msg, (int)value);
}

void bl_import_trace_c(uint32_t id, uint32_t sp) { (void)id; (void)sp; }

void bl_import_trap_c(uint32_t id)
{
    fprintf(stderr, "import trap %u\n", id);
    abort();
}

static uint32_t call_conv(void (*entry)(void *), int nargs, const uint32_t *args, int stdcall)
{
    _cpu *cpu = cpu_state;
    for (int i = nargs - 1; i >= 0; i--) {
        esp -= 4;
        *(uint32_t *)REG2PTR(esp) = args[i];
    }
    uint32_t saved = esp;
    entry(cpu);
    if (stdcall) saved += 4 * nargs;
    if (esp != saved) {
        fprintf(stderr, "esp off by %d\n", (int)(esp - saved));
        exit(1);
    }
    if (!stdcall) esp += 4 * nargs;
    return eax;
}

static uint32_t call(void (*entry)(void *), int nargs, const uint32_t *args)
{
    return call_conv(entry, nargs, args, 0);
}

static double st0_double(void)
{
    _cpu *cpu = cpu_state;
    return cpu->_st[cpu->_st_top & 7];
}

#ifdef __vita__
#include <psp2/kernel/processmgr.h>
#include <psp2/io/stat.h>
int _newlib_heap_size_user = 16 * 1024 * 1024;
#endif

int main(void)
{
#ifdef __vita__
    sceIoMkdir("ux0:data/vtmb", 0777);
    if (!freopen("ux0:data/vtmb/poc.txt", "w", stdout)) sceKernelExitProcess(1);
#endif
    static uint8_t stack[256 * 1024] __attribute__((aligned(16)));
    _cpu *cpu = cpu_state = calloc(1, sizeof(_cpu));
    cpu->stack_bottom = stack;
    cpu->stack_top = stack + sizeof(stack);
    cpu->_st_cw = 0x037f;
    esp = PTR2REG(stack + sizeof(stack) - 64);
    eflags = 0x0202;

    uint32_t a3[3] = { 0, 1, 0 };
    printf("DllMain=%u\n", call_conv(c_testdll_DllEntry, 3, a3, 1));

    for (int k = -1; k <= 8; k++) {
        uint32_t a = (uint32_t)k;
        printf("switch(%d)=%d\n", k, (int)call(c_testdll_t__switch, 1, &a));
    }

    double d = 1.5;
    float f = 2.25f;
    uint32_t af[4];
    memcpy(af, &d, 8);
    memcpy(&af[2], &f, 4);
    af[3] = 1000;
    uint32_t top_before = cpu->_st_top;
    call(c_testdll_t__float, 4, af);
    printf("float=%.12f\n", st0_double());
    cpu->_st_top = top_before;

    int64_t x = 123456789012LL, y = -98765;
    uint32_t ai[4];
    memcpy(ai, &x, 8);
    memcpy(&ai[2], &y, 8);
    uint32_t lo = call(c_testdll_t__int64, 4, ai);
    int64_t r = (int64_t)(((uint64_t)edx << 32) | lo);
    printf("int64=%lld\n", (long long)r);

    for (int w = 0; w < 2; w++) {
        uint32_t a[2] = { (uint32_t)w, 12 };
        printf("callback(%d,12)=%d\n", w, (int)call(c_testdll_t__callback, 2, a));
    }

    for (int i = 0; i < 3; i++) {
        uint32_t a = (uint32_t)i * 3;
        uint32_t p = call(c_testdll_t__name, 1, &a);
        printf("name(%d)=%s\n", i * 3, (const char *)(uintptr_t)p);
    }

    char out[64];
    const char *in = "Vampire Bloodlines";
    uint32_t as[2] = { PTR2REG(out), PTR2REG((char *)in) };
    uint32_t n = call(c_testdll_t__string, 2, as);
    printf("string=%u '%s'\n", n, out);
#ifdef __vita__
    fclose(stdout);
    sceKernelExitProcess(0);
#endif
    return 0;
}
