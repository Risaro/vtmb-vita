#pragma once
#include <stdint.h>
#include <string.h>

// The game and touch/UI coordinates stay in the guest mode. Only the device
// back buffer is scaled. D3D texture levels and plain surfaces keep their size.
struct bl_resolution { uint32_t w, h; };
static inline struct bl_resolution bl_resolution(const char *mode)
{
    if (mode) {
        if (!strcmp(mode, "960x544")) return (struct bl_resolution){960,544};
        if (!strcmp(mode, "720x408")) return (struct bl_resolution){720,408};
        if (!strcmp(mode, "576x328")) return (struct bl_resolution){576,328};
        if (!strcmp(mode, "480x272")) return (struct bl_resolution){480,272};
    }
    return (struct bl_resolution){0,0};
}

// Map adjacent half-open scissor rectangles to the same pixel boundary.
static inline unsigned bl_edge(unsigned pos, unsigned extent, unsigned pixels)
{
    return (pos * pixels + extent / 2) / extent;
}

// Locks and surface copies use the original guest dimensions. Only needed
// for explicit CPU transfers. Normal presentation samples the strided texture.
static inline void bl_copy_scaled(uint8_t *dst, unsigned dp, unsigned dw, unsigned dh,
                                  const uint8_t *src, unsigned sp, unsigned sw, unsigned sh)
{
    if (!dw || !dh || !sw || !sh) return;
    for (unsigned y = 0; y < dh; y++, dst += dp) {
        const uint8_t *row = src + ((2*y+1) * sh / (2*dh)) * sp;
        if (sw == dw) memcpy(dst, row, dw*4);
        else for (unsigned x = 0; x < dw; x++)
            memcpy(dst + 4*x, row + 4*((2*x+1)*sw/(2*dw)), 4);
    }
}
