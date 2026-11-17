// Text in Windows' Western code page (bl_kernel32.c MultiByteToWideChar and
// WideCharToMultiByte).
#include <stdlib.h>

#include "bl_win32.h"

// Windows' Western code page (1252, the ANSI one here: GetACP) is Latin-1 except bytes
// 0x80-0x9F, which hold curly quotes, dashes, the ellipsis and the like. The five it
// leaves unassigned map to the same code, as Windows does.
static const uint16_t cp1252_high[32] = {
    0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D,
    0x017D, 0x008F, 0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A,
    0x0153, 0x009D, 0x017E, 0x0178,
};

uint16_t bl_cp1252_to_wide(uint8_t c) { return c >= 0x80 && c < 0xA0 ? cp1252_high[c - 0x80] : c; }

// The byte for c, or -1 if code page 1252 has none.
int bl_wide_to_cp1252(uint16_t c)
{
    if (c < 0x80 || (c >= 0xA0 && c < 0x100)) return c;
    for (int i = 0; i < 32; i++)
        if (cp1252_high[i] == c) return 0x80 + i;
    return -1;
}

// The ANSI code page the text is in (GetACP): 1252, or 1251 with BL_CODEPAGE=1251 for
// a Cyrillic translation.
int bl_codepage_ansi(void)
{
    static int cp;
    if (!cp) cp = getenv("BL_CODEPAGE") && atoi(getenv("BL_CODEPAGE")) == 1251 ? 1251 : 1252;
    return cp;
}

// Windows-1251 (Cyrillic): 0x80-0xBF from the table, 0xC0-0xFF are U+0410-U+044F.
static const uint16_t cp1251_high[64] = {
    0x0402, 0x0403, 0x201A, 0x0453, 0x201E, 0x2026, 0x2020, 0x2021, 0x20AC, 0x2030, 0x0409, 0x2039, 0x040A, 0x040C,
    0x040B, 0x040F, 0x0452, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x0098, 0x2122, 0x0459, 0x203A,
    0x045A, 0x045C, 0x045B, 0x045F, 0x00A0, 0x040E, 0x045E, 0x0408, 0x00A4, 0x0490, 0x00A6, 0x00A7, 0x0401, 0x00A9,
    0x0404, 0x00AB, 0x00AC, 0x00AD, 0x00AE, 0x0407, 0x00B0, 0x00B1, 0x0406, 0x0456, 0x0491, 0x00B5, 0x00B6, 0x00B7,
    0x0451, 0x2116, 0x0454, 0x00BB, 0x0458, 0x0405, 0x0455, 0x0457,
};

uint16_t bl_cp1251_to_wide(uint8_t c)
{
    if (c < 0x80) return c;
    return c >= 0xC0 ? (uint16_t)(0x0410 + c - 0xC0) : cp1251_high[c - 0x80];
}

int bl_wide_to_cp1251(uint16_t c)
{
    if (c < 0x80) return c;
    if (c >= 0x0410 && c <= 0x044F) return 0xC0 + (c - 0x0410);
    for (int i = 0; i < 64; i++)
        if (cp1251_high[i] == c) return 0x80 + i;
    return -1;
}

// The ANSI code page's conversions (GetACP: bl_codepage_ansi).
uint16_t bl_ansi_to_wide(uint8_t c) { return bl_codepage_ansi() == 1251 ? bl_cp1251_to_wide(c) : bl_cp1252_to_wide(c); }
int bl_wide_to_ansi(uint16_t c) { return bl_codepage_ansi() == 1251 ? bl_wide_to_cp1251(c) : bl_wide_to_cp1252(c); }
