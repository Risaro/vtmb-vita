// Verify the register map independently of the Vita shader compiler.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "d3d9_cg.h"
#include "d3d9_glsl.h"

_Noreturn void bl_fatal(const char *fmt, ...) { abort(); }

static void check(unsigned pixel, unsigned count, unsigned step)
{
    char input[8192];
    unsigned limit = pixel ? 224 : 256;
    const char *name = pixel ? "pc" : "c";
    int n = snprintf(input, sizeof input, "uniform vec4 %s[%u];\nvoid main() {\n", name, limit);
    unsigned indices[512];
    int seen[256] = {0};
    for (unsigned i = 0; i < count; ++i) {
        indices[i] = limit - 1 - ((i * step) % limit);
        seen[indices[i]] = 1;
        n += snprintf(input + n, sizeof input - n, " %s[%u];\n", name, indices[i]);
    }
    strcpy(input + n, "}\n");
    char *cg = d3d_glsl_to_cg(input, pixel);
    struct cg_registers map;
    d3d_cg_pack(cg, pixel, &map);
    unsigned expected = 0;
    for (unsigned i = 0; i < limit; i++)
        if (seen[i]) assert(map.source[expected++] == i);
    assert(map.count == expected && map.extent == limit);
    char *decl = strstr(cg, "uniform vec4 ");
    assert(decl && strtoul(strchr(decl, '[') + 1, NULL, 10) == expected);
    char *p = strstr(decl, "void main()");
    for (unsigned i = 0; i < count; ++i) {
        p = strchr(p, '[');
        assert(p);
        unsigned reg = strtoul(++p, NULL, 10);
        assert(reg < map.count && map.source[reg] == indices[i]);
    }
    free(cg);
}

static void translated(void)
{
    char err[256] = {0};
    struct cg_registers map;
    for (unsigned transformed = 0; transformed < 2; transformed++) {
        struct d3d_ff_vs key = {.positiont = transformed, .tex_mask = 1};
        char *glsl = d3d_ff_vs_glsl(&key, err, sizeof err);
        assert(glsl);
        char *cg = d3d_glsl_to_cg(glsl, 0);
        d3d_cg_pack(cg, 0, &map);
        assert(map.count == (transformed ? 1 : 4));
        free(cg);
        free(glsl);
    }
    struct d3d_shader_variant variant = {0};
    struct d3d_ff_ps key = {.colorop = {2, 1}, .colorarg = {{0, 3}}, .alphaop = {1}};
    char *glsl = d3d_ff_ps_glsl(&key, &variant, err, sizeof err);
    assert(glsl);
    char *cg = d3d_glsl_to_cg(glsl, 1);
    d3d_cg_pack(cg, 1, &map);
    assert(map.count == 1 && map.source[0] == 0);
    assert(strstr(glsl, "discard;") && strstr(glsl, "mix(bl_fogc"));
    variant.omit_alpha_fog = 1;
    char *simple = d3d_ff_ps_glsl(&key, &variant, err, sizeof err);
    assert(simple && !strstr(simple, "discard;") && !strstr(simple, "mix(bl_fogc"));
    assert(strstr(simple, "gl_FragColor = clamp(oc0"));
    char *translated = d3d_glsl_to_cg(simple, 1);
    assert(translated && !strstr(translated, "discard;"));
    free(translated);
    free(simple);
    variant.omit_alpha_fog = 0;
    free(cg);
    free(glsl);
    // vs_1_1: add oPos, c90, c2
    const uint32_t shader[] = {0xfffe0101, 2, 0xc00f0000, 0xa0e4005a, 0xa0e40002, 0xffff};
    glsl = d3d_shader_glsl(shader, &variant, err, sizeof err);
    assert(glsl);
    cg = d3d_glsl_to_cg(glsl, 0);
    d3d_cg_pack(cg, 0, &map);
    assert(map.count == 2 && map.source[0] == 2 && map.source[1] == 90);
    free(cg);
    free(glsl);
}

int main(void)
{
    translated();
    for (unsigned pixel = 0; pixel <= 1; pixel++) {
        check(pixel, 1, 1);
        check(pixel, 32, 13);
        check(pixel, 512, 1);
        check(pixel, 512, 8);
    }
    const char *fallback[] = {
        "uniform vec4 c[256];\n c[16]+c[int(a.x)]",
        "uniform vec4 c[256];\n c[244]+c[256]",
        "uniform vec4 c[256];\n pc[9]+abc[2]",
        "uniform vec4 c[256];\n c[1]+c[3+2]",
        "uniform vec4 c[256];\n c[9",
        "uniform vec4 c[8];\n c[7]"
    };
    for (unsigned i = 0; i < sizeof fallback / sizeof *fallback; i++) {
        char *cg = strdup(fallback[i]);
        struct cg_registers map;
        d3d_cg_pack(cg, 0, &map);
        assert(!map.count && !strcmp(cg, fallback[i]));
        free(cg);
    }
    char source[] = "uniform vec4 c[256];\n c[22]+pc[17]+abc[4]+c[22]";
    struct cg_registers map;
    d3d_cg_pack(source, 0, &map);
    assert(map.count == 1 && map.source[0] == 22);
    assert(strstr(source, "c[0 ]+pc[17]+abc[4]+c[0 ]"));
}
