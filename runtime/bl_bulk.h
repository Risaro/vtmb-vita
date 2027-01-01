#pragma once
#include <stdint.h>
#include <string.h>

// The caller owns all inputs until the helpers finish. If busy, run locally.
typedef void (*bl_part_fn)(void *arg, unsigned index, unsigned parts);
#ifdef BL_GAMEOS
unsigned bl_parallel_parts(bl_part_fn fn, void *arg);
int bl_bulk_split(void *dst, const void *src, uint32_t bytes, uint32_t fill);
#endif

static inline void bl_bulk_move(void *dst, const void *src, uint32_t bytes)
{
#ifdef BL_GAMEOS
    if (bytes >= (128u << 10)) {
        uintptr_t a = (uintptr_t)dst, b = (uintptr_t)src;
        if ((a > b ? a - b : b - a) >= bytes && bl_bulk_split(dst, src, bytes, 0)) return;
    }
#endif
    memmove(dst, src, bytes);
}
