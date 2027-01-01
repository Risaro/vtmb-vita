// The stages with only what passes between them (d3d_cg_link), and the pixel tail for one fog mode and alpha comparison.
//   clang -O1 -Iruntime -Iruntime/d3d9 tests/cg_link_test.c runtime/d3d9/d3d9_cg.c runtime/d3d9/d3d9_glsl.c -lm -o link && ./link
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "d3d9_cg.h"
#include "d3d9_glsl.h"
_Noreturn void bl_fatal(const char *fmt, ...) { (void)fmt; abort(); }

static void expect(const char *glsl, const char *want)
{
    char *cg = d3d_glsl_to_cg(glsl, 1), got[12];
    struct cg_link l;
    d3d_cg_reads(cg, &l);
    for (int i = 0; i < 11; i++) got[i] = (char)('0' + l.n[i]);
    got[11] = 0;
    if (strcmp(got, want)) { printf("reads %s, not %s:\n%s\n", got, want, strstr(cg, "void main")); exit(1); }
    char *p = d3d_cg_link(cg, 1, &l, 0);
    assert(p);
    for (int i = 0; i < 11; i++) if (!l.n[i]) assert(strstr(p, "(0.0)\n"));
    free(p), free(cg);
}

int main(void)
{
    char err[256];
    struct d3d_shader_variant v = { .omit_alpha_fog = 1 };
    // ps_1_1: tex t0; mul r0, t0, v0
    const uint32_t a[] = { 0xffff0101, 0x42, 0xb00f0000, 5, 0x800f0000, 0xb0e40000, 0x90e40000, 0xffff };
    char *g = d3d_shader_glsl(a, &v, err, sizeof err);
    assert(g), expect(g, "40200000000"), free(g);
    // The same with fog, and with an alpha test
    v.omit_alpha_fog = D3D_TAIL_OWN | 1 << 4 | 8, g = d3d_shader_glsl(a, &v, err, sizeof err);
    assert(!strstr(g, "discard") && strstr(g, "bl_fogc.xyz, oc0.xyz, clamp(v_fog.x")), expect(g, "40200000002"), free(g);
    v.omit_alpha_fog = D3D_TAIL_OWN | 7, g = d3d_shader_glsl(a, &v, err, sizeof err);
    assert(strstr(g, "if (!(oc0.w >= bl_alpha.x - 0.5 / 255.0)) discard;") && !strstr(g, "mix(bl_fogc")), expect(g, "40200000000"), free(g);
    v.omit_alpha_fog = 0, g = d3d_shader_glsl(a, &v, err, sizeof err), expect(g, "40200000002"), free(g);
    // Projected by w: all four
    v.omit_alpha_fog = 1, v.projected[0] = 4, g = d3d_shader_glsl(a, &v, err, sizeof err), expect(g, "40400000000"), free(g);
    v.projected[0] = 0, v.tex_kind[0] = D3D_TEX_CUBE, g = d3d_shader_glsl(a, &v, err, sizeof err), expect(g, "40300000000"), free(g);
    v.tex_kind[0] = 0;
    // ps_2_0: dcl t0, t2, s0; texld r0, t0, s0; mul r0, r0, t2; mov oC0, r0
    const uint32_t b[] = { 0xffff0200, 0x0200001f, 0x80000000, 0xb00f0000, 0x0200001f, 0x80000000, 0xb00f0002, 0x0200001f, 0x90000000, 0xa00f0800,
                           0x03000042, 0x800f0000, 0xb0e40000, 0xa0e40800, 0x03000005, 0x800f0000, 0x80e40000, 0xb0e40002,
                           0x02000001, 0x800f0800, 0x80e40000, 0xffff };
    g = d3d_shader_glsl(b, &v, err, sizeof err);
    if (!g) puts(err);
    assert(g), expect(g, "00204000000");
    // The vertex side hands over just those
    char *pc = d3d_glsl_to_cg(g, 1);
    struct cg_link l;
    d3d_cg_reads(pc, &l);
    struct d3d_ff_vs k = { .tex_mask = 1 };
    char *vg = d3d_ff_vs_glsl(&k, err, sizeof err), *vc = d3d_glsl_to_cg(vg, 0), *lv = d3d_cg_link(vc, 0, &l, 0);
    assert(lv && strstr(lv, "varying out float2 v_t0_o : TEXCOORD0;") && strstr(lv, "v_t0_o = v_t0.xy;") && strstr(lv, "varying out float4 v_t2_o : TEXCOORD2;"));
    assert(!strstr(lv, "v_t1_o") && !strstr(lv, "v_d0_o") && !strstr(lv, "v_fog_o") && strstr(lv, "static float gl_PointSize;"));
    puts(strstr(lv, "void main")), puts(strstr(pc, "varying in vec4 v_d0"));
    free(g), free(pc), free(vg), free(vc), free(lv);
    puts("ok");
    return 0;
}
