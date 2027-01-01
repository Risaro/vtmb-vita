// Backend selection: BL_GXM=1 (config.txt -> env, read before bl_main) picks the sceGxm
// backend (d3d9_render_gxm.c), anything else the vitaGL/GLES2 one (d3d9_render_gl.c).
// Both are linked. d3d9_render_mt.c owns the d3d_render_* names and calls these be_* on the render thread.
#include <stdlib.h>

#include "d3d9_objects.h"
#include "d3d9_state.h"
#include "d3d9_render_mt.h"


void gl_render_init(uint32_t window);
void gl_render_resize(uint32_t width, uint32_t height);
void gl_render_windowed(int windowed);
void gl_render_present(struct d3d_state *s);
void gl_render_clear(struct d3d_state *s, uint32_t count, uint32_t rects, uint32_t flags, uint32_t color, float z,
                     uint32_t stencil);
void gl_render_draw(struct d3d_state *s, uint32_t type, int32_t base_vertex, uint32_t min_index, uint32_t nverts,
                    uint32_t start, uint32_t count, int indexed, uint32_t unused0, uint32_t unused1);
void gl_render_draw_up(struct d3d_state *s, uint32_t type, uint32_t min_index, uint32_t nverts, uint32_t count,
                       uint32_t indices, uint32_t index_format, uint32_t data, uint32_t stride);
void gl_render_stretch(struct obj *src, uint32_t src_rect, struct obj *dst, uint32_t dst_rect, uint32_t filter);
void gl_render_color_fill(struct obj *surf, uint32_t rect, uint32_t color);
void gl_render_present_pixels(const void *pixels, uint32_t w, uint32_t h, int bottom_up, const int32_t src_rect[4],
                              const int32_t dst_rect[4]);
void gl_render_read_back(struct obj *rt);
void gl_image_changed(struct obj *surface);
void gl_buffer_changed(struct obj *buffer);
void gl_render_free(struct obj *o);
void gl_render_shader_created(struct obj *shader);
void gl_render_forget(struct obj *o);

#ifdef BL_VITA
void gxm_render_init(uint32_t window);
void gxm_render_resize(uint32_t width, uint32_t height);
void gxm_render_windowed(int windowed);
void gxm_render_present(struct d3d_state *s);
unsigned gxm_render_idle(int queued);
void gxm_render_world_done(struct d3d_state *s);
void gxm_render_clear(struct d3d_state *s, uint32_t count, uint32_t rects, uint32_t flags, uint32_t color, float z,
                      uint32_t stencil);
void gxm_render_draw(struct d3d_state *s, uint32_t type, int32_t base_vertex, uint32_t min_index, uint32_t nverts,
                     uint32_t start, uint32_t count, int indexed, uint32_t unused0, uint32_t unused1);
void gxm_render_draw_up(struct d3d_state *s, uint32_t type, uint32_t min_index, uint32_t nverts, uint32_t count,
                        uint32_t indices, uint32_t index_format, uint32_t data, uint32_t stride);
void gxm_render_stretch(struct obj *src, uint32_t src_rect, struct obj *dst, uint32_t dst_rect, uint32_t filter);
void gxm_render_color_fill(struct obj *surf, uint32_t rect, uint32_t color);
void gxm_render_present_pixels(const void *pixels, uint32_t w, uint32_t h, int bottom_up, const int32_t src_rect[4],
                               const int32_t dst_rect[4]);
void gxm_render_read_back(struct obj *rt);
void gxm_image_changed(struct obj *surface);
void gxm_buffer_changed(struct obj *buffer);
void gxm_render_free(struct obj *o);
void gxm_render_shader_created(struct obj *shader);
void gxm_render_forget(struct obj *o);

static int gxm_on(void)
{
    static int on = -1;
    if (on < 0) {
        const char *e = getenv("BL_GXM");
        on = e && atoi(e) != 0;
    }
    return on;
}
#endif

void be_init(uint32_t window)
{
#ifdef BL_VITA
    if (gxm_on()) return gxm_render_init(window);
#endif
    gl_render_init(window);
}

void be_resize(uint32_t width, uint32_t height)
{
#ifdef BL_VITA
    if (gxm_on()) return gxm_render_resize(width, height);
#endif
    gl_render_resize(width, height);
}

void be_windowed(int windowed)
{
#ifdef BL_VITA
    if (gxm_on()) return gxm_render_windowed(windowed);
#endif
    gl_render_windowed(windowed);
}

void be_present(struct d3d_state *s)
{
#ifdef BL_VITA
    if (gxm_on()) return gxm_render_present(s);
#endif
    gl_render_present(s);
}

// Shows pictures between the game's frames (BL_WARP); microseconds until the next one is due, 0: never.
unsigned be_idle(int queued)
{
#ifdef BL_VITA
    if (gxm_on()) return gxm_render_idle(queued);
#endif
    return 0;
}

void be_world_done(struct d3d_state *s)
{
#ifdef BL_VITA
    if (gxm_on()) gxm_render_world_done(s);
#else
    (void)s;
#endif
}

void be_clear(struct d3d_state *s, uint32_t count, uint32_t rects, uint32_t flags, uint32_t color, float z,
                      uint32_t stencil)
{
#ifdef BL_VITA
    if (gxm_on()) return gxm_render_clear(s, count, rects, flags, color, z, stencil);
#endif
    gl_render_clear(s, count, rects, flags, color, z, stencil);
}

void be_draw(struct d3d_state *s, uint32_t type, int32_t base_vertex, uint32_t min_index, uint32_t nverts,
                     uint32_t start, uint32_t count, int indexed, uint32_t unused0, uint32_t unused1)
{
#ifdef BL_VITA
    if (gxm_on()) return gxm_render_draw(s, type, base_vertex, min_index, nverts, start, count, indexed, unused0, unused1);
#endif
    gl_render_draw(s, type, base_vertex, min_index, nverts, start, count, indexed, unused0, unused1);
}

void be_draw_up(struct d3d_state *s, uint32_t type, uint32_t min_index, uint32_t nverts, uint32_t count,
                        uint32_t indices, uint32_t index_format, uint32_t data, uint32_t stride)
{
#ifdef BL_VITA
    if (gxm_on()) return gxm_render_draw_up(s, type, min_index, nverts, count, indices, index_format, data, stride);
#endif
    gl_render_draw_up(s, type, min_index, nverts, count, indices, index_format, data, stride);
}

void be_stretch(struct obj *src, uint32_t src_rect, struct obj *dst, uint32_t dst_rect, uint32_t filter)
{
#ifdef BL_VITA
    if (gxm_on()) return gxm_render_stretch(src, src_rect, dst, dst_rect, filter);
#endif
    gl_render_stretch(src, src_rect, dst, dst_rect, filter);
}

void be_color_fill(struct obj *surf, uint32_t rect, uint32_t color)
{
#ifdef BL_VITA
    if (gxm_on()) return gxm_render_color_fill(surf, rect, color);
#endif
    gl_render_color_fill(surf, rect, color);
}

void be_present_pixels(const void *pixels, uint32_t w, uint32_t h, int bottom_up, const int32_t src_rect[4],
                               const int32_t dst_rect[4])
{
#ifdef BL_VITA
    if (gxm_on()) return gxm_render_present_pixels(pixels, w, h, bottom_up, src_rect, dst_rect);
#endif
    gl_render_present_pixels(pixels, w, h, bottom_up, src_rect, dst_rect);
}

void be_read_back(struct obj *rt)
{
#ifdef BL_VITA
    if (gxm_on()) return gxm_render_read_back(rt);
#endif
    gl_render_read_back(rt);
}

void be_image_changed(struct obj *surface)
{
#ifdef BL_VITA
    if (gxm_on()) return gxm_image_changed(surface);
#endif
    gl_image_changed(surface);
}

void be_buffer_changed(struct obj *buffer)
{
#ifdef BL_VITA
    if (gxm_on()) return gxm_buffer_changed(buffer);
#endif
    gl_buffer_changed(buffer);
}

void be_free(struct obj *o)
{
#ifdef BL_VITA
    if (gxm_on()) return gxm_render_free(o);
#endif
    gl_render_free(o);
}

void d3d_render_shader_created(struct obj *shader)
{
#ifdef BL_VITA
    if (gxm_on()) return gxm_render_shader_created(shader);
#endif
    gl_render_shader_created(shader);
}

void d3d_render_forget(struct obj *o)
{
#ifdef BL_VITA
    if (gxm_on()) return gxm_render_forget(o);
#endif
    gl_render_forget(o);
}
int be_threads(void)
{
    return 1;
}
