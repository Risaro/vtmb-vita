#pragma once
#include <stdint.h>

// CHudDialog lays out up to four answers from the bottom up. Keep only the
// measured bounds, never a reference to a client panel across frames.
struct dialog_rows {
    unsigned long frame;
    int count, left, right, y[5];
};

static inline void dialog_row(struct dialog_rows *r, unsigned long frame, int index, int count,
                              int left, int width, int bottom, int offset)
{
    if (count < 1 || count > 4 || index < 0 || index >= count) return;
    if (index == count - 1) {
        *r = (struct dialog_rows){ .frame = frame, .left = left, .right = left + width };
        r->y[count] = bottom - 50 * 480 / 768;
    }
    if (r->frame != frame || offset < 0 || offset > 480) return;
    r->y[index] = bottom - offset;
    if (!index) {
        for (int i = 0; i < count; i++) if (r->y[i] >= r->y[i+1]) return;
        r->count = count;
    }
}

// One alternate frame may replay the HUD. Expire immediately after that.
static inline int dialog_visible(const struct dialog_rows *r, unsigned long frame)
{
    return frame - r->frame <= 2 ? r->count : 0;
}

static inline int dialog_hit(const struct dialog_rows *r, int x, int y)
{
    if (x >= r->left && x < r->right)
        for (int i = 0; i < r->count; i++)
            if (y >= r->y[i] && y < r->y[i+1]) return i + 1;
    return 0;
}
#ifdef BL_VITA
extern struct dialog_rows vita_replies;
#endif

struct use_icon {
    unsigned long frame;
    int x, y, w, h;
};

static inline int use_icon_hit(const struct use_icon *icon, unsigned long frame, int x, int y)
{
    // Allow a finger to overlap the sprite rim. Ignore stale HUD replays.
    return frame - icon->frame <= 2 && icon->w > 0 && icon->h > 0 &&
           x >= icon->x - 10 && x < icon->x + icon->w + 10 &&
           y >= icon->y - 10 && y < icon->y + icon->h + 10;
}
#ifdef BL_VITA
extern struct use_icon vita_use_icon;
extern unsigned long vita_barter_frame;
struct loot_press { unsigned long frame; int x, y, pending; };
extern struct loot_press vita_loot;
#endif
