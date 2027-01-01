// Count simulated card lookups and verify that a writer invalidates a reader's misses.
#include <assert.h>
#include "bl_studio_detail.h"
#include "plat/dialog_input.h"
#include <errno.h>
#include <stdio.h>
#include <pthread.h>
#include <string.h>
#include <sys/stat.h>
static int calls, created, transient;
static int card_stat(const char *path, struct stat *st)
{
    calls++;
    if (created && (!strcmp(path, "game/mod/models/a") ||
                    !strcmp(path, "game/mod/materials") ||
                    !strcmp(path, "game/mod/materials/ui/art"))) {
        st->st_mode = !strcmp(path, "game/mod/materials") ? S_IFDIR : S_IFREG;
        return 0;
    }
    if (!strcmp(path, "game/mod/sound") || !strcmp(path, "game/patch/particles")) {
        st->st_mode = S_IFDIR;
        return 0;
    }
    errno = transient ? EIO : ENOENT;
    return -1;
}
#define stat(path, buf) card_stat(path, buf)
#include "bl_asset_probe.h"
#undef stat
#include "bl_texture_detail.h"
_Thread_local uint8_t bl_texture_hint;

static void *writer(void *arg)
{
    assert(bl_take_texture_hint() == BL_DETAIL_DEFAULT);
    bl_texture_probe("game/materials/hud/health.ttz");
    assert(bl_take_texture_hint() == BL_DETAIL_UI);
    created = 1;
    assets_changed();
    return arg;
}

int main(void)
{
    bl_texture_probe("game/materials/PLASTER/MEDDRA.ttz");
    assert(bl_take_texture_hint() == BL_DETAIL_DOOR);
    bl_texture_probe("game/materials/WOOD/OHFLOORA.tth");
    assert(bl_take_texture_hint() == BL_DETAIL_INTERIOR);
    bl_texture_probe("game/materials/plaster/meddra_ref.ttz");
    assert(bl_take_texture_hint() == BL_DETAIL_DEFAULT);
    struct use_icon icon = { 20, 394, 400, 66, 72 };
    assert(use_icon_hit(&icon, 22, 427, 437));
    assert(!use_icon_hit(&icon, 23, 427, 437));
    assert(!use_icon_hit(&icon, 20, 380, 420));
    assert(!use_icon_hit(&(struct use_icon){0}, 0, 0, 0));
    struct dialog_rows rows = {0};
    for (int i = 3; i >= 0; i--)
        dialog_row(&rows, 100, i, 4, 80, 694, 467, 31 + (4-i)*18 + (i <= 1 ? 18 : 0));
    assert(dialog_visible(&rows, 101) == 4 && dialog_visible(&rows, 102) == 4);
    assert(!dialog_visible(&rows, 103));
    assert(dialog_hit(&rows, 110, 427) == 4 && dialog_hit(&rows, 110, 410) == 3);
    assert(dialog_hit(&rows, 110, 397) == 2 && dialog_hit(&rows, 110, 372) == 2);
    assert(dialog_hit(&rows, 110, 357) == 1 && !dialog_hit(&rows, 110, 310));
    assert(!dialog_hit(&rows, 10, 427) && !dialog_hit(&rows, 110, 440));
    dialog_row(&rows, 103, 1, 2, 80, 694, 467, 49);
    assert(!dialog_visible(&rows, 104));
    assert(bl_cinematic_model("cinematic/Santa_Monica/Courtroom/Actor.mdl"));
    assert(bl_cinematic_model("MODELS\\Cinematic\\actor.mdl"));
    assert(!bl_cinematic_model("models/character/actor.mdl"));
    assert(!bl_cinematic_model("cinematics/actor.mdl"));
    bl_texture_probe("game/materials/sprites/VolumeLightA.ttz");
    assert(bl_take_texture_hint() == BL_DETAIL_BEAM);
    bl_texture_probe("game/materials/wood/beam.ttz");
    assert(bl_take_texture_hint() == BL_DETAIL_DEFAULT);
    bl_texture_probe("game/MATERIALS/Interface/menu.TTH");
    assert(bl_take_texture_hint() == BL_DETAIL_UI);
    assert(bl_take_texture_hint() == BL_DETAIL_DEFAULT);
    bl_texture_probe("game/materials/models/character/male/Shirt.ttz");
    assert(bl_take_texture_hint() == BL_DETAIL_MODEL);
    bl_texture_probe("game/materials/models/character/NPC/Unique/actor/body.ttz");
    assert(bl_take_texture_hint() == BL_DETAIL_CAST);
    bl_texture_probe("game/materials/models/character/NPC/Unique/actor/head.ttz");
    assert(bl_take_texture_hint() == BL_DETAIL_FACE);
    bl_texture_probe("game/materials/models/character/EYES/blue.ttz");
    assert(bl_take_texture_hint() == BL_DETAIL_FACE);
    bl_texture_probe("game/materials/models/character/Male_Head.TTH");
    bl_texture_probe("game/materials/world/brick.ttz");
    assert(bl_take_texture_hint() == BL_DETAIL_DEFAULT);
    bl_texture_probe("game/materials/models/character/Male_Face.ttz");
    int exists = 0;
    struct stat st;
#define PROBE(p) asset_probe("game", p, &st, &exists)
    assert(!PROBE("game/mod/save/slot") && !PROBE("game/mod/cfg/config.cfg"));
    assert(!PROBE("game2/mod/sound/a") && calls == 0);
    assert(PROBE("game/mod/models/a") == BL_ERROR_PATH_NOT_FOUND && calls == 2);
    assert(PROBE("game/mod/models/b") == BL_ERROR_PATH_NOT_FOUND && calls == 2);
    assert(PROBE("game/mod/sound/a") == BL_ERROR_FILE_NOT_FOUND && calls == 4);
    assert(PROBE("game/mod/sound/a") == BL_ERROR_FILE_NOT_FOUND && calls == 4);
    assert(PROBE("game/mod/sound/b") == BL_ERROR_FILE_NOT_FOUND && calls == 6);
    transient = 1;
    assert(!PROBE("game/mod/particles/fx") && !exists && calls == 7);
    transient = 0;
    assert(PROBE("game/mod/particles/fx") == BL_ERROR_PATH_NOT_FOUND && calls == 9);
    // A missing root handles any depth, without hiding other mods or folders.
    assert(PROBE("game/mod/materials/ui/art") == BL_ERROR_PATH_NOT_FOUND && calls == 10);
    assert(PROBE("game/mod/materials/world/brick/wall") == BL_ERROR_PATH_NOT_FOUND && calls == 10);
    assert(PROBE("game/base/materials/world/brick/wall") == BL_ERROR_PATH_NOT_FOUND && calls == 11);
    assert(!PROBE("game/mod/materials2/ui/art") && calls == 11);
    transient = 1;
    assert(!PROBE("game/mod/vdata/a/b") && calls == 13);
    transient = 0;
    assert(PROBE("game/mod/vdata/a/b") == BL_ERROR_PATH_NOT_FOUND && calls == 14);
    pthread_t tid;
    assert(!pthread_create(&tid, NULL, writer, NULL));
    assert(!pthread_join(tid, NULL));
    assert(!PROBE("game/mod/models/a") && exists && S_ISREG(st.st_mode) && calls == 15);
    exists = 0;
    assert(!PROBE("game/mod/materials/ui/art") && exists && S_ISREG(st.st_mode) && calls == 17);
    exists = 0;
    assert(!PROBE("game/mod/materials/ui/art") && exists && calls == 18);
    assert(bl_take_texture_hint() == BL_DETAIL_FACE);
    int before = calls;
    for (unsigned i = 0; i < 400; i++) {
        char file[64];
        snprintf(file, sizeof file, "game/patch/particles/p%u.txt", i);
        assert(PROBE(file) == BL_ERROR_FILE_NOT_FOUND);
    }
    assert(calls - before == 401);
    assets_changed();
    assert(PROBE("game/patch/particles/p399.txt") == BL_ERROR_FILE_NOT_FOUND);
    assert(calls - before == 403);
    return 0;
}
