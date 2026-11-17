// What the macOS renderer and window layer provided to the rest of the runtime, here
// reduced to a fixed 960x544 screen (the console's) and no optional effects.
#include <stdint.h>

// The game's resolution: 854x480 is in the Unofficial Patch's whitelist (960x544 is not);
// the renderer scales it to the console's 960x544 at present.
#define SCREEN_W 854
#define SCREEN_H 480

void bl_crash_thread_init(void) {}
void bl_crash_thread_done(void) {}

// Display modes the adapter offers (d3d9_adapter.c): the screen's alone.
int bl_display_mode_count(void) { return 1; }
int bl_display_mode(int i, uint32_t *w, uint32_t *h)
{
    if (i != 0) return 0;
    *w = SCREEN_W, *h = SCREEN_H;
    return 1;
}
void bl_screen_size(uint32_t *w, uint32_t *h) { *w = SCREEN_W, *h = SCREEN_H; }
void bl_render_output_size(uint32_t *w, uint32_t *h) { *w = SCREEN_W, *h = SCREEN_H; }
int bl_render_live_mode(uint32_t w, uint32_t h) { return w == SCREEN_W && h == SCREEN_H; }
int bl_display_mode_get(void) { return 2; }  // full screen
void bl_display_mode_set(int mode) { (void)mode; }

// The macOS renderer's optional effects (the video options' extra boxes): none here.
int bl_effect_enabled(int effect) { (void)effect; return 0; }
void bl_effect_set(int effect, int on) { (void)effect, (void)on; }
int bl_upscaler_get(int which) { (void)which; return 0; }
int bl_upscaler_set(int which, int value) { (void)which; return value == 0; }
