// The game's interface (engine 2010D370: every vgui panel laid out and painted) is drawn anew every other frame. In
// between, the draws of the last one are repeated from the render thread's queue (d3d9_render_mt.c).
// BL_HUD_SKIP=0: painted every frame, as the original; n: painted every n + 1 frames.
#include <stdint.h>
#include <stdlib.h>

#include "bl_vm.h"
#include "d3d9/d3d9_render_mt.h"

extern void engine_VGuiPaintOrig(void *cpu);

void bl_engine_VGuiPaint(void *cpu)
{
    static int skip = -1, repeated;
    if (skip < 0) skip = getenv("BL_HUD_SKIP") ? atoi(getenv("BL_HUD_SKIP")) : 1;
    d3d_world_done();
    if (repeated < skip && d3d_tape_play()) {
        repeated++;
        return;
    }
    repeated = 0;
    if (skip) d3d_tape_begin();
    bl_call_guest(cpu, bl_h2g((void *)engine_VGuiPaintOrig), BL_CDECL, 0, 0, NULL);
    if (skip) d3d_tape_end();
}
