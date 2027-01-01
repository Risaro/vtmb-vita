// BL_PHASES=1: one table of where a game frame goes (bl_phase.c). Off, each of these is one test.
#pragma once
#include <stdint.h>

enum bl_phase {
    PHASE_INPUT, PHASE_SERVER, PHASE_CLIENT, PHASE_SCREEN, PHASE_REST,                     // game thread, by the engine's clock
    PHASE_PHYSICS, PHASE_SUBMIT, PHASE_WAIT_FRAME, PHASE_WAIT_OTHER,                       // within those
    PHASE_R_DRAW, PHASE_R_PRESENT, PHASE_R_AGAIN, PHASE_R_QUEUE,                           // render thread
    PHASE_G_GAME, PHASE_G_COPY, PHASE_G_AGAIN,                                             // graphics chip
    PHASE_FIXED
};
extern int bl_phases;
extern unsigned bl_phase_things;                       // renderables left to draw (bl_occlude.c)
void bl_phase_start(void);                             // game thread, before the renderer
void bl_phase_put(enum bl_phase p, uint64_t us);       // any thread
void bl_phase_picture(int again);                      // render thread: a picture sent to the display, of an earlier moment or the frame itself
void bl_phase_flip(void);                              // it is on the screen
void bl_phase_frame(void *cpu, unsigned draws);        // game thread, each present
static inline void bl_phase_time(enum bl_phase p, uint64_t us) { if (bl_phases) bl_phase_put(p, us); }
