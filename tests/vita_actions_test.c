#include <assert.h>
#include <string.h>
#include "plat_input.h"
#include "d3d9_keyboard.h"

int main(void)
{
    static uint32_t pixels[480*120];
    for (int i = 0; i < VA_COUNT; ++i) {
        const struct vita_action *a = &vita_actions[i];
        if (a->key) assert(pin_key_by_name(a->key));
        assert(va_move(va_move(i, 1, 0), -1, 0) == i);
        assert(va_move(va_move(i, 0, -1), 0, 1) == i);
        assert(va_hit(i%6*160+80, 304+i/6*48+24) == i);
        for (int ru = 0; ru <= 1; ++ru) {
            unsigned n = 0;
            const unsigned char *p = (const unsigned char *)(ru ? a->ru : a->en);
            for (; *p; ++p) if ((*p & 0xc0) != 0x80) ++n;
            assert(n && n <= 6);
            unsigned state = KB_ACTIVE | VA_PANEL | (ru ? VA_RU : 0) | i;
            kb_draw(pixels, state);
            if (a->confirm) kb_draw(pixels, state | VA_CONFIRM);
        }
    }
    assert(va_hit(960, 304) < 0 && va_hit(100, 303) < 0 && va_hit(0, 544) < 0);
    assert(pin_key_by_name("f")->dik == 0x21);
    assert(pin_key_by_name("r")->dik == 0x13);
    assert(pin_key_by_name("i")->dik == 0x17);
    assert(pin_key_by_name("pgup") && pin_key_by_name("pgdn") && pin_key_by_name("home"));
    return 0;
}
