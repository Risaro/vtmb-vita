// Linux host: cc -std=gnu11 -Iruntime runtime/bl_scene_index.c tests/scene_index.c -lz
// Optional arguments: VSC path, BSP path, model name at original index zero.
#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <zlib.h>
#include "bl_scene_index.h"

static unsigned char bsp[23000] = "VBSP\x11";
static unsigned char vsc[32 + 3*64 + 8];
static char map_path[64], cache_path[64];

static void put32(unsigned char *where, uint32_t value)
{
    memcpy(where, &value, sizeof value);
}

static FILE *fixture(char path[64], unsigned char *data, size_t size)
{
    FILE *f = tmpfile();
    assert(f && fwrite(data, 1, size, f) == size && fflush(f) == 0);
    snprintf(path, 64, "/proc/self/fd/%d", fileno(f));
    return f;
}

static int load(size_t size)
{
    FILE *f = fixture(cache_path, vsc, size);
    int result = bl_scene_load(cache_path, map_path);
    fclose(f);
    return result;
}

static void refresh(void)
{
    put32(vsc + 12, crc32(0, vsc + 32, sizeof vsc - 32));
}

int main(int argc, char **argv)
{
    const char name[] = "MODELS\\a\\Test.MDL";
    float position[3] = {1, -0.0f, 4};
    assert(bl_scene_lookup(position, name) == -1);
    FILE *map = fixture(map_path, bsp, sizeof bsp);
    memcpy(vsc, "VSC1", 4);
    put32(vsc + 4, sizeof bsp);
    put32(vsc + 8, crc32(0, bsp, sizeof bsp));
    put32(vsc + 16, 3);
    put32(vsc + 20, 2);
    put32(vsc + 24, 1);
    put32(vsc + 28, 64);
    for (unsigned i = 0; i < 3; i++) {
        unsigned char *r = vsc + 32 + 64*i;
        memcpy(r, position, sizeof position);
        r[36] = i == 2;
        r[40] = 1;
        const char *path = i == 2 ? "b.mdl" : "a/test.mdl";
        put32(r + 56, crc32(0, (const Bytef *)path, strlen(path)));
        put32(r + 60, i);
    }
    refresh();
    assert(load(sizeof vsc) == 3);
    assert(bl_scene_lookup(position, name) == -1); // duplicate origin and name
    assert(bl_scene_lookup(position, "B.mdl") == 2);
    put32(vsc + 32, 0x40000000u); // move first to x=2
    assert(load(sizeof vsc) == 0); // stale payload
    assert(bl_scene_lookup(position, "b.mdl") == -1);
    refresh();
    assert(load(sizeof vsc) == 3);
    position[1] = 0.0f;
    assert(bl_scene_lookup(position, name) == 1);
    assert(bl_scene_lookup(position, "a/test_lit.mdl") == -1);
    char bad_name[128];
    memset(bad_name, 'a', sizeof bad_name);
    assert(bl_scene_lookup(position, bad_name) == -1);
    assert(bl_scene_lookup(NULL, name) == -1 && bl_scene_lookup(position, NULL) == -1);
    position[0] = 2;
    assert(bl_scene_lookup(position, "a/test.mdl") == 0);
    position[0] = 2.001f;
    assert(bl_scene_lookup(position, name) == -1);
    assert(load(sizeof vsc - 1) == 0);
    assert(load(31) == 0);
    vsc[8] ^= 1;
    assert(load(sizeof vsc) == 0);
    vsc[8] ^= 1;
    put32(vsc + 16, 1201);
    assert(load(sizeof vsc) == 0);
    put32(vsc + 16, 3);
    put32(vsc + 24, 3001);
    assert(load(sizeof vsc) == 0);
    put32(vsc + 24, 1);
    const unsigned invalid[] = {32 + 36, 32 + 40, 32 + 60, sizeof vsc - 1};
    for (unsigned i = 0; i < sizeof invalid / sizeof *invalid; ++i) {
        vsc[invalid[i]] ^= 4;
        refresh();
        assert(load(sizeof vsc) == 0);
        vsc[invalid[i]] ^= 4;
    }
    fclose(map);
    if (argc == 4) {
        int n = bl_scene_load(argv[1], argv[2]);
        FILE *f = fopen(argv[1], "rb");
        assert(n > 0 && f && fseek(f, 32, SEEK_SET) == 0);
        assert(fread(position, sizeof position, 1, f) == 1);
        fclose(f);
        assert(bl_scene_lookup(position, argv[3]) == 0);
        printf("%d props, first model matched\n", n);
    }
    puts("scene index passed");
}
