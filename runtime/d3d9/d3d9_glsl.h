// D3D9 shaders and fixed-function stages to GLSL ES 1.00 (d3d9_glsl.c).
#pragma once
#include "d3d9_shader.h"

// GLSL source (malloc'd); NULL and err on failure.
char *d3d_shader_glsl(const uint32_t *code, const struct d3d_shader_variant *v, char *err, int errlen);
char *d3d_ff_ps_glsl(const struct d3d_ff_ps *k, const struct d3d_shader_variant *v, char *err, int errlen);
char *d3d_ff_vs_glsl(const struct d3d_ff_vs *k, char *err, int errlen);
