// What both renderers need of a draw: its vertex layout, shader text and formats (defined in d3d9_render_gl.c).
#pragma once
#include "d3d9_glsl.h"
#include "d3d9_state.h"

struct element { uint16_t stream, offset; uint8_t type, method, usage, index; };

struct shader_src {
    char *text;
    struct d3d_shader_info info;
    int relative;  // reads constants with relative addressing: upload them all
};

int d3d_vertex_elements(struct d3d_state *s, struct element *e, int max);
const struct shader_src *d3d_shader_text(uint64_t serial, const struct d3d_shader_variant *v, const uint32_t *code,
                                         const struct d3d_ff_ps *ffp, const struct d3d_ff_vs *ffv, int pixel);
const struct d3d_shader_info *d3d_shader_info_of(int ps, uint64_t serial, const uint32_t *code);
char *d3d_swizzle_colors(char *src, uint16_t bgra);
int d3d_highest_const(const struct d3d_shader_info *info, int max);
int d3d_ff_ps_index(const struct d3d_ff_ps *k);
int d3d_ff_vs_index(const struct d3d_ff_vs *k);
void d3d_convert_row(uint32_t f, const uint8_t *src, uint8_t *dst, uint32_t w);
void d3d_dxt_decode(const uint8_t *src, uint8_t *dst, uint32_t w, uint32_t h, int kind);
void d3d_mat_mul(const float *a, const float *b, float *out);
