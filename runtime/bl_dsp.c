// The sound inner loops, native: in the recompiled code they are emulated MMX and x87, and took a quarter of a
// frame on the console. BL_DSP=0: the originals; BL_DSP=2: both, compared (PC stand).
//
//   bl_engine_Mix16      engine 20136D50: adds a mono 16-bit channel to the stereo 32-bit paint buffer
//   bl_mssmp3_Synth      mssmp3 26F07A66: the MP3 polyphase window, 32 samples a call
#include <stdlib.h>
#include <string.h>

#include "bl_vm.h"
#include "llasm_cpu.h"
#include "plat.h"
#ifdef __ARM_NEON
#include <arm_neon.h>
#endif

extern void engine_Mix16Orig(void *cpu);
extern void mssmp3_SynthOrig(void *cpu);

static int mode(void)
{
    static int m = -1;
    if (m < 0) m = getenv("BL_DSP") ? atoi(getenv("BL_DSP")) : 1;
    return m;
}

static inline int sat16(int v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : v; }

// (paint, volumes, samples, fraction, step 4.28, count)
static void mix16(int32_t *out, int32_t vl, int32_t vr, const int16_t *s, uint32_t frac, uint32_t step, int32_t count)
{
    int l = sat16(vl), r = sat16(vr);
    if (step == 0x10000000) {
#ifdef __ARM_NEON
        int16x4_t vol = vdup_n_s16((int16_t)l), vor = vdup_n_s16((int16_t)r);
        for (; count >= 4; count -= 4, s += 4, out += 8) {
            int16x4_t x = vld1_s16(s);
            int32x4x2_t o = vld2q_s32(out);
            o.val[0] = vsraq_n_s32(o.val[0], vmull_s16(x, vol), 8);
            o.val[1] = vsraq_n_s32(o.val[1], vmull_s16(x, vor), 8);
            vst2q_s32(out, o);
        }
#endif
        for (; count >= 2; count -= 2, s += 2, out += 4) {
            out[0] += s[0] * l >> 8, out[1] += s[0] * r >> 8;
            out[2] += s[1] * l >> 8, out[3] += s[1] * r >> 8;
        }
        if (count == 1) out[0] += (int32_t)((uint32_t)s[0] * (uint32_t)vl) >> 8, out[1] += (int32_t)((uint32_t)s[0] * (uint32_t)vr) >> 8;
        return;
    }
    // 32.32 position: the step's low 28 bits on top of a word, its (signed) top 4 whole samples.
    uint32_t lo = step << 4;
    int32_t hi = (int32_t)step >> 28, at = 0;
    for (; count >= 2; count -= 2, out += 4) {
        int a = s[at], b;
        uint32_t f = frac + lo;
        at += hi + (f < frac), frac = f;
        b = s[at];
        f = frac + lo;
        at += hi + (f < frac), frac = f;
        out[0] += a * l >> 8, out[1] += a * r >> 8;
        out[2] += b * l >> 8, out[3] += b * r >> 8;
    }
    if (count == 1) out[0] += (int32_t)((uint32_t)s[at] * (uint32_t)vl) >> 8, out[1] += (int32_t)((uint32_t)s[at] * (uint32_t)vr) >> 8;
}

void bl_engine_Mix16(void *vcpu)
{
    _cpu *cpu = vcpu;
    uint32_t a[7];
    memcpy(a, (uint32_t *)REG2PTR(esp) + 1, sizeof a);
    int32_t count = (int32_t)a[6];
    // The original's loops run once before they look at the count.
    if (!mode() || count < 1) { bl_call_guest(cpu, bl_h2g((void *)engine_Mix16Orig), BL_CDECL, 0, 7, a); return; }
    int32_t *out = bl_g2h(a[1]);
    const int32_t *vol = bl_g2h(a[2]);
    if (mode() == 2) {
        static unsigned long n, bad;
        int32_t *mine = malloc(8u * (uint32_t)count);
        memcpy(mine, out, 8u * (uint32_t)count);
        mix16(mine, vol[0], vol[1], bl_g2h(a[3]), a[4], a[5], count);
        bl_call_guest(cpu, bl_h2g((void *)engine_Mix16Orig), BL_CDECL, 0, 7, a);
        if (memcmp(mine, out, 8u * (uint32_t)count)) bad++;
        if (++n % 5000 == 1) plat_log("[dsp] mixes %lu, wrong %lu", n, bad);
        free(mine);
        return;
    }
    mix16(out, vol[0], vol[1], bl_g2h(a[3]), a[4], a[5], count);
}

static inline int16_t pcm(float v) { return (int16_t)sat16((int)(v + (v < 0 ? -0.5f : 0.5f))); }

static void synth(const float *v, const float *win, int32_t off, uint8_t *out, int32_t stride, uint32_t odd)
{
    const float *w = win + 16 - off;
#define PUT(x) (*(int16_t *)out = (x), out += stride)
#ifdef __ARM_NEON
    for (int i = 0; i < 16; i++, v += 16, w += 32) {
        float32x4_t t = vmulq_f32(vld1q_f32(v), vld1q_f32(w));
        for (int k = 4; k < 16; k += 4) t = vmlaq_f32(t, vld1q_f32(v + k), vld1q_f32(w + k));
        float32x2_t h = vadd_f32(vget_low_f32(t), vget_high_f32(t));
        PUT(pcm(vget_lane_f32(vpadd_f32(h, h), 0)));
    }
#else
    for (int i = 0; i < 16; i++, v += 16, w += 32) {
        float t = 0;
        for (int k = 0; k < 16; k++) t += v[k] * w[k];
        PUT(pcm(t));
    }
#endif
    float t = 0;
    for (int k = odd ? 0 : 1; k < 16; k += 2) t += v[k] * w[k];
    PUT(pcm(t));
    w += 2 * off - 48;
#ifdef __ARM_NEON
    static const float sign[4] = { -1, 1, -1, 1 };
    float32x4_t sg = vld1q_f32(sign);
    if (!odd) sg = vnegq_f32(sg);
    for (int i = 0; i < 15; i++, w -= 32) {
        v -= 16;
        float32x4_t s4 = vdupq_n_f32(0);
        for (int k = 0; k < 16; k += 4) {
            float32x4_t b = vrev64q_f32(vld1q_f32(w + 12 - k));  // w[15-k], [14-k], ...
            s4 = vmlaq_f32(s4, vld1q_f32(v + k), vcombine_f32(vget_high_f32(b), vget_low_f32(b)));
        }
        s4 = vmulq_f32(s4, sg);
        float32x2_t h = vadd_f32(vget_low_f32(s4), vget_high_f32(s4));
        PUT(pcm(vget_lane_f32(vpadd_f32(h, h), 0)));
    }
#else
    for (int i = 0; i < 15; i++, w -= 32) {
        v -= 16;
        float e = 0, o = 0;
        for (int k = 0; k < 16; k += 2) e += v[k] * w[15 - k], o += v[k + 1] * w[14 - k];
        PUT(pcm(odd ? o - e : e - o));
    }
#endif
#undef PUT
}

// (V, window, offset, out, stride in bytes, odd)
void bl_mssmp3_Synth(void *vcpu)
{
    _cpu *cpu = vcpu;
    uint32_t a[6];
    uint32_t *sp = REG2PTR(esp);
    memcpy(a, sp + 1, sizeof a);
    sp[6] = sp[0], esp += 24;  // stdcall: the arguments go, the hook pops the return address
    if (!mode()) { bl_call_guest(cpu, bl_h2g((void *)mssmp3_SynthOrig), BL_STDCALL, 0, 6, a); return; }
    if (mode() == 2) {
        static unsigned long n, bad;
        static int worst;
        int16_t mine[32];
        synth(bl_g2h(a[0]), bl_g2h(a[1]), (int32_t)a[2], (uint8_t *)mine, 2, a[5] & 1);
        bl_call_guest(cpu, bl_h2g((void *)mssmp3_SynthOrig), BL_STDCALL, 0, 6, a);
        for (int i = 0; i < 32; i++) {
            int d = abs(mine[i] - *(int16_t *)((uint8_t *)bl_g2h(a[3]) + i * (int32_t)a[4]));
            if (d > worst) worst = d;
            if (d > 1) bad++;
        }
        if (++n % 500 == 1) plat_log("[dsp] synths %lu, samples off by more than 1: %lu, worst %d", n, bad, worst);
        return;
    }
    synth(bl_g2h(a[0]), bl_g2h(a[1]), (int32_t)a[2], bl_g2h(a[3]), (int32_t)a[4], a[5] & 1);
}
