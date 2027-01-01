#pragma once
#include "bl_texture_detail.h"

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
