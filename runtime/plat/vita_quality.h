#pragma once
#include <stdlib.h>
#include <string.h>

// Config entries override preset defaults. With no preset, retain the
// existing GameOS/stock defaults and original back buffer.
static inline void vita_quality(void)
{
    const char *name = getenv("BL_PRESET");
    if (!name) return;
    int fast = !strcmp(name, "PERFORMANCE"), high = !strcmp(name, "QUALITY");
    if (!fast && !high && strcmp(name, "BALANCED")) return;
    setenv("BL_GXM", "1", 0);
    setenv("BL_INTERNAL_RES", fast ? "480x272" : high ? "960x544" : "720x408", 0);
    setenv("BL_DYNAMIC_LIGHTS", high ? "1" : "0", 0);
    setenv("BL_SHADOW_LEVEL", fast ? "0" : high ? "3" : "1", 0);
    setenv("BL_FACE_DIST", fast ? "200" : high ? "450" : "300", 0);
    if (fast) {
        setenv("BL_RING_MB", "3", 0);
        setenv("BL_VS_REUSE", "1", 0);
        setenv("BL_GEOMETRY_DETAIL", "2", 0);
        setenv("BL_PARTICLE_SCALE", "0.5", 0);
    }
}
