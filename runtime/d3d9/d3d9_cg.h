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

// What the pixel program reads of the eleven values between the stages: components (0-4) of v_d0, v_d1, v_t0..v_t7, v_fog.
struct cg_link { uint8_t n[11]; };
void d3d_cg_reads(const char *pixel_cg, struct cg_link *link);
// The stage with only those declared; points: the vertex program keeps its point size. NULL: cannot be done, use the text as it is.
char *d3d_cg_link(const char *cg, int pixel, const struct cg_link *link, int points);
