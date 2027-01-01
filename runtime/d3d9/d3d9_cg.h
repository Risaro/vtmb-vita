// GLSL from d3d9_glsl.c to SceShaccCg's Cg (d3d9_cg.c).
#pragma once

// Cg source (malloc'd) for the GLSL text of one shader stage.
char *d3d_glsl_to_cg(const char *glsl, int pixel);

#include <stdint.h>

// Mapping belongs to the source program, not the compiled shader. Different
// register sets may generate exactly the same packed shader text.
struct cg_registers {
    uint16_t count, extent;
    uint8_t source[256];
};
void d3d_cg_pack(char *cg, int pixel, struct cg_registers *map);
