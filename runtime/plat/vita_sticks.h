#pragma once
#include <stdint.h>

// W A S D and the game's own Walk modifier (Shift). Hysteresis prevents
// the gait from alternating when the thumb rests near the run threshold.
enum { STICK_WALK = 16 };
static inline int vita_movement(int lx, int ly, int previous)
{
    int ax = lx < 0 ? -lx : lx, ay = ly < 0 ? -ly : ly;
    int x = ax >= (previous & 10 ? 32 : 40) && 2 * ax >= ay;
    int y = ay >= (previous & 5 ? 32 : 40) && 2 * ay >= ax;
    int keys = (x ? (lx < 0 ? 2 : 8) : 0) | (y ? (ly < 0 ? 1 : 4) : 0);
    int threshold = (previous & 15) && !(previous & STICK_WALK) ? 106 : 118;
    if (keys && ax*ax + ay*ay < threshold*threshold) keys |= STICK_WALK;
    return keys;
}

struct vita_look {
    uint64_t last;
    float x, y;
};

static inline int vita_axis(int raw, float distance, float *fraction)
{
    int a = raw < 0 ? -raw : raw;
    if (a <= 20) {
        *fraction = 0;
        return 0;
    }
    float u = (a > 127 ? 107 : a - 20) / 107.0f;
    float v = distance * u * (0.12f + 0.88f * u);
    v = (raw < 0 ? -v : v) + *fraction;
    int whole = (int)v;
    *fraction = v - whole;
    return whole;
}

static inline void vita_look_step(struct vita_look *look, uint64_t now, int rx, int ry,
                                  int camera, int *dx, int *dy)
{
    uint64_t elapsed = look->last && now >= look->last ? now - look->last : 16667;
    look->last = now;
    if (!camera) {
        look->x = look->y = 0;
        *dx = rx * (rx < 0 ? -rx : rx) / 600;
        *dy = ry * (ry < 0 ? -ry : ry) / 600;
        return;
    }
    // Clamp a single step after a long frame or resume. Keep subpixel
    // motion across frames so slow aiming still works at high FPS.
    if (elapsed > 500000) elapsed = 16667;
    if (elapsed > 125000) elapsed = 125000;
    float seconds = (float)elapsed * 0.000001f;
    *dx = vita_axis(rx, seconds * 2600.0f, &look->x);
    *dy = vita_axis(ry, seconds * 1800.0f, &look->y);
}

static inline int vita_camera_active(int hidden, int exclusive, int replies, int barter, int keyboard)
{
    return (hidden || exclusive) && !replies && !barter && !keyboard;
}
