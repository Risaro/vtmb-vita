// The D3D9 renderer on OpenGL ES 2: Mesa (EGL, headless) on the PC, vitaGL on the console.
//
// Every target is drawn upside down (clip y negated, bl_vp.z = -1) so that a GL texture's
// row 0 holds the D3D9 top row, both for the textures uploaded from guest memory and for
// render targets; the back buffer is an FBO turned the right way up at present. With the
// rows matching, D3D9 viewports, scissors and clear rectangles go to GL unchanged, and
// D3D9's clockwise front faces are GL's counter-clockwise ones.
//
// Vertices come from guest memory as client arrays; textures are uploaded from guest
// memory when a level changed (gl_image_changed); shaders are translated to GLSL
// (d3d9_glsl.c) per vertex/pixel shader pair and variant, and linked once.
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef BL_VITA
#include <vitaGL.h>
#include <psp2/gxm.h>
#else
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#endif

#include "bl_win32.h"
#include "com_gen.h"
#include "d3d9_render_mt.h"
#include "d3d9_glsl.h"
#include "d3d9_render_common.h"
#ifdef BL_VITA
#include <vitashark.h>
#include "d3d9_cg.h"
#endif
#include "d3d9_objects.h"
#include "d3d9_state.h"
#include "plat.h"
#include "plat_input.h"

#ifndef GL_COMPRESSED_RGBA_S3TC_DXT1_EXT
#define GL_COMPRESSED_RGBA_S3TC_DXT1_EXT 0x83F1
#define GL_COMPRESSED_RGBA_S3TC_DXT3_EXT 0x83F2
#define GL_COMPRESSED_RGBA_S3TC_DXT5_EXT 0x83F3
#endif
#ifndef GL_DEPTH24_STENCIL8_OES
#define GL_DEPTH24_STENCIL8_OES 0x88F0
#endif
#ifndef GL_HALF_FLOAT_OES
#define GL_HALF_FLOAT_OES 0x8D61
#endif
#ifndef GL_MIN_EXT
#define GL_MIN_EXT 0x8007
#define GL_MAX_EXT 0x8008
#endif

#define FOURCC(a, b, c, d) ((uint32_t)(a) | (uint32_t)(b) << 8 | (uint32_t)(c) << 16 | (uint32_t)(d) << 24)
#define LOG_ONCE(...)                                                                                              \
    do {                                                                                                           \
        static int said_;                                                                                          \
        if (!said_) said_ = 1, plat_log(__VA_ARGS__);                                                              \
    } while (0)

static uint32_t hwnd;
static pthread_t render_thread;
static uint32_t screen_w, screen_h;
static int gl_ready;
static int trace_gl = -1;

static void check_gl(const char *where)
{
    if (trace_gl < 0) trace_gl = getenv("BL_GL_TRACE") != NULL;
    if (!trace_gl) return;
    GLenum e = glGetError();
    if (e) plat_log("[gl] error 0x%x after %s", e, where);
}

// --- GPU objects -------------------------------------------------------------------------

struct gtex {
    GLuint tex;
    GLenum target;       // GL_TEXTURE_2D or GL_TEXTURE_CUBE_MAP
    uint32_t w, h;
    int levels;
    int rt;              // a render target: its contents live on the GPU
    int uploaded;        // guest memory uploaded at least once
    int skip;            // top mip levels left out (BL_TEX_MAX)
    int mipless;         // only the top level is on the GPU (Vita: uncompressed formats)
    uint32_t gpu_bytes;  // bytes uploaded into this texture (BL_TEX_STATS accounting)
    int kind;            // TS_* bucket of gpu_bytes
    GLuint depth_rb;     // depth-stencil surfaces: a renderbuffer instead of a texture
};

static int is_depth_format(uint32_t f) { return f >= 70 && f <= 83; }

// The object whose GL texture holds a surface: the texture it is a level of, or itself.
static struct obj *tex_owner(struct obj *o)
{
    return o && o->type == OBJ_SURFACE && o->owner && (o->owner->type == OBJ_TEXTURE || o->owner->type == OBJ_CUBETEXTURE)
               ? o->owner : o;
}

static int level_of(struct obj *tex, struct obj *surf, int *face)
{
    *face = 0;
    for (uint32_t i = 0; i < tex->nsubs; i++)
        if (tex->subs[i] == surf) {
            if (tex->type == OBJ_CUBETEXTURE) {
                *face = (int)(i / tex->levels);
                return (int)(i % tex->levels);
            }
            return (int)i;
        }
    return 0;
}

struct fmt { GLenum ifmt, fmt, type; int compressed, convert, bpp; };

static struct fmt gl_format(uint32_t f)
{
    switch (f) {
    case FOURCC('D', 'X', 'T', '1'): return (struct fmt){ GL_COMPRESSED_RGBA_S3TC_DXT1_EXT, 0, 0, 8, 0, 0 };
    case FOURCC('D', 'X', 'T', '2'): case FOURCC('D', 'X', 'T', '3'):
        return (struct fmt){ GL_COMPRESSED_RGBA_S3TC_DXT3_EXT, 0, 0, 16, 0, 0 };
    case FOURCC('D', 'X', 'T', '4'): case FOURCC('D', 'X', 'T', '5'):
        return (struct fmt){ GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 0, 0, 16, 0, 0 };
    case 28: return (struct fmt){ GL_ALPHA, GL_ALPHA, GL_UNSIGNED_BYTE, 0, 0, 1 };                // A8
    case 50: return (struct fmt){ GL_LUMINANCE, GL_LUMINANCE, GL_UNSIGNED_BYTE, 0, 0, 1 };        // L8
    case 51: return (struct fmt){ GL_LUMINANCE_ALPHA, GL_LUMINANCE_ALPHA, GL_UNSIGNED_BYTE, 0, 0, 2 };  // A8L8
    default: return (struct fmt){ GL_RGBA, GL_RGBA, GL_UNSIGNED_BYTE, 0, (int)f, 4 };              // to RGBA8
    }
}

static inline uint32_t expand(uint32_t v, int bits)
{
    return bits ? (v * 255 + ((1u << bits) - 1) / 2) / ((1u << bits) - 1) : 255;
}

// One row of a D3D format as RGBA8.
void d3d_convert_row(uint32_t f, const uint8_t *src, uint8_t *dst, uint32_t w)
{
    for (uint32_t x = 0; x < w; x++, dst += 4) {
        uint32_t r = 0, g = 0, b = 0, a = 255;
        if (f == 21 || f == 22) {  // A8R8G8B8, X8R8G8B8 (bytes B, G, R, A)
            b = src[4 * x], g = src[4 * x + 1], r = src[4 * x + 2], a = f == 21 ? src[4 * x + 3] : 255;
        } else if (f == 20) {
            b = src[3 * x], g = src[3 * x + 1], r = src[3 * x + 2];
        } else if (f == 31 || f == 32 || f == 33) {
            uint32_t v = ((const uint32_t *)src)[x];
            if (f == 31) r = v >> 2 & 255, g = v >> 12 & 255, b = v >> 22 & 255, a = expand(v >> 30, 2);
            else r = v & 255, g = v >> 8 & 255, b = v >> 16 & 255, a = f == 32 ? v >> 24 : 255;
        } else if (f == 52) {
            uint8_t v = src[x];
            r = g = b = expand(v & 15, 4), a = expand(v >> 4, 4);
        } else if (f == 27) {
            uint8_t v = src[x];
            r = expand(v >> 5 & 7, 3), g = expand(v >> 2 & 7, 3), b = expand(v & 3, 2);
        } else if (f == 60) {  // V8U8, signed: biased into 0..1 (approximation)
            r = (uint8_t)(src[2 * x] + 128), g = (uint8_t)(src[2 * x + 1] + 128), b = 255;
        } else if (f == 63) {  // Q8W8V8U8
            r = (uint8_t)(src[4 * x] + 128), g = (uint8_t)(src[4 * x + 1] + 128);
            b = (uint8_t)(src[4 * x + 2] + 128), a = (uint8_t)(src[4 * x + 3] + 128);
        } else if (f == 23 || f == 24 || f == 25 || f == 26 || f == 29 || f == 30) {
            uint32_t v = ((const uint16_t *)src)[x];
            switch (f) {
            case 23: r = expand(v >> 11, 5), g = expand(v >> 5 & 63, 6), b = expand(v & 31, 5); break;
            case 24: case 25:
                r = expand(v >> 10 & 31, 5), g = expand(v >> 5 & 31, 5), b = expand(v & 31, 5);
                a = f == 25 ? (v >> 15 ? 255 : 0) : 255;
                break;
            case 26: case 30:
                r = expand(v >> 8 & 15, 4), g = expand(v >> 4 & 15, 4), b = expand(v & 15, 4);
                a = f == 26 ? expand(v >> 12, 4) : 255;
                break;
            case 29: r = expand(v >> 5 & 7, 3), g = expand(v >> 2 & 7, 3), b = expand(v & 3, 2), a = v >> 8; break;
            }
        } else {
            LOG_ONCE("[gl] texture format %u not supported: drawn white", f);
            r = g = b = a = 255;
        }
        dst[0] = (uint8_t)r, dst[1] = (uint8_t)g, dst[2] = (uint8_t)b, dst[3] = (uint8_t)a;
    }
}

static unsigned long up_count, up_bytes;  // texture level uploads since the last stats line
// Live GPU texture bytes by kind, for BL_TEX_STATS: what fills the console's pools.
enum { TS_DXT, TS_RGBA, TS_SMALLFMT, TS_RT, TS_N };
static uint64_t buf_live, buf_sub_bytes, buf_ib, buf_ib32;  // static VB/IB bytes in GL buffers; glBufferSubData traffic
static unsigned long buf_live_n, buf_sub_n;
static uint64_t tex_live[TS_N];
static unsigned long tex_live_n[TS_N];
static int tex_kind(struct gtex *t, struct fmt f) { return t->rt ? TS_RT : f.compressed ? TS_DXT : f.bpp >= 4 || f.convert ? TS_RGBA : TS_SMALLFMT; }
static uint64_t up_us;

// Returns 0 when the level was not uploaded (no GPU memory): it stays dirty and keeps its copy.
// Uncompressed textures are the console's biggest GPU consumer after the DXT cap: single-level
// RGBA pages (lightmaps 512x256, 1024x512 UI/sky) went in at 4 bytes a pixel. On the Vita they
// are box-halved down to BL_TEX_UNC_MAX (Vita default 64, PC off) and opaque ones packed to
// RGB565; textures with alpha are only halved past 2x the cap and stay 8 bits. UVs are normalised, so a smaller texture samples the same image.
// Partial locks (lightmaps) still work: a dirty level is re-uploaded whole from the guest copy.
static int unc_max = -1;
static int upload_single_level;  // the texture being uploaded has one level on the GPU (set by texture_ready)
static uint32_t last_up_bytes;  // GPU bytes of the level upload_level just sent (after any shrink)
static uint8_t *shrink_rgba(uint8_t *px, uint32_t *w, uint32_t *h)
{
    while ((*w > (uint32_t)unc_max || *h > (uint32_t)unc_max) && *w > 1 && *h > 1) {
        uint32_t nw = *w / 2, nh = *h / 2;
        for (uint32_t y = 0; y < nh; y++)
            for (uint32_t x = 0; x < nw; x++)
                for (int c = 0; c < 4; c++) {
                    const uint8_t *a = px + ((size_t)(2 * y) * *w + 2 * x) * 4 + c, *b = a + (size_t)*w * 4;
                    px[((size_t)y * nw + x) * 4 + c] = (uint8_t)((a[0] + a[4] + b[0] + b[4] + 2) >> 2);
                }
        *w = nw, *h = nh;
    }
    return px;
}

// RGBA8 -> 16-bit in place; returns the GL type.
static GLenum pack16(uint8_t *px, uint32_t n, int alpha)
{
    uint16_t *o = (uint16_t *)px;
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t *p = px + (size_t)i * 4;
        o[i] = alpha ? (uint16_t)((p[0] >> 4) << 12 | (p[1] >> 4) << 8 | (p[2] >> 4) << 4 | p[3] >> 4)
                     : (uint16_t)((p[0] >> 3) << 11 | (p[1] >> 2) << 5 | p[2] >> 3);
    }
    return alpha ? GL_UNSIGNED_SHORT_4_4_4_4 : GL_UNSIGNED_SHORT_5_6_5;
}

// Single-level DXT textures (no mip chain, so BL_TEX_MAX cannot drop levels) are decoded,
// box-halved down to BL_TEX_DXT1L_MAX (Vita default 64, PC off) and uploaded at 16 bits:
// RGB565 for DXT1, RGBA4444 for DXT3/5. In VtMB these are model skins up to 1024x1024.
static int dxt1l_max = -1;
static void rgb565_to8(uint16_t c, uint8_t *o) { o[0] = (uint8_t)expand(c >> 11, 5), o[1] = (uint8_t)expand(c >> 5 & 63, 6), o[2] = (uint8_t)expand(c & 31, 5); }
void d3d_dxt_decode(const uint8_t *src, uint8_t *dst, uint32_t w, uint32_t h, int kind /*1,3,5*/)
{
    uint32_t bw = (w + 3) / 4, bh = (h + 3) / 4;
    for (uint32_t by = 0; by < bh; by++)
        for (uint32_t bx = 0; bx < bw; bx++) {
            const uint8_t *b = src + ((size_t)by * bw + bx) * (kind == 1 ? 8 : 16);
            uint8_t alpha[16];
            for (int i = 0; i < 16; i++) alpha[i] = 255;
            if (kind == 3) {
                for (int i = 0; i < 16; i++) alpha[i] = (uint8_t)(((b[i / 2] >> ((i & 1) * 4)) & 15) * 17);
            } else if (kind == 5) {
                uint8_t a[8] = { b[0], b[1] };
                if (a[0] > a[1]) for (int i = 1; i < 7; i++) a[i + 1] = (uint8_t)(((7 - i) * a[0] + i * a[1]) / 7);
                else { for (int i = 1; i < 5; i++) a[i + 1] = (uint8_t)(((5 - i) * a[0] + i * a[1]) / 5); a[6] = 0, a[7] = 255; }
                uint64_t bits = 0;
                for (int i = 0; i < 6; i++) bits |= (uint64_t)b[2 + i] << (8 * i);
                for (int i = 0; i < 16; i++) alpha[i] = a[bits >> (3 * i) & 7];
            }
            const uint8_t *c = kind == 1 ? b : b + 8;
            uint16_t c0 = (uint16_t)(c[0] | c[1] << 8), c1 = (uint16_t)(c[2] | c[3] << 8);
            uint8_t col[4][4];
            rgb565_to8(c0, col[0]), rgb565_to8(c1, col[1]);
            col[0][3] = col[1][3] = col[2][3] = 255, col[3][3] = 255;
            for (int k = 0; k < 3; k++) {
                if (c0 > c1 || kind != 1) {
                    col[2][k] = (uint8_t)((2 * col[0][k] + col[1][k]) / 3), col[3][k] = (uint8_t)((col[0][k] + 2 * col[1][k]) / 3);
                } else {
                    col[2][k] = (uint8_t)((col[0][k] + col[1][k]) / 2), col[3][k] = 0;
                }
            }
            if (kind == 1 && c0 <= c1) col[3][3] = 0;
            uint32_t idx = (uint32_t)(c[4] | c[5] << 8 | c[6] << 16 | (uint32_t)c[7] << 24);
            for (int py = 0; py < 4; py++)
                for (int px = 0; px < 4; px++) {
                    uint32_t x = bx * 4 + (uint32_t)px, y = by * 4 + (uint32_t)py;
                    if (x >= w || y >= h) continue;
                    const uint8_t *cc = col[idx >> (2 * (py * 4 + px)) & 3];
                    uint8_t *o = dst + ((size_t)y * w + x) * 4;
                    o[0] = cc[0], o[1] = cc[1], o[2] = cc[2], o[3] = kind == 1 ? cc[3] : alpha[py * 4 + px];
                }
        }
}

static int upload_level(GLenum target, int level, struct obj *s, struct fmt f)
{
    const uint8_t *src = bl_g2h(s->mem);
    if (!src) return 1;
    uint32_t level_bytes = f.compressed ? (uint32_t)s->slice : s->width * s->height * 4u;
    last_up_bytes = f.compressed ? (uint32_t)s->slice : s->width * s->height * (uint32_t)(f.convert ? 4 : f.bpp);
    if (!plat_gl_upload_guard(level_bytes, f.compressed)) return 0;
    uint64_t t0 = plat_us();
    up_count++, up_bytes += (unsigned long)s->width * s->height * (f.compressed ? 1 : 4);
    if (f.compressed && upload_single_level && level == 0) {
        if (dxt1l_max < 0) {
#ifdef BL_VITA
            dxt1l_max = getenv("BL_TEX_DXT1L_MAX") ? atoi(getenv("BL_TEX_DXT1L_MAX")) : 64;
#else
            dxt1l_max = getenv("BL_TEX_DXT1L_MAX") ? atoi(getenv("BL_TEX_DXT1L_MAX")) : 0;
#endif
        }
        if (dxt1l_max > 0 && (s->width > (uint32_t)dxt1l_max || s->height > (uint32_t)dxt1l_max)) {
            int kind = f.ifmt == GL_COMPRESSED_RGBA_S3TC_DXT1_EXT ? 1 : f.ifmt == GL_COMPRESSED_RGBA_S3TC_DXT3_EXT ? 3 : 5;
            uint32_t w = s->width, h = s->height;
            uint8_t *tmp = malloc((size_t)w * h * 4);
            if (tmp) {
                d3d_dxt_decode(src, tmp, w, h, kind);
                int keep = unc_max;
                unc_max = dxt1l_max;
                shrink_rgba(tmp, &w, &h);
                unc_max = keep;
                int alpha = kind != 1;
                if (kind == 1)
                    for (uint32_t i = 0; i < w * h && !alpha; i++) alpha = tmp[(size_t)i * 4 + 3] < 128;
                GLenum type = pack16(tmp, w * h, alpha);
                glPixelStorei(GL_UNPACK_ALIGNMENT, 2);
                glTexImage2D(target, 0, alpha ? GL_RGBA : GL_RGB, (GLsizei)w, (GLsizei)h, 0, alpha ? GL_RGBA : GL_RGB, type, tmp);
                glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
                free(tmp);
                last_up_bytes = w * h * 2;
                s->dirty = 0;
                up_us += plat_us() - t0;
                return 1;
            }
        }
    }
    if (f.compressed) {
        glCompressedTexImage2D(target, level, f.ifmt, (GLsizei)s->width, (GLsizei)s->height, 0, (GLsizei)s->slice, src);
#ifdef BL_VITA
        // vitaGL swizzles DXT3/5 levels with an asynchronous GPU transfer, and the next level
        // reallocates (moves) the texture buffer: let the copy land first.
        sceGxmTransferFinish();
#endif
    } else if (f.convert) {
        uint32_t row = s->width * 4;
        uint8_t *tmp = malloc((size_t)row * s->height);
        for (uint32_t y = 0; y < s->height; y++) d3d_convert_row((uint32_t)f.convert, src + y * s->pitch, tmp + y * row, s->width);
        if (unc_max < 0) {
#ifdef BL_VITA
            unc_max = getenv("BL_TEX_UNC_MAX") ? atoi(getenv("BL_TEX_UNC_MAX")) : 64;
#else
            unc_max = getenv("BL_TEX_UNC_MAX") ? atoi(getenv("BL_TEX_UNC_MAX")) : 0;
#endif
        }
        int plain = f.convert == 20 || f.convert == 21 || f.convert == 22;  // colour, not bump/signed data
        if (level == 0 && plain && unc_max > 0) {
            uint32_t w = s->width, h = s->height;
            int alpha = 0;
            if (f.convert == 21)
                for (uint32_t i = 0; i < w * h && !alpha; i++) alpha = tmp[(size_t)i * 4 + 3] < 0xF0;
            // Opaque pages (lightmaps, skies) go to unc_max and RGB565. Textures with alpha are
            // mostly UI and font pages: only halved past twice that, and kept at 8 bits, so text
            // stays readable.
            int keep = unc_max;
            if (alpha) unc_max = keep * 2 < 512 ? 512 : keep * 2;  // font pages stay readable
            shrink_rgba(tmp, &w, &h);
            unc_max = keep;
            GLenum type = alpha ? GL_UNSIGNED_BYTE : pack16(tmp, w * h, 0);
            glPixelStorei(GL_UNPACK_ALIGNMENT, alpha ? 4 : 2);
            glTexImage2D(target, 0, alpha ? GL_RGBA : GL_RGB, (GLsizei)w, (GLsizei)h, 0, alpha ? GL_RGBA : GL_RGB, type, tmp);
            last_up_bytes = w * h * (alpha ? 4u : 2u);
            glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
            free(tmp);
            s->dirty = 0;
            up_us += plat_us() - t0;
            return 1;
        }
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        glTexImage2D(target, level, GL_RGBA, (GLsizei)s->width, (GLsizei)s->height, 0, GL_RGBA, GL_UNSIGNED_BYTE, tmp);
        free(tmp);
    } else {
        // Rows are padded to 4 bytes (d3d_alloc_image); copy when that differs from tight rows.
        uint32_t row = s->width * (uint32_t)f.bpp;
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        if (row == s->pitch) {
            glTexImage2D(target, level, (GLint)f.ifmt, (GLsizei)s->width, (GLsizei)s->height, 0, f.fmt, f.type, src);
        } else {
            uint8_t *tmp = malloc((size_t)row * s->height);
            for (uint32_t y = 0; y < s->height; y++) memcpy(tmp + y * row, src + y * s->pitch, row);
            glTexImage2D(target, level, (GLint)f.ifmt, (GLsizei)s->width, (GLsizei)s->height, 0, f.fmt, f.type, tmp);
            free(tmp);
        }
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    }
    s->dirty = 0;
    up_us += plat_us() - t0;
    return 1;
}

static struct gtex *gtex_of(struct obj *o)
{
    if (!o->gpu) {
        struct gtex *t = calloc(1, sizeof *t);
        o->gpu = t;
    }
    return o->gpu;
}

// A texture (2D or cube) ready to sample: created, and levels the game changed uploaded.
static struct gtex *texture_ready(struct obj *o)
{
    struct gtex *t = gtex_of(o);
    int cube = o->type == OBJ_CUBETEXTURE;
    if (!t->tex) {
        glGenTextures(1, &t->tex);
        t->target = cube ? GL_TEXTURE_CUBE_MAP : GL_TEXTURE_2D;
        t->w = o->width, t->h = o->height;
        t->levels = (int)(o->levels ? o->levels : 1);
        t->rt = (o->usage & 1) != 0;  // D3DUSAGE_RENDERTARGET
        // Texture memory: levels above BL_TEX_MAX (Vita default 32) are left out while
        // smaller levels exist.
        static int tex_max = -1;
        if (tex_max < 0) {
            const char *e = getenv("BL_TEX_MAX");
#ifdef BL_VITA
            tex_max = e ? atoi(e) : 32;
#else
            tex_max = e ? atoi(e) : 0;
#endif
        }
        if (tex_max > 0 && !t->rt)
            while (t->skip + 1 < t->levels && ((t->w >> t->skip) > (uint32_t)tex_max || (t->h >> t->skip) > (uint32_t)tex_max))
                t->skip++;
        if (o->type == OBJ_VOLUMETEXTURE) LOG_ONCE("[gl] volume textures are drawn as 2D");
    }
    glBindTexture(t->target, t->tex);
    if (t->rt) {
        if (!t->uploaded) {
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, (GLsizei)t->w, (GLsizei)t->h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
            t->levels = 1;
            t->uploaded = 1;
        }
        return t;
    }
    struct fmt f = gl_format(o->format);
    int faces = cube ? 6 : 1;
    int any = !t->uploaded;
    for (uint32_t i = 0; i < o->nsubs && !any; i++) any = o->subs[i] && o->subs[i]->dirty;
    if (!any || (d3d_no_upload && t->uploaded)) return t;
    // Static textures (managed, or default without DYNAMIC) live on the GPU alone.
    static int keep = -1;
    if (keep < 0) keep = getenv("BL_TEX_KEEP") != NULL;
    int droppable = !keep && (o->pool == 1 || (o->pool == 0 && !(o->usage & 0x200))) && o->type != OBJ_VOLUMETEXTURE;
    if (droppable)
        for (int face = 0; face < faces; face++)
            for (int l = 0; l < t->skip; l++) {
                uint32_t idx = (uint32_t)(face * t->levels + l);
                if (idx < o->nsubs && o->subs[idx] && !o->subs[idx]->keep_mem) d3d_image_drop(o->subs[idx]), o->subs[idx]->dirty = 0;
            }
    int out_of_memory = 0;
    for (int face = 0; face < faces && !out_of_memory; face++)
        for (int l = t->skip; l < t->levels; l++) {
            uint32_t idx = (uint32_t)(face * t->levels + l);
            struct obj *s = idx < o->nsubs ? o->subs[idx] : NULL;
            if (!s || (!s->dirty && t->uploaded) || !s->mem) continue;
            // An empty texture level: 3D volumes and the like keep a single level.
            if (o->type == OBJ_VOLUMETEXTURE && l > 0) continue;
#ifdef BL_VITA
            // vitaGL ignores the data of an uncompressed level > 0 and regenerates the chain
            // with GPU transfers into a buffer it reallocates per call; level after level that
            // corrupted the heap. Uncompressed textures get their top level only.
            if (!f.compressed && l > t->skip) {
                t->mipless = 1;
                if (droppable && !s->keep_mem) d3d_image_drop(s);
                s->dirty = 0;
                continue;
            }
#endif
            upload_single_level = t->levels - t->skip == 1 && !cube;
            int ok = upload_level(cube ? (GLenum)(GL_TEXTURE_CUBE_MAP_POSITIVE_X + face) : GL_TEXTURE_2D, l - t->skip, s, f);
            upload_single_level = 0;
            if (!ok) {
                out_of_memory = 1;  // the rest stays dirty with its copy and is retried on the next use
                break;
            }
            if (!t->uploaded) {
                uint32_t b = last_up_bytes;
                t->kind = tex_kind(t, f), t->gpu_bytes += b;
                tex_live[t->kind] += b;
                if (l == t->skip && face == 0) {
                    tex_live_n[t->kind]++;
                    static int list = -1;
                    if (list < 0) list = getenv("BL_TEX_LIST") != NULL;
                    if (list && (t->kind == TS_RGBA || (t->kind == TS_DXT && last_up_bytes >= 8192)))
                        plat_log("[tex] RGBA %ux%u fmt %u levels %d skip %d pool %u usage 0x%x keep %d", s->width, s->height,
                                 o->format, t->levels, t->skip, o->pool, o->usage, s->keep_mem);
                }
            }
            if (droppable && !s->keep_mem) d3d_image_drop(s);
        }
    t->uploaded = 1;
    check_gl("texture upload");
    return t;
}

// --- render targets ----------------------------------------------------------------------

// The GL texture a color render target surface draws into, and its level/face.
static GLuint target_texture(struct obj *surf, GLenum *target)
{
    struct obj *owner = tex_owner(surf);
    if (owner != surf) {
        struct gtex *t = texture_ready(owner);
        int face;
        int level = level_of(owner, surf, &face);
        (void)level;
        *target = owner->type == OBJ_CUBETEXTURE ? (GLenum)(GL_TEXTURE_CUBE_MAP_POSITIVE_X + face) : GL_TEXTURE_2D;
        return t->tex;
    }
    struct gtex *t = gtex_of(surf);
    if (!t->tex) {
        glGenTextures(1, &t->tex);
        t->target = GL_TEXTURE_2D;
        t->w = surf->width, t->h = surf->height, t->levels = 1, t->rt = 1;
        t->kind = TS_RT, t->gpu_bytes = t->w * t->h * 4, tex_live[TS_RT] += t->gpu_bytes, tex_live_n[TS_RT]++;
        glBindTexture(GL_TEXTURE_2D, t->tex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, (GLsizei)t->w, (GLsizei)t->h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        t->uploaded = 1;
    }
    *target = GL_TEXTURE_2D;
    return t->tex;
}

static GLuint depth_buffer(struct obj *surf)
{
    struct gtex *t = gtex_of(surf);
    if (!t->depth_rb) {
        glGenRenderbuffers(1, &t->depth_rb);
        glBindRenderbuffer(GL_RENDERBUFFER, t->depth_rb);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8_OES, (GLsizei)surf->width, (GLsizei)surf->height);
        t->w = surf->width, t->h = surf->height;
    }
    return t->depth_rb;
}

// FBOs by (color texture, target, depth renderbuffer).
#define MAX_FBOS 128
static struct { GLuint tex, depth, fbo; GLenum target; } fbos[MAX_FBOS];
static int nfbos;

static GLuint fbo_for(GLuint tex, GLenum target, GLuint depth)
{
    for (int i = 0; i < nfbos; i++)
        if (fbos[i].tex == tex && fbos[i].target == target && fbos[i].depth == depth) return fbos[i].fbo;
    GLuint f;
    glGenFramebuffers(1, &f);
    glBindFramebuffer(GL_FRAMEBUFFER, f);
    if (tex) glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, target, tex, 0);
    if (depth) {
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depth);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_STENCIL_ATTACHMENT, GL_RENDERBUFFER, depth);
    }
    GLenum st = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    if (st != GL_FRAMEBUFFER_COMPLETE) plat_log("[gl] framebuffer incomplete: 0x%x", st);
    if (nfbos == MAX_FBOS) {
        glDeleteFramebuffers(1, &fbos[0].fbo);
        memmove(fbos, fbos + 1, sizeof fbos[0] * (MAX_FBOS - 1));
        nfbos--;
    }
    fbos[nfbos].tex = tex, fbos[nfbos].target = target, fbos[nfbos].depth = depth, fbos[nfbos++].fbo = f;
    return f;
}

static void forget_fbos_of(GLuint tex, GLuint depth)
{
    for (int i = 0; i < nfbos;) {
        if ((tex && fbos[i].tex == tex) || (depth && fbos[i].depth == depth)) {
            glDeleteFramebuffers(1, &fbos[i].fbo);
            fbos[i] = fbos[--nfbos];
        } else {
            i++;
        }
    }
}

static uint32_t bound_w, bound_h;

// Binds the FBO for a color surface (or none) and a depth surface (or none).
static void bind_targets(struct obj *color, struct obj *depth)
{
    GLenum target = GL_TEXTURE_2D;
    GLuint tex = color ? target_texture(color, &target) : 0;
    GLuint rb = depth ? depth_buffer(depth) : 0;
    glBindFramebuffer(GL_FRAMEBUFFER, fbo_for(tex, target, rb));
    bound_w = color ? color->width : depth ? depth->width : screen_w;
    bound_h = color ? color->height : depth ? depth->height : screen_h;
}

// --- programs ----------------------------------------------------------------------------

struct prog_key {
    uint64_t vs, ps;                     // shader serials (fixed-function: negative keys)
    uint8_t tex_kind[16], projected[16], signed_tex[16];  // pixel variant
    uint16_t bgra;                        // vertex inputs that are D3DCOLOR (read .zyxw)
};

struct prog {
    struct prog_key key;
    GLuint id;
    GLint c, ci, cb, vp, pc, pci, pcb, bump, bumpl, fogc, fog, alpha, s[16];
    int vs_consts, ps_consts;  // how many float constants to upload
    uint32_t ps_samplers;
    struct prog *next;
};

#define PROG_BUCKETS 1024
static struct prog *progs[PROG_BUCKETS];

static uint32_t key_hash(const struct prog_key *k)
{
    const uint8_t *p = (const uint8_t *)k;
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < sizeof *k; i++) h = (h ^ p[i]) * 16777619u;
    return h;
}

// Fixed-function shader descriptions, kept so their keys stay stable.
#define MAX_FF 256
static struct d3d_ff_ps ff_ps[MAX_FF];
static struct d3d_ff_vs ff_vs[MAX_FF];
static int nff_ps, nff_vs;

int d3d_ff_ps_index(const struct d3d_ff_ps *k)
{
    for (int i = 0; i < nff_ps; i++)
        if (!memcmp(&ff_ps[i], k, sizeof *k)) return i;
    if (nff_ps == MAX_FF) bl_fatal("too many fixed-function pixel stage sets");
    ff_ps[nff_ps] = *k;
    return nff_ps++;
}

int d3d_ff_vs_index(const struct d3d_ff_vs *k)
{
    for (int i = 0; i < nff_vs; i++)
        if (!memcmp(&ff_vs[i], k, sizeof *k)) return i;
    if (nff_vs == MAX_FF) bl_fatal("too many fixed-function vertex layouts");
    ff_vs[nff_vs] = *k;
    return nff_vs++;
}

static GLuint compile(GLenum type, const char *src, const char *what)
{
    GLuint sh = glCreateShader(type);
    glShaderSource(sh, 1, &src, NULL);
    glCompileShader(sh);
    GLint ok = 0;
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048] = "";
        glGetShaderInfoLog(sh, sizeof log, NULL, log);
        plat_log("[gl] %s shader failed to compile: %s\n%s", what, log, src);
        glDeleteShader(sh);
        return 0;
    }
    return sh;
}

// Adds .zyxw after each D3DCOLOR input's read (vertex shader text from d3d9_glsl.c).
char *d3d_swizzle_colors(char *src, uint16_t bgra)
{
    if (!bgra) return src;
    for (int i = 0; i < 16; i++) {
        if (!(bgra & (1u << i))) continue;
        char from[32], to[40];
        snprintf(from, sizeof from, "= a%d;", i);
        snprintf(to, sizeof to, "= a%d.zyxw;", i);
        char *at = strstr(src, from);
        if (!at) {  // fixed-function: v_d0 = a1; v_d1 = a2;
            snprintf(from, sizeof from, " a%d;", i);
            snprintf(to, sizeof to, " a%d.zyxw;", i);
            at = strstr(src, from);
            if (at && !strncmp(at - 1, "=", 1)) at = NULL;
            char *body = strstr(src, "void main()");
            if (at && body && at < body) at = strstr(body, from);
        }
        if (!at) continue;
        size_t n = strlen(src), fl = strlen(from), tl = strlen(to);
        char *dst = malloc(n - fl + tl + 1);
        memcpy(dst, src, (size_t)(at - src));
        memcpy(dst + (at - src), to, tl);
        strcpy(dst + (at - src) + tl, at + fl);
        free(src);
        src = dst;
    }
    return src;
}

int d3d_highest_const(const struct d3d_shader_info *info, int max)
{
    int hi = 0;
    for (int i = 0; i < max; i++)
        if (info->const_read[i >> 5] & (1u << (i & 31))) hi = i + 1;
    for (int i = 0; i < info->ndefs; i++)
        if ((int)info->defs[i].reg + 1 > hi) hi = (int)info->defs[i].reg + 1;
    return hi;
}


static int nlinked;  // programs linked so far

#ifdef BL_VITA
// BL_CG_TEST=1: every program pair is also converted to Cg (d3d9_cg.c) and compiled with
// vitashark here, the way the sceGxm renderer will do it, while vitaGL keeps drawing. Failures
// go to the log (shark errors) and their source to cg_fail.txt; a summary every 50 pairs.
static void cg_test(const char *vs, const char *ps)
{
    static int on = -1, pairs, fails, logged;
    static uint64_t us;
    if (on < 0) on = getenv("BL_CG_TEST") != NULL;
    if (!on) return;
    // A failed compile can leave SceShaccCg unusable for every later one (vitaGL's included,
    // which then crashes in glLinkProgram): one failure ends the test.
    if (fails) return;
    const char *src[2] = { vs, ps };
    for (int i = 0; i < 2; i++) {
        char *cg = d3d_glsl_to_cg(src[i], i);
        uint32_t size = (uint32_t)strlen(cg);
        uint64_t t0 = plat_us();
        SceGxmProgram *prog = shark_compile_shader_extended(cg, &size, i ? SHARK_FRAGMENT_SHADER : SHARK_VERTEX_SHADER,
                                                            SHARK_OPT_FAST, SHARK_ENABLE, SHARK_DISABLE, SHARK_ENABLE);
        us += plat_us() - t0;
        if (!prog) {
            fails++;
            plat_log("[cg] %s shader of pair %d failed to compile", i ? "pixel" : "vertex", pairs);
            if (logged++ < 20) {
                char path[256];
                snprintf(path, sizeof path, "%s/cg_fail.txt", plat_user_dir());
                FILE *f = fopen(path, logged == 1 ? "w" : "a");
                if (f) {
                    fprintf(f, "// ==== pair %d %s\n%s\n", pairs, i ? "pixel" : "vertex", cg);
                    fclose(f);
                }
            }
        }
        shark_clear_output();
        free(cg);
    }
    if (++pairs % 50 == 0 || fails == 1)
        plat_log("[cg] %d pairs compiled, %d shaders failed, %.1f ms per pair", pairs, fails, us / 1000.0 / pairs);
}
#endif

static struct prog *program(const struct prog_key *k, const struct shader_src *vs, const struct shader_src *ps)
{
    uint32_t h = key_hash(k) % PROG_BUCKETS;
    for (struct prog *p = progs[h]; p; p = p->next)
        if (!memcmp(&p->key, k, sizeof *k)) return p;
    struct prog *p = calloc(1, sizeof *p);
    p->key = *k;
    p->next = progs[h];
    progs[h] = p;
    GLuint v = compile(GL_VERTEX_SHADER, vs->text, "vertex");
    GLuint f = compile(GL_FRAGMENT_SHADER, ps->text, "pixel");
    if (!v || !f) return p;  // id 0: draws with it are skipped
    p->id = glCreateProgram();
    glAttachShader(p->id, v);
    glAttachShader(p->id, f);
    for (int i = 0; i < 16; i++) {
        char n[8];
        snprintf(n, sizeof n, "a%d", i);
        glBindAttribLocation(p->id, (GLuint)i, n);
    }
#ifdef BL_VITA
    // vitaGL translates and compiles the GLSL pair inside glLinkProgram and crashes there on
    // a pair it cannot handle: keep the pair being linked on the card for the post-mortem.
    {
        char path[256];
        snprintf(path, sizeof path, "%s/lastprog.txt", plat_user_dir());
        FILE *lf = fopen(path, "w");
        if (lf) {
            fprintf(lf, "// program %d\n// ---- vertex\n%s\n// ---- pixel\n%s\n", nlinked, vs->text, ps->text);
            fclose(lf);
        }
    }
#endif
    nlinked++;
    glLinkProgram(p->id);
#ifdef BL_VITA
    cg_test(vs->text, ps->text);  // after vitaGL's own compile of the pair
#endif
    glDeleteShader(v);
    glDeleteShader(f);
    GLint ok = 0;
    glGetProgramiv(p->id, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048] = "";
        glGetProgramInfoLog(p->id, sizeof log, NULL, log);
        plat_log("[gl] program link failed: %s", log);
        glDeleteProgram(p->id);
        p->id = 0;
        return p;
    }
    glUseProgram(p->id);
    p->c = glGetUniformLocation(p->id, "c");
    p->ci = glGetUniformLocation(p->id, "ci");
    p->cb = glGetUniformLocation(p->id, "cb");
    p->vp = glGetUniformLocation(p->id, "bl_vp");
    p->pc = glGetUniformLocation(p->id, "pc");
    p->pci = glGetUniformLocation(p->id, "pci");
    p->pcb = glGetUniformLocation(p->id, "pcb");
    p->bump = glGetUniformLocation(p->id, "bl_bump");
    p->bumpl = glGetUniformLocation(p->id, "bl_bumpl");
    p->fogc = glGetUniformLocation(p->id, "bl_fogc");
    p->fog = glGetUniformLocation(p->id, "bl_fog");
    p->alpha = glGetUniformLocation(p->id, "bl_alpha");
    for (int i = 0; i < 16; i++) {
        char n[8];
        snprintf(n, sizeof n, "s%d", i);
        p->s[i] = glGetUniformLocation(p->id, n);
        if (p->s[i] >= 0) glUniform1i(p->s[i], i), p->ps_samplers |= 1u << i;
    }
    p->vs_consts = vs->relative ? 256 : d3d_highest_const(&vs->info, 256);
    if (p->vs_consts < 4) p->vs_consts = 4;  // fixed-function: c0..c3
    p->ps_consts = ps->relative ? 224 : d3d_highest_const(&ps->info, 224);
    if (p->ps_consts < 1) p->ps_consts = 1;  // fixed-function: TEXTUREFACTOR in c0
    static int nprogs;
    if (getenv("BL_GL_TRACE") || ++nprogs % 100 == 0) plat_log("[gl] %d programs linked", nprogs);
    check_gl("link");
    return p;
}

static int uses_relative(const uint32_t *code)
{
    // A source token with the relative bit on a constant register.
    for (const uint32_t *t = code + 1; *t != 0x0000FFFF; t++)
        if ((*t & 0x80000000u) && (*t & 0x2000) && (((*t >> 28) & 7) | ((*t >> 8) & 0x18)) == 2) return 1;
    return 0;
}

// --- vertex input --------------------------------------------------------------------------


int d3d_vertex_elements(struct d3d_state *s, struct element *e, int max)
{
    int n = 0;
    if (s->vdecl) {
        const struct element *d = bl_g2h(s->vdecl->mem);
        while (n < max && d[n].stream != 0xFF) e[n] = d[n], n++;
        return n;
    }
    uint32_t fvf = s->fvf;
    uint16_t off = 0;
#define ADD(t, u, i, size) (e[n++] = (struct element){ 0, off, t, 0, u, i }, off += size)
    uint32_t pos = fvf & 0x400E;
    if (pos == 0x4) ADD(3, 9, 0, 16);
    else if (pos) {
        ADD(2, 0, 0, 12);
        int weights = pos == 0x6 ? 1 : pos == 0x8 ? 2 : pos == 0xA ? 3 : pos == 0xC ? 4 : pos == 0xE ? 5 : 0;
        if (pos == 0x4002) ADD(3, 0, 1, 4);
        if (weights) {
            int last_is_index = (fvf & 0x1000) || (fvf & 0x8000);
            int w = weights - (last_is_index ? 1 : 0);
            if (w) ADD((uint8_t)(w - 1), 1, 0, (uint16_t)(4 * w));
            if (last_is_index) ADD((fvf & 0x1000) ? 5 : 4, 2, 0, 4);
        }
    }
    if (fvf & 0x10) ADD(2, 3, 0, 12);
    if (fvf & 0x20) ADD(0, 4, 0, 4);
    if (fvf & 0x40) ADD(4, 10, 0, 4);
    if (fvf & 0x80) ADD(4, 10, 1, 4);
    uint32_t ntex = (fvf >> 8) & 15;
    for (uint32_t i = 0; i < ntex && n < max; i++) {
        uint32_t f = (fvf >> (16 + 2 * i)) & 3;
        static const uint8_t type[4] = { 1, 2, 3, 0 }, size[4] = { 8, 12, 16, 4 };
        ADD(type[f], 5, (uint8_t)i, size[f]);
    }
#undef ADD
    return n;
}

static int attrib_format(uint8_t type, GLint *size, GLenum *gtype, GLboolean *norm)
{
    *norm = GL_FALSE;
    switch (type) {
    case 0: case 1: case 2: case 3: *size = type + 1, *gtype = GL_FLOAT; return 1;
    case 4: *size = 4, *gtype = GL_UNSIGNED_BYTE, *norm = GL_TRUE; return 1;  // D3DCOLOR (swizzled in the shader)
    case 5: *size = 4, *gtype = GL_UNSIGNED_BYTE; return 1;
    case 6: *size = 2, *gtype = GL_SHORT; return 1;
    case 7: *size = 4, *gtype = GL_SHORT; return 1;
    case 8: *size = 4, *gtype = GL_UNSIGNED_BYTE, *norm = GL_TRUE; return 1;
    case 9: *size = 2, *gtype = GL_SHORT, *norm = GL_TRUE; return 1;
    case 10: *size = 4, *gtype = GL_SHORT, *norm = GL_TRUE; return 1;
    case 11: *size = 2, *gtype = GL_UNSIGNED_SHORT, *norm = GL_TRUE; return 1;
    case 12: *size = 4, *gtype = GL_UNSIGNED_SHORT, *norm = GL_TRUE; return 1;
    case 15: *size = 2, *gtype = GL_HALF_FLOAT_OES; return 1;
    case 16: *size = 4, *gtype = GL_HALF_FLOAT_OES; return 1;
    default: LOG_ONCE("[gl] vertex type %u not supported", type); return 0;
    }
}

// --- state ---------------------------------------------------------------------------------

static GLenum blend_factor(uint32_t b)
{
    switch (b) {
    case 1: return GL_ZERO;
    case 2: return GL_ONE;
    case 3: return GL_SRC_COLOR;
    case 4: return GL_ONE_MINUS_SRC_COLOR;
    case 5: return GL_SRC_ALPHA;
    case 6: return GL_ONE_MINUS_SRC_ALPHA;
    case 7: return GL_DST_ALPHA;
    case 8: return GL_ONE_MINUS_DST_ALPHA;
    case 9: return GL_DST_COLOR;
    case 10: return GL_ONE_MINUS_DST_COLOR;
    case 11: return GL_SRC_ALPHA_SATURATE;
#ifdef GL_CONSTANT_COLOR
    case 14: return GL_CONSTANT_COLOR;
    case 15: return GL_ONE_MINUS_CONSTANT_COLOR;
#endif
    default: return GL_ONE;
    }
}

static GLenum blend_eq(uint32_t op)
{
    switch (op) {
    case 2: return GL_FUNC_SUBTRACT;
    case 3: return GL_FUNC_REVERSE_SUBTRACT;
    case 4: return GL_MIN_EXT;
    case 5: return GL_MAX_EXT;
    default: return GL_FUNC_ADD;
    }
}

static GLenum compare(uint32_t f)
{
    static const GLenum m[] = { GL_ALWAYS, GL_NEVER, GL_LESS, GL_EQUAL, GL_LEQUAL, GL_GREATER, GL_NOTEQUAL, GL_GEQUAL, GL_ALWAYS };
    return f <= 8 ? m[f] : GL_ALWAYS;
}

static GLenum stencil_op(uint32_t op)
{
    static const GLenum m[] = { GL_KEEP, GL_KEEP, GL_ZERO, GL_REPLACE, GL_INCR, GL_DECR, GL_INVERT, GL_INCR_WRAP, GL_DECR_WRAP };
    return op <= 8 ? m[op] : GL_KEEP;
}

static GLenum address_mode(uint32_t m)
{
    switch (m) {
    case 2: return GL_MIRRORED_REPEAT;
    case 3: case 4: case 5: return GL_CLAMP_TO_EDGE;
    default: return GL_REPEAT;
    }
}

static void set_sampler(struct gtex *t, const uint32_t *ss)
{
    // D3DSAMP_*: 1 ADDRESSU, 2 ADDRESSV, 5 MAGFILTER, 6 MINFILTER, 7 MIPFILTER (0 none, 1 point, 2 linear)
    GLenum target = t->target;
    int pot = !(t->w & (t->w - 1)) && !(t->h & (t->h - 1));
    GLenum wrap_s = address_mode(ss[1]), wrap_t = address_mode(ss[2]);
    if (!pot) wrap_s = wrap_t = GL_CLAMP_TO_EDGE;  // GLES 2 NPOT rule
    int mag_lin = ss[5] != 1, min_lin = ss[6] != 1;
    GLenum minf;
    // GLES 2 has no GL_TEXTURE_MAX_LEVEL: a mip filter needs the chain down to 1x1.
    uint32_t big = (t->w > t->h ? t->w : t->h) >> t->skip;
    int full = 1;
    while (big > 1) big >>= 1, full++;
    if (t->levels - t->skip >= full && full > 1 && ss[7] && pot && !t->mipless)
        minf = ss[7] == 1 ? (min_lin ? GL_LINEAR_MIPMAP_NEAREST : GL_NEAREST_MIPMAP_NEAREST)
                          : (min_lin ? GL_LINEAR_MIPMAP_LINEAR : GL_NEAREST_MIPMAP_LINEAR);
    else
        minf = min_lin ? GL_LINEAR : GL_NEAREST;
    glTexParameteri(target, GL_TEXTURE_WRAP_S, (GLint)wrap_s);
    glTexParameteri(target, GL_TEXTURE_WRAP_T, (GLint)wrap_t);
    glTexParameteri(target, GL_TEXTURE_MIN_FILTER, (GLint)minf);
    glTexParameteri(target, GL_TEXTURE_MAG_FILTER, mag_lin ? GL_LINEAR : GL_NEAREST);
}

static void apply_state(struct d3d_state *s)
{
    const uint32_t *rs = s->rs;
    if (rs[27]) {
        uint32_t src = rs[19], dst = rs[20];
        if (src == 12) src = 5, dst = 6;
        if (src == 13) src = 6, dst = 5;
        glEnable(GL_BLEND);
        if (rs[206])
            glBlendFuncSeparate(blend_factor(src), blend_factor(dst), blend_factor(rs[207]), blend_factor(rs[208])),
                glBlendEquationSeparate(blend_eq(rs[171]), blend_eq(rs[209]));
        else
            glBlendFunc(blend_factor(src), blend_factor(dst)), glBlendEquation(blend_eq(rs[171]));
#ifdef GL_CONSTANT_COLOR
        uint32_t bf = rs[193];
        glBlendColor((bf >> 16 & 255) / 255.0f, (bf >> 8 & 255) / 255.0f, (bf & 255) / 255.0f, (bf >> 24) / 255.0f);
#endif
    } else {
        glDisable(GL_BLEND);
    }
    uint32_t wm = rs[168];
    glColorMask(wm & 1, (wm >> 1) & 1, (wm >> 2) & 1, (wm >> 3) & 1);
    int has_depth = s->depth_stencil != NULL;
    if (has_depth && rs[7]) {
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(compare(rs[23]));
    } else {
        glDisable(GL_DEPTH_TEST);
    }
    glDepthMask(has_depth && rs[14] ? GL_TRUE : GL_FALSE);
    if (has_depth && rs[52]) {
        glEnable(GL_STENCIL_TEST);
        glStencilFunc(compare(rs[56]), (GLint)(rs[57] & 0xFF), rs[58] & 0xFF);
        glStencilOp(stencil_op(rs[53]), stencil_op(rs[54]), stencil_op(rs[55]));
        glStencilMask(rs[59] & 0xFF);
    } else {
        glDisable(GL_STENCIL_TEST);
    }
    if (rs[22] == 2) glEnable(GL_CULL_FACE), glCullFace(GL_FRONT);
    else if (rs[22] == 3) glEnable(GL_CULL_FACE), glCullFace(GL_BACK);
    else glDisable(GL_CULL_FACE);
    glFrontFace(GL_CCW);
    float bias = u2f(rs[195]), slope = u2f(rs[175]);
    if (bias != 0 || slope != 0) {
        glEnable(GL_POLYGON_OFFSET_FILL);
        glPolygonOffset(slope, bias * 16777215.0f);
    } else {
        glDisable(GL_POLYGON_OFFSET_FILL);
    }
    if (rs[174]) {  // SCISSORTESTENABLE
        glEnable(GL_SCISSOR_TEST);
        int32_t *r = (int32_t *)s->scissor;
        glScissor(r[0], r[1], r[2] - r[0], r[3] - r[1]);
    } else {
        glDisable(GL_SCISSOR_TEST);
    }
    glViewport((GLint)s->viewport[0], (GLint)s->viewport[1], (GLsizei)s->viewport[2], (GLsizei)s->viewport[3]);
    glDepthRangef(u2f(s->viewport[4]), u2f(s->viewport[5]));
}

// --- draws ---------------------------------------------------------------------------------

void d3d_mat_mul(const float *a, const float *b, float *out)
{
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) {
            float t = 0;
            for (int k = 0; k < 4; k++) t += a[4 * i + k] * b[4 * k + j];
            out[4 * i + j] = t;
        }
}

// Shader text for the bound vertex/pixel shaders (or the fixed-function ones), cached
// per shader object and variant in the program key.
struct shader_cache { uint64_t serial; struct d3d_shader_variant v; struct shader_src src; struct shader_cache *next; };
static struct shader_cache *shader_texts[PROG_BUCKETS];

const struct shader_src *d3d_shader_text(uint64_t serial, const struct d3d_shader_variant *v, const uint32_t *code,
                                            const struct d3d_ff_ps *ffp, const struct d3d_ff_vs *ffv, int pixel)
{
    uint32_t h = (uint32_t)(serial * 2654435761u) % PROG_BUCKETS;
    for (struct shader_cache *c = shader_texts[h]; c; c = c->next)
        if (c->serial == serial && !memcmp(&c->v, v, sizeof *v)) return &c->src;
    struct shader_cache *c = calloc(1, sizeof *c);
    c->serial = serial, c->v = *v;
    char err[256] = "";
    if (code) {
        c->src.text = d3d_shader_glsl(code, v, err, sizeof err);
        d3d_shader_parse(code, &c->src.info, err, sizeof err);
        c->src.relative = uses_relative(code);
    } else if (pixel) {
        c->src.text = d3d_ff_ps_glsl(ffp, v, err, sizeof err);
        c->src.info.pixel = 1;
    } else {
        c->src.text = d3d_ff_vs_glsl(ffv, err, sizeof err);
    }
    if (!c->src.text) plat_log("[gl] shader %llu not translated: %s", (unsigned long long)serial, err);
    c->next = shader_texts[h];
    shader_texts[h] = c;
    return &c->src;
}

static int tex_kind_of(struct obj *t)
{
    return t && t->type == OBJ_CUBETEXTURE ? D3D_TEX_CUBE : D3D_TEX_2D;
}

// Everything for a draw but the vertex pointers: program, constants, textures, state.
// Returns the program (NULL: skip the draw) and the elements matched to its inputs.
static unsigned long frames;
static FILE *dump_file;
static void dump_draw(struct d3d_state *s, const char *ps_text, const char *vs_text);

// The parsed form of a shader, kept by its serial (never reused): a draw needs both.
const struct d3d_shader_info *d3d_shader_info_of(int ps, uint64_t serial, const uint32_t *code)
{
    static struct { uint64_t serial; struct d3d_shader_info *info; } caches[2][512];
    unsigned h = serial & 511;
    __typeof__(caches[0][0]) *cache = caches[ps];
    if (cache[h].info && cache[h].serial == serial) return cache[h].info;
    char err[128];
    struct d3d_shader_info *n = cache[h].info ? cache[h].info : malloc(sizeof *n);
    if (!n) return NULL;
    cache[h].info = n, cache[h].serial = serial;
    if (d3d_shader_parse(code, n, err, sizeof err)) {
        free(n), cache[h].info = NULL;
        return NULL;
    }
    return n;
}

static struct prog *setup_draw(struct d3d_state *s, struct element *el, int nel, int match[16], uint16_t *bgra_out)
{
    struct d3d_shader_info vinfo, pinfo;  // the fixed function ones
    const struct d3d_shader_info *vsi = &vinfo, *psi = &pinfo;
    const uint32_t *vcode = s->vs ? bl_g2h(s->vs->mem) : NULL, *pcode = s->ps ? bl_g2h(s->ps->mem) : NULL;
    struct d3d_ff_vs fv;
    struct d3d_ff_ps fp;
    memset(&fv, 0, sizeof fv);
    memset(&fp, 0, sizeof fp);
    if (vcode) {
        if (!(vsi = d3d_shader_info_of(0, s->vs->serial, vcode))) return NULL;
    } else {
        memset(&vinfo, 0, sizeof vinfo);
        for (int j = 0; j < nel; j++) {
            if (el[j].usage == 9 && el[j].index == 0) fv.positiont = 1;
            if (el[j].usage == 10 && el[j].index < 2) fv.color[el[j].index] = 1;
            if (el[j].usage == 5 && el[j].index < 8) fv.tex_mask |= (uint8_t)(1u << el[j].index);
        }
        vinfo.input_mask = 1, vinfo.input_usage[0] = fv.positiont ? 9 : 0;
        for (int c = 0; c < 2; c++)
            if (fv.color[c]) vinfo.input_mask |= 2u << c, vinfo.input_usage[1 + c] = 10, vinfo.input_index[1 + c] = (uint8_t)c;
        for (int n = 0; n < 8; n++)
            if (fv.tex_mask & (1u << n))
                vinfo.input_mask |= 8u << n, vinfo.input_usage[3 + n] = 5, vinfo.input_index[3 + n] = (uint8_t)n;
    }
    if (pcode) {
        if (!(psi = d3d_shader_info_of(1, s->ps->serial, pcode))) return NULL;
    } else {
        memset(&pinfo, 0, sizeof pinfo);
        for (int i = 0; i < 8; i++) {
            const uint32_t *t = s->tss[i];
            fp.colorop[i] = (uint8_t)t[1];
            if (fp.colorop[i] <= 1) break;
            fp.colorarg[i][0] = (uint8_t)t[26], fp.colorarg[i][1] = (uint8_t)t[2], fp.colorarg[i][2] = (uint8_t)t[3];
            fp.alphaop[i] = (uint8_t)t[4];
            fp.alphaarg[i][0] = (uint8_t)t[27], fp.alphaarg[i][1] = (uint8_t)t[5], fp.alphaarg[i][2] = (uint8_t)t[6];
            fp.resultarg[i] = (uint8_t)t[28], fp.texcoord[i] = (uint8_t)(t[11] & 7);
        }
        fp.specular = s->rs[29] != 0;
        pinfo.pixel = 1, pinfo.major = 1;
        pinfo.sampler_mask = d3d_ff_ps_samplers(&fp);
    }
    struct prog_key k;
    memset(&k, 0, sizeof k);
    k.vs = vcode ? s->vs->serial : (1ull << 63) | (uint64_t)d3d_ff_vs_index(&fv);
    k.ps = pcode ? s->ps->serial : (1ull << 63) | (uint64_t)d3d_ff_ps_index(&fp);
    for (int i = 0; i < 16; i++) {
        match[i] = -1;
        if (!(vsi->input_mask & (1u << i))) continue;
        for (int j = 0; j < nel; j++)
            if (el[j].usage == vsi->input_usage[i] && el[j].index == vsi->input_index[i]) match[i] = j;
        if (match[i] >= 0 && el[match[i]].type == 4) k.bgra |= (uint16_t)(1u << i);
    }
    for (uint32_t i = 0; i < 16; i++) {
        if (!(psi->sampler_mask & (1u << i))) continue;
        k.tex_kind[i] = (uint8_t)(psi->sampler_type[i] ? psi->sampler_type[i] : tex_kind_of(s->texture[i]));
        if (s->texture[i] && (s->texture[i]->format == 60 || s->texture[i]->format == 63)) k.signed_tex[i] = 1;
        if (psi->major == 1 && i < 8 && (s->tss[i][24] & 256)) k.projected[i] = (uint8_t)((s->tss[i][24] & 255) == 3 ? 3 : 4);
    }
    struct d3d_shader_variant vv, pv;
    memset(&vv, 0, sizeof vv);
    memset(&pv, 0, sizeof pv);
    memcpy(pv.tex_kind, k.tex_kind, sizeof pv.tex_kind);
    memcpy(pv.projected, k.projected, sizeof pv.projected);
    memcpy(pv.signed_tex, k.signed_tex, sizeof pv.signed_tex);
    vv.input_kind[0] = (uint8_t)(k.bgra & 0xff), vv.input_kind[1] = (uint8_t)(k.bgra >> 8);  // keys the swizzled text
    const struct shader_src *vsrc = d3d_shader_text(k.vs, &vv, vcode, NULL, &fv, 0);
    const struct shader_src *psrc = d3d_shader_text(k.ps, &pv, pcode, &fp, NULL, 1);
    if (!vsrc->text || !psrc->text) return NULL;
    if (dump_file) dump_draw(s, psrc->text, vsrc->text);
    struct shader_src vsw = *vsrc;
    uint32_t h = key_hash(&k) % PROG_BUCKETS;
    struct prog *p = NULL;
    for (p = progs[h]; p && memcmp(&p->key, &k, sizeof k); p = p->next) {}
    if (!p) {
        vsw.text = d3d_swizzle_colors(strdup(vsrc->text), k.bgra);
        p = program(&k, &vsw, psrc);
        free(vsw.text);
    }
    if (!p->id) return NULL;
    *bgra_out = k.bgra;
    glUseProgram(p->id);

    // Vertex constants: the game's, its shader's own on top; fixed-function: the matrix.
    static float vc[256][4];
    memcpy(vc, s->vs_f, sizeof(float) * 4 * (size_t)p->vs_consts);
    for (int i = 0; i < vsi->ndefs; i++)
        if (vsi->defs[i].reg < 256) memcpy(vc[vsi->defs[i].reg], vsi->defs[i].value, 16);
    if (!vcode) {
        if (fv.positiont) {
            vc[0][0] = (float)s->viewport[0], vc[0][1] = (float)s->viewport[1];
            vc[0][2] = s->viewport[2] ? 1.0f / s->viewport[2] : 0, vc[0][3] = s->viewport[3] ? 1.0f / s->viewport[3] : 0;
        } else {
            float m[16], t[16];
            d3d_mat_mul((const float *)s->transform[24], (const float *)s->transform[2], t);
            d3d_mat_mul(t, (const float *)s->transform[3], m);
            for (int j = 0; j < 4; j++)
                for (int i = 0; i < 4; i++) vc[j][i] = m[4 * i + j];
        }
    }
    if (p->c >= 0) glUniform4fv(p->c, p->vs_consts, &vc[0][0]);
    if (p->ci >= 0) {
        int32_t vi[16][4];
        memcpy(vi, s->vs_i, sizeof vi);
        for (int i = 0; i < vsi->ndefis; i++)
            if (vsi->defis[i].reg < 16) memcpy(vi[vsi->defis[i].reg], vsi->defis[i].value, 16);
        glUniform4iv(p->ci, 16, &vi[0][0]);
    }
    if (p->cb >= 0) {
        GLint vb[16];
        for (int i = 0; i < 16; i++) vb[i] = s->vs_b[i] != 0;
        for (int i = 0; i < vsi->ndefbs; i++)
            if (vsi->defbs[i].reg < 16) vb[vsi->defbs[i].reg] = vsi->defbs[i].value != 0;
        glUniform1iv(p->cb, 16, vb);
    }
    if (p->vp >= 0) {
        float hx = s->viewport[2] ? 1.0f / s->viewport[2] : 0, hy = s->viewport[3] ? 1.0f / s->viewport[3] : 0;
        glUniform4f(p->vp, hx, hy, -1.0f, 0.0f);
    }

    // Pixel constants.
    static float pc[224][4];
    memcpy(pc, s->ps_f, sizeof(float) * 4 * (size_t)p->ps_consts);
    for (int i = 0; i < psi->ndefs; i++)
        if (psi->defs[i].reg < 224) memcpy(pc[psi->defs[i].reg], psi->defs[i].value, 16);
    if (!pcode) {
        uint32_t f = s->rs[60];
        pc[0][0] = (f >> 16 & 255) / 255.0f, pc[0][1] = (f >> 8 & 255) / 255.0f;
        pc[0][2] = (f & 255) / 255.0f, pc[0][3] = (f >> 24) / 255.0f;
    }
    if (p->pc >= 0) glUniform4fv(p->pc, p->ps_consts, &pc[0][0]);
    if (p->pci >= 0) {
        int32_t pi[16][4];
        memcpy(pi, s->ps_i, sizeof pi);
        for (int i = 0; i < psi->ndefis; i++)
            if (psi->defis[i].reg < 16) memcpy(pi[psi->defis[i].reg], psi->defis[i].value, 16);
        glUniform4iv(p->pci, 16, &pi[0][0]);
    }
    if (p->pcb >= 0) {
        GLint pb[16];
        for (int i = 0; i < 16; i++) pb[i] = s->ps_b[i] != 0;
        glUniform1iv(p->pcb, 16, pb);
    }
    if (p->bump >= 0 || p->bumpl >= 0) {
        float be[8][4], bl[8][4];
        for (int i = 0; i < 8; i++) {
            for (int j = 0; j < 4; j++) be[i][j] = u2f(s->tss[i][7 + j]);
            bl[i][0] = u2f(s->tss[i][22]), bl[i][1] = u2f(s->tss[i][23]), bl[i][2] = bl[i][3] = 0;
        }
        if (p->bump >= 0) glUniform4fv(p->bump, 8, &be[0][0]);
        if (p->bumpl >= 0) glUniform4fv(p->bumpl, 8, &bl[0][0]);
    }
    const uint32_t *rs = s->rs;
    if (p->alpha >= 0) glUniform4f(p->alpha, (rs[24] & 255) / 255.0f, (float)(rs[15] ? rs[25] : 8), 0, 0);
    if (p->fog >= 0) {
        if (rs[28]) {
            uint32_t c = rs[34], table = rs[35];
            glUniform4f(p->fogc, (c >> 16 & 255) / 255.0f, (c >> 8 & 255) / 255.0f, (c & 255) / 255.0f, 1);
            float mode = table == 3 ? 2 : table == 1 ? 3 : table == 2 ? 4 : 1;
            glUniform4f(p->fog, u2f(rs[36]), u2f(rs[37]), u2f(rs[38]), mode);
        } else {
            glUniform4f(p->fog, 0, 1, 0, 0);
        }
    }

    // Textures.
    for (int i = 0; i < 16; i++) {
        if (!(p->ps_samplers & (1u << i))) continue;
        glActiveTexture(GL_TEXTURE0 + (GLenum)i);
        struct obj *t = s->texture[i];
        if (!t || (t->type != OBJ_TEXTURE && t->type != OBJ_CUBETEXTURE && t->type != OBJ_VOLUMETEXTURE)) {
            static GLuint white[2];
            int cube = k.tex_kind[i] == D3D_TEX_CUBE;
            if (!white[cube]) {
                static const uint8_t px[4] = { 255, 255, 255, 255 };
                glGenTextures(1, &white[cube]);
                glBindTexture(cube ? GL_TEXTURE_CUBE_MAP : GL_TEXTURE_2D, white[cube]);
                for (int f = 0; f < (cube ? 6 : 1); f++)
                    glTexImage2D(cube ? (GLenum)(GL_TEXTURE_CUBE_MAP_POSITIVE_X + f) : GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0,
                                 GL_RGBA, GL_UNSIGNED_BYTE, px);
                glTexParameteri(cube ? GL_TEXTURE_CUBE_MAP : GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            }
            glBindTexture(cube ? GL_TEXTURE_CUBE_MAP : GL_TEXTURE_2D, white[cube]);
            continue;
        }
        struct gtex *g = texture_ready(t);
        set_sampler(g, s->ss[i]);
    }
    glActiveTexture(GL_TEXTURE0);
    apply_state(s);
    check_gl("setup_draw");
    return p;
}

static GLenum prim_mode(uint32_t type, uint32_t count, uint32_t *verts)
{
    switch (type) {
    case 1: *verts = count; return GL_POINTS;
    case 2: *verts = count * 2; return GL_LINES;
    case 3: *verts = count + 1; return GL_LINE_STRIP;
    case 5: *verts = count + 2; return GL_TRIANGLE_STRIP;
    case 6: *verts = count + 2; return GL_TRIANGLE_FAN;
    default: *verts = count * 3; return GL_TRIANGLES;
    }
}

struct gbuf { GLuint id; };
static GLuint buffer_id(struct obj *b) { return b && b->gpu ? ((struct gbuf *)b->gpu)->id : 0; }

static int enabled_attribs;

// Points attribute i at guest memory (stream base + offset); -1 element: a zero constant.
static void set_attribs(struct element *el, int match[16], const uint8_t *const base[16], const uint32_t stride[16],
                        const GLuint vbo[16])
{
    int want = 0;
    GLuint bound = (GLuint)-1;
    for (int i = 0; i < 16; i++) {
        if (match[i] < 0) continue;
        struct element *e = &el[match[i]];
        GLint size;
        GLenum type;
        GLboolean norm;
        if (!attrib_format(e->type, &size, &type, &norm) || (!base[e->stream] && !vbo[e->stream])) continue;
        if (bound != vbo[e->stream]) glBindBuffer(GL_ARRAY_BUFFER, bound = vbo[e->stream]);
        glVertexAttribPointer((GLuint)i, size, type, norm, (GLsizei)stride[e->stream], base[e->stream] + e->offset);
        want |= 1 << i;
    }
    for (int i = 0; i < 16; i++) {
        int on = (want >> i) & 1, was = (enabled_attribs >> i) & 1;
        if (on && !was) glEnableVertexAttribArray((GLuint)i);
        if (!on && was) glDisableVertexAttribArray((GLuint)i);
        if (!on) glVertexAttrib4f((GLuint)i, 0, 0, 0, 0);
    }
    enabled_attribs = want;
}

static void begin_target(struct d3d_state *s)
{
    bind_targets(s->render_target[0], s->depth_stencil);
}

static unsigned long draws_this_frame, draw_calls, skip_no_rt, skip_no_prog, calls_this_frame;

// BL_DRAW_SKIP=a-b (debugging): leaves out this frame's draw calls a..b.
static int skip_draw(void)
{
    static long a = -2, b;
    if (a == -2) {
        const char *e = getenv("BL_DRAW_SKIP");
        a = -1;
        if (e) a = atol(e), b = strchr(e, '-') ? atol(strchr(e, '-') + 1) : a;
    }
    long n = (long)calls_this_frame++;
    return a >= 0 && n >= a && n <= b;
}

static uint64_t draw_us, swap_us;  // time in our draw calls / in the buffer swap, for the stats

static void draw_impl(struct d3d_state *s, uint32_t type, int32_t base_vertex, uint32_t min_index, uint32_t nverts,
                      uint32_t start, uint32_t count, int indexed, uint32_t unused0, uint32_t unused1);

void gl_render_draw(struct d3d_state *s, uint32_t type, int32_t base_vertex, uint32_t min_index, uint32_t nverts,
                     uint32_t start, uint32_t count, int indexed, uint32_t unused0, uint32_t unused1)
{
    uint64_t t0 = plat_us();
    draw_impl(s, type, base_vertex, min_index, nverts, start, count, indexed, unused0, unused1);
    draw_us += plat_us() - t0;
}

static void draw_impl(struct d3d_state *s, uint32_t type, int32_t base_vertex, uint32_t min_index, uint32_t nverts,
                      uint32_t start, uint32_t count, int indexed, uint32_t unused0, uint32_t unused1)
{
    (void)unused0, (void)unused1;
    draw_calls++;
    if (skip_draw() || !gl_ready || !count) return;
    if (!s->render_target[0]) { skip_no_rt++; return; }
    begin_target(s);
    struct element el[64];
    int nel = d3d_vertex_elements(s, el, 64), match[16];
    uint16_t bgra;
    struct prog *p = setup_draw(s, el, nel, match, &bgra);
    if (!p) { skip_no_prog++; return; }
    const uint8_t *base[16] = { 0 };
    uint32_t stride[16] = { 0 };
    GLuint vbo[16] = { 0 };
    for (int i = 0; i < 16; i++) {
        struct obj *b = s->stream[i];
        if (!b) continue;
        stride[i] = s->stream_stride[i];
        intptr_t off = (intptr_t)s->stream_offset[i] + (intptr_t)((int64_t)base_vertex * stride[i]);
        if (d3d_draw_data) {  // queued: its vertices were copied, or are the GPU's
            if (d3d_draw_data->stream[i]) base[i] = d3d_draw_data->stream[i];
            else if ((vbo[i] = buffer_id(b))) base[i] = (const uint8_t *)off;
        } else if (!b->mem && (vbo[i] = buffer_id(b))) base[i] = (const uint8_t *)off;  // offset into the GL buffer
        else if (b->mem) base[i] = (const uint8_t *)bl_g2h(b->mem) + off;
    }
    uint32_t verts;
    GLenum mode = prim_mode(type, count, &verts);
    if (indexed) {
        struct obj *ib = s->indices;
        if (!ib) return;
        int wide = ib->format == 102;
        const uint8_t *idx = d3d_draw_data ? d3d_draw_data->indices
                             : ib->mem ? (const uint8_t *)bl_g2h(ib->mem) + start * (wide ? 4u : 2u) : NULL;
        GLuint ibo = idx ? 0 : buffer_id(ib);
        if (!idx && !ibo) return;
        // Client-memory vertices with client indices: a GL client-array draw copies every
        // vertex from 0 up to the highest index, and the UI writes quads further and further
        // into one big dynamic buffer -- each draw copied the whole buffer so far. Rebase to
        // the range the draw uses (D3D's MinIndex/NumVertices) with indices shifted to match.
        int client = 0;
        for (int i = 0; i < 16; i++) client |= base[i] && !vbo[i];
        static uint16_t *idx16;
        static uint32_t *idx32;
        static uint32_t idx_cap;
        if (idx && client && min_index && nverts) {
            if (verts > idx_cap) {
                idx_cap = verts + 1024;
                idx16 = realloc(idx16, idx_cap * 2);
                idx32 = realloc(idx32, idx_cap * 4);
            }
            for (int i = 0; i < 16; i++)
                if (base[i] && !vbo[i]) base[i] += (size_t)min_index * stride[i];
            if (wide) {
                const uint32_t *from = (const uint32_t *)idx;
                for (uint32_t k = 0; k < verts; k++) idx32[k] = from[k] - min_index;
                idx = (const uint8_t *)idx32;
            } else {
                const uint16_t *from = (const uint16_t *)idx;
                for (uint32_t k = 0; k < verts; k++) idx16[k] = (uint16_t)(from[k] - min_index);
                idx = (const uint8_t *)idx16;
            }
        }
        set_attribs(el, match, base, stride, vbo);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, idx ? 0 : ibo);
        glDrawElements(mode, (GLsizei)verts, wide ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT,
                       idx ? (const void *)idx : (const void *)(uintptr_t)(start * (wide ? 4u : 2u)));
        if (!idx && ibo) glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    } else {
        set_attribs(el, match, base, stride, vbo);
        glDrawArrays(mode, 0, (GLsizei)verts);
    }
    draws_this_frame++;
    check_gl("draw");
}

static void draw_up_impl(struct d3d_state *s, uint32_t type, uint32_t min_index, uint32_t nverts, uint32_t count,
                         uint32_t indices, uint32_t index_format, uint32_t data, uint32_t stride);

void gl_render_draw_up(struct d3d_state *s, uint32_t type, uint32_t min_index, uint32_t nverts, uint32_t count,
                        uint32_t indices, uint32_t index_format, uint32_t data, uint32_t stride)
{
    uint64_t t0 = plat_us();
    draw_up_impl(s, type, min_index, nverts, count, indices, index_format, data, stride);
    draw_us += plat_us() - t0;
}

static void draw_up_impl(struct d3d_state *s, uint32_t type, uint32_t min_index, uint32_t nverts, uint32_t count,
                         uint32_t indices, uint32_t index_format, uint32_t data, uint32_t stride)
{
    (void)min_index, (void)nverts;
    draw_calls++;
    if (skip_draw() || !gl_ready || !count) return;
    if (!s->render_target[0]) { skip_no_rt++; return; }
    begin_target(s);
    struct element el[64];
    int nel = d3d_vertex_elements(s, el, 64), match[16];
    uint16_t bgra;
    struct prog *p = setup_draw(s, el, nel, match, &bgra);
    if (!p) { skip_no_prog++; return; }
    const uint8_t *base[16] = { bl_g2h(data) };
    uint32_t strides[16] = { stride };
    static const GLuint none[16];
    set_attribs(el, match, base, strides, none);
    uint32_t verts;
    GLenum mode = prim_mode(type, count, &verts);
    if (indices) {
        int wide = index_format == 102;
        glDrawElements(mode, (GLsizei)verts, wide ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT, bl_g2h(indices));
    } else {
        glDrawArrays(mode, 0, (GLsizei)verts);
    }
    draws_this_frame++;
    check_gl("draw_up");
}

void gl_render_clear(struct d3d_state *s, uint32_t count, uint32_t rects, uint32_t flags, uint32_t color, float z,
                      uint32_t stencil)
{
    if (!gl_ready || !s->render_target[0]) return;
    begin_target(s);
    GLbitfield mask = 0;
    if (flags & 1) {  // TARGET
        mask |= GL_COLOR_BUFFER_BIT;
        glColorMask(1, 1, 1, 1);
        glClearColor((color >> 16 & 255) / 255.0f, (color >> 8 & 255) / 255.0f, (color & 255) / 255.0f, (color >> 24) / 255.0f);
    }
    if ((flags & 2) && s->depth_stencil) mask |= GL_DEPTH_BUFFER_BIT, glDepthMask(GL_TRUE), glClearDepthf(z);
    if ((flags & 4) && s->depth_stencil) mask |= GL_STENCIL_BUFFER_BIT, glStencilMask(0xFF), glClearStencil((GLint)stencil);
    if (!mask) return;
    glEnable(GL_SCISSOR_TEST);
    int32_t vx = (int32_t)s->viewport[0], vy = (int32_t)s->viewport[1];
    int32_t vw = (int32_t)s->viewport[2], vh = (int32_t)s->viewport[3];
    if (!count || !rects) {
        glScissor(vx, vy, vw, vh);
        glClear(mask);
    } else {
        for (uint32_t i = 0; i < count; i++) {
            const int32_t *r = bl_g2h(rects + 16 * i);
            int32_t x0 = r[0] > vx ? r[0] : vx, y0 = r[1] > vy ? r[1] : vy;
            int32_t x1 = r[2] < vx + vw ? r[2] : vx + vw, y1 = r[3] < vy + vh ? r[3] : vy + vh;
            if (x1 <= x0 || y1 <= y0) continue;
            glScissor(x0, y0, x1 - x0, y1 - y0);
            glClear(mask);
        }
    }
    glDisable(GL_SCISSOR_TEST);
    check_gl("clear");
}

// --- blits -----------------------------------------------------------------------------------

static GLuint blit_prog;
static GLint blit_tex;

static void blit_init(void)
{
    if (blit_prog) return;
    static const char *vs =
        "attribute vec4 a0;\nvarying vec2 uv;\n"
        "void main() { gl_Position = vec4(a0.xy, 0.0, 1.0); uv = a0.zw; }\n";
    static const char *fs =
        "precision mediump float;\nvarying vec2 uv;\nuniform sampler2D tex;\n"
        "void main() { gl_FragColor = texture2D(tex, uv); }\n";
    GLuint v = compile(GL_VERTEX_SHADER, vs, "blit vertex"), f = compile(GL_FRAGMENT_SHADER, fs, "blit pixel");
    blit_prog = glCreateProgram();
    glAttachShader(blit_prog, v);
    glAttachShader(blit_prog, f);
    glBindAttribLocation(blit_prog, 0, "a0");
    glLinkProgram(blit_prog);
    blit_tex = glGetUniformLocation(blit_prog, "tex");
}

// Draws texture `tex` (u0..u1, v0..v1) over the NDC rectangle x0..x1, y0..y1 of what is bound.
static void blit(GLuint tex, float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, int linear)
{
    blit_init();
    glUseProgram(blit_prog);
    glUniform1i(blit_tex, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, linear ? GL_LINEAR : GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, linear ? GL_LINEAR : GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    const float q[16] = { x0, y0, u0, v0, x1, y0, u1, v0, x0, y1, u0, v1, x1, y1, u1, v1 };
    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_POLYGON_OFFSET_FILL);
    glColorMask(1, 1, 1, 1);
    for (int i = 1; i < 16; i++)
        if (enabled_attribs & (1 << i)) glDisableVertexAttribArray((GLuint)i);
    enabled_attribs &= 1;
    if (!(enabled_attribs & 1)) glEnableVertexAttribArray(0), enabled_attribs |= 1;
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 16, q);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

// A surface's GL texture to read from: a render target's own, else uploaded from guest memory.
static GLuint readable_texture(struct obj *surf)
{
    struct obj *owner = tex_owner(surf);
    struct gtex *t = gtex_of(owner);
    if (t->rt || (owner == surf && t->tex)) return texture_ready(owner == surf ? surf : owner), t->tex;
    if (owner != surf) return texture_ready(owner)->tex;
    // A plain surface (offscreen plain or a texture level outside a texture): upload it.
    if (!t->tex) glGenTextures(1, &t->tex), t->target = GL_TEXTURE_2D, t->levels = 1;
    t->w = surf->width, t->h = surf->height;
    glBindTexture(GL_TEXTURE_2D, t->tex);
    if (surf->dirty || !t->uploaded) upload_level(GL_TEXTURE_2D, 0, surf, gl_format(surf->format)), t->uploaded = 1;
    return t->tex;
}

void gl_render_stretch(struct obj *src, uint32_t src_rect, struct obj *dst, uint32_t dst_rect, uint32_t filter)
{
    if (!gl_ready || !src || !dst || is_depth_format(src->format)) return;
    GLuint tex = readable_texture(src);
    int32_t sr[4] = { 0, 0, (int32_t)src->width, (int32_t)src->height }, dr[4] = { 0, 0, (int32_t)dst->width, (int32_t)dst->height };
    if (src_rect) memcpy(sr, bl_g2h(src_rect), 16);
    if (dst_rect) memcpy(dr, bl_g2h(dst_rect), 16);
    bind_targets(dst, NULL);
    glViewport(0, 0, (GLsizei)dst->width, (GLsizei)dst->height);
    float w = (float)dst->width, h = (float)dst->height, sw = (float)src->width, sh = (float)src->height;
    // Rows match D3D9's on both sides (row 0 the top), so NDC y grows with the row.
    blit(tex, 2 * dr[0] / w - 1, 2 * dr[1] / h - 1, 2 * dr[2] / w - 1, 2 * dr[3] / h - 1, sr[0] / sw, sr[1] / sh,
         sr[2] / sw, sr[3] / sh, filter != 1);
    check_gl("stretch");
}

void gl_render_color_fill(struct obj *surf, uint32_t rect, uint32_t color)
{
    if (!gl_ready || !surf) return;
    bind_targets(surf, NULL);
    int32_t r[4] = { 0, 0, (int32_t)surf->width, (int32_t)surf->height };
    if (rect) memcpy(r, bl_g2h(rect), 16);
    glEnable(GL_SCISSOR_TEST);
    glScissor(r[0], r[1], r[2] - r[0], r[3] - r[1]);
    glColorMask(1, 1, 1, 1);
    glClearColor((color >> 16 & 255) / 255.0f, (color >> 8 & 255) / 255.0f, (color & 255) / 255.0f, (color >> 24) / 255.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glDisable(GL_SCISSOR_TEST);
}

void gl_render_read_back(struct obj *rt)
{
    if (!gl_ready || !rt || !rt->mem) return;
    bind_targets(rt, NULL);
    uint8_t *tmp = malloc((size_t)rt->width * rt->height * 4);
    glReadPixels(0, 0, (GLsizei)rt->width, (GLsizei)rt->height, GL_RGBA, GL_UNSIGNED_BYTE, tmp);
    uint8_t *dst = bl_g2h(rt->mem);
    for (uint32_t y = 0; y < rt->height; y++)
        for (uint32_t x = 0; x < rt->width; x++) {
            const uint8_t *p = tmp + (y * rt->width + x) * 4;
            uint8_t *q = dst + y * rt->pitch + x * 4;
            q[0] = p[2], q[1] = p[1], q[2] = p[0], q[3] = p[3];
        }
    free(tmp);
}

// --- frame -------------------------------------------------------------------------------------

static void to_screen(GLuint tex, uint32_t w, uint32_t h, int flip)
{
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, (GLsizei)screen_w, (GLsizei)screen_h);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    // Fit, keeping the aspect ratio.
    float sx = (float)screen_w / w, sy = (float)screen_h / h, sc = sx < sy ? sx : sy;
    float x = w * sc / screen_w, y = h * sc / screen_h;
    // GL's screen row 0 is the bottom: the texture's row 0 (the top) goes at y = +1.
    if (flip) blit(tex, -x, y, x, -y, 0, 0, 1, 1, 1);
    else blit(tex, -x, -y, x, y, 0, 0, 1, 1, 1);
}

// BL_DRAW_DUMP=<frame>: every draw of that frame (shaders, textures, key states) to
// <user dir>/draws.txt, then frame PNGs as usual.
static unsigned long ndump;
static void dump_draw(struct d3d_state *s, const char *ps_text, const char *vs_text)
{
    fprintf(dump_file, "=== draw %lu vs %s ps %s blend %u %u/%u alphatest %u ref %u fog %u srgb %u\n", ndump++,
            s->vs ? "shader" : "ff", s->ps ? "shader" : "ff", s->rs[27], s->rs[19], s->rs[20], s->rs[15], s->rs[24],
            s->rs[28], s->rs[194]);
    for (int i = 0; i < 8; i++) {
        struct obj *t = s->texture[i];
        if (!t) continue;
        struct obj *l0 = t->nsubs ? t->subs[0] : NULL;
        double sum[4] = { 0 };
        uint32_t cnt = 0;
        if (l0 && l0->mem && (t->format == 21 || t->format == 22)) {
            const uint8_t *p = bl_g2h(l0->mem);
            for (uint32_t y = 0; y < l0->height; y += 4)
                for (uint32_t x = 0; x < l0->width; x += 4, cnt++)
                    for (int c = 0; c < 4; c++) sum[c] += p[y * l0->pitch + 4 * x + c];
        }
        fprintf(dump_file, "  tex%d %ux%u fmt %u levels %u type %d mem %s mean bgra %.1f %.1f %.1f %.1f\n", i, t->width, t->height,
                t->format, t->levels, t->type, l0 && l0->mem ? "yes" : "no", cnt ? sum[0] / cnt : -1, cnt ? sum[1] / cnt : -1,
                cnt ? sum[2] / cnt : -1, cnt ? sum[3] / cnt : -1);
    }
    for (int i = 0; i < 8; i++)
        fprintf(dump_file, "  pc%d %.3f %.3f %.3f %.3f\n", i, u2f(((uint32_t *)s->ps_f)[4 * i]), u2f(((uint32_t *)s->ps_f)[4 * i + 1]),
                u2f(((uint32_t *)s->ps_f)[4 * i + 2]), u2f(((uint32_t *)s->ps_f)[4 * i + 3]));
    fprintf(dump_file, "--- ps\n%s--- vs (head)\n%.600s\n", ps_text, vs_text);
}

void gl_render_present(struct d3d_state *s)
{
    if (!gl_ready) return;
    frames++;
    extern volatile uint32_t bl_frame_no;
    bl_frame_no++;
    static long want = -2;
    if (want == -2) want = getenv("BL_DRAW_DUMP") ? atol(getenv("BL_DRAW_DUMP")) : -1;
    if (dump_file) fclose(dump_file), dump_file = NULL, plat_log("[gl] draws dumped");
    if (want >= 0 && frames == (unsigned long)want) {
        char p[1024];
        snprintf(p, sizeof p, "%s/draws.txt", plat_user_dir());
        dump_file = fopen(p, "w");
    }
    struct obj *bb = s->back_buffer;
    if (bb) {
        GLenum target;
        GLuint tex = target_texture(bb, &target);
        to_screen(tex, bb->width, bb->height, 1);
    }
    uint64_t sw0 = plat_us();
    plat_gl_swap();
    swap_us += plat_us() - sw0;
    void bl_guest_heap_stats(uint32_t *live, uint32_t *peak, uint32_t *bump);
    if (getenv("BL_FRAME_STATS") && frames % 600 == 0) {
        uint32_t live, peak, bump;
        bl_guest_heap_stats(&live, &peak, &bump);
        extern uint64_t d3d_image_bytes, d3d_buffer_bytes;
        void bl_heap_report(void);
        if (getenv("BL_HEAP_BIG") && frames == 3000) bl_heap_report();
        // BL_PEEK=<host addr>,...: 32-bit words logged with the stats (engine globals).
        for (const char *p = getenv("BL_PEEK"); p && *p;) {
            char *end;
            unsigned long a = strtoul(p, &end, 16);
            plat_log("[peek] %08lx = %u", a, *(const uint32_t *)(uintptr_t)a);
            p = *end ? end + 1 : end;
        }
        void bl_heap_arenas_log(void);
        bl_heap_arenas_log();
        plat_log("[heap] frame %lu: live %u MiB (peak %u), carved %u MiB; D3D images %u MiB, buffers %u MiB", frames,
                 live >> 20, peak >> 20, bump >> 20, (uint32_t)(d3d_image_bytes >> 20), (uint32_t)(d3d_buffer_bytes >> 20));
    }
    static uint64_t stat_t0;
    if (getenv("BL_FRAME_STATS") && frames % 60 == 0) {
        uint64_t now = plat_us();
        double ms = stat_t0 ? (now - stat_t0) / 60000.0 : 0;
        stat_t0 = now;
        plat_log("[gl] frame %lu: %.1f ms/frame (%.1f fps), %lu draws; draw %.1f ms, swap %.1f ms, uploads %.1f ms (%lu, %lu KiB /60f)",
                 frames, ms, ms > 0 ? 1000.0 / ms : 0.0, draws_this_frame, draw_us / 60000.0, swap_us / 60000.0,
                 up_us / 60000.0, up_count, up_bytes >> 10);
        up_count = up_bytes = 0, up_us = 0, draw_us = swap_us = 0;
        if (frames % 120 == 0) {
            plat_mem_stats();
            plat_log("[tex] live: DXT %lu tex %u KiB, RGBA %lu tex %u KiB, A8/L8/etc %lu tex %u KiB, RT %lu tex %u KiB",
                     tex_live_n[TS_DXT], (unsigned)(tex_live[TS_DXT] >> 10), tex_live_n[TS_RGBA],
                     (unsigned)(tex_live[TS_RGBA] >> 10), tex_live_n[TS_SMALLFMT], (unsigned)(tex_live[TS_SMALLFMT] >> 10),
                     tex_live_n[TS_RT], (unsigned)(tex_live[TS_RT] >> 10));
            plat_log("[buf] live %lu GL buffers %u KiB (index %u KiB, 32-bit %u KiB); sub-updates since last line %lu, %u KiB",
                     buf_live_n, (unsigned)(buf_live >> 10), (unsigned)(buf_ib >> 10), (unsigned)(buf_ib32 >> 10), buf_sub_n,
                     (unsigned)(buf_sub_bytes >> 10));
            buf_sub_n = 0, buf_sub_bytes = 0;
        }
    }
    draws_this_frame = 0, calls_this_frame = 0;
    if (!d3d_render_threaded) pin_frame(hwnd);
}

// Bink's frames through GDI: straight to the screen.
void gl_render_present_pixels(const void *pixels, uint32_t w, uint32_t h, int bottom_up, const int32_t src_rect[4],
                               const int32_t dst_rect[4])
{
    (void)src_rect, (void)dst_rect;
    if (!gl_ready) return;
    static GLuint tex;
    if (!tex) glGenTextures(1, &tex);
    uint8_t *tmp = malloc((size_t)w * h * 4);
    for (uint32_t y = 0; y < h; y++) d3d_convert_row(21, (const uint8_t *)pixels + (size_t)(bottom_up ? h - 1 - y : y) * w * 4,
                                                 tmp + (size_t)y * w * 4, w);
    for (size_t i = 3; i < (size_t)w * h * 4; i += 4) tmp[i] = 255;
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, (GLsizei)w, (GLsizei)h, 0, GL_RGBA, GL_UNSIGNED_BYTE, tmp);
    free(tmp);
    to_screen(tex, w, h, 1);
    plat_gl_swap();
    if (!d3d_render_threaded) pin_frame(hwnd);
}

void gl_render_init(uint32_t window)
{
    hwnd = window;
    render_thread = pthread_self();
    if (gl_ready) return;
    uint32_t w = 0, h = 0;
    if (!plat_gl_open(screen_w, screen_h, &w, &h)) bl_fatal("no GL context");
    screen_w = w, screen_h = h;
    gl_ready = 1;
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    plat_log("[gl] renderer up, screen %ux%u", w, h);
}

void gl_render_resize(uint32_t width, uint32_t height) { (void)width, (void)height; }
void gl_render_windowed(int windowed) { (void)windowed; }

void gl_image_changed(struct obj *surface)
{
    if (!surface) return;
    surface->dirty = 1;
    // A static texture's level goes to the GPU when the game unlocks it, so its guest
    // copy can go at once (texture_ready drops it), not only once it is first drawn.
    struct obj *owner = tex_owner(surface);
    if (!gl_ready || owner == surface || !pthread_equal(pthread_self(), render_thread)) return;
    if (owner->type != OBJ_TEXTURE && owner->type != OBJ_CUBETEXTURE) return;
    if (owner->usage & 1) return;  // render target
    if (!(owner->pool == 1 || (owner->pool == 0 && !(owner->usage & 0x200)))) return;
    // Lightmap pages keep their guest copy and get dozens of small locks a frame (flickering lights): one upload
    // of the page at its next draw, not one for each lock.
    if (surface->keep_mem && owner->gpu && ((struct gtex *)owner->gpu)->uploaded) return;
    GLint was;
    glGetIntegerv(owner->type == OBJ_CUBETEXTURE ? GL_TEXTURE_BINDING_CUBE_MAP : GL_TEXTURE_BINDING_2D, &was);
    texture_ready(owner);
    glBindTexture(owner->type == OBJ_CUBETEXTURE ? GL_TEXTURE_CUBE_MAP : GL_TEXTURE_2D, (GLuint)was);
}

// Static vertex and index buffers live in GL buffers: the first unlock uploads all of
// it, later ones the locked range; the guest copy is dropped in between (a lock gets a
// zeroed one). BL_BUF_KEEP=1 keeps every buffer in guest memory, drawn as client arrays.

void gl_buffer_changed(struct obj *b)
{
    static int keep = -1;
    if (keep < 0) keep = getenv("BL_BUF_KEEP") != NULL;
    if (keep || !b || !b->mem || !gl_ready || !pthread_equal(pthread_self(), render_thread)) return;
    if ((b->usage & 0x200) || b->pool == 2) return;  // DYNAMIC, SYSTEMMEM: stay client arrays
    GLenum target = b->type == OBJ_INDEXBUFFER ? GL_ELEMENT_ARRAY_BUFFER : GL_ARRAY_BUFFER;
    struct gbuf *g = b->gpu;
    if (!g) {
        g = calloc(1, sizeof *g);
        b->gpu = g;
        glGenBuffers(1, &g->id);
        glBindBuffer(target, g->id);
        glBufferData(target, (GLsizeiptr)b->size, bl_g2h(b->mem), GL_STATIC_DRAW);
        buf_live += b->size, buf_live_n++;
        if (b->type == OBJ_INDEXBUFFER) buf_ib += b->size, buf_ib32 += b->format == 102 ? b->size : 0;
    } else {
        glBindBuffer(target, g->id);
        glBufferSubData(target, (GLintptr)b->lock_off, (GLsizeiptr)b->lock_len, (const uint8_t *)bl_g2h(b->mem) + b->lock_off);
        buf_sub_bytes += b->lock_len, buf_sub_n++;
    }
    glBindBuffer(target, 0);
    extern uint64_t d3d_buffer_bytes;
    bl_guest_free(b->mem);
    b->mem = 0;
    d3d_buffer_bytes -= b->size;
    check_gl("buffer upload");
}
void gl_render_shader_created(struct obj *shader) { (void)shader; }
void gl_render_forget(struct obj *o) { (void)o; }

void gl_render_free(struct obj *o)
{
    if (o->gpu && (o->type == OBJ_VERTEXBUFFER || o->type == OBJ_INDEXBUFFER)) {
        struct gbuf *b = o->gpu;
        if (gl_ready) glDeleteBuffers(1, &b->id);
        buf_live -= o->size, buf_live_n--;
        if (o->type == OBJ_INDEXBUFFER) buf_ib -= o->size, buf_ib32 -= o->format == 102 ? o->size : 0;
        free(b);
        o->gpu = NULL;
        return;
    }
    struct gtex *t = o->gpu;
    if (!t) return;
    if (o->type == OBJ_SURFACE || o->type == OBJ_TEXTURE || o->type == OBJ_CUBETEXTURE || o->type == OBJ_VOLUMETEXTURE) {
        if (gl_ready) {
            forget_fbos_of(t->tex, t->depth_rb);
            if (t->gpu_bytes) tex_live[t->kind] -= t->gpu_bytes, tex_live_n[t->kind]--;
            if (t->tex) glDeleteTextures(1, &t->tex);
            if (t->depth_rb) glDeleteRenderbuffers(1, &t->depth_rb);
        }
        free(t);
        o->gpu = NULL;
    }
}
