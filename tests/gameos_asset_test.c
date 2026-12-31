// Count simulated card lookups and verify that a writer invalidates a reader's misses.
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <string.h>
#include <sys/stat.h>
static int calls, created, transient;
static int card_stat(const char *path, struct stat *st)
{
    calls++;
    if (created && !strcmp(path, "game/mod/models/a")) {
        st->st_mode = S_IFREG;
        return 0;
    }
    if (!strcmp(path, "game/mod/sound")) {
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
    bl_texture_probe("game/MATERIALS/Interface/menu.TTH");
    assert(bl_take_texture_hint() == BL_DETAIL_UI);
    assert(bl_take_texture_hint() == BL_DETAIL_DEFAULT);
    bl_texture_probe("game/materials/models/character/male/Shirt.ttz");
    assert(bl_take_texture_hint() == BL_DETAIL_MODEL);
    bl_texture_probe("game/materials/models/character/EYES/blue.ttz");
    assert(bl_take_texture_hint() == BL_DETAIL_FACE);
    bl_texture_probe("game/materials/models/character/Male_Head.TTH");
    bl_texture_probe("game/materials/world/floor.ttz");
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
    pthread_t tid;
    assert(!pthread_create(&tid, NULL, writer, NULL));
    assert(!pthread_join(tid, NULL));
    assert(!PROBE("game/mod/models/a") && exists && S_ISREG(st.st_mode) && calls == 10);
    assert(bl_take_texture_hint() == BL_DETAIL_FACE);
    return 0;
}
