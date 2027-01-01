// Compare split uploads against the original per-pixel and Morton formulas.
#include <assert.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include "plat.h"
#include "d3d9_pack.h"

int plat_gameos_active = 1, plat_gameos_fast = 1;
unsigned plat_gameos_cpus;
static atomic_uint pinned;
unsigned plat_vita_affinity(const char *role, unsigned mask)
{
    assert(!strcmp(role, "texture") && (mask == 2 || mask == 8));
    atomic_fetch_or(&pinned, mask);
    return mask;
}

static uint8_t input[2 << 20], expected[2 << 20], output[2 << 20];

static void check(enum pack_format fmt, unsigned w, unsigned h)
{
    unsigned n = fmt == PACK_BGR565 ? 3 : 4;
    struct pack_job j = {output, input, w, h, (w + 7) / 8 * 16, w * n + 4, fmt};
    unsigned bytes = fmt == PACK_DXT8 ? 8 : 16;
    memset(expected, 0xab, sizeof expected);
    memset(output, 0xab, sizeof output);
    for (unsigned y = 0; y < h; y++)
        for (unsigned x = 0; x < w; x++) {
            if (fmt == PACK_DXT8 || fmt == PACK_DXT16) {
                unsigned m = w < h ? w : h, pos = (w > h ? x / m : y / m) * m * m;
                for (unsigned i = 1; i < m; i <<= 1)
                    pos += ((x & i) * 2 + (y & i)) * i;
                memcpy(expected + pos * bytes, input + (y * w + x) * bytes, bytes);
            } else {
                const uint8_t *p = input + y * j.pitch + x * n;
                uint16_t pixel = 0;
                if (fmt == PACK_BGRA4444) {
                    for (int k = 0; k < 4; k++) pixel |= ((p[k] * 15 + 127) / 255) << (4 * k);
                } else pixel = (p[2] >> 3) << 11 | (p[1] >> 2) << 5 | (p[0] >> 3);
                memcpy(expected + y * j.stride + x * 2, &pixel, 2);
            }
        }
    d3d_pack(&j);
    assert(!memcmp(expected, output, sizeof output));
}

int main(int argc, char **argv)
{
    assert(argc == 2 || argc == 3);
    unsetenv("BL_MESH_WORKERS");
    plat_gameos_cpus = atoi(argv[1]);
    unsetenv("BL_MESH_WORKERS");
    unsetenv("BL_TEX_WORKERS");
    unsigned helpers = !!(plat_gameos_cpus & 2) + !!(plat_gameos_cpus & 8);
    plat_gameos_active = 0;
    assert(!d3d_pack_init());
    plat_gameos_active = 1;
    setenv("BL_TEX_WORKERS", "0", 1);
    assert(!d3d_pack_init());
    unsetenv("BL_TEX_WORKERS");
    if (argc > 2) setenv("BL_MESH_WORKERS", "1", 1);
    assert(d3d_pack_init() == helpers);
    for (size_t i = 0; i < sizeof input; i++) input[i] = rand();
    for (int k = 0; k < 8; k++) {
        input[0] ^= 0xff;
        for (int fmt = PACK_BGR565; fmt <= PACK_BGRA4444; fmt++) {
            check(fmt, 513, 257);
            check(fmt, 13, 7);
        }
        for (int fmt = PACK_DXT8; fmt <= PACK_DXT16; fmt++) {
            check(fmt, 256, 128);
            check(fmt, 64, 256);
            check(fmt, 128, 128);
            check(fmt, 1, 8);
            check(fmt, 4, 1);
        }
    }
    for (unsigned i = 0; i < 500; i++) {
        unsigned size = 16384 + (i*12347u) % (sizeof input - 16384 - 32);
        struct mesh_copy m = {output + 3, input + 1, size};
        memset(output, 0x55, size + 8);
        if (!helpers || argc <= 2) {
            assert(!d3d_mesh_begin(&m));
            continue;
        }
        assert(d3d_mesh_begin(&m));
        assert(!d3d_mesh_begin(&m));
        d3d_mesh_join();
        assert(!memcmp(output+3, input+1, size));
        assert(output[2] == 0x55 && output[size+3] == 0x55);
    }
    assert(atomic_load(&pinned) == (plat_gameos_cpus & 10));
}
