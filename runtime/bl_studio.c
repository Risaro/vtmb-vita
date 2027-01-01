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

extern void StudioRender_DrawModelOrig(void *cpu);
extern unsigned bl_profile_draw_serial(void) __attribute__((weak));

// Producer only. BL_STUDIO_STATS=1 counts DrawModel calls, 2 also measures
// inclusive guest wall time (including queue waits, never GPU time).
#ifndef BL_VITA
// The standalone host call test has no platform timer.
extern uint64_t plat_us(void) __attribute__((weak));
#endif
static int profile = -1;
static int studio_mode(void)
{
    if (profile < 0) {
        const char *s = getenv("BL_STUDIO_STATS");
        profile = s && !strcmp(s, "2") ? 2 : s && !strcmp(s, "1");
#ifndef BL_VITA
        if (profile == 2 && !plat_us) profile = 1;
#endif
    }
    return profile;
}

enum { OTHER, PROP_FLAG, UNKNOWN, GROUPS, MODEL_SLOTS = 128 };
struct model_count {
    unsigned calls, draws;
    uint64_t us;
    char name[128];
};
static struct {
    unsigned calls[GROUPS], reduced, preserved, characters, distinct, overflow;
    unsigned draws[GROUPS], attributed, overflow_draws;
    uint64_t us[GROUPS];
    struct model_count models[MODEL_SLOTS];
} window;

// Keep a bounded copy, never retain a guest address across an eviction.
// The hash is just a starting slot. Compare the full header name on hits.
static struct model_count *count_model(const char *name, uint32_t checksum)
{
    unsigned slot = (checksum * 2654435761u) >> 25;
    for (unsigned i = 0; i < MODEL_SLOTS; i++) {
        struct model_count *m = &window.models[(slot + i) % MODEL_SLOTS];
        if (!m->calls) {
            memcpy(m->name, name, sizeof m->name);
            window.distinct++;
        } else if (strncmp(m->name, name, sizeof m->name)) {
            continue;
        }
        m->calls++;
        return m;
    }
    window.overflow++;
    return NULL;
}

// VTMB IDST version 2531. The model flag is a hint, not an instance type.
// In the patched hub/pier BSP static prop dictionaries 119/120 and 58/58
// model names have bit 0x10, but some non-static entities use it too.
static unsigned classify(const uint8_t *hdr, struct model_count **model)
{
    uint32_t version, length, flags, checksum;
    if (!hdr) return UNKNOWN;
    memcpy(&version, hdr + 4, 4);
    if (version != 2531) return UNKNOWN;
    memcpy(&length, hdr + 140, 4);
    if (length < 232) return UNKNOWN;
    memcpy(&flags, hdr + 228, 4);
    memcpy(&checksum, hdr + 8, 4);
    const char *name = (const char *)hdr + 12;
    *model = count_model(name, checksum);
    if (!strncasecmp(name, "models/", 7) || !strncasecmp(name, "models\\", 7)) name += 7;
    window.characters += !strncasecmp(name, "character/", 10) || !strncasecmp(name, "character\\", 10);
    return flags & 0x10 ? PROP_FLAG : OTHER;
}

// Same game-thread boundaries as the call counts. The producer counter
// starts at zero and wraps naturally. These are command entries before
// backend filtering, not successful GPU draws.
static void report_draws(unsigned presents)
{
    static unsigned previous;
    unsigned serial = bl_profile_draw_serial(), producer = serial - previous;
    previous = serial;
    unsigned names = 0;
    for (unsigned i = 0; i < MODEL_SLOTS; i++) names += window.models[i].draws != 0;
    plat_log("[studio-draws] frame %u producer %u attributed %u prop %u other %u unknown %u overflow %u names %u",
             presents, producer, window.attributed, window.draws[PROP_FLAG], window.draws[OTHER],
             window.draws[UNKNOWN], window.overflow_draws, names);
    for (unsigned rank = 1; rank <= 3 && rank <= names; rank++) {
        struct model_count *best = window.models;
        for (unsigned i = 1; i < MODEL_SLOTS; i++)
            if (window.models[i].draws > best->draws) best = &window.models[i];
        plat_log("[studio-draw-model] frame %u rank %u calls %u draws %u name %.128s",
                 presents, rank, best->calls, best->draws, best->name);
        best->draws = 0;
    }
}

void bl_studio_window(unsigned presents)
{
    if (!studio_mode()) return;
    unsigned *n = window.calls;
    uint64_t *us = window.us;
    plat_log("[studio-window] frame %u calls %u prop_flag %u other %u unknown %u character %u "
             "reduced %u preserved %u names %u overflow_calls %u timed %u "
             "guest_us %llu prop_us %llu other_us %llu unknown_us %llu",
             presents, n[PROP_FLAG] + n[OTHER] + n[UNKNOWN], n[PROP_FLAG], n[OTHER], n[UNKNOWN],
             window.characters, window.reduced, window.preserved, window.distinct, window.overflow,
             (unsigned)(profile == 2), (unsigned long long)(us[PROP_FLAG]+us[OTHER]+us[UNKNOWN]),
             (unsigned long long)us[PROP_FLAG], (unsigned long long)us[OTHER], (unsigned long long)us[UNKNOWN]);
    if (profile == 2 && bl_profile_draw_serial) report_draws(presents);
    // Bound log traffic even in dense scenes. Rank by inclusive time when available.
    for (unsigned rank = 1; rank <= 3; rank++) {
        struct model_count *best = NULL;
        for (unsigned i = 0; i < MODEL_SLOTS; i++) {
            struct model_count *m = &window.models[i];
            if (m->calls && (!best || m->us > best->us ||
                              (m->us == best->us && m->calls > best->calls))) best = m;
        }
        if (!best) break;
        plat_log("[studio-model] frame %u rank %u calls %u guest_us %llu name %.128s",
                 presents, rank, best->calls, (unsigned long long)best->us, best->name);
        best->calls = 0;
    }
    memset(&window, 0, sizeof window);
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
    int measure = studio_mode();
    const uint8_t *header = NULL;
    int was_distant = distant;
    if ((distant || measure) && a[0]) {
        // DrawModelInfo_t starts with the studio header. Keep the engine's
        // original flags for cinematic actors, even on a distant origin.
        uint32_t hdr;
        memcpy(&hdr, bl_g2h(a[0]), sizeof hdr);
        if (hdr && !memcmp(bl_g2h(hdr), "IDST", 4)) header = bl_g2h(hdr);
        if (distant && header && bl_cinematic_model((const char *)header + 12)) {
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
    struct model_count *model = NULL;
    unsigned group = UNKNOWN;
    if (measure) {
        group = classify(header, &model);
        window.calls[group]++;
        window.reduced += distant;
        window.preserved += was_distant && !distant;
    }
    if (distant) memcpy(kept, on, 2), on[0] = on[1] = 0, a[4] |= 4;
    int attribute = measure == 2 && bl_profile_draw_serial;
    unsigned serial = attribute ? bl_profile_draw_serial() : 0;
    unsigned credited = window.attributed;
    uint64_t start = measure == 2 ? plat_us() : 0;
    eax = bl_call_guest(cpu, bl_h2g((void *)StudioRender_DrawModelOrig), BL_THISCALL, self, 5, a);
    if (distant) memcpy(on, kept, 2);
    if (measure == 2) {
        uint64_t elapsed = plat_us() - start;
        window.us[group] += elapsed;
        if (model) model->us += elapsed;
        if (attribute) {
            // Nested DrawModel calls credited their own entries before
            // returning. Subtract them once from the inclusive serial delta.
            unsigned own = bl_profile_draw_serial() - serial - (window.attributed - credited);
            window.attributed += own;
            window.draws[group] += own;
            if (model) model->draws += own;
            else if (group != UNKNOWN) window.overflow_draws += own;
        }
    }
}
