#pragma once
#include <stdint.h>
void bl_prof_frame(void);               // each present
uint32_t bl_prof_mark(uint32_t id);     // the game thread is in runtime code `id` (< 64); returns what to put back
enum { PROF_DRAW = 1, PROF_DRAW_UP, PROF_PRESENT, PROF_CLEAR, PROF_IMAGE, PROF_BUFFER, PROF_STRETCH, PROF_PACK };
