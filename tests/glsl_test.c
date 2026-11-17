// Finds D3D9 shader bytecode inside files (the stdshader DLLs embed theirs), translates
// each to GLSL ES 1.00 in a few variants and writes them out for glslangValidator.
//   glsl_test <outdir> <file>...      -> <outdir>/<n>.vert|.frag, prints a summary
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "d3d9_glsl.h"
#include "d3d9_shader.h"

static int plausible(const uint32_t *t, size_t words, size_t *len)
{
    uint32_t v = t[0];
    int pixel = (v >> 16) == 0xFFFF, vertex = (v >> 16) == 0xFFFE;
    uint32_t major = (v >> 8) & 255, minor = v & 255;
    if (!(pixel || vertex) || major < 1 || major > 2 || minor > 4) return 0;
    for (size_t i = 1; i < words && i < 65536; i++)
        if (t[i] == 0x0000FFFF) {
            if (i < 3) return 0;
            *len = i + 1;
            return 1;
        }
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 3) return 2;
    int n = 0, ok = 0, bad = 0;
    for (int a = 2; a < argc; a++) {
        FILE *f = fopen(argv[a], "rb");
        if (!f) continue;
        fseek(f, 0, SEEK_END);
        long size = ftell(f);
        fseek(f, 0, SEEK_SET);
        uint8_t *buf = malloc((size_t)size + 4);
        if (fread(buf, 1, (size_t)size, f) != (size_t)size) size = 0;
        fclose(f);
        for (long off = 0; off + 8 <= size; off += 4) {
            const uint32_t *t = (const uint32_t *)(buf + off);
            size_t len;
            if (!plausible(t, (size_t)(size - off) / 4, &len)) continue;
            struct d3d_shader_info info;
            char err[256] = "";
            if (d3d_shader_parse(t, &info, err, sizeof err)) continue;  // not a shader after all
            struct d3d_shader_variant v[3];
            memset(v, 0, sizeof v);
            for (int i = 0; i < D3D_SHADER_MAX_SAMPLERS; i++) v[1].tex_kind[i] = D3D_TEX_CUBE, v[2].projected[i] = 4;
            for (int k = 0; k < (info.pixel ? 3 : 1); k++) {
                char *src = d3d_shader_glsl(t, &v[k], err, sizeof err);
                if (!src) {
                    printf("FAIL %s+%lx v%d: %s\n", argv[a], off, k, err);
                    bad++;
                    continue;
                }
                char path[1024];
                snprintf(path, sizeof path, "%s/%04d_%s_%lx_v%d.%s", argv[1], n, strrchr(argv[a], '/') ? strrchr(argv[a], '/') + 1 : argv[a],
                         off, k, info.pixel ? "frag" : "vert");
                FILE *o = fopen(path, "w");
                fputs(src, o);
                fclose(o);
                free(src);
                ok++;
            }
            n++;
            off += (long)(len - 1) * 4;
        }
        free(buf);
    }
    printf("%d shaders, %d translations, %d failed\n", n, ok, bad);
    return bad != 0;
}
