// The render thread (d3d9_render_mt.c): what the device tells it, and what a draw it runs reads instead of guest buffers.
#pragma once
#include <stdint.h>

#include "d3d9_state.h"

// The device state changed at p (inside its struct d3d_state): the render thread's copy gets it with the next command.
void d3d_touch(const void *p, uint32_t bytes);

// A draw from the queue: vertices and indices copied when it was recorded. NULL: the draw reads its buffers itself.
struct d3d_draw_data {
    const uint8_t *stream[16];  // where vertex 0 (after the base vertex) would be; NULL: the GPU's buffer
    const uint8_t *indices;     // the draw's first index; NULL: the GPU's buffer
};
extern const struct d3d_draw_data *d3d_draw_data;
extern int d3d_render_threaded;  // the backend runs on the render thread: input is not its to pump
extern int d3d_no_upload;        // a queued draw: textures changed since are not uploaded now

// The backends (d3d9_render_sel.c), called on the render thread.
void be_init(uint32_t window);
void be_resize(uint32_t width, uint32_t height);
void be_windowed(int windowed);
void be_present(struct d3d_state *s);
unsigned be_idle(int queued);
void be_world_done(struct d3d_state *s);
void be_clear(struct d3d_state *s, uint32_t count, uint32_t rects, uint32_t flags, uint32_t color, float z, uint32_t stencil);
void be_draw(struct d3d_state *s, uint32_t type, int32_t base_vertex, uint32_t min_index, uint32_t nverts,
             uint32_t start, uint32_t count, int indexed, uint32_t unused0, uint32_t unused1);
void be_draw_up(struct d3d_state *s, uint32_t type, uint32_t min_index, uint32_t nverts, uint32_t count,
                uint32_t indices, uint32_t index_format, uint32_t data, uint32_t stride);
void be_stretch(struct obj *src, uint32_t src_rect, struct obj *dst, uint32_t dst_rect, uint32_t filter);
void be_color_fill(struct obj *surf, uint32_t rect, uint32_t color);
void be_present_pixels(const void *pixels, uint32_t w, uint32_t h, int bottom_up, const int32_t src_rect[4],
                       const int32_t dst_rect[4]);
void be_read_back(struct obj *rt);
void be_image_changed(struct obj *surface);
void be_buffer_changed(struct obj *buffer);
void be_free(struct obj *o);
int be_threads(void);  // the backend chosen can run on the render thread

// The interface's draws, kept and repeated (bl_hud.c).
void d3d_world_done(void);  // the interface comes next
void d3d_tape_begin(void);
void d3d_tape_end(void);
int d3d_tape_play(void);
