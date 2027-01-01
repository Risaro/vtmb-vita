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

extern void StudioRender_DrawModelOrig(void *cpu);

// BL_LOD_STATS=1: which detail level each model is drawn with, once for each pair.
static void lod_note(uint32_t info, int lod, float metric, float away)
{
    static struct { uint32_t hdr; int lod; } seen[512];
    static int n, raw;
    uint32_t hdr = *(uint32_t *)bl_g2h(info), hw = ((uint32_t *)bl_g2h(info))[1];
    for (int i = 0; i < n; i++) if (seen[i].hdr == hdr && seen[i].lod == lod) return;
    if (n == 512 || !hdr || !hw) return;
    seen[n].hdr = hdr, seen[n++].lod = lod;
    const uint32_t *d = bl_g2h(info), *w = bl_g2h(hw);
    if (raw++ < 6) plat_log("[lod] info %x %x %x %x %x %x %x %x %x; data %x %x %x %x %x", d[0], d[1], d[2], d[3], d[4], d[5], d[6], d[7], d[8], w[0], w[1], w[2], w[3], w[4]);
    plat_log("[lod] %.64s: level %d, metric %.2f, %.0f away, first %u of %u", (char *)bl_g2h(hdr + 12), lod, metric, away, w[0], w[1]);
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
    static int levels = -1;
    static uint32_t out;
    if (levels < 0) levels = getenv("BL_LOD_STATS") ? atoi(getenv("BL_LOD_STATS")) : 0, out = levels ? bl_guest_malloc(8) : 0;
    if (levels && !a[2]) a[2] = out;
    if (levels && !a[3]) a[3] = out + 4;
    eax = bl_call_guest(cpu, bl_h2g((void *)StudioRender_DrawModelOrig), BL_THISCALL, self, 5, a);
    if (levels && a[0] && a[1]) {
        const float *o = bl_g2h(a[1]), *eye = (const float *)((uint8_t *)bl_g2h(self) + 0x9E0);
        float x = o[0] - eye[0], y = o[1] - eye[1], z = o[2] - eye[2];
        lod_note(a[0], *(int *)bl_g2h(a[2]), *(float *)bl_g2h(a[3]), __builtin_sqrtf(x * x + y * y + z * z));
    }
#ifdef BL_ARCH_BENCH
    if (bl_arch_sample) {
        bl_arch_model_us += plat_us() - start;
        bl_arch_models++;
    }
#endif
    if (distant) memcpy(on, kept, 2);
}
