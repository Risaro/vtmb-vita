// Camera turn between two game frames as a map from screen to picture (BL_WARP, d3d9_render_gxm.c).
// A view-projection without its translation sends a direction to (x, y, w). With M of the last frame and D the turn from
// the frame before, the camera t of a frame later sees through M D^t, so its pixel p shows the picture at M D^-t M^-1 p.
#pragma once
#include <math.h>
#include <string.h>

static int warp_invert(const float m[9], float out[9])
{
    float a = m[4] * m[8] - m[5] * m[7], b = m[5] * m[6] - m[3] * m[8], c = m[3] * m[7] - m[4] * m[6];
    float d = m[0] * a + m[1] * b + m[2] * c;
    if (!(fabsf(d) > 1e-6f)) return 0;
    d = 1 / d;
    out[0] = a * d, out[1] = (m[2] * m[7] - m[1] * m[8]) * d, out[2] = (m[1] * m[5] - m[2] * m[4]) * d;
    out[3] = b * d, out[4] = (m[0] * m[8] - m[2] * m[6]) * d, out[5] = (m[2] * m[3] - m[0] * m[5]) * d;
    out[6] = c * d, out[7] = (m[1] * m[6] - m[0] * m[7]) * d, out[8] = (m[0] * m[4] - m[1] * m[3]) * d;
    return 1;
}

static void warp_mul(const float a[9], const float b[9], float out[9])
{
    float r[9];
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) r[3 * i + j] = a[3 * i] * b[j] + a[3 * i + 1] * b[3 + j] + a[3 * i + 2] * b[6 + j];
    memcpy(out, r, sizeof r);
}

// Turn from view `a` to view `b` (directions, row-major): axis and angle. 0: no turn that may be continued, which
// also covers a cut, a teleport and a change of the field of view.
static int warp_turn(const float a[9], const float b[9], float axis[3], float *angle)
{
    float i[9], d[9];
    *angle = 0;
    if (!warp_invert(a, i)) return 0;
    warp_mul(i, b, d);
    for (int r = 0; r < 3; r++)
        for (int s = r; s < 3; s++) {
            float dot = d[3 * r] * d[3 * s] + d[3 * r + 1] * d[3 * s + 1] + d[3 * r + 2] * d[3 * s + 2];
            if (!(fabsf(dot - (r == s)) < 0.01f)) return 0;
        }
    float x = d[7] - d[5], y = d[2] - d[6], z = d[3] - d[1], n = sqrtf(x * x + y * y + z * z);  // 2 sin(angle)
    float c = d[0] + d[4] + d[8] - 1;                                                          // 2 cos(angle)
    if (n < 1e-5f || c < 1.6f) return 0;  // still, or more than 37 degrees in a frame
    axis[0] = x / n, axis[1] = y / n, axis[2] = z / n;
    *angle = atan2f(n, c);
    return 1;
}

// out: clip (x, y, w) on the screen now -> clip in the picture of view m; `angle` is the turn since that picture.
static int warp_map(const float m[9], const float axis[3], float angle, float out[9])
{
    float i[9], s = sinf(-angle), c = cosf(-angle), k = 1 - c, x = axis[0], y = axis[1], z = axis[2];
    if (!warp_invert(m, i)) return 0;
    const float r[9] = { c + x * x * k, x * y * k - z * s, x * z * k + y * s, y * x * k + z * s, c + y * y * k, y * z * k - x * s,
                         z * x * k - y * s, z * y * k + x * s, c + z * z * k };
    warp_mul(m, r, out);
    warp_mul(out, i, out);
    return 1;
}

// Where the camera stands: rows x, y, w of a view-projection, `t` their fourth members.
static int warp_eye(const float m[9], const float t[3], float eye[3])
{
    float i[9];
    if (!warp_invert(m, i)) return 0;
    for (int r = 0; r < 3; r++) eye[r] = -(i[3 * r] * t[0] + i[3 * r + 1] * t[1] + i[3 * r + 2] * t[2]);
    return 1;
}

// The same for a camera that also moves by `move` (world units): a point that is w_s deep in the picture and seen in
// direction p = h (x, y, 1) lies in the picture at q = p (1 - e_w / w_s) + e p_w / w_s. This is what the shader computes.
static void warp_shift(const float m[9], const float move[3], float e[3])
{
    for (int r = 0; r < 3; r++) e[r] = m[3 * r] * move[0] + m[3 * r + 1] * move[1] + m[3 * r + 2] * move[2];
}
