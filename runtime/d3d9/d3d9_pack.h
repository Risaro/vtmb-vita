// CPU-side conversion. The render thread owns both buffers until this returns.
#pragma once
#include <stdint.h>

enum pack_format { PACK_BGR565, PACK_BGRA565, PACK_BGRA4444, PACK_DXT8, PACK_DXT16 };
struct pack_job {
    uint8_t *dst;
    const uint8_t *src;
    uint32_t width, height;   // pixels, or compressed blocks for DXT
    uint32_t stride, pitch;   // row sizes in bytes, ignored for DXT
    enum pack_format format;
};

unsigned d3d_pack_init(void);
void d3d_pack(const struct pack_job *job);

// Single render-thread producer. The caller retains the source and scratch
// destination until join, including when shader setup fails.
struct mesh_copy {
    uint8_t *dst;
    const uint8_t *src;
    uint32_t bytes;
};
int d3d_mesh_begin(const struct mesh_copy *job);
void d3d_mesh_join(void);
