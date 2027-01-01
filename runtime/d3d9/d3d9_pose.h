// The scene drawn again between two of the game's frames (BL_WARP): the camera goes on, models go from their last pose to this one.
// Source's vertex shaders take clip = c8..c11 * world, clip = c4..c7 * model, and bones as rows c48, c49, c50 of model to world each.
#pragma once
#include <math.h>
#include <string.h>

static inline float pose_dot(const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

// `vp` (rows x, y, z, w) for a camera that stands at `eye`, then turned by `angle` around `axis` (as warp_turn gives them) and moved.
static void pose_camera(float vp[4][4], const float eye[3], const float axis[3], float angle, const float move[3], float out[4][4])
{
    float c = cosf(angle), s = sinf(angle), x = axis[0], y = axis[1], z = axis[2], k = 1 - c;
    const float d[9] = { c + x * x * k, x * y * k - z * s, x * z * k + y * s, y * x * k + z * s, c + y * y * k, y * z * k - x * s,
                         z * x * k - y * s, z * y * k + x * s, c + z * z * k };
    for (int r = 0; r < 4; r++) {
        float n[3], t = vp[r][3] + pose_dot(vp[r], eye);  // what the row adds besides the eye's place
        for (int i = 0; i < 3; i++) n[i] = vp[r][0] * d[i] + vp[r][1] * d[3 + i] + vp[r][2] * d[6 + i];
        out[r][3] = t - pose_dot(n, eye) - pose_dot(n, move);
        memcpy(out[r], n, 12);
    }
}

// a * (3 rows of a model's matrix, and 0 0 0 1)
static void pose_model(float a[4][4], const float *b, float out[4][4])
{
    float m[4][4];
    for (int r = 0; r < 4; r++)
        for (int i = 0; i < 4; i++) m[r][i] = a[r][0] * b[i] + a[r][1] * b[4 + i] + a[r][2] * b[8 + i] + (i == 3 ? a[r][3] : 0);
    memcpy(out, m, sizeof m);
}

// The same camera but for rounding, which reaches a tenth of a unit far from the map's middle.
static int pose_near(float a[4][4], float b[4][4])
{
    for (int r = 0; r < 4; r++)
        for (int i = 0; i < 4; i++)
            if (!(fabsf(a[r][i] - b[r][i]) <= 1e-3f + 2e-4f * fabsf(b[r][i]) + (i == 3 ? 0.5f : 0))) return 0;
    return 1;
}

static int pose_invert(float a[4][4], double out[4][4])
{
    double m[4][8];
    for (int r = 0; r < 4; r++)
        for (int i = 0; i < 8; i++) m[r][i] = i < 4 ? (double)a[r][i] : i - 4 == r;
    for (int c = 0; c < 4; c++) {
        int p = c;
        for (int r = c + 1; r < 4; r++) if (fabs(m[r][c]) > fabs(m[p][c])) p = r;
        if (fabs(m[p][c]) < 1e-9) return 0;
        for (int i = 0; i < 8; i++) { double t = m[c][i]; m[c][i] = m[p][i], m[p][i] = t; }
        double q = 1 / m[c][c];
        for (int i = 0; i < 8; i++) m[c][i] *= q;
        for (int r = 0; r < 4; r++)
            if (r != c) { double f = m[r][c]; for (int i = 0; i < 8; i++) m[r][i] -= f * m[c][i]; }
    }
    for (int r = 0; r < 4; r++) memcpy(out[r], m[r] + 4, 32);
    return 1;
}

static void pose_mul(double a[4][4], float b[4][4], float out[4][4])
{
    for (int r = 0; r < 4; r++)
        for (int i = 0; i < 4; i++) out[r][i] = (float)(a[r][0] * b[0][i] + a[r][1] * b[1][i] + a[r][2] * b[2][i] + a[r][3] * b[3][i]);
}

// Between two bones (3 rows each), t from a to b. A bone that turned far or jumped is not the same bone's next pose: b.
static void pose_bone(const float *a, const float *b, float t, float *out)
{
    float far2 = 0;
    for (int r = 0; r < 3; r++) far2 += (a[4 * r + 3] - b[4 * r + 3]) * (a[4 * r + 3] - b[4 * r + 3]);
    if (!(far2 < 64 * 64) || pose_dot(a, b) + pose_dot(a + 4, b + 4) + pose_dot(a + 8, b + 8) < 1 * pose_dot(b, b)) t = 1;
    float m[12];
    for (int i = 0; i < 12; i++) m[i] = a[i] + (b[i] - a[i]) * t;
    if (t > 0 && t < 1)  // a straight line between two turns shortens the rows
        for (int r = 0; r < 3; r++) {
            float l = pose_dot(m + 4 * r, m + 4 * r), w = pose_dot(b + 4 * r, b + 4 * r);
            if (l > 1e-12f) { l = sqrtf(w / l); for (int i = 0; i < 3; i++) m[4 * r + i] *= l; }
        }
    memcpy(out, m, sizeof m);
}
