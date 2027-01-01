#pragma once
// One animation at one moment, for every bone of a mask: the run-length tracks, the blend of the two frames and its normalising.
// Same order of work and the same rounding steps as the game's functions: server 100C2420 (100C0E50, 100C1070, 1013AAB0),
// client 10089B20. tests/pose_calc.c compares them.
#include <math.h>
#include <stdint.h>
#include <string.h>
#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif

typedef float pose_f __attribute__((may_alias));
typedef int32_t pose_i __attribute__((may_alias));
typedef union { struct { uint8_t valid, total; } n; int16_t v; } pose_run;

struct pose_bone {  // 0xa0 bytes in the model file
    int32_t name, parent;
    uint8_t pad[0x18];
    float pos[3], quat[4], pos_scale[3], quat_scale[4];  // 0x20, 0x2c, 0x3c, 0x48
    uint8_t rest[0xa0 - 0x58];
};
struct pose_anim { float weight; int32_t pos[3], quat[4]; };  // 0x20 bytes, offsets from itself
_Static_assert(sizeof(struct pose_bone) == 0xa0 && sizeof(struct pose_anim) == 0x20, "model file");

static inline void pose_quat(int frame, float s, const struct pose_bone *b, const struct pose_anim *a, pose_f *out)
{
    float q1[4], q2[4];
    if (a->weight == 0) { out[0] = out[1] = out[2] = out[3] = 0; return; }
    for (int j = 0; j < 4; j++) {
        if (!a->quat[j]) { q1[j] = q2[j] = b->quat[j]; continue; }
        const pose_run *r = (const pose_run *)((const uint8_t *)a + a->quat[j]);
        int k = frame, v1, v2;
        while (r->n.total <= k) k -= r->n.total, r += r->n.valid + 1;
        if (r->n.valid > k) {
            v1 = r[k + 1].v;
            v2 = r->n.valid > k + 1 ? r[k + 2].v : r->n.total > k + 1 ? v1 : r[r->n.valid + 2].v;
        } else {
            v1 = r[r->n.valid].v;
            v2 = r->n.total > k + 1 ? v1 : r[r->n.valid + 2].v;
        }
        q1[j] = (float)v1 * b->quat_scale[j], q2[j] = (float)v2 * b->quat_scale[j];
    }
    if (!memcmp(q1, q2, sizeof q1)) { memcpy(out, q1, sizeof q1); return; }
    float d = 0, e = 0;  // the nearer of q2 and -q2
    for (int j = 0; j < 4; j++) d += (q1[j] - q2[j]) * (q1[j] - q2[j]), e += (q1[j] + q2[j]) * (q1[j] + q2[j]);
    float p = 1.0f - s, t = d > e ? -s : s, r = 0;
    for (int j = 0; j < 4; j++) q1[j] = p * q1[j] + t * q2[j];
    r = q1[3] * q1[3] + q1[2] * q1[2] + q1[1] * q1[1] + q1[0] * q1[0];
    if (r != 0) { r = 1.0f / sqrtf(r); for (int j = 0; j < 4; j++) q1[j] *= r; }
    memcpy(out, q1, sizeof q1);
}

static inline void pose_pos(int frame, float s, const struct pose_bone *b, const struct pose_anim *a, pose_f *out)
{
    if (a->weight == 0) { out[0] = out[1] = out[2] = 0; return; }
    for (int j = 0; j < 3; j++) {
        float v = b->pos[j];
        if (a->pos[j]) {
            const pose_run *r = (const pose_run *)((const uint8_t *)a + a->pos[j]);
            int k = frame, v1, v2;
            if (r->n.total < r->n.valid) k = 0;
            while (r->n.total <= k) {
                k -= r->n.total, r += r->n.valid + 1;
                if (r->n.total < r->n.valid) k = 0;
            }
            if (r->n.valid > k) v1 = r[k + 1].v, v2 = r->n.valid > k + 1 ? r[k + 2].v : v1;
            else v1 = r[r->n.valid].v, v2 = r->n.total <= k + 1 ? r[r->n.valid + 2].v : v1;
            v += (v1 == v2 ? (float)v1 : (float)v1 * (1.0f - s) + s * (float)v2) * b->pos_scale[j];
        }
        out[j] = v;
    }
}

static inline void pose_calc(int count, const struct pose_bone *b, const struct pose_anim *a, int frame, float s, const uint32_t *mask,
                             uint8_t *pos, uint8_t *q)
{
    for (int i = 0; i < count; i++) {
        if (!(mask[i >> 5] >> (i & 31) & 1)) continue;
        __builtin_prefetch(&a[i + 2]);
        pose_quat(frame, s, &b[i], &a[i], (pose_f *)(q + 16 * i));
        pose_pos(frame, s, &b[i], &a[i], (pose_f *)(pos + 12 * i));
    }
}
