// Animation tracks of one sequence at one moment, native (bl_pose_calc.h), on the server and the client. The translated code went
// through the guest's stack twice for every bone.
//   BL_POSE=0        the old functions
//   BL_POSE_STATS=1  calls, bones and time every 2048 calls (with BL_POSE=0 too: the other side of the comparison)
//   BL_POSE_CHECK=1  runs both on every input and logs the largest difference
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "bl_hook.h"
#include "bl_pose_calc.h"
#include "bl_vm.h"
#include "llasm_cpu.h"
#include "plat.h"

#ifdef BL_HOOK
BL_HOOK(nat_client_10089B20);
BL_HOOK(nat_vampire_100C2420);

typedef void calc_fn(_cpu *cpu, uint32_t hdr, uint32_t pos, uint32_t q, uint32_t anim, uint32_t mask, float cycle);
extern calc_fn bl_old_nat_client_10089B20, bl_old_nat_vampire_100C2420;

static int on = -1, stats, check;
static struct { unsigned calls, bones; uint64_t us; float q, pos; } sum[2];

static void setup(void)
{
    on = getenv("BL_POSE") ? atoi(getenv("BL_POSE")) : 1;
    stats = getenv("BL_POSE_STATS") != NULL, check = getenv("BL_POSE_CHECK") != NULL;
}

static void fast(uint32_t hdr, uint32_t pos, uint32_t q, uint32_t anim, uint32_t mask, float cycle)
{
    const int32_t *h = bl_g2h(hdr), *a = bl_g2h(anim);  // bones: +0xf0 how many, +0xf4 where; frames +0xc, tracks +0x30
    float at = (float)(a[3] - 1) * cycle;
    int frame = (int)at;
    pose_calc(h[0xf0 / 4], (const void *)((const uint8_t *)h + h[0xf4 / 4]), (const void *)((const uint8_t *)a + a[0x30 / 4]), frame,
              at - (float)frame, (const uint32_t *)bl_g2h(mask) + 1, bl_g2h(pos), bl_g2h(q));
}

static void compare(int side, calc_fn *old, _cpu *cpu, uint32_t hdr, uint32_t pos, uint32_t q, uint32_t anim, uint32_t mask, float cycle)
{
    static _Thread_local float p2[350][3], q2[350][4];
    const float *p1 = bl_g2h(pos), *q1 = bl_g2h(q);
    int n = ((const int32_t *)bl_g2h(hdr))[0xf0 / 4];
    old(cpu, hdr, pos, q, anim, mask, cycle);
    if (n <= 0 || n > 350) return;
    memcpy(p2, p1, (size_t)n * 12), memcpy(q2, q1, (size_t)n * 16);
    fast(hdr, pos, q, anim, mask, cycle);
    for (int i = 0; i < n * 3; i++) { float d = fabsf(p1[i] - p2[0][i]); if (!(d <= sum[side].pos)) sum[side].pos = d; }
    for (int i = 0; i < n * 4; i++) { float d = fabsf(q1[i] - q2[0][i]); if (!(d <= sum[side].q)) sum[side].q = d; }
}

static void calc(int side, calc_fn *old, _cpu *cpu, uint32_t hdr, uint32_t pos, uint32_t q, uint32_t anim, uint32_t mask, float cycle)
{
    if (on < 0) setup();
    uint64_t t = stats ? plat_us() : 0;
    if (check) compare(side, old, cpu, hdr, pos, q, anim, mask, cycle);
    else if (on) fast(hdr, pos, q, anim, mask, cycle);
    else old(cpu, hdr, pos, q, anim, mask, cycle);
    if (!stats && !check) return;
    const uint32_t *m = (const uint32_t *)bl_g2h(mask) + 1;
    int n = ((const int32_t *)bl_g2h(hdr))[0xf0 / 4];
    sum[side].us += stats ? plat_us() - t : 0;
    for (int i = 0; i < n; i++) sum[side].bones += m[i >> 5] >> (i & 31) & 1;
    if (++sum[side].calls < 2048) return;
    plat_log("[pose] %s: %u calls, %u bones, %u us; largest difference: quaternion %g, position %g", side ? "server" : "client", sum[side].calls,
             sum[side].bones, (unsigned)sum[side].us, sum[side].q, sum[side].pos);
    memset(&sum[side], 0, sizeof sum[side]);
}

void bl_new_nat_client_10089B20(_cpu *cpu, uint32_t hdr, uint32_t pos, uint32_t q, uint32_t anim, uint32_t mask, float cycle)
{
    calc(0, bl_old_nat_client_10089B20, cpu, hdr, pos, q, anim, mask, cycle);
}

void bl_new_nat_vampire_100C2420(_cpu *cpu, uint32_t hdr, uint32_t pos, uint32_t q, uint32_t anim, uint32_t mask, float cycle)
{
    calc(1, bl_old_nat_vampire_100C2420, cpu, hdr, pos, q, anim, mask, cycle);
}
#endif
