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
    float a[9], b[9], axis[3], angle;
    view(0, 0, a), view(1.5f, 0, b), assert(!warp_turn(a, b, axis, &angle));  // a cut
    memcpy(b, a, sizeof b), b[0] *= 1.2f, b[1] *= 1.2f, b[2] *= 1.2f, assert(!warp_turn(a, b, axis, &angle));  // a zoom
    printf("warp: worst error %.2g of half a screen\n", worst);
    assert(worst < 2e-3f);
    return 0;
}
