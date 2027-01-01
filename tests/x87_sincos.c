#include <assert.h>
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "llasm_cpu.h"

void live(_cpu *);
void pair(_cpu *);
void bl_x87_fsincos(_cpu *);

int main(void)
{
    const double edges[] = {0., -0., 0.125, -1.5, 1.e15, DBL_MIN, DBL_TRUE_MIN,
                            DBL_MAX, INFINITY, -INFINITY, NAN};
    for (unsigned top = 0; top < 8; ++top) {
        for (unsigned i = 0; i < 2048; ++i) {
            double x = i < sizeof(edges) / sizeof(*edges) ? edges[i] : (i - 1024.) * 0.01235;
            _cpu a = {._st_top = top, ._st_cw = 0x37f, ._st_sw_cond = 0x4100};
            a._st[top] = x;
            _cpu b = a;
            bl_x87_fsincos(&a);
            live(&b);
            assert(!memcmp(&a, &b, sizeof a));
            float input = (float)x;
            memcpy(&b, &input, 4);
            unsigned j = (top + 6) & 7;
            a._st[(j+1)&7] = input;
            bl_x87_fsincos(&a);
            float result[2] = {(float)a._st[j], (float)a._st[(j+1)&7]};
            pair(&b);
            assert(!memcmp(result, &b, sizeof result));
            assert(b._st_top == ((top + 7) & 7) && b._st_cw == 0x37f && b._st_sw_cond == 0x4100);
        }
    }
    puts("16384 live and 16384 balanced FSINCOS cases passed");
}
