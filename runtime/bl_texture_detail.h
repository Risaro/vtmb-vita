#pragma once
#include <stdint.h>
#include <string.h>
#include <strings.h>

// A loose-file probe precedes the pack read. Treat the name only as a hint
// for the next texture on this thread. Never substitute one texture for another.
enum { BL_DETAIL_DEFAULT, BL_DETAIL_MODEL, BL_DETAIL_FACE, BL_DETAIL_UI, BL_DETAIL_BEAM, BL_DETAIL_CAST, BL_DETAIL_DOOR, BL_DETAIL_INTERIOR, BL_DETAIL_PROP, BL_DETAIL_COUNT };
extern _Thread_local uint8_t bl_texture_hint;

static inline int bl_contains_ci(const char *text, const char *part)
{
    size_t n = strlen(part);
    for (; *text; text++) if (!strncasecmp(text, part, n)) return 1;
    return 0;
}

static inline void bl_texture_probe(const char *path)
{
    const char *ext = strrchr(path, '.');
    if (!ext || (strcasecmp(ext, ".ttz") && strcasecmp(ext, ".tth"))) return;
    bl_texture_hint = BL_DETAIL_DEFAULT;
    if (bl_contains_ci(path, "/materials/models/character/")) {
        const char *name = strrchr(path, '/') + 1;
        bl_texture_hint = bl_contains_ci(name, "head") || bl_contains_ci(name, "face") ||
                          bl_contains_ci(path, "/eyes/") ? BL_DETAIL_FACE :
                          bl_contains_ci(path, "/npc/unique/") ? BL_DETAIL_CAST : BL_DETAIL_MODEL;
    } else if (bl_contains_ci(path, "/materials/sprites/volumelight") ||
               bl_contains_ci(path, "/materials/sprites/beam") ||
               bl_contains_ci(path, "/materials/effects/spotlight"))
        bl_texture_hint = BL_DETAIL_BEAM;
    else if (bl_contains_ci(path, "/materials/interface/") || bl_contains_ci(path, "/materials/hud/"))
        bl_texture_hint = BL_DETAIL_UI;
    else if (bl_contains_ci(path, "/materials/")) {
        const char *name = strrchr(path, '/') + 1;
        if (bl_contains_ci(name, "_ref") || bl_contains_ci(name, "_normal")) return;
        // The BSP uses abbreviated material names as well as "door".
        if (bl_contains_ci(name, "door") || bl_contains_ci(name, "meddr") ||
            bl_contains_ci(name, "pawndr")) bl_texture_hint = BL_DETAIL_DOOR;
        else if (bl_contains_ci(path, "/models/scenery/furniture/") ||
                 bl_contains_ci(path, "/models/scenery/misc/") ||
                 bl_contains_ci(path, "/models/scenery/structural/"))
            bl_texture_hint = BL_DETAIL_PROP;
        else if (bl_contains_ci(name, "wll") || bl_contains_ci(name, "wall") ||
                 bl_contains_ci(name, "floor") || bl_contains_ci(name, "carpet") ||
                 bl_contains_ci(path, "/materials/brick/") || bl_contains_ci(path, "/materials/concrete/") ||
                 bl_contains_ci(path, "/materials/road/"))
            bl_texture_hint = BL_DETAIL_INTERIOR;
    }
}

static inline uint8_t bl_take_texture_hint(void)
{
    uint8_t hint = bl_texture_hint;
    bl_texture_hint = BL_DETAIL_DEFAULT;
    return hint;
}
