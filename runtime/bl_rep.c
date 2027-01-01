// Bulk operations for the translated x86 loops. Keep the SR helpers for
// descending addresses, wraparound and overlapping copies (which can
// replicate a pattern, unlike memmove).
#include <stdint.h>
#include <string.h>
#include "bl_bulk.h"
#include "bl_memstat.h"
#ifdef __ARM_NEON
#include <arm_neon.h>
#endif
#include "llasm_cpu.h"

void CCALL bl_scalar_movsd(CPU);
void CCALL bl_scalar_stosd(CPU);
uint32_t CCALL bl_scalar_cmpsb(CPU);

void CCALL x86_rep_movsd(CPU)
{
    uint32_t n = ecx, src = esi, dst = edi;
    if (!n) return;
    BL_MEM(MEM_MOVS, n * 4);
    uint32_t gap = src > dst ? src - dst : dst - src;
    if ((eflags & DF) || n > gap / 4 || n > (UINT32_MAX - (src > dst ? src : dst)) / 4) {
        bl_scalar_movsd(cpu);
        return;
    }
    const uint8_t *s = REG2PTR(src);
    uint8_t *d = REG2PTR(dst);
#ifdef BL_GAMEOS
    if (n >= 32768 && bl_bulk_split(d, s, n * 4, 0)) n = 0;
#endif
#ifdef __ARM_NEON
    // Most game copies are between 32 and 127 bytes.
    for (; n >= 8; n -= 8, s += 32, d += 32) {
        uint8x16_t a = vld1q_u8(s), b = vld1q_u8(s + 16);
        vst1q_u8(d, a);
        vst1q_u8(d + 16, b);
    }
    if (n & 4) {
        vst1q_u8(d, vld1q_u8(s));
        s += 16, d += 16;
    }
    if (n & 2) {
        vst1_u8(d, vld1_u8(s));
        s += 8, d += 8;
    }
    if (n & 1) memcpy(d, s, 4);
#else
    memcpy(d, s, n * 4);
#endif
    edi = dst + ecx * 4;
    esi = src + ecx * 4;
    ecx = 0;
}

void CCALL x86_rep_stosd(CPU)
{
    uint32_t n = ecx, dst = edi, v = eax;
    if (!n) return;
    BL_MEM(MEM_STOS, n * 4);
    if ((eflags & DF) || n > (UINT32_MAX - dst) / 4) {
        bl_scalar_stosd(cpu);
        return;
    }
    uint8_t *d = REG2PTR(dst);
#ifdef BL_GAMEOS
    if (n >= 32768 && bl_bulk_split(d, NULL, n * 4, v)) n = 0;
#endif
#ifdef __ARM_NEON
    uint8x16_t fill = vreinterpretq_u8_u32(vdupq_n_u32(v));
    for (; n >= 4; n -= 4, d += 16) vst1q_u8(d, fill);
#endif
    for (; n; n--, d += 4) memcpy(d, &v, 4);
    edi = dst + ecx * 4;
    ecx = 0;
}

uint32_t CCALL x86_repe_cmpsb(CPU)
{
    uint32_t n = ecx, src = esi, dst = edi;
    if (!n) return 0;
    if (eflags & DF) return bl_scalar_cmpsb(cpu);
    // Only read aligned words. A short-circuit mismatch must not touch
    // the next page.
    if (!((src | dst) & 3) && n >= 4) {
        uint32_t a, b;
        do {
            memcpy(&a, REG2PTR(src), 4);
            memcpy(&b, REG2PTR(dst), 4);
            if (a != b) break;
            src += 4, dst += 4, n -= 4;
        } while (n >= 4);
        if (!n) {
            esi = src, edi = dst, ecx = 0;
            return ((const uint8_t *)&a)[3] * 257u;
        }
    }
    uint32_t a, b;
    do {
        a = *(const uint8_t *)REG2PTR(src);
        b = *(const uint8_t *)REG2PTR(dst);
        src++, dst++, n--;
        if (a != b) break;
    } while (n);
    esi = src, edi = dst, ecx = n;
    return a | (b << 8);
}
