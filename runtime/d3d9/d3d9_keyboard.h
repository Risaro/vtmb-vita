#pragma once
#include <string.h>
#include "plat/vita_keyboard.h"
#include "plat/vita_actions.h"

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
    // Upper-case А..Я and Ё, in the same 5x7 grid as the Latin labels.
    static const uint8_t cyrillic[33][5] = {
        {126,9,9,9,126},{127,73,73,73,49},{127,73,73,73,54},{127,1,1,1,1},
        {96,63,33,63,96},{127,73,73,73,65},{119,8,127,8,119},{34,65,73,73,54},
        {127,32,16,8,127},{126,33,18,9,126},{127,8,20,34,65},{64,62,1,1,127},
        {127,2,12,2,127},{127,8,8,8,127},{62,65,65,65,62},{127,1,1,1,127},
        {127,9,9,9,6},{62,65,65,65,34},{1,1,127,1,1},{7,72,72,72,63},
        {28,34,127,34,28},{99,20,8,20,99},{63,32,32,63,96},{15,16,16,16,127},
        {127,64,127,64,127},{63,32,63,32,127},{1,127,72,72,48},{127,72,48,0,127},
        {127,72,72,72,48},{34,65,73,73,62},{127,8,62,65,62},{70,41,25,9,127},
        {126,75,74,75,66}
    };
    static const char *const labels[] = {"SHIFT","ESC","SPACE","HACK","ENTER","HIDE"};
    for (int j = 0; j < 480 * 120; j++) pixels[j] = 0xff16110e;
    int panel = state & VA_PANEL;
    for (int i = 0; i < (panel ? VA_COUNT : KB_COUNT); i++) {
        int left = kb_start(i)/2, width = i < 40 ? 48 : (kb_start(i+1) - kb_start(i))/2;
        int top = i/10 * 24;
        if (panel) left = (i % VA_COLS) * 80, width = 80, top = i / VA_COLS * 24;
        int focus = i == (state & 63), shift = i == KB_SHIFT && (state & KB_UPPER);
        uint32_t edge = focus || shift ? 0xff8bdcfb : 0xff425061;
        uint32_t bg = focus ? (state & KB_PRESSED ? 0xff347894 : 0xff263c5a)
                            : shift ? 0xff324938 : 0xff221c19;
        for (int y = 1; y < 23; y++)
            for (int x = 1; x < width-1; x++)
                pixels[(top+y)*480+left+x] = x==1 || y==1 || x==width-2 || y==22 ? edge : bg;
        int code = kb_text(i, state & KB_RU ? 1 : state & KB_UPPER, state & KB_RU);
        char single[2] = {(char)code,0};
        if (single[0] >= 'a' && single[0] <= 'z') single[0] -= 32;
        const char *word = i == KB_LANG ? (state & KB_RU ? "EN" : "RU") : i >= 40 ? labels[i-40] : i == 29 ? "DEL" : single;
        if (panel) {
            word = state & VA_RU ? vita_actions[i].ru : vita_actions[i].en;
            if (focus && (state & VA_CONFIRM)) word = state & VA_RU ? "ТОЧНО?" : "SURE?";
        }
        int chars = 0;
        for (const unsigned char *q = (const unsigned char *)word; *q; q++)
            if ((*q & 0xc0) != 0x80) chars++;
        int start = left + (width - chars*12 + 2)/2;
        for (; *word; word++, start += 12) {
            if (panel) {
                // All translated labels use uppercase А..Я in UTF-8.
                code = 0;
                if ((uint8_t)*word == 0xd0 && (uint8_t)word[1] >= 0x90 && (uint8_t)word[1] <= 0xaf)
                    code = (uint8_t)*++word + 0x30;
            }
            const char *p = strchr(glyphs,*word);
            const uint8_t *shape = code == 0xa8 ? cyrillic[32] :
                code >= 0xc0 && code <= 0xdf ? cyrillic[code - 0xc0] : p ? font[p-glyphs] : NULL;
            if (!shape) continue;
            for (int x = 0; x < 5; x++) for (int y = 0; y < 7; y++)
                if (shape[x] & (1 << y)) {
                    uint32_t *out = pixels + (top+5+y*2)*480 + start+x*2;
                    out[0] = out[1] = out[480] = out[481] = i >= 40 || focus ? 0xffa6d9fc : 0xffd5e9ec;
                }
        }
    }
}
