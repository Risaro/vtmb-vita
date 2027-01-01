// Short-lived negative lookups for loose assets before the engine tries its packs.
// Included by bl_kernel32.c only. A guest mutation invalidates every thread's entries.
#pragma once
#include <errno.h>
#include <stdatomic.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include "bl_win32.h"

static _Atomic unsigned asset_generation;

static void assets_changed(void)
{
    atomic_fetch_add(&asset_generation, 1);
}

// Return a definite Windows error, or zero to use the usual stat/open path.
// Never cache a successful file lookup or an ambiguous I/O failure.
static unsigned asset_probe(const char *root, const char *path, struct stat *st, int *exists)
{
    struct miss { char key[192]; size_t len; unsigned error; };
    static _Thread_local struct miss recent[8];
    // Base assets often exist only inside packs. Keep directory checks
    // separate so misses on individual loose files cannot evict them.
    struct directory { char key[96]; size_t len; int missing; };
    static _Thread_local struct directory roots[12];
    static _Thread_local unsigned next_root;
    static _Thread_local unsigned seen, cursor;
    size_t base = strlen(root);
    if (!base || strncmp(path, root, base) || path[base] != '/') return 0;
    const char *sub = strchr(path + base + 1, '/');
    if (!sub || (strncasecmp(sub, "/materials/", 11) && strncasecmp(sub, "/models/", 8) &&
                 strncasecmp(sub, "/particles/", 11) && strncasecmp(sub, "/sound/", 7) &&
                 strncasecmp(sub, "/vdata/", 7))) return 0;
    size_t n = strlen(path), parent = (size_t)(strrchr(path, '/') - path);
    if (n >= sizeof recent[0].key || parent + 1 == n) return 0;
    unsigned gen = atomic_load(&asset_generation);
    if (seen != gen) {
        memset(recent, 0, sizeof recent);
        memset(roots, 0, sizeof roots);
        seen = gen;
    }
    size_t top = (size_t)(strchr(sub + 1, '/') - path);
    int flat = top == parent && !strncasecmp(sub, "/particles/", 11);
    int known_parent = 0;
    if ((top < parent || flat) && top < sizeof roots[0].key) {
        unsigned i;
        for (i = 0; i < 12; i++) {
            if (roots[i].len == top && !memcmp(roots[i].key, path, top)) {
                if (roots[i].missing) return BL_ERROR_PATH_NOT_FOUND;
                known_parent = flat;
                break;
            }
        }
        if (i == 12 && !flat) {
            char dir[sizeof roots[0].key];
            memcpy(dir, path, top);
            dir[top] = 0;
            int missing = stat(dir, st) != 0;
            if (missing ? errno == ENOENT : S_ISDIR(st->st_mode)) {
                struct directory *r = &roots[next_root++ % 12];
                memcpy(r->key, dir, top);
                r->len = top;
                r->missing = missing;
                if (missing) return BL_ERROR_PATH_NOT_FOUND;
            }
        }
    }
    for (unsigned i = 0; i < 8; i++) {
        struct miss *m = &recent[i];
        if (m->len == (m->error == BL_ERROR_PATH_NOT_FOUND ? parent : n) && !memcmp(m->key, path, m->len))
            return m->error;
    }
    if (!stat(path, st)) {
        *exists = 1;
        return 0;
    }
    if (errno != ENOENT) return 0;
    unsigned error = BL_ERROR_FILE_NOT_FOUND;
    if (!known_parent) {
        char dir[sizeof recent[0].key];
        memcpy(dir, path, parent);
        dir[parent] = 0;
        if (stat(dir, st)) {
            if (errno != ENOENT) return 0;
            error = BL_ERROR_PATH_NOT_FOUND;
            n = parent;
        } else if (!S_ISDIR(st->st_mode)) return 0;
        else if (flat && top < sizeof roots[0].key) {
            struct directory *r = &roots[next_root++ % 12];
            memcpy(r->key, dir, top);
            r->len = top;
            r->missing = 0;
        }
    }
    struct miss *m = &recent[cursor++ % 8];
    memcpy(m->key, path, n);
    m->len = n;
    m->error = error;
    return error;
}
