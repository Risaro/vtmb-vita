// Input events from the platform layer (runtime/plat/input.c).
#pragma once
#include <stdint.h>

struct pin_key_name { const char *name; int dik, vk, ch; };
extern const struct pin_key_name pin_keys[];
const struct pin_key_name *pin_key_by_name(const char *name);

void pin_key(int dik, int vk, int down, int ch);  // DIK scan code, Windows VK, WM_CHAR (0: none)
void pin_button(int b, int down);                 // 0 left, 1 right, 2 middle
void pin_motion(int dx, int dy);                  // relative mouse motion
void pin_cursor_to(int x, int y);                 // absolute cursor, game pixels
void pin_wheel(int dz);                           // 120 per notch
// Once per presented frame (the renderer's present): runs the test scripts and polls.
void pin_frame(uint32_t hwnd);
unsigned long pin_frame_number(void);
