// gdi32 text rendering on stb_truetype: memory DCs, fonts, 32-bit DIB sections, text
// metrics, ABC widths, GGO_GRAY8_BITMAP glyph outlines and ExtTextOut.
//
// That is what vguimatsurface's Win32Font needs: it creates a font and a DIB the size
// of the widest character, then for each character asks GetGlyphOutline for an 8-bit
// coverage bitmap, or draws the character white on black with ExtTextOut and reads
// the DIB back. Windows faces map to the Liberation fonts (metric-compatible with
// Arial, Times New Roman and Courier New), loaded from <user dir>/fonts.
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "../third_party/stb/stb_truetype.h"

#include "bl_win32.h"
#include "plat.h"

#define G(a) ((uint8_t *)bl_g2h(a))
#define U32(a) (*(uint32_t *)bl_g2h(a))
#define I32(a) (*(int32_t *)bl_g2h(a))

typedef uint16_t UniChar;

enum kind { K_FREE, K_DC, K_FONT, K_BITMAP };

struct font {
    const stbtt_fontinfo *tt;
    float scale;  // font units to pixels
    int marlett;  // em size in pixels when the font is Marlett, drawn by marlett_render
    int ascent, descent, height, internal_leading, ave_width, max_width, weight, italic;
};

struct bitmap {
    uint32_t bits;  // guest address
    int width, height, top_down, bpp;
};

struct dc {
    uint32_t font, bitmap;  // selected handles, 0 if none
    uint32_t text_color, bk_color, bk_mode, align, stretch_mode;
    int x, y;  // current position
};

#define MAX_OBJECTS 4096
#define HANDLE_BASE 0x50000u
static struct object {
    enum kind kind;
    union { struct dc dc; struct font font; struct bitmap bitmap; };
} objects[MAX_OBJECTS];
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;

static uint32_t new_object(enum kind kind)
{
    for (int i = 0; i < MAX_OBJECTS; i++)
        if (objects[i].kind == K_FREE) {
            memset(&objects[i], 0, sizeof objects[i]);
            objects[i].kind = kind;
            return HANDLE_BASE + 4u * i;
        }
    bl_fatal("too many GDI objects");
}

static struct object *object(uint32_t h, enum kind kind)
{
    if (h < HANDLE_BASE || (h - HANDLE_BASE) % 4 || (h - HANDLE_BASE) / 4 >= MAX_OBJECTS) return NULL;
    struct object *o = &objects[(h - HANDLE_BASE) / 4];
    return o->kind == kind ? o : NULL;
}

// Windows-1252 0x80-0x9F; the rest of the code page matches Unicode.
static const uint16_t cp1252[32] = {
    0x20AC, 0x81, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x8D, 0x017D, 0x8F,
    0x90, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x9D, 0x017E, 0x0178,
};
// Windows-1251 0x80-0xBF (Cyrillic); 0xC0-0xFF are U+0410-U+044F.
static const uint16_t cp1251[64] = {
    0x0402, 0x0403, 0x201A, 0x0453, 0x201E, 0x2026, 0x2020, 0x2021, 0x20AC, 0x2030, 0x0409, 0x2039, 0x040A, 0x040C, 0x040B, 0x040F,
    0x0452, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x0098, 0x2122, 0x0459, 0x203A, 0x045A, 0x045C, 0x045B, 0x045F,
    0x00A0, 0x040E, 0x045E, 0x0408, 0x00A4, 0x0490, 0x00A6, 0x00A7, 0x0401, 0x00A9, 0x0404, 0x00AB, 0x00AC, 0x00AD, 0x00AE, 0x0407,
    0x00B0, 0x00B1, 0x0406, 0x0456, 0x0491, 0x00B5, 0x00B6, 0x00B7, 0x0451, 0x2116, 0x0454, 0x00BB, 0x0458, 0x0405, 0x0455, 0x0457,
};
int bl_codepage_ansi(void);  // bl_codepage.c: 1252 or 1251
// BL_FONT_CODEPAGE=1251: glyphs for codes 0x80-0xFF come from Cyrillic. Russian VtMB
// translations keep the game on 1252 (vgui caches glyphs by code < 256) and only swap
// what the font draws there, like their Cyrillic-in-Latin-1-slots Windows fonts.
static int font_cp(void)
{
    static int cp;
    if (!cp) {
        const char *e = getenv("BL_FONT_CODEPAGE");
        cp = e && atoi(e) == 1251 ? 1251 : bl_codepage_ansi();
    }
    return cp;
}
static UniChar ansi_char(uint32_t c)
{
    c &= 0xff;
    if (font_cp() == 1251 && c >= 0x80) return c >= 0xc0 ? (UniChar)(0x0410 + c - 0xc0) : cp1251[c - 0x80];
    return c >= 0x80 && c < 0xa0 ? cp1252[c - 0x80] : (UniChar)c;
}

// Font files, loaded once and kept.
static const char *const families[][2] = {
    { "sans", "LiberationSans" }, { "serif", "LiberationSerif" }, { "mono", "LiberationMono" },
};
static const char *const styles[4] = { "Regular", "Bold", "Italic", "BoldItalic" };
static stbtt_fontinfo faces[3][4];
static int face_state[3][4];  // 0 not tried, 1 loaded, -1 missing

static const stbtt_fontinfo *load_face(int fam, int style)
{
    if (!face_state[fam][style]) {
        char path[512];
        snprintf(path, sizeof path, "%s/fonts/%s-%s.ttf", plat_user_dir(), families[fam][1], styles[style]);
        FILE *f = fopen(path, "rb");
        face_state[fam][style] = -1;
        if (f) {
            fseek(f, 0, SEEK_END);
            long n = ftell(f);
            fseek(f, 0, SEEK_SET);
            unsigned char *data = malloc((size_t)n);
            if (data && fread(data, 1, (size_t)n, f) == (size_t)n &&
                stbtt_InitFont(&faces[fam][style], data, stbtt_GetFontOffsetForIndex(data, 0)))
                face_state[fam][style] = 1;
            else
                free(data);
            fclose(f);
        }
        if (face_state[fam][style] < 0) plat_log("[gdi] font %s missing", path);
    }
    if (face_state[fam][style] > 0) return &faces[fam][style];
    if (style) return load_face(fam, 0);
    if (fam) return load_face(0, 0);
    bl_fatal("no fonts: put the Liberation TTF files in %s/fonts", plat_user_dir());
}

static int face_family(const char *face)
{
    static const char *const serif[] = { "Times New Roman", "Times", "Georgia", "Garamond", "Book Antiqua" };
    static const char *const mono[] = { "Courier New", "Courier", "Lucida Console", "Consolas", "Fixedsys", "Terminal" };
    for (size_t i = 0; i < sizeof serif / sizeof serif[0]; i++)
        if (!strcasecmp(face, serif[i])) return 1;
    for (size_t i = 0; i < sizeof mono / sizeof mono[0]; i++)
        if (!strcasecmp(face, mono[i])) return 2;
    return 0;
}

static int glyph_of(const stbtt_fontinfo *f, UniChar c) { return stbtt_FindGlyphIndex(f, c); }

// Pixel box of a glyph at the origin, y up: x0..x1, y0..y1. Empty glyphs give 0x0.
struct box { int x0, y0, x1, y1, advance; };
static struct box glyph_box(const struct font *f, int g)
{
    int adv, lsb, x0, y0, x1, y1;
    stbtt_GetGlyphHMetrics(f->tt, g, &adv, &lsb);
    struct box b = { 0, 0, 0, 0, (int)lroundf(adv * f->scale) };
    stbtt_GetGlyphBitmapBox(f->tt, g, f->scale, f->scale, &x0, &y0, &x1, &y1);
    if (x1 > x0 && y1 > y0) b.x0 = x0, b.x1 = x1, b.y0 = -y1, b.y1 = -y0;
    return b;
}

// Marlett, the Windows symbol font that vgui draws check boxes, radio buttons, scroll
// arrows and the combo box arrow with. Its glyphs are drawn here as shapes in a 13-unit
// em square, 4x4 supersampled: vgui's CheckButton prints 'g' (background), 'e' and 'f'
// (the dark and light edges) and 'b' (the check); RadioButton 'n', 'j', 'k', 'l', 'm' and
// 'h'; ScrollBar and Menu '3' to '6'; ComboBox 'u'; Frame '0' to '2' and 'r'.
static int marlett_has(UniChar c)
{
    return c && strchr("abeghjklmnrtu0123456", c) != NULL;
}

static int in_rect(double x, double y, double x0, double y0, double x1, double y1)
{
    return x >= x0 && x < x1 && y >= y0 && y < y1;
}

static int near_segment(double x, double y, double ax, double ay, double bx, double by, double half)
{
    double dx = bx - ax, dy = by - ay, t = ((x - ax) * dx + (y - ay) * dy) / (dx * dx + dy * dy);
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    double px = ax + t * dx - x, py = ay + t * dy - y;
    return px * px + py * py <= half * half;
}

static int in_tri(double x, double y, double cx, double cy, double r, int dir)
{
    // dir: 0 left, 1 right, 2 up, 3 down; y runs down.
    double u, v;
    switch (dir) {
    case 0: u = x - (cx - r), v = fabs(y - cy); return u >= 0 && u <= 2 * r && v <= u * 0.9;
    case 1: u = (cx + r) - x, v = fabs(y - cy); return u >= 0 && u <= 2 * r && v <= u * 0.9;
    case 2: u = y - (cy - r), v = fabs(x - cx); return u >= 0 && u <= 2 * r && v <= u * 0.9;
    default: u = (cy + r) - y, v = fabs(x - cx); return u >= 0 && u <= 2 * r && v <= u * 0.9;
    }
}

static int marlett_in(UniChar c, double x, double y)
{
    double dx = x - 6.5, dy = y - 6.5, d = sqrt(dx * dx + dy * dy), a = atan2(-dy, dx);
    switch (c) {
    case 'g': return in_rect(x, y, 1, 1, 12, 12);
    case 'e': return in_rect(x, y, 1, 1, 12, 2) || in_rect(x, y, 1, 1, 2, 12);
    case 'f': return in_rect(x, y, 1, 11, 12, 12) || in_rect(x, y, 11, 1, 12, 12);
    case 'a': case 'b':
        return near_segment(x, y, 3.5, 6.0, 5.5, 8.3, 0.85) || near_segment(x, y, 5.5, 8.3, 9.5, 4.0, 0.85);
    case 'n': return d <= 5.5;
    case 'j': case 'k': case 'l': case 'm': {
        double r = (c == 'l' || c == 'm') ? 4.0 : 5.0;
        int upper = a >= M_PI * 0.25 - M_PI && a <= M_PI * 0.25;  // the lower-right half
        int want_upper = !(c == 'j' || c == 'l');
        return fabs(d - r) <= 0.5 && (upper != want_upper);
    }
    case 'h': return d <= 2.0;
    case '3': return in_tri(x, y, 6.5, 6.5, 1.8, 0);
    case '4': return in_tri(x, y, 6.5, 6.5, 1.8, 1);
    case '5': return in_tri(x, y, 6.5, 6.5, 1.8, 2);
    case '6': return in_tri(x, y, 6.5, 6.5, 1.8, 3);
    case 't': return in_tri(x, y, 6.5, 6.5, 1.4, 2);
    case 'u': return in_tri(x, y, 6.5, 6.5, 1.4, 3);
    case '0': return in_rect(x, y, 3, 9, 9, 11);
    case '1': return in_rect(x, y, 2, 2, 11, 11) && !in_rect(x, y, 3, 4, 10, 10);
    case '2':
        return (in_rect(x, y, 4, 1, 12, 8) && !in_rect(x, y, 5, 3, 11, 7)) ||
               (in_rect(x, y, 1, 5, 9, 12) && !in_rect(x, y, 2, 7, 8, 11));
    case 'r': return near_segment(x, y, 3.5, 3.5, 9.5, 9.5, 0.8) || near_segment(x, y, 9.5, 3.5, 3.5, 9.5, 0.8);
    }
    return 0;
}

// 8-bit coverage of Marlett character c in an s x s cell, top row first.
static uint8_t *marlett_render(UniChar c, int s, int *w, int *h)
{
    *w = *h = s;
    if (s <= 0 || !marlett_has(c)) return NULL;
    uint8_t *px = calloc((size_t)s * s, 1);
    double u = 13.0 / s;
    for (int y = 0; y < s; y++)
        for (int x = 0; x < s; x++) {
            int n = 0;
            for (int sy = 0; sy < 4; sy++)
                for (int sx = 0; sx < 4; sx++) n += marlett_in(c, (x + (sx + 0.5) / 4) * u, (y + (sy + 0.5) / 4) * u);
            px[y * s + x] = (uint8_t)(n * 255 / 16);
        }
    return px;
}

uint32_t bl_gdi_CreateFontA_c(uint32_t h, uint32_t w, uint32_t esc, uint32_t orient, uint32_t weight,
                              uint32_t italic, uint32_t underline, uint32_t strike, uint32_t charset,
                              uint32_t out_prec, uint32_t clip_prec, uint32_t quality, uint32_t pitch, uint32_t face)
{
    (void)w, (void)esc, (void)orient, (void)underline, (void)strike, (void)charset;
    (void)out_prec, (void)clip_prec, (void)quality, (void)pitch;
    char name[64] = "";
    if (face) snprintf(name, sizeof name, "%s", (const char *)G(face));
    int height = (int32_t)h;
    int bold = (int32_t)weight >= 600, ital = (italic & 0xff) != 0;
    static int trace = -1;
    if (trace < 0) trace = getenv("BL_FONT_TRACE") != NULL;
    if (trace) plat_log("[gdi] CreateFont \"%s\" height %d weight %u", name, height, weight);
    pthread_mutex_lock(&lock);
    const stbtt_fontinfo *tt = load_face(face_family(name), (bold ? 1 : 0) + (ital ? 2 : 0));
    uint32_t handle = new_object(K_FONT);
    struct font *f = &object(handle, K_FONT)->font;
    f->tt = tt;
    // Positive heights are cell heights (ascent + descent), negative ones em sizes.
    double size = height < 0 ? -height : 12;
    if (height > 0) f->scale = stbtt_ScaleForPixelHeight(tt, (float)height);
    else f->scale = stbtt_ScaleForMappingEmToPixels(tt, (float)size);
    int asc, desc, gap;
    stbtt_GetFontVMetrics(tt, &asc, &desc, &gap);
    if (height > 0) size = (double)f->scale * (double)(stbtt_ScaleForMappingEmToPixels(tt, 1) > 0
                                                          ? 1.0 / stbtt_ScaleForMappingEmToPixels(tt, 1) : 1.0);
    f->ascent = (int)ceil(asc * f->scale);
    f->descent = (int)ceil(-desc * f->scale);
    f->height = height > 0 ? height : f->ascent + f->descent;
    if (f->ascent + f->descent > f->height) f->descent = f->height - f->ascent;
    f->internal_leading = f->height - (int)lround(size);
    if (f->internal_leading < 0) f->internal_leading = 0;
    f->ave_width = glyph_box(f, glyph_of(tt, 'x')).advance;
    int max = 0;
    for (UniChar c = 32; c < 256; c++) {
        struct box b = glyph_box(f, glyph_of(tt, c));
        int wdt = b.x1 > b.advance ? b.x1 : b.advance;
        if (b.x0 < 0) wdt -= b.x0;
        if (wdt > max) max = wdt;
    }
    f->max_width = max ? max : 1;
    f->weight = weight ? (int)weight : 400;
    f->italic = ital;
    if (!strcasecmp(name, "Marlett")) {
        // A square cell, the glyph filling it from the top.
        int em = height < 0 ? -height : height > 0 ? height : 12;
        f->marlett = em;
        f->ascent = f->height = f->ave_width = f->max_width = em;
        f->descent = f->internal_leading = 0;
    }
    pthread_mutex_unlock(&lock);
    return handle;
}

uint32_t bl_gdi_CreateCompatibleDC_c(uint32_t other)
{
    (void)other;
    pthread_mutex_lock(&lock);
    uint32_t h = new_object(K_DC);
    struct dc *d = &object(h, K_DC)->dc;
    d->text_color = 0, d->bk_color = 0xffffff, d->bk_mode = 2;  // black on white, OPAQUE
    pthread_mutex_unlock(&lock);
    return h;
}

uint32_t bl_gdi_DeleteDC_c(uint32_t h)
{
    pthread_mutex_lock(&lock);
    struct object *o = object(h, K_DC);
    if (o) o->kind = K_FREE;
    pthread_mutex_unlock(&lock);
    return o != NULL;
}

uint32_t bl_gdi_DeleteObject_c(uint32_t h)
{
    pthread_mutex_lock(&lock);
    struct object *o = object(h, K_FONT);
    if (o) o->kind = K_FREE;
    else if ((o = object(h, K_BITMAP))) bl_guest_free(o->bitmap.bits), o->kind = K_FREE;
    pthread_mutex_unlock(&lock);
    return 1;
}

// Returns the previously selected object of the same kind (or a stock object).
uint32_t bl_gdi_SelectObject_c(uint32_t dc, uint32_t h)
{
    pthread_mutex_lock(&lock);
    struct object *d = object(dc, K_DC);
    uint32_t old = 0x30000 + 4 * 13;  // SYSTEM_FONT
    if (d && object(h, K_FONT)) old = d->dc.font ? d->dc.font : old, d->dc.font = h;
    else if (d && object(h, K_BITMAP)) old = d->dc.bitmap ? d->dc.bitmap : 0x30000 + 4 * 21, d->dc.bitmap = h;
    pthread_mutex_unlock(&lock);
    return old;
}

#define DC_SETTER(name, field)                                                                                     \
    uint32_t bl_gdi_##name##_c(uint32_t dc, uint32_t v)                                                           \
    {                                                                                                             \
        pthread_mutex_lock(&lock);                                                                                \
        struct object *d = object(dc, K_DC);                                                                      \
        uint32_t old = d ? d->dc.field : 0;                                                                       \
        if (d) d->dc.field = v;                                                                                   \
        pthread_mutex_unlock(&lock);                                                                              \
        return old;                                                                                               \
    }
DC_SETTER(SetTextColor, text_color)
DC_SETTER(SetBkColor, bk_color)
DC_SETTER(SetBkMode, bk_mode)
DC_SETTER(SetTextAlign, align)
DC_SETTER(SetStretchBltMode, stretch_mode)

void d3d_render_present_pixels(const void *pixels, uint32_t w, uint32_t h, int bottom_up, const int32_t src_rect[4],
                               const int32_t dst_rect[4]);

// Bink draws movie frames with these when it has no DirectDraw surface: from a memory
// DC holding a 32-bit DIB section to the window's DC. Those blits go to the window
// through Metal; any other pair of DCs is not drawn.
static uint32_t blit(const char *name, uint32_t dst, int x, int y, int w, int h, uint32_t src, int sx, int sy, int sw,
                     int sh)
{
    pthread_mutex_lock(&lock);
    struct object *d = object(dst, K_DC), *s = object(src, K_DC);
    struct object *b = s && s->dc.bitmap ? object(s->dc.bitmap, K_BITMAP) : NULL;
    struct bitmap bm = b ? b->bitmap : (struct bitmap){0};
    pthread_mutex_unlock(&lock);
    if (!d && (dst & 0xffff0000) == 0x40000 && bm.bits && bm.bpp == 32) {  // a window DC (user32 GetDC)
        int32_t sr[4] = {sx, sy, sx + sw, sy + sh}, dr[4] = {x, y, x + w, y + h};
        static int trace = -1;
        static int32_t last[6];
        if (trace < 0) trace = getenv("BL_GDI_TRACE") != NULL;
        int32_t now[6] = {x, y, w, h, sw, sh};
        if (trace && memcmp(now, last, sizeof now)) {
            const uint32_t *px = bl_g2h(bm.bits);
            fprintf(stderr, "[gdi] %s %dx%d DIB, src %d,%d %dx%d -> dst %d,%d %dx%d, corner %08x centre %08x\n", name,
                    bm.width, bm.height, sx, sy, sw, sh, x, y, w, h, px[0], px[bm.height / 2 * bm.width + bm.width / 2]);
            memcpy(last, now, sizeof now);
        }
        d3d_render_present_pixels(bl_g2h(bm.bits), (uint32_t)bm.width, (uint32_t)bm.height, !bm.top_down, sr, dr);
        return 1;
    }
    static int logged;
    if (!__atomic_exchange_n(&logged, 1, __ATOMIC_RELAXED)) fprintf(stderr, "[gdi] %s between these DCs ignored\n", name);
    return 1;
}

uint32_t bl_gdi_StretchBlt_c(uint32_t dst, int x, int y, int w, int h, uint32_t src, int sx, int sy, int sw, int sh,
                             uint32_t rop)
{
    (void)rop;
    return blit("StretchBlt", dst, x, y, w, h, src, sx, sy, sw, sh);
}

uint32_t bl_gdi_BitBlt_c(uint32_t dst, int x, int y, int w, int h, uint32_t src, int sx, int sy, uint32_t rop)
{
    (void)rop;
    return blit("BitBlt", dst, x, y, w, h, src, sx, sy, w, h);
}

uint32_t bl_gdi_MoveToEx_c(uint32_t dc, uint32_t x, uint32_t y, uint32_t old)
{
    pthread_mutex_lock(&lock);
    struct object *d = object(dc, K_DC);
    if (d && old) I32(old) = d->dc.x, I32(old + 4) = d->dc.y;
    if (d) d->dc.x = (int32_t)x, d->dc.y = (int32_t)y;
    pthread_mutex_unlock(&lock);
    return d != NULL;
}

static struct font *dc_font(uint32_t dc)
{
    struct object *d = object(dc, K_DC);
    struct object *f = d ? object(d->dc.font, K_FONT) : NULL;
    return f ? &f->font : NULL;
}

// TEXTMETRICA
uint32_t bl_gdi_GetTextMetricsA_c(uint32_t dc, uint32_t tm)
{
    pthread_mutex_lock(&lock);
    struct font *f = dc_font(dc);
    if (f) {
        memset(G(tm), 0, 56);
        I32(tm + 0) = f->height;
        I32(tm + 4) = f->ascent;
        I32(tm + 8) = f->height - f->ascent;
        I32(tm + 12) = f->internal_leading;
        I32(tm + 16) = 0;  // external leading
        I32(tm + 20) = f->ave_width;
        I32(tm + 24) = f->max_width;
        I32(tm + 28) = f->weight;
        I32(tm + 36) = 96, I32(tm + 40) = 96;  // digitized aspect
        G(tm)[44] = 32, G(tm)[45] = 255, G(tm)[46] = 31, G(tm)[47] = 32;  // first, last, default, break
        G(tm)[48] = (uint8_t)f->italic;
        G(tm)[51] = 0x06;  // TMPF_VECTOR | TMPF_TRUETYPE
        G(tm)[52] = 0;     // ANSI_CHARSET
    }
    pthread_mutex_unlock(&lock);
    return f != NULL;
}

// BITMAPINFOHEADER with 32 bits per pixel and no compression only.
uint32_t bl_gdi_CreateDIBSection_c(uint32_t dc, uint32_t bmi, uint32_t usage, uint32_t bits_out, uint32_t section,
                                   uint32_t offset)
{
    (void)dc, (void)usage, (void)section, (void)offset;
    int w = I32(bmi + 4), h = I32(bmi + 8), bpp = *(uint16_t *)G(bmi + 14);
    uint64_t rows = h < 0 ? (uint64_t)-(int64_t)h : (uint64_t)h, size64 = (uint64_t)(w > 0 ? w : 0) * rows * 4;
    if (w <= 0 || h == 0 || bpp != 32 || size64 > 0x40000000) {  // at most 1 GB of guest memory
        fprintf(stderr, "[gdi] CreateDIBSection %dx%d %d bpp not supported\n", w, h, bpp);
        if (bits_out) U32(bits_out) = 0;
        return 0;
    }
    uint32_t size = (uint32_t)size64;
    uint32_t bits = bl_guest_calloc(1, size);
    if (!bits) return 0;
    pthread_mutex_lock(&lock);
    uint32_t handle = new_object(K_BITMAP);
    struct bitmap *b = &object(handle, K_BITMAP)->bitmap;
    b->bits = bits, b->width = w, b->height = (int)rows, b->top_down = h < 0, b->bpp = bpp;
    pthread_mutex_unlock(&lock);
    if (bits_out) U32(bits_out) = bits;
    return handle;
}

static struct box font_box(const struct font *f, UniChar c);

static uint32_t abc_widths(uint32_t dc, uint32_t first, uint32_t last, uint32_t out, int wide)
{
    pthread_mutex_lock(&lock);
    struct font *f = dc_font(dc);
    for (uint32_t c = first; f && c <= last; c++) {
        struct box b = font_box(f, wide && c > 0xff ? (UniChar)c : ansi_char(c));
        int a = b.x0, w = b.x1 - b.x0;
        if (w <= 0) a = 0, w = 1;  // Windows reports at least one pixel of black box
        uint32_t e = out + 12 * (c - first);
        I32(e) = a, U32(e + 4) = (uint32_t)w, I32(e + 8) = b.advance - a - w;
    }
    pthread_mutex_unlock(&lock);
    return f != NULL;
}
uint32_t bl_gdi_GetCharABCWidthsA_c(uint32_t dc, uint32_t first, uint32_t last, uint32_t out)
{
    return abc_widths(dc, first, last, out, 0);
}
uint32_t bl_gdi_GetCharABCWidthsW_c(uint32_t dc, uint32_t first, uint32_t last, uint32_t out)
{
    return abc_widths(dc, first, last, out, 1);
}

// 8-bit coverage of glyph g, top row first, w x h bytes.
static uint8_t *render_gray(const struct font *f, int g, struct box b, int *w, int *h)
{
    *w = b.x1 - b.x0, *h = b.y1 - b.y0;
    if (*w <= 0 || *h <= 0) return NULL;
    uint8_t *px = calloc((size_t)*w * *h, 1);
    stbtt_MakeGlyphBitmap(f->tt, px, *w, *h, *w, f->scale, f->scale, g);
    return px;  // top row first
}

// A character's box and coverage in font f, for Core Text fonts and Marlett alike.
static struct box font_box(const struct font *f, UniChar c)
{
    if (f->marlett) return marlett_has(c) ? (struct box){ 0, 0, f->marlett, f->marlett, f->marlett }
                                          : (struct box){ 0, 0, 0, 0, f->marlett };
    return glyph_box(f, glyph_of(f->tt, c));
}

static uint8_t *font_render(const struct font *f, UniChar c, struct box b, int *w, int *h)
{
    if (f->marlett) return marlett_render(c, f->marlett, w, h);
    return render_gray(f, glyph_of(f->tt, c), b, w, h);
}

// GetGlyphOutlineA with GGO_METRICS (0) or GGO_GRAY8_BITMAP (6) and an identity matrix.
uint32_t bl_gdi_GetGlyphOutlineA_c(uint32_t dc, uint32_t ch, uint32_t format, uint32_t gm, uint32_t size,
                                   uint32_t buf, uint32_t mat2)
{
    (void)mat2;
    if (format != 0 && format != 6) {
        fprintf(stderr, "[gdi] GetGlyphOutline format %u not supported\n", format);
        return 0xffffffff;  // GDI_ERROR
    }
    pthread_mutex_lock(&lock);
    struct font *f = dc_font(dc);
    if (!f) {
        pthread_mutex_unlock(&lock);
        return 0xffffffff;
    }
    // vguimatsurface passes wide characters here; values above 0xff are Unicode.
    UniChar c = ch > 0xff ? (UniChar)ch : ansi_char(ch);
    struct box b = font_box(f, c);
    int w = b.x1 - b.x0, h = b.y1 - b.y0;
    if (gm) {
        U32(gm) = w > 0 ? (uint32_t)w : 1, U32(gm + 4) = h > 0 ? (uint32_t)h : 1;
        I32(gm + 8) = b.x0, I32(gm + 12) = b.y1;
        *(int16_t *)G(gm + 16) = (int16_t)b.advance, *(int16_t *)G(gm + 18) = 0;
    }
    uint32_t pitch = ((uint32_t)(w > 0 ? w : 0) + 3) & ~3u, need = pitch * (uint32_t)(h > 0 ? h : 0);
    uint32_t ret = format == 0 ? 0 : need;
    if (format == 6 && need && buf && size >= need) {
        int rw, rh;
        uint8_t *px = font_render(f, c, b, &rw, &rh);
        uint8_t *dst = G(buf);
        memset(dst, 0, need);
        for (int y = 0; y < rh; y++)
            for (int x = 0; x < rw; x++) dst[y * pitch + x] = (uint8_t)((px[y * rw + x] * 64 + 127) / 255);
        free(px);
    }
    pthread_mutex_unlock(&lock);
    return ret;
}

// Draws text into the DIB selected into dc: the background box (OPAQUE) in the
// background colour, glyph coverage blended in the text colour. TA_UPDATECP draws at
// and advances the current position; otherwise at x, y. TA_TOP only.
static uint32_t ext_text_out(uint32_t dc, int x, int y, const UniChar *s, int n)
{
    pthread_mutex_lock(&lock);
    struct object *d = object(dc, K_DC);
    struct font *f = dc_font(dc);
    struct object *bo = d ? object(d->dc.bitmap, K_BITMAP) : NULL;
    if (!d || !f || !bo) {
        pthread_mutex_unlock(&lock);
        return d != NULL;
    }
    struct bitmap *bm = &bo->bitmap;
    if (d->dc.align & 1) x = d->dc.x, y = d->dc.y;  // TA_UPDATECP
    uint8_t *bits = G(bm->bits);
    uint32_t fg = d->dc.text_color, bg = d->dc.bk_color;
    for (int i = 0; i < n; i++) {
        UniChar u = s[i] > 0xff ? s[i] : ansi_char(s[i]);
        struct box b = font_box(f, u);
        int rw = 0, rh = 0;
        uint8_t *px = font_render(f, u, b, &rw, &rh);
        for (int row = 0; row < f->height; row++) {
            int py = y + row;
            if (py < 0 || py >= bm->height) continue;
            uint8_t *line = bits + (size_t)(bm->top_down ? py : bm->height - 1 - py) * bm->width * 4;
            for (int col = 0; col < b.advance || col < b.x1; col++) {
                int pxl = x + col;
                if (pxl < 0 || pxl >= bm->width) continue;
                // Coverage at this cell pixel: glyph rows run down from ascent - y1.
                int gy = row - (f->ascent - b.y1), gx = col - b.x0;
                unsigned cov = gy >= 0 && gy < rh && gx >= 0 && gx < rw ? px[gy * rw + gx] : 0;
                uint8_t *p = line + 4 * pxl;  // B, G, R, X
                for (int k = 0; k < 3; k++) {
                    unsigned fc = (fg >> (8 * (2 - k))) & 0xff, bc = (bg >> (8 * (2 - k))) & 0xff;
                    unsigned base = d->dc.bk_mode == 2 ? bc : p[k];
                    p[k] = (uint8_t)((fc * cov + base * (255 - cov) + 127) / 255);
                }
            }
        }
        free(px);
        x += b.advance;
    }
    if (d->dc.align & 1) d->dc.x = x;
    pthread_mutex_unlock(&lock);
    return 1;
}

uint32_t bl_gdi_ExtTextOutA_c(uint32_t dc, uint32_t x, uint32_t y, uint32_t options, uint32_t rect, uint32_t str,
                              uint32_t count, uint32_t dx)
{
    (void)options, (void)rect, (void)dx;
    UniChar s[256];
    int n = count < 256 ? (int)count : 256;
    for (int i = 0; i < n; i++) s[i] = ansi_char(G(str)[i]);
    return ext_text_out(dc, (int32_t)x, (int32_t)y, s, n);
}

uint32_t bl_gdi_ExtTextOutW_c(uint32_t dc, uint32_t x, uint32_t y, uint32_t options, uint32_t rect, uint32_t str,
                              uint32_t count, uint32_t dx)
{
    (void)options, (void)rect, (void)dx;
    UniChar s[256];
    int n = count < 256 ? (int)count : 256;
    for (int i = 0; i < n; i++) s[i] = ((uint16_t *)G(str))[i];
    return ext_text_out(dc, (int32_t)x, (int32_t)y, s, n);
}
