// The game's CalcAnimation as decompiled (x87: every expression in double, every store in float) against runtime/bl_pose_calc.h,
// on random tracks:  clang -O2 -fno-strict-aliasing -Iruntime tests/pose_calc.c -lm -o /tmp/t && /tmp/t
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "bl_pose_calc.h"

static void old_quat(int frame, float s, const struct pose_bone *b, const struct pose_anim *a, float *q)
{
    float q1[4], q2[4], l[4];
    if (a->weight == 0) { q[0] = q[1] = q[2] = q[3] = 0; return; }
    for (int j = 0; j < 4; j++) {
        if (a->quat[j] == 0) q1[j] = q2[j] = b->quat[j];
        else {
            const pose_run *r = (const pose_run *)((const uint8_t *)a + a->quat[j]);
            int k = frame;
            while (r->n.total <= k) { k -= r->n.total; r += r->n.valid + 1; }
            if (r->n.valid > k) {
                q1[j] = r[k + 1].v;
                if (r->n.valid > k + 1) q2[j] = r[k + 2].v;
                else if (r->n.total > k + 1) q2[j] = q1[j];
                else q2[j] = r[r->n.valid + 2].v;
            } else {
                q1[j] = r[r->n.valid].v;
                if (r->n.total > k + 1) q2[j] = q1[j];
                else q2[j] = r[r->n.valid + 2].v;
            }
            q1[j] *= b->quat_scale[j], q2[j] *= b->quat_scale[j];
        }
    }
    if (!memcmp(q1, q2, 16)) { memcpy(q, q1, 16); return; }
    double d = 0, e = 0;
    for (int i = 0; i < 4; i++) d += ((double)q1[i] - q2[i]) * ((double)q1[i] - q2[i]), e += ((double)q1[i] + q2[i]) * ((double)q1[i] + q2[i]);
    for (int i = 0; i < 4; i++) l[i] = d > e ? -q2[i] : q2[i];
    float p = 1.0f - s;
    for (int i = 0; i < 4; i++) q[i] = (float)((double)p * q1[i] + (double)s * l[i]);
    float r = (float)((double)q[3] * q[3] + (double)q[2] * q[2] + (double)q[1] * q[1] + (double)q[0] * q[0]);
    if (r) { r = (float)sqrt(r); float n = (float)(1.0 / r); for (int i = 0; i < 4; i++) q[i] *= n; }
}

static void old_pos(int frame, float s, const struct pose_bone *b, const struct pose_anim *a, float *pos)
{
    if (a->weight == 0) { pos[0] = pos[1] = pos[2] = 0; return; }
    for (int j = 0; j < 3; j++) {
        pos[j] = b->pos[j];
        if (!a->pos[j]) continue;
        const pose_run *r = (const pose_run *)((const uint8_t *)a + a->pos[j]);
        int k = frame;
        if (r->n.total < r->n.valid) k = 0;
        while (r->n.total <= k) { k -= r->n.total; r += r->n.valid + 1; if (r->n.total < r->n.valid) k = 0; }
        if (r->n.valid > k) {
            if (r->n.valid > k + 1) pos[j] += (r[k + 1].v * (1.0 - s) + s * (double)r[k + 2].v) * b->pos_scale[j];
            else pos[j] += (double)r[k + 1].v * b->pos_scale[j];
        } else if (r->n.total <= k + 1) pos[j] += (r[r->n.valid].v * (1.0 - s) + s * (double)r[r->n.valid + 2].v) * b->pos_scale[j];
        else pos[j] += (double)r[r->n.valid].v * b->pos_scale[j];
    }
}

static float rnd(float lo, float hi) { return lo + (hi - lo) * (float)(rand() / (double)RAND_MAX); }

int main(void)
{
    enum { BONES = 64, FRAMES = 60 };
    static struct pose_bone b[BONES];
    static struct { struct pose_anim a[BONES]; int16_t runs[BONES * 7 * (FRAMES * 2 + 8)]; } t;
    double worst_q = 0, worst_p = 0;
    for (int round = 0; round < 400; round++) {
        int at = 0;
        for (int i = 0; i < BONES; i++) {
            t.a[i].weight = rand() % 10 ? 1 : 0;
            for (int j = 0; j < 4; j++) b[i].quat[j] = rnd(-1, 1), b[i].quat_scale[j] = 1 / 32768.0f;
            for (int j = 0; j < 3; j++) b[i].pos[j] = rnd(-20, 20), b[i].pos_scale[j] = rnd(0.0001f, 0.001f);
            for (int j = 0; j < 7; j++) {
                int32_t *o = j < 3 ? &t.a[i].pos[j] : &t.a[i].quat[j - 3];
                if (rand() % 4 == 0) { *o = 0; continue; }
                *o = (int32_t)((uint8_t *)&t.runs[at] - (uint8_t *)&t.a[i]);
                int v = rand() % 40000 - 20000;
                for (int f = 0; f < FRAMES + 2;) {  // runs: some values, the last one held
                    int total = 1 + rand() % 20, valid = 1 + rand() % total;
                    pose_run h; h.n.valid = (uint8_t)valid, h.n.total = (uint8_t)total;
                    t.runs[at++] = h.v;
                    for (int k = 0; k < valid; k++) t.runs[at++] = (int16_t)(v += rand() % 600 - 300);
                    f += total;
                }
                t.runs[at] = t.runs[at + 1] = 0;
            }
        }
        uint32_t mask[2] = { (uint32_t)rand() * 2u + 1, ~0u };
        float p0[BONES][3] = { 0 }, q0[BONES][4] = { 0 }, p1[BONES][3] = { 0 }, q1[BONES][4] = { 0 }, s = round % 7 ? rnd(0, 1) : 0;
        int frame = rand() % FRAMES;
        for (int i = 0; i < BONES; i++)
            if (mask[i >> 5] >> (i & 31) & 1) old_quat(frame, s, &b[i], &t.a[i], q0[i]), old_pos(frame, s, &b[i], &t.a[i], p0[i]);
        pose_calc(BONES, b, t.a, frame, s, mask, (uint8_t *)p1, (uint8_t *)q1);
        for (int i = 0; i < BONES; i++) {
            for (int j = 0; j < 4; j++) worst_q = fmax(worst_q, fabs(q0[i][j] - q1[i][j]));
            for (int j = 0; j < 3; j++) worst_p = fmax(worst_p, fabs(p0[i][j] - p1[i][j]));
        }
    }
    printf("largest difference: quaternion %.3g, position %.3g units\n", worst_q, worst_p);
    assert(worst_q < 1e-6 && worst_p < 1e-5);
    return 0;
}
