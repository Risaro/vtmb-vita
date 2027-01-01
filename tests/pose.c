// clang -O2 tests/pose.c -lm: the camera and bones of a scene drawn between two frames (runtime/d3d9/d3d9_pose.h).
#include <assert.h>
#include <stdio.h>
#include "../runtime/d3d9/d3d9_warp.h"
#include "../runtime/d3d9/d3d9_pose.h"

static void camera(float yaw, float pitch, const float e[3], float m[4][4])
{
    float cy = cosf(yaw), sy = sinf(yaw), cp = cosf(pitch), sp = sinf(pitch);
    const float f[3] = { cy * cp, sy * cp, sp }, r[3] = { sy, -cy, 0 }, u[3] = { -cy * sp, -sy * sp, cp };
    for (int i = 0; i < 3; i++) m[0][i] = 1.2f * r[i], m[1][i] = 2.1f * u[i], m[2][i] = f[i] * 1.0003f, m[3][i] = f[i];
    for (int i = 0; i < 4; i++) m[i][3] = -pose_dot(m[i], e);
    m[2][3] -= 8;
}
static void rows(float m[4][4], float o[9]) { for (int i = 0; i < 3; i++) memcpy(o + 3 * i, m[i == 2 ? 3 : i], 12); }

int main(void)
{
    float worst = 0;
    for (int k = 0; k < 500; k++) {
        float yaw = k * 0.37f, dy = 0.08f * sinf(k), t = (k % 11) / 10.0f, a[4][4], b[4][4], want[4][4], got[4][4], ma[9], mb[9], axis[3] = { 0, 0, 1 }, angle = 0, eye[3], back[3];
        const float e0[3] = { 1700 - k, -3200 + k, 50 }, mv[3] = { 15, -9, 1 }, e1[3] = { e0[0] + mv[0], e0[1] + mv[1], e0[2] + mv[2] };
        const float part[3] = { mv[0] * t, mv[1] * t, mv[2] * t }, e2[3] = { e1[0] + part[0], e1[1] + part[1], e1[2] + part[2] };
        camera(yaw, 0.2f, e0, a), camera(yaw + dy, 0.2f, e1, b), camera(yaw + dy * (1 + t), 0.2f, e2, want);
        rows(a, ma), rows(b, mb);
        const float tr[3] = { b[0][3], b[1][3], b[3][3] };
        assert(warp_eye(mb, tr, eye));
        if (!warp_turn(ma, mb, axis, &angle)) angle = 0;
        pose_camera(b, eye, axis, angle * t, part, got);
        for (int j = 0; j < 27; j++) {  // points 30 to 1000 units ahead
            float yw = yaw + dy + ((j % 3) - 1) * 0.5f, d = 30 * powf(1.14f, j), p[3] = { e2[0] + cosf(yw) * d, e2[1] + sinf(yw) * d, e2[2] + (j / 3 % 3 - 1) * d * 0.3f };
            float g[4], w[4];
            for (int r = 0; r < 4; r++) g[r] = pose_dot(got[r], p) + got[r][3], w[r] = pose_dot(want[r], p) + want[r][3];
            for (int r = 0; r < 3; r++) { float x = fabsf(g[r] / g[3] - w[r] / w[3]); if (x > worst) worst = x; }
        }
        // the camera's matrix for a model, straight and through the inverse
        const float bone[12] = { 0, -1, 0, 1700, 1, 0, 0, -3100, 0, 0, 1, 20 };
        float m1[4][4], m2[4][4], m3[4][4]; double inv[4][4], q[4][4];
        pose_model(b, bone, m1), pose_model(got, bone, m2);
        assert(pose_invert(b, inv));
        for (int r = 0; r < 4; r++) for (int i = 0; i < 4; i++) { q[r][i] = 0; for (int n = 0; n < 4; n++) q[r][i] += got[r][n] * inv[n][i]; }
        pose_mul(q, m1, m3);
        assert(pose_near(m3, m2)), assert(pose_near(m1, m1) && !pose_near(m1, a));
        (void)back;
    }
    printf("pose: worst camera error %.2g of half a screen\n", worst);
    assert(worst < 2e-3f);
    const float a[12] = { 1, 0, 0, 10, 0, 1, 0, 0, 0, 0, 1, 5 }, b[12] = { cosf(0.6f), -sinf(0.6f), 0, 14, sinf(0.6f), cosf(0.6f), 0, 2, 0, 0, 1, 5 }, far[12] = { 1, 0, 0, 500, 0, 1, 0, 0, 0, 0, 1, 5 };
    float m[12];
    pose_bone(a, b, 0, m), assert(!memcmp(m, a, sizeof a));
    pose_bone(a, b, 1, m), assert(!memcmp(m, b, sizeof b) || fabsf(m[3] - 14) < 1e-5f);
    pose_bone(a, b, 0.5f, m), assert(fabsf(m[0] - cosf(0.3f)) < 1e-3f && fabsf(m[4] - sinf(0.3f)) < 1e-3f && fabsf(m[3] - 12) < 1e-5f);
    pose_bone(a, far, 0.5f, m), assert(m[3] == 500);
    puts("pose: bones ok");
    return 0;
}
