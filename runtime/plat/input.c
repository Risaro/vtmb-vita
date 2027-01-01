// Input shared by both platforms: turns key, button and motion events into the
// window messages the game's menus read (WM_KEYDOWN, WM_CHAR, WM_MOUSEMOVE...) and the
// DirectInput data it reads in play (bl_input_*, runtime/d3d9/dinput8.c). The platform
// files call these from plat_input_poll.
//
// Test scripts (both platforms), by presented frame number:
//   BL_KEYS="120:enter 125:enter:u 300:esc"   key down (or :u up) by name
//   BL_CLICKS="200:480,300 400:100,50"        left click at x,y game pixels
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bl_input.h"
#include "bl_win32.h"
#include "plat.h"
#include "plat_input.h"

uint32_t bl_u32_PostMessageA_c(uint32_t h, uint32_t msg, uint32_t wp, uint32_t lp);
void bl_window_set_cursor(uint32_t h, int32_t x, int32_t y);
void bl_window_get_cursor(uint32_t h, int32_t *x, int32_t *y);
void bl_window_move_cursor(int32_t dx, int32_t dy);

enum {
    WM_KEYDOWN = 0x100, WM_KEYUP = 0x101, WM_CHAR = 0x102, WM_MOUSEMOVE = 0x200, WM_LBUTTONDOWN = 0x201,
    WM_LBUTTONUP = 0x202, WM_RBUTTONDOWN = 0x204, WM_RBUTTONUP = 0x205, WM_MBUTTONDOWN = 0x207, WM_MBUTTONUP = 0x208,
    WM_MOUSEWHEEL = 0x20A, MK_LBUTTON = 1, MK_RBUTTON = 2, MK_MBUTTON = 0x10,
};

static uint32_t hwnd;
static int mouse_buttons;
static unsigned long frame;

const struct pin_key_name pin_keys[] = {
    { "esc", 0x01, 0x1b, 0x1b }, { "enter", 0x1c, 0x0d, 0x0d }, { "space", 0x39, 0x20, ' ' },
    { "tab", 0x0f, 0x09, 0x09 }, { "back", 0x0e, 0x08, 0x08 }, { "up", 0xc8, 0x26, 0 },
    { "down", 0xd0, 0x28, 0 }, { "left", 0xcb, 0x25, 0 }, { "right", 0xcd, 0x27, 0 },
    { "shift", 0x2a, 0x10, 0 }, { "ctrl", 0x1d, 0x11, 0 }, { "f5", 0x3f, 0x74, 0 }, { "f9", 0x43, 0x78, 0 },
    { "w", 0x11, 'W', 'w' }, { "a", 0x1e, 'A', 'a' }, { "s", 0x1f, 'S', 's' }, { "d", 0x20, 'D', 'd' },
    { "e", 0x12, 'E', 'e' }, { "q", 0x10, 'Q', 'q' }, { "r", 0x13, 'R', 'r' }, { "f", 0x21, 'F', 'f' },
    { "c", 0x2e, 'C', 'c' }, { "j", 0x24, 'J', 'j' }, { "i", 0x17, 'I', 'i' }, { "m", 0x32, 'M', 'm' },
    { "1", 0x02, '1', '1' }, { "2", 0x03, '2', '2' }, { "3", 0x04, '3', '3' }, { "4", 0x05, '4', '4' },
    { "5", 0x06, '5', '5' }, { "tilde", 0x29, 0xc0, '`' },
    { "6", 0x07, '6', '6' }, { "7", 0x08, '7', '7' }, { "8", 0x09, '8', '8' },
    { "9", 0x0a, '9', '9' }, { "0", 0x0b, '0', '0' }, { "z", 0x2c, 'Z', 'z' },
    { "l", 0x26, 'L', 'l' }, { "k", 0x25, 'K', 'k' }, { "h", 0x23, 'H', 'h' },
    { "b", 0x30, 'B', 'b' }, { "v", 0x2f, 'V', 'v' }, { "p", 0x19, 'P', 'p' },
    { "last", 0x2b, 0xdc, 92 }, { "home", 0xc7, 0x24, 0 },
    { "pgup", 0xc9, 0x21, 0 }, { "pgdn", 0xd1, 0x22, 0 },
    { "f1", 0x3b, 0x70, 0 }, { "f2", 0x3c, 0x71, 0 }, { "f3", 0x3d, 0x72, 0 },
    { "f8", 0x42, 0x77, 0 }, { "f10", 0x44, 0x79, 0 }, { "f12", 0x58, 0x7b, 0 },
    { NULL, 0, 0, 0 },
};

const struct pin_key_name *pin_key_by_name(const char *name)
{
    for (const struct pin_key_name *k = pin_keys; k->name; k++)
        if (!strcmp(k->name, name)) return k;
    return NULL;
}

static uint32_t key_lparam(int dik, int up)
{
    return 1u | (uint32_t)(dik & 0x7f) << 16 | (dik & 0x80 ? 1u << 24 : 0) | (up ? 3u << 30 : 0);
}

void pin_key(int dik, int vk, int down, int ch)
{
    bl_input_key(dik, down);
    bl_input_vk(vk, down);
    if (!hwnd) return;
    bl_u32_PostMessageA_c(hwnd, down ? WM_KEYDOWN : WM_KEYUP, (uint32_t)vk, key_lparam(dik, !down));
    if (down && ch) bl_u32_PostMessageA_c(hwnd, WM_CHAR, (uint32_t)ch, key_lparam(dik, 0));
}

static uint32_t cursor_lparam(void)
{
    int32_t x = 0, y = 0;
    if (hwnd) bl_window_get_cursor(hwnd, &x, &y);
    return (uint32_t)(x & 0xFFFF) | (uint32_t)(y & 0xFFFF) << 16;
}

void pin_button(int b, int down)
{
    static const uint32_t flag[3] = { MK_LBUTTON, MK_RBUTTON, MK_MBUTTON };
    static const uint32_t msg[3][2] = { { WM_LBUTTONUP, WM_LBUTTONDOWN }, { WM_RBUTTONUP, WM_RBUTTONDOWN },
                                        { WM_MBUTTONUP, WM_MBUTTONDOWN } };
    bl_input_mouse_button(b, down);
    if (b < 3) {
        mouse_buttons = down ? mouse_buttons | (int)flag[b] : mouse_buttons & ~(int)flag[b];
        if (hwnd) bl_u32_PostMessageA_c(hwnd, msg[b][down], (uint32_t)mouse_buttons, cursor_lparam());
    }
}

void pin_motion(int dx, int dy)
{
    if (!dx && !dy) return;
    bl_input_mouse_move(dx, dy);
    if (!hwnd) return;
    bl_window_move_cursor(dx, dy);
    bl_u32_PostMessageA_c(hwnd, WM_MOUSEMOVE, (uint32_t)mouse_buttons, cursor_lparam());
}

void pin_cursor_to(int x, int y)
{
    if (!hwnd) return;
    bl_window_set_cursor(hwnd, x, y);
    bl_u32_PostMessageA_c(hwnd, WM_MOUSEMOVE, (uint32_t)mouse_buttons, cursor_lparam());
}

void pin_wheel(int dz)
{
    bl_input_mouse_wheel(dz);
    if (hwnd) bl_u32_PostMessageA_c(hwnd, WM_MOUSEWHEEL, (uint32_t)mouse_buttons | (uint32_t)(dz & 0xFFFF) << 16,
                                    cursor_lparam());
}

static void run_scripts(void)
{
    // BL_TURN=<frame>:<dx>[:<last frame>]: from that frame on the mouse moves dx every frame (a camera that turns, for measurements).
    static long turn_from = -1, turn_by, turn_to;
    if (turn_from < 0) {
        const char *t = getenv("BL_TURN"), *c = t ? strchr(t, ':') : NULL;
        turn_from = t ? atol(t) : 0, turn_by = c ? atol(c + 1) : 0;
        c = c ? strchr(c + 1, ':') : NULL, turn_to = c ? atol(c + 1) : 0;
    }
    if (turn_by && (long)frame >= turn_from && (!turn_to || (long)frame < turn_to)) pin_motion((int)turn_by, 0);
    const char *keys = getenv("BL_KEYS");
    for (const char *p = keys; p && *p;) {
        char *end;
        unsigned long f = strtoul(p, &end, 10);
        if (*end != ':') break;
        char name[16];
        int n = 0;
        end++;
        while (*end && *end != ':' && *end != ' ' && n < 15) name[n++] = *end++;
        name[n] = 0;
        int up = 0;
        if (*end == ':') up = end[1] == 'u', end += 2;
        if (f == frame) {
            const struct pin_key_name *k = pin_key_by_name(name);
            if (k) {
                plat_log("[input] frame %lu: %s %s", frame, name, up ? "up" : "down");
                pin_key(k->dik, k->vk, !up, k->ch);
            }
        }
        p = end;
        while (*p == ' ') p++;
    }
    const char *clicks = getenv("BL_CLICKS");
    for (const char *p = clicks; p && *p;) {
        char *end;
        unsigned long f = strtoul(p, &end, 10);
        int x = 0, y = 0;
        if (*end == ':') x = (int)strtol(end + 1, &end, 10);
        if (*end == ',') y = (int)strtol(end + 1, &end, 10);
        if (frame == f) pin_cursor_to(x, y);
        if (frame == f + 3 || frame == f + 6) {
            plat_log("[input] frame %lu: click %s at %d,%d", frame, frame == f + 3 ? "down" : "up", x, y);
            pin_button(0, frame == f + 3);
        }
        p = end;
        while (*p == ' ') p++;
        if (p == end && *p) break;
    }
}

uint32_t bl_u32_SetActiveWindow_c(uint32_t h);
uint32_t bl_u32_SetFocus_c(uint32_t h);

void pin_frame(uint32_t window)
{
    if (window) hwnd = window;
    frame++;
    // The window is the screen: active and focused from the first frame, as the macOS
    // window became key (the engine draws nothing while it thinks it is in the background).
    static int activated;
    if (!activated && hwnd) {
        activated = 1;
        bl_u32_SetActiveWindow_c(hwnd);
        bl_u32_SetFocus_c(hwnd);
        bl_u32_PostMessageA_c(hwnd, 0x1C, 1, 0);  // WM_ACTIVATEAPP
        bl_u32_PostMessageA_c(hwnd, 0x06, 1, 0);  // WM_ACTIVATE
        bl_u32_PostMessageA_c(hwnd, 0x07, 0, 0);  // WM_SETFOCUS
    }
    run_scripts();
    plat_input_poll(hwnd);
}

unsigned long pin_frame_number(void) { return frame; }

// The macOS window layer's pump: input arrives through pin_frame here.
int bl_cocoa_pump(void) { return 0; }
void bl_cocoa_pump_if_idle(void) {}
