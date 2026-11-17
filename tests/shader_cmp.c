// Prints a shader's GLSL (ours) and MSL (the reference's translator) side by side.
//   shader_cmp <file.bin> [glsl|msl]
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "d3d9_glsl.h"
#include "d3d9_shader.h"

int main(int argc, char **argv)
{
    FILE *f = fopen(argv[1], "rb");
    if (!f) return 1;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint32_t *t = calloc(1, (size_t)n + 8);
    if (fread(t, 1, (size_t)n, f) != (size_t)n) return 1;
    fclose(f);
    t[n / 4] = 0x0000FFFF;
    struct d3d_shader_variant v;
    memset(&v, 0, sizeof v);
    char err[256] = "";
    const char *what = argc > 2 ? argv[2] : "glsl";
    char *s = !strcmp(what, "msl") ? d3d_shader_msl(t, &v, err, sizeof err) : d3d_shader_glsl(t, &v, err, sizeof err);
    if (!s) {
        printf("FAIL %s\n", err);
        return 1;
    }
    puts(s);
    return 0;
}
