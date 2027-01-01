#pragma once
#include <stdint.h>

// Bake the optional toe and shoulder into the game's 16-bit display ramp.
// Preserve black and apply only the original ramp for flat menus and fades.
static inline int bl_display_lut(uint8_t pixels[256][4], const uint16_t gamma[3][256], int tone)
{
    int changed = 0;
    for (unsigned i = 0; i < 256; i++) {
        for (unsigned channel = 0; channel < 3; channel++) {
            float x = gamma[channel][i] * (1.0f / 65535.0f);
            if (tone) {
                float u = 1.0f - x;
                x *= 1.0f + 1.8f * u * u * u * u - 0.08f * x * x;
            }
            pixels[i][channel] = (uint8_t)(x * 255.0f + 0.5f);
            changed |= pixels[i][channel] != i;
        }
        pixels[i][3] = 255;
    }
    return changed;
}
