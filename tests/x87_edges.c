// Port-specific x87 helpers with the host's default FP environment.
#include <assert.h>
#include <float.h>
#include <math.h>
#include <stdio.h>
#include "llasm_cpu.h"

void bl_x87_frndint(_cpu *);
void bl_x87_fxam(_cpu *);
void bl_x87_ftst(_cpu *);
void bl_x87_fsincos(_cpu *);
void bl_x87_fstp80(_cpu *, uint32_t);
void bl_x87_fld80(_cpu *, uint32_t);
int nat_x_fist(float);
int32_t nat_ftol(double);

static void rounding(void)
{
    static const double values[] = {-2.5, -1.5, -0.5, 0.5, 1.5, 2.5};
    static const double expected[4][6] = {
        {-2, -2, -0., 0, 2, 2}, {-3, -2, -1, 0, 1, 2},
        {-2, -1, -0., 1, 2, 3}, {-2, -1, -0., 0, 1, 2}
    };
    for (unsigned mode = 0; mode < 4; mode++) {
        _cpu c = {._st_cw = 0x37f | (mode << 10)};
        for (unsigned i = 0; i < sizeof values / sizeof *values; i++) {
            c._st[0] = values[i];
            bl_x87_frndint(&c);
            assert(c._st[0] == expected[mode][i]);
            assert(signbit(c._st[0]) == signbit(expected[mode][i]));
            assert(nat_x_fist(values[i]) == expected[0][i]);
            assert(nat_ftol(values[i]) == expected[3][i]);
        }
    }
    assert(nat_ftol(0x1p32 + 3.5) == 3);
    assert(nat_ftol(-2147483648.75) == INT32_MIN);
    assert(nat_ftol(INFINITY) == 0 && nat_ftol(NAN) == 0);
}

int main(void)
{
    rounding();
    static const struct { double v; unsigned fxam, ftst; } cases[] = {
        {0., 0x4000, 0x4000}, {-0., 0x4200, 0x4000},
        {DBL_TRUE_MIN, 0x4400, 0}, {-DBL_TRUE_MIN, 0x4600, 0x100},
        {DBL_MIN, 0x400, 0}, {DBL_MAX, 0x400, 0},
        {INFINITY, 0x500, 0}, {-INFINITY, 0x700, 0x100}, {NAN, 0x100, 0x4500}
    };
    // Guest addresses are 32-bit. Link this static buffer below 4 GiB.
    static unsigned char packed[10];
    assert((uintptr_t)packed <= UINT32_MAX);
    _cpu c = {._st_top = 7};
    for (unsigned i = 0; i < sizeof cases / sizeof *cases; i++) {
        const double v = cases[i].v;
        c._st[7] = v;
        bl_x87_fstp80(&c, PTR2REG(packed));
        assert(c._st_top == 0);
        c._st[7] = 1.;
        bl_x87_fld80(&c, PTR2REG(packed));
        assert(c._st_top == 7);
        assert(isnan(v) ? isnan(c._st[7]) : c._st[7] == v && signbit(c._st[7]) == signbit(v));
        bl_x87_fxam(&c);
        assert(c._st_sw_cond == cases[i].fxam);
        bl_x87_ftst(&c);
        assert(c._st_sw_cond == cases[i].ftst);
    }
    c._st_top = 0;
    c._st[0] = 0.5;
    bl_x87_fsincos(&c);
    assert(c._st_top == 7);
    assert(fabs(c._st[7] - 0.8775825618903727) < 2 * DBL_EPSILON);
    assert(fabs(c._st[0] - 0.4794255386042030) < 2 * DBL_EPSILON);
    puts("guest x87 rounding, conversion, classification and trigonometry passed");
}
