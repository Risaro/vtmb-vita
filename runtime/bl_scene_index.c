// Startup-only index for tools/vita_benchmark/scene_cache.py (little endian).
#include "bl_scene_index.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <zlib.h>

enum { MAX_PROPS = 1200, MAX_REFS = 3000, BUCKETS = 2048 };
struct header {
    char magic[4];
    uint32_t size, bsp_crc, payload_crc, props, models, refs, stride;
};
struct record {
    uint32_t xyz[3], angles[3];  // IEEE-754 bits
    int16_t mins[3], maxs[3];
    uint16_t model, first, count;
    uint8_t solid, flags;
    int32_t skin;
    uint32_t fade[2], key, id;
};
struct reference {
    uint16_t leaf;
    int16_t cluster;
    uint16_t area, reserved;
};
_Static_assert(sizeof(struct header) == 32 && sizeof(struct record) == 64 &&
               sizeof(struct reference) == 8, "VSC1 layout");

// 25,696 bytes including the streaming buffer (aliased before installation).
static struct slot { uint32_t xyz[3], key; } slots[MAX_PROPS];
static uint16_t heads[BUCKETS], next_slot[MAX_PROPS];  // 1-based, zero ends chain
static int loaded;

static int at_end(FILE *f)
{
    return fgetc(f) == EOF && !ferror(f);
}

static int match_bsp(const char *path, const struct header *h)
{
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    uint32_t left = h->size;
    uLong crc = 0;
    unsigned char *buf = (unsigned char *)slots;
    while (left) {
        size_t n = left < sizeof slots ? left : sizeof slots;
        if (fread(buf, 1, n, f) != n) break;
        if (left == h->size && memcmp(buf, "VBSP\x11\0\0\0", 8)) break;
        crc = crc32(crc, buf, (uInt)n);
        left -= n;
    }
    int ok = !left && crc == h->bsp_crc && at_end(f);
    fclose(f);
    return ok;
}

static int finite_bits(uint32_t bits)
{
    return (bits & 0x7f800000u) != 0x7f800000u;
}

static unsigned bucket(uint32_t xyz[3])
{
    // Match exact coordinates except signed zeros. Defer path normalization
    // and hashing until a full origin match, skipping most unrelated draws.
    for (unsigned j = 0; j < 3; j++)
        if (!(xyz[j] & 0x7fffffffu)) xyz[j] = 0;
    uint32_t hash = xyz[0] * 0x9e3779b1u ^ xyz[1] * 0x85ebca77u ^ xyz[2] * 0xc2b2ae3du;
    return (hash ^ (hash >> 16)) & (BUCKETS - 1);
}

static int read_index(FILE *f, const char *bsp_path)
{
    struct header h;
    if (fread(&h, sizeof h, 1, f) != 1 || memcmp(h.magic, "VSC1", 4) ||
        h.stride != sizeof(struct record) || !h.props || h.props > MAX_PROPS ||
        !h.models || h.models > UINT16_MAX || h.refs > MAX_REFS ||
        h.size < 1036 || h.size > (128u << 20) || !match_bsp(bsp_path, &h)) return 0;

    memset(heads, 0, sizeof heads);
    uLong crc = 0;
    for (unsigned i = 0; i < h.props; i++) {
        struct record r;
        if (fread(&r, sizeof r, 1, f) != 1 || r.id != i || r.model >= h.models ||
            r.first + r.count > h.refs || !finite_bits(r.fade[0]) || !finite_bits(r.fade[1]))
            return 0;
        for (unsigned j = 0; j < 3; j++)
            if (!finite_bits(r.xyz[j]) || !finite_bits(r.angles[j]) || r.mins[j] > r.maxs[j])
                return 0;
        crc = crc32(crc, (const Bytef *)&r, sizeof r);
        unsigned b = bucket(r.xyz);
        memcpy(slots[i].xyz, r.xyz, sizeof r.xyz);
        slots[i].key = r.key;
        next_slot[i] = heads[b];
        heads[b] = i + 1;
    }
    for (unsigned i = 0; i < h.refs; i++) {
        struct reference ref;
        if (fread(&ref, sizeof ref, 1, f) != 1 || ref.reserved ||
            ref.cluster < -1 || ref.area > 511) return 0;
        crc = crc32(crc, (const Bytef *)&ref, sizeof ref);
    }
    return crc == h.payload_crc && at_end(f) ? (int)h.props : 0;
}

int bl_scene_load(const char *vsc_path, const char *bsp_path)
{
    loaded = 0;
    if (!vsc_path || !bsp_path) return 0;
    FILE *f = fopen(vsc_path, "rb");
    if (!f) return 0;
    loaded = read_index(f, bsp_path);
    fclose(f);
    return loaded;
}

static int model_key(const char *name, uint32_t *key)
{
    unsigned char path[128];
    unsigned n = 0;
    for (; n < sizeof path; n++) {
        unsigned char c = name[n];
        if (!c) break;
        if (c >= 128) return 0;
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        path[n] = c == '\\' ? '/' : c;
    }
    unsigned start = n >= 7 && !memcmp(path, "models/", 7) ? 7 : 0;
    if (n == sizeof path || n <= start + 4 || memcmp(path + n - 4, ".mdl", 4)) return 0;
    *key = crc32(0, path + start, n - start);
    return 1;
}

int bl_scene_lookup(const void *origin, const char *name128)
{
    if (!loaded || !origin || !name128) return -1;
    uint32_t xyz[3], key = 0;
    memcpy(xyz, origin, sizeof xyz);
    int match = -1, have_key = 0;
    for (unsigned link = heads[bucket(xyz)]; link; link = next_slot[link - 1]) {
        const struct slot *s = &slots[link - 1];
        if (memcmp(s->xyz, xyz, sizeof xyz)) continue;
        if (!have_key && !model_key(name128, &key)) return -1;
        have_key = 1;
        if (s->key != key) continue;
        if (match >= 0) return -1;
        match = (int)link - 1;
    }
    return match;
}
