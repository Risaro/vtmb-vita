// Exercise the real render producer/consumer with a checking backend. Build
// without PIE so the simulated guest pointers fit into 32 bits.
#include <assert.h>
#include <stdatomic.h>
#include <sched.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include "d3d9_render_mt.h"
#include "plat.h"

struct d3d_state st;
int plat_gameos_active = 1, plat_gameos_fast = 1;
unsigned plat_gameos_cpus = 15;
static _Alignas(64) uint8_t arena[2 << 20];
static uint32_t used, draws, uploads, changes, sequence, partial;
static uint32_t vertices[64], rect[4];
static uint32_t dynamic_vertices[1024], streamed, borrowed;
static uint16_t dynamic_indices[512];
static uint16_t indices[3] = {0, 1, 2};

uint32_t bl_guest_malloc(uint32_t n)
{
    uint32_t start = used;
    used += n;
    assert(used <= sizeof arena);
    return bl_h2g(arena + start);
}
_Noreturn void bl_fatal(const char *fmt, ...) { abort(); }
static unsigned reports, queue_bytes;
void plat_log(const char *fmt, ...)
{
    if (strncmp(fmt, "[queue] ", 8)) return;
    va_list ap;
    va_start(ap, fmt);
    unsigned frame = va_arg(ap, unsigned), bytes = va_arg(ap, unsigned);
    queue_bytes += bytes;
    assert(frame == 60 * ++reports && bytes > 0);
    for (unsigned i = 0; i < 5; i++) {
        unsigned count = va_arg(ap, unsigned);
        unsigned long long us = va_arg(ap, unsigned long long);
        assert(us == count * 5ull);
    }
    va_end(ap);
}
uint64_t plat_us(void) { static uint64_t now; return now += 5; }
void bl_crash_thread_init(void) {}
uint32_t bl_prof_mark(uint32_t id) { return 0; }
void bl_prof_frame(void) {}
void bl_cache_window(unsigned frame) { assert(frame && !(frame % 60)); }
void pin_frame(uint32_t w) {}
void d3d_image_drop(struct obj *o) { abort(); }

int be_threads(void) { return 1; }
void be_init(uint32_t w) {}
void be_present(struct d3d_state *s) {}
static atomic_int hold;
void be_image_changed(struct obj *s)
{
    while (atomic_load(&hold)) sched_yield();
    uploads++;
    if (s->size) s->mem = 0;
}
void be_buffer_changed(struct obj *b) { assert(b); changes++; }
void be_free(struct obj *o) {}
void be_stretch(struct obj *a, uint32_t b, struct obj *c, uint32_t d, uint32_t e) { abort(); }
void be_read_back(struct obj *o) {}
static unsigned delta_frames;

static void mutate(uint8_t *bank, uint32_t seq, int producer)
{
    uint32_t seed = seq + 7;
    unsigned ranges = seq%37 == 0 ? 201 : 1 + seq%12;
    for (unsigned j = 0; j < ranges; ++j) {
        seed = 1664525u * seed + 1013904223u;
        uint32_t n = ranges == 201 ? 1 : 1 + (seed >> 27);
        uint32_t off = ranges == 201 ? 4*j : (seed >> 4) % (sizeof st.rs - n + 1);
        memset(bank + off, seed >> 13, n);
        if (producer) d3d_touch(bank + off,n);
    }
}

void be_clear(struct d3d_state *s, uint32_t n, uint32_t r, uint32_t flags, uint32_t color, float z, uint32_t stencil)
{
    if (flags == 31337) {
        static uint8_t expected[sizeof st.rs];
        assert(color == delta_frames++);
        mutate(expected,color,0);
        assert(!memcmp(expected,s->rs,sizeof expected));
        return;
    }
    if (!n) {
        assert(s->rs[3] == partial && s->rs[170] == ~partial);
        assert(s->rs[4] == 2 * partial);
        partial++;
        return;
    }
    assert(n == 1 && *(uint32_t *)bl_g2h(r) == sequence);
    assert(s->rs[3] == sequence);
}
void be_draw_up(struct d3d_state *s, uint32_t type, uint32_t min, uint32_t nv, uint32_t count,
                uint32_t idx, uint32_t format, uint32_t data, uint32_t stride)
{
    assert(s->rs[3] == sequence && *(uint32_t *)bl_g2h(data) == sequence);
    assert(!memcmp(bl_g2h(idx), indices, sizeof indices));
    draws++;
    if (!(draws & 1)) sequence++;
}
void be_draw(struct d3d_state *s, uint32_t type, int32_t base, uint32_t min, uint32_t nv,
             uint32_t start, uint32_t count, int indexed, uint32_t x, uint32_t y)
{
    if (nv == 5) {
        assert(d3d_draw_data && !memcmp(d3d_draw_data->indices, indices, sizeof indices));
        for (unsigned i = 0; i < 16; ++i) {
            const uint8_t *p = d3d_draw_data->stream[i];
            if (!(s->rs[6] & (1u << i))) assert(!p);
            else {
                assert(p);
                for (unsigned j = 0; j < nv; ++j) {
                    uint32_t v;
                    memcpy(&v, p + (min+j)*4, 4);
                    assert(v == 500 + i + j);
                }
            }
        }
        return;
    }
    if (nv == 300) {
        const uint32_t *v = (const uint32_t *)d3d_draw_data->stream[0] + min;
        const uint16_t *idx = (const uint16_t *)d3d_draw_data->indices;
        if (v == dynamic_vertices + 35 && idx == dynamic_indices + 7) borrowed++;
        for (unsigned i = 0; i < nv; i++) {
            assert(v[i] == streamed + i);
            assert(idx[i] == (uint16_t)(streamed + i));
        }
        streamed++;
        return;
    }
    assert(s->rs[3] == sequence);
    uint32_t v;
    memcpy(&v, d3d_draw_data->stream[0] + min * 4, 4);
    assert(v == sequence && !memcmp(d3d_draw_data->indices, indices, sizeof indices));
}
void d3d_buffer_before_lock(struct obj *b, uint32_t offset, uint32_t size);
void d3d_render_free(struct obj *b);

int main(int argc, char **argv)
{
    setenv("BL_RENDER_BATCH", argc > 1 ? argv[1] : "16", 1);
    setenv("BL_RENDER_THREAD", "1", 1);
    setenv("BL_HUD_WORKER", "1", 1);
    int stock = argc > 2;
    if (stock) plat_gameos_active = plat_gameos_fast = 0;
    int batching = !stock || atoi(argv[2]);
    if (batching) setenv("BL_BUFFER_BATCH", "1", 1);
    else unsetenv("BL_BUFFER_BATCH");
    setenv("BL_MIP_BATCH", "1", 1);
    setenv("BL_GXM", "1", 1);
    setenv("BL_ASYNC_IMAGES", "1", 1);
    d3d_render_init(0);
    assert(d3d_render_threaded);
    struct obj vb = {.type = OBJ_VERTEXBUFFER, .size = sizeof vertices, .mem = bl_h2g(vertices)};
    struct obj ib = {.type = OBJ_INDEXBUFFER, .size = sizeof indices, .mem = bl_h2g(indices), .format = 101};
    struct obj *subs[3], levels[3] = {0};
    struct obj tex = {.type = OBJ_TEXTURE, .nsubs = 3, .subs = subs};
    for (int i = 0; i < 3; i++) {
        subs[i] = &levels[i];
        levels[i].owner = &tex;
        levels[i].mem = 1;
        d3d_image_changed(subs[i]);
    }
    assert(uploads == 1);
    d3d_buffer_changed(&vb);
    d3d_buffer_changed(&ib);
    assert(changes == (batching ? 0u : 2u));
    d3d_buffer_before_lock(&vb, 0, vb.size);
    assert(changes == 2);
    d3d_image_changed(subs[0]);
    d3d_render_free(&tex);
    st.stream[0] = &vb;
    st.stream_stride[0] = 4;
    st.indices = &ib;
    static const unsigned masks[] = {0, 1, 0x8000, 0x8080, 0x4211, 0xffff};
    for (unsigned m = 0; m < sizeof masks / sizeof masks[0]; ++m) {
        st.rs[6] = masks[m];
        for (unsigned i = 0; i < 16; ++i) {
            st.stream[i] = masks[m] & (1u << i) ? &vb : NULL;
            st.stream_stride[i] = 4;
            st.stream_offset[i] = 4*i;
        }
        for (unsigned i = 0; i < 64; ++i) vertices[i] = 500 + i;
        d3d_tape_begin();
        d3d_render_draw(&st, 4, -8192, 8192, 5, 0, 1, 1, 0, 0);
        d3d_tape_end();
        memset(vertices, 0x77, sizeof vertices);
        assert(d3d_tape_play());
    }
    for (unsigned i = 1; i < 16; ++i) st.stream[i] = NULL;
    for (unsigned i = 0; i < 4096; i++) {
        st.rs[3] = vertices[0] = vertices[32] = rect[0] = i;
        d3d_tape_begin();
        d3d_render_clear(&st, 1, bl_h2g(rect), 0, 0, 0, 0);
        d3d_render_draw(&st, 4, 0, 32, 3, 0, 1, 1, 0, 0);
        d3d_render_draw_up(&st, 4, 0, 3, 1, bl_h2g(indices), 101, bl_h2g(vertices), 4);
        d3d_tape_end();
        vertices[0] = vertices[32] = rect[0] = 0xeeee;
        assert(d3d_tape_play());
        if (i % 16 == 0) d3d_render_present(&st);
    }
    d3d_render_read_back(&tex);
    assert(draws == 8192 && uploads == 1);
    d3d_render_free(&vb);
    assert(!d3d_tape_play());
    // Reuse stale slot indices, grow a non-adjacent range, then drain a
    // partial batch via destruction without a present or synchronous call.
    for (unsigned i = 0; i < 20003; i++) {
        st.rs[3] = i;
        d3d_touch(st.rs + 3, 4);
        st.rs[170] = ~i;
        d3d_touch(st.rs + 170, 4);
        st.rs[4] = i * 2;
        d3d_touch(st.rs + 3, 8);
        d3d_render_clear(&st, 0, 0, 0, 0, 0, 0);
    }
    d3d_render_free(&ib);
    assert(partial == 20003);
    struct obj dyn = {.type = OBJ_VERTEXBUFFER, .usage = 0x200, .serial = 1,
                      .size = sizeof dynamic_vertices, .mem = bl_h2g(dynamic_vertices)};
    struct obj ind = {.type = OBJ_INDEXBUFFER, .usage = 0x200, .serial = 2,
                      .size = sizeof dynamic_indices, .mem = bl_h2g(dynamic_indices), .format = 101};
    st.stream[0] = &dyn;
    st.indices = &ind;
    d3d_touch(&st, sizeof st);
    for (unsigned i = 0; i < 2048; i++) {
        for (unsigned n = 0; n < 300; n++) {
            dynamic_vertices[n+35] = i+n;
            dynamic_indices[n+7] = (uint16_t)(i+n);
        }
        d3d_render_draw(&st, 4, 3, 32, 300, 7, 100, 1, 0, 0);
        d3d_buffer_before_lock(&dyn, 350*4, 4); // disjoint append
        dynamic_vertices[350] = 0;
        d3d_buffer_before_lock(&dyn, 35*4, 300*4);
        d3d_buffer_before_lock(&ind, 7*2, 300*2);
        memset(dynamic_vertices, 0x55, sizeof dynamic_vertices);
        memset(dynamic_indices, 0x55, sizeof dynamic_indices);
        if (!(i % 5)) d3d_render_present(&st);
    }
    d3d_render_free(&dyn);
    d3d_render_free(&ind);
    assert(streamed == 2048);
    // Keep the consumer busy until the producer has submitted both objects.
    struct obj images[2] = {0}, surfaces[2] = {0}, *parts[2];
    atomic_store(&hold, 1);
    for (unsigned i = 0; i < 2; i++) {
        parts[i] = &surfaces[i];
        images[i] = (struct obj){.type = OBJ_TEXTURE, .nsubs = 1, .subs = parts+i, .serial = 5+i};
        surfaces[i] = (struct obj){.owner = images+i, .mem = 1, .size = 65536};
        d3d_image_changed(parts[i]);
    }
    atomic_store(&hold, 0);
    d3d_image_before_access(parts[0]);
    assert(!surfaces[0].mem);
    d3d_render_free(&images[1]);
    assert(!surfaces[1].mem && uploads == 3);
    d3d_render_free(&images[0]);
    // A multi-level resource has a single owner fence. Locking a different
    // level still observes completion of the final mip upload.
    atomic_store(&hold, 1);
    struct obj chain = {.type = OBJ_TEXTURE, .nsubs = 3, .subs = subs, .serial = 9};
    for (unsigned i = 0; i < 3; i++) {
        levels[i] = (struct obj){.owner = &chain, .size = 65536u >> (2*i), .mem = 1};
        d3d_image_changed(subs[i]);
    }
    atomic_store(&hold, 0);
    d3d_image_before_access(subs[0]);
    assert(!levels[2].mem && uploads == 4);
    d3d_render_free(&chain);
    assert((borrowed > 0) == !!(getenv("BL_RENDER_STREAMS") && atoi(getenv("BL_RENDER_STREAMS"))));
    if (getenv("BL_QUEUE_FUZZ")) {
        memset(st.rs,0,sizeof st.rs);
        d3d_touch(&st,sizeof st);
        for (unsigned j = 0; j < 8192; ++j) {
            mutate((uint8_t *)st.rs,j,1);
            d3d_render_clear(&st,0,0,31337,j,0,0);
        }
        d3d_render_read_back(&tex);
        assert(delta_frames == 8192);
    }
    int benchmark = getenv("BL_BENCH") && atoi(getenv("BL_BENCH"));
    assert(reports == (benchmark ? (256 + 410) / 60 : 0));
    if (getenv("BL_QUEUE_TEST_REPORT")) printf("%u bytes\n", queue_bytes);
    return 0;
}
