#pragma once
#include <string.h>
#include <strings.h>

// The model header stores a 128-byte name relative to models/. A cinematic
// actor can move far from its sequence origin while remaining in close-up.
static inline int bl_cinematic_model(const char *name)
{
    if (!strncasecmp(name, "models/", 7) || !strncasecmp(name, "models\\", 7)) name += 7;
    return !strncasecmp(name, "cinematic/", 10) || !strncasecmp(name, "cinematic\\", 10);
}
