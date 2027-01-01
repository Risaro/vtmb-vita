// Compare split uploads against the original per-pixel and Morton formulas.
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include "bl_file_index.h"
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include "plat.h"
#include "d3d9_pack.h"
#include "d3d9_rows.h"

int plat_gameos_active = 1, plat_gameos_fast = 1;
unsigned plat_gameos_cpus;
static atomic_uint pinned;
unsigned plat_vita_affinity(const char *role, unsigned mask)
{
    assert(!strcmp(role, "bulk") && (mask == 2 || mask == 8));
    atomic_fetch_or(&pinned, mask);
    return mask;
}

static uint8_t input[2 << 20], expected[2 << 20], output[2 << 20];

void d3d_convert_row(uint32_t f, const uint8_t *src, uint8_t *dst, uint32_t w)
{
    assert(f == 21);
    for (uint32_t x = 0; x < w * 4; x++) dst[x] = src[x] ^ 0xab;
}

static void check_rows(unsigned w, unsigned h)
{
    unsigned stride = ((w + 7) & ~7u) * 4;
    struct image_rows job = {output, input, w, h, stride, w * 4 + 8, 21, 4};
    assert(stride * h <= sizeof output && job.pitch * h <= sizeof input);
    for (unsigned kind = 0; kind <= 5; kind++) {
        if (kind == 4) continue;
        memset(expected, 0xad, sizeof expected);
        memset(output, 0xad, sizeof output);
        job.convert = kind == 2;
        job.kind = job.convert ? 0 : kind;
        if (job.kind) d3d_dxt_rows(input, expected, w, h, kind, stride);
        else for (unsigned y = 0; y < h; y++)
            for (unsigned x = 0; x < w*4; x++)
                expected[y*stride+x] = input[y*job.pitch+x] ^ (job.convert ? 0xab : 0);
        image_run_rows(&job, image_copy_rows);
        assert(!memcmp(expected, output, sizeof output));
    }
    job.src = output;
    job.kind = 0;
    memset(output, 240, sizeof output);
    image_run_rows(&job, image_alpha_rows);
    assert(!job.transparent[0] && !job.transparent[1] && !job.transparent[2]);
    output[(h-1)*job.pitch+w*4-1] = 239;
    image_run_rows(&job, image_alpha_rows);
    assert(job.transparent[0] || job.transparent[1] || job.transparent[2]);
}

static void check(enum pack_format fmt, unsigned w, unsigned h)
{
    unsigned n = fmt == PACK_BGR565 ? 3 : 4;
    struct pack_job j = {output, input, w, h, (w + 7) / 8 * 16, w * n + 4, fmt};
    unsigned bytes = fmt == PACK_DXT8 ? 8 : 16;
    // Exercise byte-aligned DXT source and destination and verify guard bytes.
    if (fmt == PACK_DXT8 || fmt == PACK_DXT16) {
        j.src += 1;
        j.dst += 3;
        assert(w * h * bytes + 3 <= sizeof output);
    }
    memset(expected, 0xab, sizeof expected);
    memset(output, 0xab, sizeof output);
    for (unsigned y = 0; y < h; y++)
        for (unsigned x = 0; x < w; x++) {
            if (fmt == PACK_DXT8 || fmt == PACK_DXT16) {
                unsigned m = w < h ? w : h, pos = (w > h ? x / m : y / m) * m * m;
                for (unsigned i = 1; i < m; i <<= 1)
                    pos += ((x & i) * 2 + (y & i)) * i;
                memcpy(expected + 3 + pos * bytes, j.src + (y * w + x) * bytes, bytes);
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

static void *copy_stress(void *unused)
{
    (void)unused;
    static uint8_t dst[300000];
    for (unsigned i = 0; i < 300; i++) {
        unsigned n = sizeof dst - i;
        bl_bulk_move(dst, input + i, n);
        assert(!memcmp(dst, input + i, n));
    }
    return NULL;
}

static void test_bulk(unsigned helpers)
{
    uint32_t v = 0xff807123;
    assert(!bl_bulk_split(output, NULL, 131073, v));
    assert(!bl_bulk_split(output, input, 131071, 0));
    if (helpers) {
        assert(bl_bulk_split(output + 1, NULL, 200004, v));
        for (int i = 0; i < 200004; i += 4) assert(!memcmp(output + 1 + i, &v, 4));
        assert(bl_bulk_split(output, NULL, 200008, 0));
        for (int i = 0; i < 200008; i++) assert(!output[i]);
    }
    memcpy(output, input, 300000);
    bl_bulk_move(output + 101, output, 250000);
    assert(!memcmp(output + 101, input, 250000));
    enum { N = 4243 };
    struct fm_name names[N];
    char keys[N][24];
    for (int i = 0; i < N; i++) {
        snprintf(keys[i], sizeof keys[i], "path%d", (i * 193) % 823);
        names[i] = (struct fm_name){keys[i], i};
    }
    sort_index(names, N);
    uint8_t used[N] = {0};
    for (int i = 0; i < N; i++) {
        if (i) assert(strcmp(names[i-1].name, names[i].name) <= 0);
        assert(!used[names[i].at]++);
        assert(names[i].name == keys[names[i].at]);
    }
    pthread_t thread;
    assert(!pthread_create(&thread, NULL, copy_stress, NULL));
    for (int i = 0; i < 160; i++) check(PACK_DXT16, 128, 128);
    assert(!pthread_join(thread, NULL));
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
    test_bulk(helpers);
    check_rows(1, 3);
    check_rows(513, 511);
    check_rows(512, 513);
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
