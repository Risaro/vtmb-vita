#include <assert.h>
#include "bl_mod_python.h"
#include "d3d9_buffer_store.h"
#include "d3d9_keyboard.h"
#include "d3d9_gxm_state.h"
#include "d3d9_display.h"
#include "d3d9_tex_budget.h"

static void test_geometry(void)
{
    struct buffer_store store = { .file = tmpfile() };
    assert(store.file);
    struct buffer_slot a = {0}, b = {0}, c = {0};
    char bytes[16] = {0};
    assert(buffer_save(&store, &a, "vertices", 9, NULL));
    assert(buffer_save(&store, &b, "indices", 8, NULL));
    assert(buffer_load(&store, &a, bytes) && !strcmp(bytes, "vertices"));
    buffer_discard(&store, &a);
    assert(buffer_save(&store, &c, "new", 4, NULL) && !c.offset);
    assert(buffer_load(&store, &b, bytes) && !strcmp(bytes, "indices"));
    assert(buffer_load(&store, &c, bytes) && !strcmp(bytes, "new"));
    assert(store.live == 12 && !buffer_load(&store, &a, bytes));
    assert(!buffer_save(&store, &a, bytes, 129u << 20, NULL));
    buffer_discard(&store, &b);
    buffer_discard(&store, &c);
    assert(!store.live && !store.first);
    fclose(store.file);
}

static void test_python_path(void)
{
    assert(!bl_patch_name(NULL) && !bl_patch_name("  "));
    assert(!bl_patch_name("-game Vampire") && !bl_patch_name("-game Unofficial_Patch_old"));
    assert(!bl_patch_name("-game ../Unofficial_Patch"));
    assert(!strcmp(bl_patch_name(" -game Unofficial_Patch +map abc"), "Unofficial_Patch"));
    assert(!strcmp(bl_patch_name("-foo 1 -GAME \"unofficial_patch_ru\""), "Unofficial_Patch_RU"));
    assert(!strcmp(bl_loader_suffix("\\Loader\\python\\zvtool\\__init__.py"), "\\python\\zvtool\\__init__.py"));
    assert(!bl_loader_suffix("\\loader\\python2") && !bl_loader_suffix("\\Vampire\\python"));
}

static void test_keyboard(void)
{
    static uint32_t pixels[480*120];
    for (int i = 0; i < KB_COUNT; i++) {
        assert(kb_hit(kb_start(i), 304 + i / 10 * 48, 0) == i);
        assert(kb_hit(kb_start(i), i / 10 * 48, 1) == i);
        assert(kb_move(kb_move(i, -1, 0), 1, 0) == i);
        assert((unsigned)kb_move(i, 0, -1) < KB_COUNT);
        assert((unsigned)kb_move(i, 0, 1) < KB_COUNT);
        kb_draw(pixels, KB_ACTIVE | i | (i % 2 ? KB_UPPER : 0));
    }
    assert(kb_hit(720, 532, 0) == KB_ENTER && kb_hit(720, 300, 0) == -1);
    assert(kb_char(10,0) == 'q' && kb_char(10,1) == 'Q');
    int letters[256] = {0};
    for (int i = 0; i < 40; i++) {
        kb_draw(pixels, KB_ACTIVE | KB_RU | i);
        letters[kb_text(i, 0, 1)]++;
        letters[kb_text(i, 1, 1)]++;
        assert(kb_text(i, 1, 0) == kb_char(i, 1));
    }
    for (int c = 0xc0; c <= 0xff; c++) assert(letters[c] == 1);
    assert(letters[0xa8] == 1 && letters[0xb8] == 1);
    assert(kb_hit(900, 520, 0) == KB_LANG);
    struct pointer_tap tap = {0};
    assert(!pointer_step(&tap, 9, 1, 308, 445));
    assert(!pointer_step(&tap, 10, 0, 0, 0));
    assert(pointer_step(&tap, 12, 0, 0, 0) == 1 && tap.x == 308 && tap.y == 445);
    assert(pointer_step(&tap, 15, 0, 0, 0) == -1 && !tap.active);
}

static void test_map_mips(void)
{
    const uint32_t mb = 1u << 20;
    struct mip_budget b = {0};
    mip_begin(&b, 1);
    mip_resize(&b, 1, BL_DETAIL_FACE, 0, 2*mb);
    mip_resize(&b, 1, BL_DETAIL_DEFAULT, 0, 12*mb);
    mip_begin(&b, 2);
    assert(b.live == 14*mb && !b.current && !b.classes[BL_DETAIL_FACE]);
    assert(map_texture_room(&b, BL_DETAIL_FACE, 512, 512, 63*mb, 5*mb, 16, 0, 1) == 512);
    assert(map_texture_room(&b, BL_DETAIL_MODEL, 512, 512, 63*mb, 5*mb, 16, 0, 1) == 256);
    assert(map_texture_room(&b, BL_DETAIL_DOOR, 512, 512, 63*mb, 5*mb, 8, 128, 1) == 128);
    assert(map_texture_room(&b, BL_DETAIL_FACE, 512, 512, 63*mb, 5*mb, 16, 0, 0) == 16);
    assert(map_texture_room(&b, BL_DETAIL_FACE, 512, 512, 63*mb, mb, 16, 0, 1) == 16);
    mip_resize(&b, 2, BL_DETAIL_FACE, 0, mb);
    mip_begin(&b, 2);
    mip_resize(&b, 1, BL_DETAIL_FACE, 2*mb, 0);
    assert(b.current == mb && b.classes[BL_DETAIL_FACE] == mb && b.live == 13*mb);
    mip_resize(&b, 2, BL_DETAIL_DEFAULT, 0, 6*mb);
    assert(map_texture_room(&b, BL_DETAIL_FACE, 512, 512, 63*mb, 5*mb, 16, 0, 1) == 16);
    mip_begin(&b, 3);
    mip_resize(&b, 2, BL_DETAIL_DEFAULT, 6*mb, 5*mb);
    assert(map_texture_room(&b, BL_DETAIL_PROP, 512, 512, 63*mb, 4*mb, 8, 0, 1) == 128);
    mip_resize(&b, 2, BL_DETAIL_DEFAULT, 5*mb, 6*mb);
    mip_resize(&b, 1, BL_DETAIL_DEFAULT, 12*mb, 0);
    mip_resize(&b, 2, BL_DETAIL_DEFAULT, 6*mb, 0);
    mip_resize(&b, 2, BL_DETAIL_FACE, mb, 0);
    assert(!b.live && !b.current && !b.classes[BL_DETAIL_FACE]);
}

int main(void)
{
    test_map_mips();
    test_python_path();
    test_keyboard();
    test_geometry();
    assert(bl_texture_room(BL_DETAIL_UI, 128, 128, 63u<<20, 0, 19u<<20, 0, 8, 0) >= 128);
    const uint32_t mb = 1u << 20;
    assert(bl_texture_room(BL_DETAIL_FACE, 512, 512, 63*mb, 24*mb, 4*mb, 0, 16, 0) == 512);
    assert(bl_texture_room(BL_DETAIL_FACE, 512, 512, 63*mb, 24*mb, 4*mb, 2*mb, 16, 0) == 256);
    assert(bl_texture_room(BL_DETAIL_FACE, 512, 512, 63*mb, 24*mb, 4*mb, 0, 16, 64) == 64);
    assert(bl_texture_room(BL_DETAIL_MODEL, 1024, 512, 63*mb, 24*mb, 4*mb, 0, 16, 0) == 256);
    assert(bl_texture_room(BL_DETAIL_CAST, 1024, 1024, 63*mb, 24*mb, 4*mb, 0, 16, 0) == 1024);
    assert(bl_texture_room(BL_DETAIL_CAST, 1024, 1024, 63*mb, 24*mb, 4*mb, 2*mb, 16, 0) == 256);
    assert(bl_texture_room(BL_DETAIL_MODEL, 1024, 512, 96*mb, 24*mb, 4*mb, mb, 16, 0) == 1024);
    assert(bl_texture_room(BL_DETAIL_MODEL, 1024, 512, 96*mb, 3*mb, 4*mb, 0, 16, 0) == 16);
    assert(bl_texture_room(BL_DETAIL_DEFAULT, 512, 512, 63*mb, 24*mb, 5*mb, 0, 8, 0) == 64);
    assert(bl_texture_room(BL_DETAIL_DEFAULT, 512, 512, 96*mb, 24*mb, 5*mb, 0, 8, 0) == 512);
    assert(bl_texture_room(BL_DETAIL_DOOR, 256, 512, 63*mb, 7*mb, 9*mb, 0, 8, 0) == 512);
    assert(bl_texture_room(BL_DETAIL_DOOR, 256, 512, 63*mb, 7*mb, 9*mb, mb, 8, 0) == 16);
    assert(bl_texture_room(BL_DETAIL_INTERIOR, 512, 512, 63*mb, 8*mb, 9*mb, 0, 8, 0) == 256);
    assert(bl_texture_room(BL_DETAIL_INTERIOR, 512, 512, 63*mb, 4*mb, 9*mb, 0, 8, 0) == 16);
    assert(bl_texture_room(BL_DETAIL_BEAM, 256, 256, 63*mb, 4*mb, 12*mb, 0, 8, 0) == 256);
    uint16_t gamma[3][256];
    uint8_t lut[256][4];
    for (unsigned i = 0; i < 256; i++)
        gamma[0][i] = gamma[1][i] = gamma[2][i] = i * 257;
    assert(!bl_display_lut(lut, gamma, 0));
    assert(bl_display_lut(lut, gamma, 1));
    assert(!lut[0][0] && lut[32][0] > 48 && lut[255][0] < 255);
    for (unsigned i = 1; i < 256; i++) {
        assert(lut[i][0] >= lut[i - 1][0]);
        assert(lut[i][0] == lut[i][1] && lut[i][1] == lut[i][2] && lut[i][3] == 255);
    }
    gamma[2][25] = 123 * 257;
    assert(bl_display_lut(lut, gamma, 0));
    assert(lut[25][0] == 25 && lut[25][1] == 25 && lut[25][2] == 123);
    struct gxm_state_cache cache = {0};
    struct d3d_state s = {0};
    struct obj depth = {0};
    int a, b, c;
    assert(gxm_programs_changed(&cache, &a, &b));
    assert(gxm_state_changes(&cache, &s) == 63);
    assert(!gxm_programs_changed(&cache, &a, &b));
    assert(gxm_programs_changed(&cache, &a, &c));
    assert(gxm_programs_changed(&cache, &b, &c));
    cache.valid = 0;
    assert(gxm_programs_changed(&cache, &b, &c));
    assert(gxm_state_changes(&cache, &s) == 63);
    assert(!gxm_state_changes(&cache, &s));
    s.depth_stencil = &depth;
    assert(gxm_state_changes(&cache, &s) == (GXM_UPDATE_DEPTH | GXM_UPDATE_STENCIL));
    // A disabled depth or stencil test ignores register churn. Verify the
    // pending settings are applied once when the corresponding test resumes.
    for (unsigned i = 1; i <= 1000; i++) {
        s.rs[14] = i & 1;
        s.rs[23] = 1 + i % 8;
        s.rs[57] = i & 255;
        assert(!gxm_state_changes(&cache, &s));
    }
    s.rs[7] = s.rs[52] = 1;
    assert(gxm_state_changes(&cache, &s) == (GXM_UPDATE_DEPTH | GXM_UPDATE_STENCIL));
    assert(cache.func == s.rs[23] && cache.stencil[5] == s.rs[57]);
    s.rs[7] = s.rs[52] = 0;
    assert(gxm_state_changes(&cache, &s) == (GXM_UPDATE_DEPTH | GXM_UPDATE_STENCIL));
    assert(!gxm_state_changes(&cache, &s));
    for (unsigned i = 0; i < 256; i++) {
        unsigned expected = 0;
        if (i == 7 || i == 14 || i == 23) expected = GXM_UPDATE_DEPTH;
        if (i == 22) expected = GXM_UPDATE_CULL;
        if (i >= 52 && i <= 59) expected = GXM_UPDATE_STENCIL;
        if (i == 174) expected = GXM_UPDATE_CLIP;
        if (i == 175 || i == 195) expected = GXM_UPDATE_BIAS;
        s.rs[i]++;
        assert(gxm_state_changes(&cache, &s) == expected);
        assert(!gxm_state_changes(&cache, &s));
    }
    for (int i = 0; i < 6; i++) {
        s.viewport[i]++;
        assert(gxm_state_changes(&cache, &s) == (GXM_UPDATE_VIEW | GXM_UPDATE_CLIP));
    }
    for (int i = 0; i < 4; i++) {
        s.scissor[i]++;
        assert(gxm_state_changes(&cache, &s) == GXM_UPDATE_CLIP);
    }
    s.rs[174] = 0;
    assert(gxm_state_changes(&cache, &s) == GXM_UPDATE_CLIP);
    s.scissor[2]++;
    assert(!gxm_state_changes(&cache, &s));
    s.rs[174] = 1;
    assert(gxm_state_changes(&cache, &s) == GXM_UPDATE_CLIP);
    assert(!memcmp(cache.scissor, s.scissor, sizeof s.scissor));
    cache.valid = 0;
    assert(gxm_state_changes(&cache, &s) == 63);
    unsigned char seen[2048] = {0};
    uint32_t *ss = s.ss[0];
    for (ss[1] = 0; ss[1] < 6; ss[1]++)
        for (ss[2] = 0; ss[2] < 6; ss[2]++)
            for (ss[5] = 0; ss[5] < 2; ss[5]++)
                for (ss[6] = 0; ss[6] < 2; ss[6]++)
                    for (ss[7] = 0; ss[7] < 3; ss[7]++) {
                        uint32_t key = gxm_sampler_key(ss);
                        assert(key && key < sizeof seen && !seen[key]);
                        seen[key] = 1;
                    }
    return 0;
}
