// Run from the repo after building the runtime:
// cc -no-pie -O2 -ffunction-sections -Wl,--gc-sections -Ibuild/runtime-vita-gameos -Iruntime -Iruntime/plat -Iruntime/d3d9 tests/gameos_d3d_stats_test.c runtime/d3d9/d3d9_device.c runtime/d3d9/d3d9_resources.c -o build/d3d_stats_test && build/d3d_stats_test
#include <assert.h>
#include <stdarg.h>
#include <string.h>
#include "com_gen.h"
#include "d3d9_stats.h"
#include "d3d9_render_mt.h"

extern struct d3d_state st;
static unsigned touches, logs;
static struct obj decl = {.guest = 123};
static char line[2048];
void plat_log(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    assert(n > 0 && n < (int)sizeof line);
    logs++;
}
void d3d_touch(const void *p, uint32_t bytes) { (void)p; (void)bytes; touches++; }
void d3d_render_present(struct d3d_state *s) { assert(s == &st); }
struct obj *obj_of(uint32_t guest) { assert(!guest || guest == decl.guest); return guest ? &decl : NULL; }
uint32_t obj_addref(struct obj *o) { return ++o->refs; }
uint32_t obj_release(struct obj *o) { return --o->refs; }
void d3d_buffer_changed(struct obj *b) { (void)b; }

static void present(unsigned n)
{
    while (n--) bl_IDirect3DDevice9_Present_c(0,0,0,0,0);
}

int main(void)
{
    assert(!d3d_calls);
    present(60);
    assert(!logs);
    struct d3d_stats counts = {0};
    d3d_calls = &counts;
    for (unsigned i = 0; i < 1000; i++) bl_IDirect3DDevice9_SetFVF_c(0, 42);
    assert(touches == 1 && st.fvf == 42);
    for (unsigned i = 0; i < 1000; i++) bl_IDirect3DDevice9_SetVertexDeclaration_c(0, decl.guest);
    assert(touches == 3 && !st.fvf && decl.refs == 1);
    bl_IDirect3DDevice9_SetFVF_c(0, 42);
    assert(touches == 5 && !decl.refs && !st.vdecl);
    bl_IDirect3DDevice9_SetVertexShaderConstantF_c(0, 0, 0, 0);
    bl_IDirect3DIndexBuffer9_Unlock_c(decl.guest);
    present(59);
    assert(!logs && counts.SetFVF == 1001);
    present(1);
    assert(logs == 1 && strstr(line, "[d3d] frame=60 window=60 "));
    assert(strstr(line, " SetVertexDeclaration=1000 ") && strstr(line, " SetFVF=1001 "));
    assert(strstr(line, " SetVertexShaderConstantF=1 ") && strstr(line, " IndexBuffer_Unlock=1 "));
    assert(!counts.SetFVF && !counts.SetVertexDeclaration && !counts.IndexBuffer_Unlock);
    present(60);
    assert(logs == 2 && strstr(line, "[d3d] frame=120 window=60 ") && strstr(line, " SetFVF=0 "));
    static uint8_t input[65];
    uint32_t src = bl_h2g(input + 1);
    assert((uintptr_t)(input + 1) == src);
    const uint32_t words[4] = {0x80000000u, 0x7fc04000u, 0, 0xffffffffu};
    memcpy(input+1, words, 16);
    for (unsigned i = 0; i < 16; ++i) {
        input[i+1] ^= 1;
        for (int repeat = 0; repeat < 2; ++repeat)
            assert(!bl_IDirect3DDevice9_SetVertexShaderConstantF_c(0,255,src,1));
        assert(!memcmp(st.vs_f[255],input+1,16) && touches == i+6);
    }
    assert(bl_IDirect3DDevice9_SetVertexShaderConstantF_c(0,255,src,2) == D3DERR_INVALIDCALL);
    assert(!bl_IDirect3DDevice9_SetPixelShaderConstantF_c(0,11,src,4));
    assert(!memcmp(st.ps_f[11],input+1,64));
    return 0;
}
