#pragma once
#include <string.h>
#include "plat/vita_keyboard.h"

// Five columns per glyph, low bit on top. The overlay uses a single
// nearest-filtered quad and has no dependency on the installed game fonts.
static inline void kb_draw(uint32_t *pixels, unsigned state)
{
    static const char glyphs[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-./_?:!@#$%^&*()";
    static const uint8_t font[][5] = {
        {126,9,9,9,126},{127,73,73,73,54},{62,65,65,65,34},{127,65,65,34,28},
        {127,73,73,73,65},{127,9,9,9,1},{62,65,73,73,122},{127,8,8,8,127},
        {65,65,127,65,65},{32,64,65,63,1},{127,8,20,34,65},{127,64,64,64,64},
        {127,2,12,2,127},{127,4,8,16,127},{62,65,65,65,62},{127,9,9,9,6},
        {62,65,81,33,94},{127,9,25,41,70},{38,73,73,73,50},{1,1,127,1,1},
        {63,64,64,64,63},{31,32,64,32,31},{127,32,24,32,127},{99,20,8,20,99},
        {3,4,120,4,3},{97,81,73,69,67},{62,81,73,69,62},{0,66,127,64,0},
        {98,81,73,73,70},{34,65,73,73,54},{24,20,18,127,16},{39,69,69,69,57},
        {62,73,73,73,50},{1,113,9,5,3},{54,73,73,73,54},{38,73,73,73,62},
        {8,8,8,8,8},{0,96,96,0,0},{64,32,8,2,1},{64,64,64,64,64},
        {2,1,81,9,6},{0,54,54,0,0},{0,0,95,0,0},{62,65,93,85,30},
        {20,127,20,127,20},{36,74,127,74,18},{99,19,8,100,99},{4,2,1,2,4},
        {54,73,85,34,80},{20,8,62,8,20},{0,28,34,65,0},{0,65,34,28,0}
    };
    _Static_assert(sizeof font / sizeof font[0] == sizeof glyphs - 1, "key glyph count");
    static const char *const labels[] = {"SHIFT","ESC","SPACE","HACK","ENTER","HIDE"};
    for (int j = 0; j < 480 * 120; j++) pixels[j] = 0xff16110e;
    for (int i = 0; i < KB_COUNT; i++) {
        int left = kb_start(i)/2, width = i < 40 ? 48 : (kb_start(i+1) - kb_start(i))/2;
        int top = i/10 * 24;
        int focus = i == (state & 63), shift = i == KB_SHIFT && (state & KB_UPPER);
        uint32_t edge = focus || shift ? 0xff8bdcfb : 0xff425061;
        uint32_t bg = focus ? (state & KB_PRESSED ? 0xff347894 : 0xff263c5a)
                            : shift ? 0xff324938 : 0xff221c19;
        for (int y = 1; y < 23; y++)
            for (int x = 1; x < width-1; x++)
                pixels[(top+y)*480+left+x] = x==1 || y==1 || x==width-2 || y==22 ? edge : bg;
        char single[2] = {kb_char(i, state & KB_UPPER),0};
        if (single[0] >= 'a' && single[0] <= 'z') single[0] -= 32;
        const char *word = i >= 40 ? labels[i-40] : i == 29 ? "DEL" : single;
        int start = left + (width - (int)strlen(word)*12 + 2)/2;
        for (; *word; word++, start += 12) {
            const char *p = strchr(glyphs,*word);
            if (!p) continue;
            for (int x = 0; x < 5; x++) for (int y = 0; y < 7; y++)
                if (font[p-glyphs][x] & (1 << y)) {
                    uint32_t *out = pixels + (top+5+y*2)*480 + start+x*2;
                    out[0] = out[1] = out[480] = out[481] = i >= 40 || focus ? 0xffa6d9fc : 0xffd5e9ec;
                }
        }
    }
}
