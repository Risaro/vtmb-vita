#pragma once
#include <stdint.h>
#ifdef BL_SCENE_BENCH
struct bl_draw_scope { uint64_t start; unsigned parent; };
struct bl_draw_scope bl_scene_draw_begin(void);
void bl_scene_draw_end(struct bl_draw_scope *);
void bl_scene_studio(void *cpu, uint32_t fn, uint32_t self, uint32_t *args);
#endif
