#pragma once
#include <stdatomic.h>
#include <stdint.h>

// Positions in the native 960x544 display. The input thread publishes a
// single snapshot so GXM never reads partially updated key or shift state.
enum { KB_SHIFT = 40, KB_ESC, KB_SPACE, KB_HACK, KB_ENTER, KB_HIDE, KB_LANG, KB_COUNT };
enum { KB_ACTIVE = 64, KB_UPPER = 128, KB_TOP = 256, KB_PRESSED = 512, KB_RU = 1024 };
extern _Atomic unsigned vita_keyboard;
extern int vita_terminal_prompt;

static inline int kb_start(int i)
{
    static const int x[] = {0, 144, 264, 444, 564, 732, 864, 960};
    return i < 40 ? i % 10 * 96 : x[i-40];
}

static inline int kb_hit(int x, int y, int top)
{
    y -= top ? 0 : 304;
    if ((unsigned)x >= 960 || (unsigned)y >= 240) return -1;
    if (y < 192) return y / 48 * 10 + x / 96;
    for (int i = 40; i < KB_COUNT; i++) if (x < kb_start(i + 1)) return i;
    return -1;
}

static inline int kb_move(int i, int dx, int dy)
{
    int row = i / 10, col = i % 10, cols = row == 4 ? KB_COUNT - 40 : 10;
    if (dx) return row * 10 + (col + dx + cols) % cols;
    int center = kb_start(i) + (row == 4 ? (kb_start(i + 1) - kb_start(i))/2 : 48);
    return kb_hit(center, ((row + dy + 5) % 5) * 48, 1);
}

static inline char kb_char(int i, int upper)
{
    const char *layout = upper ? "!@#$%^&*()QWERTYUIOPASDFGHJKL\bZXCVBNM_?:" :
                                 "1234567890qwertyuiopasdfghjkl\bzxcvbnm-./";
    return i >= 0 && i < 40 ? layout[i] : 0;
}

// The terminal stores single-byte strings. Send Windows-1251 bytes,
// keeping the physical scan code for key-up and modifier handling.
static inline int kb_text(int i, int upper, int russian)
{
    if (!russian || i < 0 || i >= 40) return kb_char(i, upper);
    static const uint8_t layout[40] = {
        0xb8, 0xf5, 0xfa, 0xfd, 0x35, 0x36, 0x37, 0x38, 0x39, 0x30,
        0xe9, 0xf6, 0xf3, 0xea, 0xe5, 0xed, 0xe3, 0xf8, 0xf9, 0xe7,
        0xf4, 0xfb, 0xe2, 0xe0, 0xef, 0xf0, 0xee, 0xeb, 0xe4, 0x08,
        0xff, 0xf7, 0xf1, 0xec, 0xe8, 0xf2, 0xfc, 0xe1, 0xfe, 0xe6,
    };
    int c = layout[i];
    if (upper && c >= 0xe0) return c - 32;
    if (upper && c == 0xb8) return 0xa8;
    return c;
}

static inline int kb_scan(int i)
{
    static const int scan[] = {2,3,4,5,6,7,8,9,10,11, 16,17,18,19,20,21,22,23,24,25,
                               30,31,32,33,34,35,36,37,38,14, 44,45,46,47,48,49,50,12,52,53};
    return scan[i];
}

// VGUI determines the hovered panel before dispatching mouse-down. Keep
// even a short tap alive across both passes while preserving held drags.
struct pointer_tap { int active, down, x, y; unsigned long start; };
static inline int pointer_step(struct pointer_tap *p, unsigned long frame, int contact, int x, int y)
{
    if (contact) {
        if (!p->active) p->active = 1, p->start = frame;
        p->x = x;
        p->y = y;
    }
    if (!p->active) return 0;
    if (!p->down && frame - p->start >= 3) {
        p->down = 1;
        return 1;
    }
    if (p->down && !contact && frame - p->start >= 6) {
        p->down = p->active = 0;
        return -1;
    }
    return 0;
}
