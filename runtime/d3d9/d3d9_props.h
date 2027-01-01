// Draws of a model that does not change, kept and issued again without the guest code that makes them (d3d9_props.c).
#pragma once
#include <stdint.h>

#include "d3d9_state.h"

struct prop_view { float eye[12]; };  // the camera as the model renderer was given it: origin, right, up, forward

enum prop_way { PROP_PLAIN, PROP_REAL, PROP_DONE };
// Before a model is drawn. PROP_DONE: its draws were issued, *ret is what the guest's function returned and *lod the level it
// chose. PROP_REAL: draw it, then call d3d_prop_end. PROP_PLAIN: draw it. bone: its only matrix (3 rows of 4).
enum prop_way d3d_prop_begin(uint64_t key, const struct prop_view *view, const float *bone, uint32_t *ret, uint32_t *lod);
void d3d_prop_end(uint32_t ret, uint32_t lod);

extern int d3d_prop_on;
// From the device, on the game's thread.
void d3d_prop_draw(const struct d3d_state *s, uint32_t type, int32_t base, uint32_t min, uint32_t nverts, uint32_t start,
                   uint32_t count, int indexed);
void d3d_prop_spoil(void);              // something else was drawn: not a model to keep
void d3d_prop_gone(struct obj *o);      // o is freed or rewritten
void d3d_prop_frame(void);
