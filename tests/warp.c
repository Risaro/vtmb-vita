// A camera turning at a steady rate: the predicted map must land on the picture where the real next frame has the point.
#include <assert.h>
#include <stdio.h>
#include "../runtime/d3d9/d3d9_warp.h"
static void view(float yaw, float pitch, float m[9])
{   // Source: x forward, y left, z up; 75 degrees wide, 16:9
    float cy = cosf(yaw), sy = sinf(yaw), cp = cosf(pitch), sp = sinf(pitch), px = 1 / tanf(0.6545f), py = px * 16 / 9;
    const float right[3] = { sy, -cy, 0 }, up[3] = { sp * cy, sp * sy, cp }, fwd[3] = { cp * cy, cp * sy, -sp };
    for (int i = 0; i < 3; i++) m[i] = right[i] * px, m[3 + i] = up[i] * py, m[6 + i] = fwd[i];
}
static void at(const float m[9], const float v[3], float o[3]) { for (int i = 0; i < 3; i++) o[i] = m[3 * i] * v[0] + m[3 * i + 1] * v[1] + m[3 * i + 2] * v[2]; }
int main(void)
{
    float worst = 0;
    for (int k = 0; k < 400; k++) {
        float yaw = k * 0.37f, w = (k % 21 - 10) * 0.02f, t = (k % 11) / 10.0f, a[9], b[9], now[9], h[9], axis[3], angle;
        view(yaw, 0, a), view(yaw + w, 0, b), view(yaw + w + w * t, 0, now);
        int turning = warp_turn(a, b, axis, &angle);
        assert(turning == (w != 0));
        if (!turning) continue;
        assert(fabsf(angle - fabsf(w)) < 1e-4f && warp_map(b, axis, angle * t, h));
        for (int j = 0; j < 9; j++) {
            float dir[3], seen[3], pic[3], got[3], i[9], p[3] = { (j % 3 - 1) * 0.8f, (j / 3 - 1) * 0.8f, 1 };
            assert(warp_invert(now, i)), at(i, p, dir), at(now, dir, seen), at(b, dir, pic), at(h, seen, got);
            float ex = fabsf(got[0] / got[2] - pic[0] / pic[2]) + fabsf(got[1] / got[2] - pic[1] / pic[2]);
            if (ex > worst) worst = ex;
        }
    }
    float moved = 0;  // turning and walking at once, points from 20 units away
    for (int k = 0; k < 300; k++) {
        float yaw = k * 0.21f, t = (k % 9) / 8.0f, a[9], b[9], now[9], h[9], axis[3], angle, eye[3], back[3], e[3];
        const float from[3] = { 1000 + k, -500, 64 }, go[3] = { 25 * cosf(yaw), 25 * sinf(yaw), 0 }, part[3] = { go[0] * t, go[1] * t, 0 };
        view(yaw - 0.05f, 0, a), view(yaw, 0, b), view(yaw + 0.05f * t, 0, now), at(b, from, eye);
        for (int i = 0; i < 3; i++) eye[i] = -eye[i];
        assert(warp_eye(b, eye, back) && fabsf(back[0] - from[0]) + fabsf(back[1] - from[1]) + fabsf(back[2] - from[2]) < 0.02f);
        assert(warp_turn(a, b, axis, &angle) && warp_map(b, axis, angle * t, h)), warp_shift(b, part, e);
        for (int j = 0; j < 9; j++) {
            float i[9], dir[3], pic[3], rel[3], p[3], scr[3] = { (j % 3 - 1) * 0.7f, (j / 3 - 1) * 0.7f, 1 }, depth = 60 + 37 * j;
            assert(warp_invert(now, i)), at(i, scr, dir);
            for (int r = 0; r < 3; r++) rel[r] = dir[r] * depth + part[r];  // the point, seen from the picture's camera
            at(b, rel, pic), at(h, scr, p);
            float q[3], w = pic[2]; for (int r = 0; r < 3; r++) q[r] = p[r] * (1 - e[2] / w) + e[r] * p[2] / w;
            float ex = fabsf(q[0] / q[2] - pic[0] / pic[2]) + fabsf(q[1] / q[2] - pic[1] / pic[2]);
            if (ex > moved) moved = ex;
        }
    }
    printf("warp: worst error walking %.2g\n", moved);
    assert(moved < 2e-3f);
    float a[9], b[9], axis[3], angle;
    view(0, 0, a), view(1.5f, 0, b), assert(!warp_turn(a, b, axis, &angle));  // a cut
    memcpy(b, a, sizeof b), b[0] *= 1.2f, b[1] *= 1.2f, b[2] *= 1.2f, assert(!warp_turn(a, b, axis, &angle));  // a zoom
    printf("warp: worst error %.2g of half a screen\n", worst);
    assert(worst < 2e-3f);
    return 0;
}
