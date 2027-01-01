#pragma once
#include <string.h>
#include <strings.h>

// The model header stores a 128-byte name relative to models/. A cinematic
// actor can move far from its sequence origin while remaining in close-up.
static inline int bl_cinematic_model(const char *name)
{
    // Most models are ordinary props. Match each component once and
    // only read its separator after the whole component matched.
    if ((*name == 'm' || *name == 'M') && !strncasecmp(name, "models", 6)
        && (name[6] == '/' || name[6] == '\\')) name += 7;
    return (*name == 'c' || *name == 'C') && !strncasecmp(name, "cinematic", 9)
        && (name[9] == '/' || name[9] == '\\');
}
