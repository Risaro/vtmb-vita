// A kept model must reach the backend with the state the guest would have set, and leave the state as it was.
// clang -O1 -fsanitize=address,undefined -include runtime/plat/bl_compat.h -Iruntime -Iruntime/d3d9 -Iruntime/plat tests/prop_tape.c -o /tmp/prop_tape && /tmp/prop_tape
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "d3d9/d3d9_props.c"

struct d3d_state st;
static struct d3d_state drawn[64], mirror;
static int ndrawn;
void d3d_touch(const void *p, uint32_t n) { size_t o = (size_t)((const char *)p - (const char *)&st); assert(o + n <= sizeof st); memcpy((char *)&mirror + o, p, n); }
void d3d_render_draw(struct d3d_state *s, uint32_t t, int32_t b, uint32_t m, uint32_t nv, uint32_t a, uint32_t c, int i, uint32_t u, uint32_t v)
{ (void)t, (void)b, (void)m, (void)nv, (void)a, (void)c, (void)i, (void)u, (void)v; drawn[ndrawn++] = *s; }
void plat_log(const char *f, ...) { va_list v; va_start(v, f); vprintf(f, v); puts(""); va_end(v); }
uint64_t plat_us(void) { return 0; }
_Noreturn void bl_fatal(const char *f, ...) { puts(f); abort(); }
static struct d3d_shader_info vi = { .major = 1, .const_read = { 0xFFFF0FF7, 0x0007FFFF } }, pi = { .major = 1, .sampler_mask = 7, .const_read = { 0xF } };
const struct d3d_shader_info *d3d_shader_info_of(int ps, uint64_t serial, const uint32_t *code) { (void)serial, (void)code; return ps ? &pi : &vi; }

static struct obj o[12];
static const float bone[12] = { 0, -1, 0, 10, 1, 0, 0, 20, 0, 0, 1, 30 };
static struct prop_view view;
static void camera(float f) { for (int r = 2; r < 17; r++) for (int k = 0; k < 4; k++) if (r != 3) st.vs_f[r][k] = f2u(f * (float)(r * 4 + k)); view.eye[0] = f; }
static void guest_draw(int pass, int seed)  // as the shader API: whole state of a pass, whatever was there
{
    for (unsigned i = 0; i < NS; i++) st.rs[states[i]] = (uint32_t)(pass * 7 + (int)i);
    for (int i = 0; i < 3; i++) { st.texture[i] = &o[4 + (i + pass) % 3]; for (int k = 0; k < 14; k++) st.ss[i][k] = (uint32_t)(k + pass); for (unsigned k = 0; k < NT; k++) st.tss[i][stage_states[k]] = (uint32_t)pass; }
    for (int i = 16; i < 51; i++) if (i != 16) for (int k = 0; k < 4; k++) st.vs_f[i][k] = f2u((float)(seed * i + k));
    for (int i = 0; i < 4; i++) for (int k = 0; k < 4; k++) st.ps_f[i][k] = (uint32_t)(seed + pass * i);
    for (int k = 0; k < 4; k++) st.vs_f[0][k] = 1, st.vs_f[1][k] = 2;
    float rows[4][4];
    model_rows((const float(*)[4])st.vs_f[8], bone, rows), memcpy(st.vs_f[4], rows, 64);
    st.vs = &o[0], st.ps = &o[1], st.vdecl = &o[2], st.indices = &o[3], st.stream[0] = &o[8], st.stream_stride[0] = 48;
    d3d_prop_on ? d3d_prop_draw(&st, 4, 0, 0, 30, (uint32_t)pass * 30, 10, 1) : (void)0;
    d3d_render_draw(&st, 4, 0, 0, 30, (uint32_t)pass * 30, 10, 1, 0, 0);
}
static int model(int key, int real_only)
{
    uint32_t ret = 0, lod = 0;
    enum prop_way w = real_only ? PROP_PLAIN : d3d_prop_begin((uint64_t)key, &view, bone, &ret, &lod);
    if (w == PROP_DONE) { assert(ret == 77 && lod == 2); return 1; }
    for (int p = 0; p < 3; p++) guest_draw(p, key);
    if (w == PROP_REAL) d3d_prop_end(77, 2);
    return 0;
}
int main(void)
{
    for (int i = 0; i < 12; i++) o[i].serial = (uint64_t)i + 1;
    st.viewport[2] = 960;
    int hits = 0;
    for (int f = 0; f < 200; f++) {
        for (unsigned i = 0; i < sizeof st.rs / 4; i++) st.rs[i] = (uint32_t)rand();  // left by the world
        camera(1.0f + (float)f);
        for (int m = 1; m < 20; m++) {
            ndrawn = 0;
            mirror = st;
            static struct d3d_state before, got[3];
            before = st;
            int hit = model(m, 0);
            hits += hit;
            if (hit) {
                assert(ndrawn == 3 && !memcmp(&before, &st, sizeof st) && !memcmp(&mirror, &st, sizeof st));
                memcpy(got, drawn, sizeof got);
                ndrawn = 0;
                model(m, 1);
                for (int p = 0; p < 3; p++)
                    assert(!memcmp(&got[p].rs, &drawn[p].rs, sizeof st.rs) && !memcmp(got[p].vs_f, drawn[p].vs_f, sizeof st.vs_f) &&
                           !memcmp(got[p].ps_f, drawn[p].ps_f, sizeof st.ps_f) && !memcmp(got[p].texture, drawn[p].texture, sizeof st.texture) &&
                           !memcmp(got[p].ss, drawn[p].ss, sizeof st.ss) && !memcmp(got[p].tss, drawn[p].tss, sizeof st.tss) &&
                           !memcmp(got[p].stream, drawn[p].stream, sizeof st.stream) && got[p].vs == drawn[p].vs && got[p].indices == drawn[p].indices);
            }
        }
        if (f == 100) d3d_prop_gone(&o[5]);
        d3d_prop_frame();
    }
    printf("%d models issued of 3800\n", hits);
    assert(hits > 3300 && count.flush == 1);
    return 0;
}
