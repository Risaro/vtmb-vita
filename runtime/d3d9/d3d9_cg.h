// GLSL from d3d9_glsl.c to SceShaccCg's Cg (d3d9_cg.c).
#pragma once

// Cg source (malloc'd) for the GLSL text of one shader stage.
char *d3d_glsl_to_cg(const char *glsl, int pixel);
