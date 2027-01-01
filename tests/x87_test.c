// Unit test of SR's x87 helpers as the runtime builds them: fld, fmul, fcom, fst,
// fnstsw (the MaterialSystem lightmap-table pattern).
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "llasm_cpu.h"

#define EXTERNC
#define CCALL
EXTERNC void x87_fld_float(_cpu *cpu, int32_t num);
EXTERNC void x87_fmul_float(_cpu *cpu, int32_t num);
EXTERNC void x87_fcom_float(_cpu *cpu, int32_t num);
EXTERNC int32_t x87_fst_float(_cpu *cpu);
EXTERNC int32_t x87_fstp_float(_cpu *cpu);
EXTERNC uint32_t x87_fnstsw_void(_cpu *cpu);

static int32_t f2i(float f) { int32_t i; memcpy(&i, &f, 4); return i; }
static float i2f(int32_t i) { float f; memcpy(&f, &i, 4); return f; }

int main(void)
{
    static _cpu cpu;
    cpu._st_cw = 0x037f;
    float vals[] = { 0.25f, 0.999f, 1.0f, 1.5f };
    for (int k = 0; k < 4; k++) {
        x87_fld_float(&cpu, f2i(vals[k]));
        x87_fmul_float(&cpu, f2i(1.0f));
        x87_fcom_float(&cpu, f2i(1.0f));
        int32_t st = x87_fst_float(&cpu);
        uint32_t sw = x87_fnstsw_void(&cpu);
        int keep = (sw >> 8) & 0x41;
        printf("v=%g stored=%g sw=%04x keep=%s (expect %s)\n", vals[k], i2f(st), sw & 0xffff, keep ? "yes" : "no",
               vals[k] <= 1.0f ? "yes" : "no");
        assert(st == f2i(vals[k]));
        assert(!!keep == (vals[k] <= 1.0f));
        int32_t popped = x87_fstp_float(&cpu);
        assert(popped == st && cpu._st_top == 0);
    }
    return 0;
}
