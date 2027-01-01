#ifndef BL_SCENE_INDEX_H
#define BL_SCENE_INDEX_H

// VSC1 performance hints only. Load before starting any lookups, with paths to
// the sidecar and the exact active BSP. Failure disables the previous index.
int bl_scene_load(const char *vsc_path, const char *bsp_path);

// Three guest floats and an IDST 2531 name (at most 128 bytes, including NUL).
// Returns the original zero-based static prop number or -1 on miss or ambiguity.
// A match does not establish visibility or distinguish a coincident moving prop.
int bl_scene_lookup(const void *origin, const char *name128);

#endif
