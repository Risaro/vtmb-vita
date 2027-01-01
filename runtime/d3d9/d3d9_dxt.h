#pragma once
#include <stddef.h>
#include <stdint.h>

// Write compressed block rows directly to the destination pitch.
static inline uint32_t d3d_expand(uint32_t v, int bits)
{
    return bits ? (v * 255 + ((1u << bits) - 1) / 2) / ((1u << bits) - 1) : 255;
}

static void rgb565_to8(uint16_t c, uint8_t *o) { o[0] = (uint8_t)d3d_expand(c >> 11, 5), o[1] = (uint8_t)d3d_expand(c >> 5 & 63, 6), o[2] = (uint8_t)d3d_expand(c & 31, 5); }
static inline void d3d_dxt_rows(const uint8_t *src, uint8_t *dst, uint32_t w, uint32_t h, int kind, size_t stride)
{
    uint32_t bw = (w + 3) / 4, bh = (h + 3) / 4;
    for (uint32_t by = 0; by < bh; by++)
        for (uint32_t bx = 0; bx < bw; bx++) {
            const uint8_t *b = src + ((size_t)by * bw + bx) * (kind == 1 ? 8 : 16);
            uint8_t alpha[16];
            for (int i = 0; i < 16; i++) alpha[i] = 255;
            if (kind == 3) {
                for (int i = 0; i < 16; i++) alpha[i] = (uint8_t)(((b[i / 2] >> ((i & 1) * 4)) & 15) * 17);
            } else if (kind == 5) {
                uint8_t a[8] = { b[0], b[1] };
                if (a[0] > a[1]) for (int i = 1; i < 7; i++) a[i + 1] = (uint8_t)(((7 - i) * a[0] + i * a[1]) / 7);
                else { for (int i = 1; i < 5; i++) a[i + 1] = (uint8_t)(((5 - i) * a[0] + i * a[1]) / 5); a[6] = 0, a[7] = 255; }
                uint64_t bits = 0;
                for (int i = 0; i < 6; i++) bits |= (uint64_t)b[2 + i] << (8 * i);
                for (int i = 0; i < 16; i++) alpha[i] = a[bits >> (3 * i) & 7];
            }
            const uint8_t *c = kind == 1 ? b : b + 8;
            uint16_t c0 = (uint16_t)(c[0] | c[1] << 8), c1 = (uint16_t)(c[2] | c[3] << 8);
            uint8_t col[4][4];
            rgb565_to8(c0, col[0]), rgb565_to8(c1, col[1]);
            col[0][3] = col[1][3] = col[2][3] = 255, col[3][3] = 255;
            for (int k = 0; k < 3; k++) {
                if (c0 > c1 || kind != 1) {
                    col[2][k] = (uint8_t)((2 * col[0][k] + col[1][k]) / 3), col[3][k] = (uint8_t)((col[0][k] + 2 * col[1][k]) / 3);
                } else {
                    col[2][k] = (uint8_t)((col[0][k] + col[1][k]) / 2), col[3][k] = 0;
                }
            }
            if (kind == 1 && c0 <= c1) col[3][3] = 0;
            uint32_t idx = (uint32_t)(c[4] | c[5] << 8 | c[6] << 16 | (uint32_t)c[7] << 24);
            for (int py = 0; py < 4; py++)
                for (int px = 0; px < 4; px++) {
                    uint32_t x = bx * 4 + (uint32_t)px, y = by * 4 + (uint32_t)py;
                    if (x >= w || y >= h) continue;
                    const uint8_t *cc = col[idx >> (2 * (py * 4 + px)) & 3];
                    uint8_t *o = dst + (size_t)y * stride + x * 4;
                    o[0] = cc[0], o[1] = cc[1], o[2] = cc[2], o[3] = kind == 1 ? cc[3] : alpha[py * 4 + px];
                }
        }
}
