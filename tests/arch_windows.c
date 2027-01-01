#include <assert.h>
#include <math.h>
#include "bl_arch_bench.h"

int main(void)
{
    const double previous[10] = {1,0,2,4,7};
    double current[10] = {22,0,23,26,30,11,12,13,16,17};
    struct bl_phase_window w = {0};
    for (int i=0; i<60; i++) bl_phase_add(&w,previous,current);
    assert(w.frames==60 && w.invalid==0);
    for (int i=0; i<6; i++) assert(w.elapsed[i]==60*(i+1));
    current[8]=10;
    bl_phase_add(&w,previous,current);
    current[8]=NAN;
    bl_phase_add(&w,previous,current);
    current[0]=0;
    bl_phase_add(&w,previous,current);
    assert(w.frames==60 && w.invalid==3);
    for (int i=0; i<6; i++) assert(w.elapsed[i]==60*(i+1));
}
