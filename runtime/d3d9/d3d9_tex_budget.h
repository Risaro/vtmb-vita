#pragma once
#include "bl_texture_detail.h"

// Only the render thread mutates these counters. Old maps can remain
// referenced during loading. Charge their allocations against the live
// ceiling until the engine actually destroys them.
struct mip_budget {
    uint32_t epoch, live, current, classes[BL_DETAIL_COUNT];
};

static inline void mip_begin(struct mip_budget *b, uint32_t epoch)
{
    if (b->epoch != epoch)
        *b = (struct mip_budget){ .epoch = epoch, .live = b->live };
}

static inline void mip_resize(struct mip_budget *b, uint32_t epoch, unsigned detail,
                              uint32_t old, uint32_t size)
{
    b->live = b->live - old + size;
    if (epoch == b->epoch) {
        b->current = b->current - old + size;
        b->classes[detail] = b->classes[detail] - old + size;
    }
}

// Keep the early world uploads from consuming the space needed by the cast.
// Only spend extra CDRAM actually mapped by GXM, regardless of launch mode.
static inline uint32_t bl_texture_room(unsigned detail, uint32_t w, uint32_t h,
                                      uint32_t cdram, uint32_t free_bytes, uint32_t mips,
                                      uint32_t class_bytes, unsigned block_bytes, uint32_t limit)
{
    const uint32_t mb = 1u << 20;
    uint32_t extra = cdram > 64 * mb ? cdram - 64 * mb : 0;
    uint32_t room = mips > 13 * mb + extra / 2 || free_bytes < 8 * mb ? 16
                  : mips > 8 * mb + extra / 2 || free_bytes < 12 * mb ? 32
                  : mips > 4 * mb + extra / 4 ? 64 : limit ? limit : 128;
    // Interface icons can be among the last uploads on a large map.
    // They use a single level. Keep small symbols readable even after
    // the world has consumed its budget. The allocator can still retry.
    if (detail == BL_DETAIL_UI) {
        uint32_t target = w >= 8*h || h >= 8*w ? 1024 : w >= 4*h || h >= 4*w ? 512 :
                          class_bytes < 2 * mb + extra / 12 ? 256 : 128;
        if (room < target) room = target;
        return limit && room > limit ? limit : room;
    }
    if (block_bytes && mips < 13 * mb + extra / 2 && free_bytes >= 8 * mb && room < 64)
        room = 64;
    // Nearby world surfaces arrive late on a map change. Give them a
    // bounded share independent of the order of cast and UI uploads.
    if (detail == BL_DETAIL_DOOR || detail == BL_DETAIL_INTERIOR || detail == BL_DETAIL_PROP) {
        int door = detail == BL_DETAIL_DOOR;
        uint32_t budget = (door ? mb : detail == BL_DETAIL_PROP ? 3*mb/2 : 2*mb) + extra / 12;
        uint32_t target = door ? 512 : 256;
        if (block_bytes && free_bytes >= 6 * mb && mips < 13 * mb + extra / 2) {
            while ((w > h ? w : h) > target) {
                if (w > 1) w >>= 1;
                if (h > 1) h >>= 1;
            }
            while ((w > h ? w : h) > room && budget > class_bytes) {
                uint32_t bytes = ((w + 3) / 4) * ((h + 3) / 4) * block_bytes;
                if (bytes + bytes / 3 + 1024 <= budget - class_bytes) {
                    room = w > h ? w : h;
                    break;
                }
                if (w > 1) w >>= 1;
                if (h > 1) h >>= 1;
            }
        }
        return limit && room > limit ? limit : room;
    }
    int beam = detail == BL_DETAIL_BEAM;
    if (detail && free_bytes >= (beam ? 3 : 6) * mb && mips < (beam ? 18 : 16) * mb + extra / 2) {
        uint32_t want = beam ? 256
                      : detail == BL_DETAIL_FACE || detail == BL_DETAIL_CAST ? 256
                      : mips < 10 * mb + extra / 2 ? 128 : 64;
        if (room < want) room = want;
    }

    // Promote only compressed power-of-two chains. Include the smaller mips,
    // small-block padding and allocation alignment in the admission estimate.
    if (block_bytes && free_bytes >= 12 * mb && mips < 12 * mb + extra / 2) {
        uint32_t budget = detail == BL_DETAIL_FACE ? mb + extra / 8
                        : detail == BL_DETAIL_CAST ? 2 * mb + extra / 6
                        : detail == BL_DETAIL_MODEL ? extra / 8
                        : detail == BL_DETAIL_DEFAULT ? extra / 12 : 0;
        // Preserve more detail on models that arrive while there is still
        // room for the rest of the cast. Bound spending by live class bytes.
        if (free_bytes >= 22 * mb && mips < 10 * mb) {
            if (detail == BL_DETAIL_MODEL && class_bytes < mb && room < 256) room = 256;
            if (detail == BL_DETAIL_FACE && class_bytes < 3 * mb / 2 && room < 512) room = 512;
        }
        uint32_t side = w > h ? w : h;
        while (budget > class_bytes && side > room) {
            uint32_t bytes = ((w + 3) / 4) * ((h + 3) / 4) * block_bytes;
            bytes += bytes / 3 + 1024;
            if (bytes <= budget - class_bytes && bytes <= free_bytes - 10 * mb) {
                room = side;
                break;
            }
            if (w > 1) w >>= 1;
            if (h > 1) h >>= 1;
            side >>= 1;
        }
    }
    return limit && room > limit ? limit : room;
}

// During a changelevel the outgoing map can occupy the entire normal
// budget. Spend at most 6 MiB of overlap on compressed incoming mips.
// Keep the original pressure fallback for cards without geometry paging.
static inline uint32_t map_texture_room(const struct mip_budget *b, unsigned detail,
                                        uint32_t w, uint32_t h, uint32_t cdram, uint32_t left,
                                        unsigned block, uint32_t limit, int paging)
{
    const uint32_t mb = 1u << 20;
    uint32_t live = b->live, used = b->classes[detail];
    uint32_t room = bl_texture_room(detail, w, h, cdram, left, live, used, block, limit);
    if (!paging || !block || detail == BL_DETAIL_UI || b->current == live || left < 2*mb)
        return room;
    uint32_t extra = cdram > 64*mb ? (cdram - 64*mb)/2 : 0;
    uint32_t ceiling = 19*mb + extra;
    if (live >= ceiling) return room;
    uint32_t side = w > h ? w : h;
    uint32_t target = 64, budget = 3*mb/2;
    switch (detail) {
    case BL_DETAIL_FACE: target = 512; budget = 2*mb; break;
    case BL_DETAIL_MODEL:
    case BL_DETAIL_CAST: target = 256; budget = mb; break;
    case BL_DETAIL_DOOR: target = 256; budget = mb/2; break;
    case BL_DETAIL_INTERIOR:
    case BL_DETAIL_PROP: target = 128; budget = mb; break;
    default: break;
    }
    // Leave space for faces and outfits, which arrive after scenery.
    // A previous city can still occupy 18 MiB while the engine loads
    // the next interior. Share the reserve once per map, not per class.
    if (target < 256 && b->current >= mb) ceiling -= 2*mb;
    if (target < 256 && b->current < mb && ceiling - live > mb - b->current &&
        live >= ceiling - 2*mb)
        ceiling = live + mb - b->current;
    if (limit && target > limit) target = limit;
    while (side > room && live < ceiling && used < budget) {
        if (side <= target) {
            uint32_t bytes = ((w+3)/4) * ((h+3)/4) * block;
            bytes += bytes/3 + 1024;
            if (bytes <= budget - used && bytes <= ceiling - live)
                return side;
        }
        if (w > 1) w >>= 1;
        if (h > 1) h >>= 1;
        side >>= 1;
    }
    return room;
}
