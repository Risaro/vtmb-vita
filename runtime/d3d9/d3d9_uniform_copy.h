#pragma once
#include <string.h>
#include "d3d9_shader.h"
#include "d3d9_cg.h"

static inline unsigned bl_uniform_copy(uint32_t *buffer, unsigned bytes, unsigned offset,
                                        unsigned floats, const uint32_t src[][4], unsigned n,
                                        const struct cg_registers *map, const struct d3d_shader_info *info)
{
    unsigned count = map->count ? map->count : n;
    if (!count || count > n || count > floats / 4 || offset > bytes / 4 ||
        count > (bytes / 4 - offset) / 4) return 0;
    uint32_t *dst = buffer + offset;
    if (map->count && count != map->extent) {
        if (info->ndefs || map->extent > n) return 0;
        for (unsigned i = 0; i < count; ++i)
            memcpy(dst + 4*i, src[map->source[i]], 16);
    } else {
        memcpy(dst, src, 16 * count);
        for (int i = 0; i < info->ndefs; i++)
            if (info->defs[i].reg < count)
                memcpy(dst + 4*info->defs[i].reg, info->defs[i].value, 16);
    }
    return 16 * n;
}
