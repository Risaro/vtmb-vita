#pragma once
#include <stdint.h>
#include <string.h>

struct bl_vertex_snapshot {
    const void *variant;
    uint32_t width, height, *buffer;
    uint32_t values[256][4];
};

static inline uint32_t *bl_vertex_hit(const struct bl_vertex_snapshot *last,
                                     const void *variant, const uint32_t viewport[6],
                                     const void *values, unsigned n)
{
    if (last->variant != variant || last->width != viewport[2] ||
        last->height != viewport[3] || memcmp(last->values, values, n * 16)) return NULL;
    return last->buffer;
}

static inline void bl_vertex_save(struct bl_vertex_snapshot *last, const void *variant,
                                  const uint32_t viewport[6], const void *values,
                                  unsigned n, uint32_t *buffer)
{
    last->variant = variant;
    last->width = viewport[2];
    last->height = viewport[3];
    last->buffer = buffer;
    memcpy(last->values, values, n * 16);
}
