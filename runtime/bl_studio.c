// StudioRender 2C004F00 (DrawModel): preserve scripted cinematic actors. Beyond BL_FACE_DIST units from
// the camera (300 if unset, about 7.5 metres; 0: always drawn) a regular model has no flexes, eyes or teeth animated: the
// renderer's own switches (r_flex, r_eyes, r_teeth) are turned off for that one call.
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "llasm_cpu.h"
#include "plat.h"
#include "bl_vm.h"
#include "bl_studio_detail.h"
#include "bl_arch_bench.h"
#include "d3d9/d3d9_props.h"

extern void StudioRender_DrawModelOrig(void *cpu);

static uint64_t mix(uint64_t h, const void *at, uint32_t words)
{
    for (const uint32_t *w = at; words--; w++) h = (h ^ *w) * 0x9E3779B97F4A7C15ull, h ^= h >> 29;
    return h;
}

// What the draws of a model follow from, but for the camera: 0 if that is more than is read here. info: DrawModelInfo_t,
// header, hardware data, decals (16 bits each), skin, body, -, renderable, level, -. self: the model renderer.
static uint64_t model_key(const uint8_t *self, const uint32_t *info, uint32_t flags, const float **bone)
{
    uint32_t hdr = info[0], hw = info[1], level = info[7];
    if (!hdr || !hw || (int32_t)level < 0 || info[2] != 0xFFFFFFFFu || memcmp(bl_g2h(hdr), "IDST", 4)) return 0;
    const uint32_t *h = bl_g2h(hdr), *u = (const uint32_t *)self, *m = bl_g2h(hw);
    if (h[0xF0 / 4] != 1 || !u[0x5C / 4]) return 0;                      // one bone
    if (*(const int32_t *)m <= 0 || !m[1]) return 0;
    if (level >= m[0]) level = m[0] - 1;
    // Its materials (an array for the level): one with a proxy may change at any time.
    const uint32_t *l = (const uint32_t *)bl_g2h(m[1]) + 6 * level;
    uint32_t n = l[2], list = l[3];
    if (!list || n > 64) return 0;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t mat = ((const uint32_t *)bl_g2h(list))[i];
        if (!mat || ((const uint8_t *)bl_g2h(mat))[0x1F]) return 0;
    }
    if (u[0x1164 / 4] || u[0x1168 / 4] || u[0xA70 / 4] > 20) return 0;    // another material for all of it
    *bone = bl_g2h(u[0x5C / 4]);
    uint64_t k = mix(0xCBF29CE484222325ull ^ flags, info, 2);
    uint32_t w[4] = { info[3], info[4], info[5], level };
    k = mix(k, w, 4);
    k = mix(k, *bone, 12);
    k = mix(k, self + 0x9AC, (0x9E0 - 0x9AC) / 4);                       // the renderer's switches
    k = mix(k, self + 0xA10, 24);                                        // light from six sides
    k = mix(k, self + 0xA70, 1 + 21 * u[0xA70 / 4]);                     // lights
    k = mix(k, self + 0x1154, 4);                                        // colour and alpha
    return k ? k : 1;
}

void bl_studio_DrawModel(void *vcpu)
{
    _cpu *cpu = vcpu;
    static float far2 = -1;
    static int stats;
    static unsigned models, reduced, preserved, traced;
    if (far2 < 0) {
        float d = getenv("BL_FACE_DIST") ? (float)atof(getenv("BL_FACE_DIST")) : 300.0f;
        far2 = d * d;
        stats = getenv("BL_FRAME_STATS") != NULL;
    }
    uint32_t a[5], self = ecx;  // info, origin, lod out, metric out, flags
    memcpy(a, (uint32_t *)REG2PTR(esp) + 1, sizeof a);
    uint8_t *on = (uint8_t *)bl_g2h(self) + 0x9C8, kept[2];  // teeth, eyes
    int distant = 0;
    if (far2 > 0 && a[1]) {
        const float *o = bl_g2h(a[1]), *eye = (const float *)((uint8_t *)bl_g2h(self) + 0x9E0);
        float x = o[0] - eye[0], y = o[1] - eye[1], z = o[2] - eye[2];
        distant = x * x + y * y + z * z > far2;
    }
    if (distant && a[0]) {
        // DrawModelInfo_t starts with the studio header. Keep the engine's
        // original flags for cinematic actors, even on a distant origin.
        uint32_t hdr;
        memcpy(&hdr, bl_g2h(a[0]), sizeof hdr);
        if (hdr && !memcmp(bl_g2h(hdr), "IDST", 4) && bl_cinematic_model(bl_g2h(hdr + 12))) {
            if (stats) preserved++;
            if (stats && traced < 4) {
                plat_log("[studio] %.96s distant %d flex %u flags %x", (char *)bl_g2h(hdr + 12), distant, on[2], a[4]);
                traced++;
            }
            distant = 0;
        }
    }
    // Counts describe submitted model calls, not unique or culled entities.
    if (stats) {
        reduced += distant;
        if (++models == 2048) {
            plat_log("[lod] %u model calls, %u reduced, %u distant cinematic preserved", models, reduced, preserved);
            models = reduced = preserved = 0;
        }
    }
    if (distant) memcpy(kept, on, 2), on[0] = on[1] = 0, a[4] |= 4;
#ifdef BL_ARCH_BENCH
    uint64_t start = bl_arch_sample ? plat_us() : 0;
#endif
    const float *bone = NULL;
    uint32_t *info = bl_g2h(a[0]), ret, lod;
    uint64_t key = a[0] ? model_key(bl_g2h(self), info, a[4], &bone) : 0;
    enum prop_way way = key ? d3d_prop_begin(key, (const struct prop_view *)((uint8_t *)bl_g2h(self) + 0x9E0), bone, &ret, &lod) : PROP_PLAIN;
    if (way == PROP_DONE) {
        eax = ret, info[7] = lod, info[9] = info[10] = info[11] = 0;
        if (a[2]) *(uint32_t *)bl_g2h(a[2]) = lod;
        if (a[3]) *(float *)bl_g2h(a[3]) = 0;
    } else eax = bl_call_guest(cpu, bl_h2g((void *)StudioRender_DrawModelOrig), BL_THISCALL, self, 5, a);
    if (way == PROP_REAL) d3d_prop_end(eax, info[7]);
#ifdef BL_ARCH_BENCH
    if (bl_arch_sample) {
        bl_arch_model_us += plat_us() - start;
        bl_arch_models++;
    }
#endif
    if (distant) memcpy(on, kept, 2);
}
