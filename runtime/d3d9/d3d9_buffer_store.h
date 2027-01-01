#pragma once
#include <stdint.h>
#include <stdio.h>

// A temporary backing file for static geometry. The renderer is the only
// owner. Offsets are valid only in this process, never after a restart.
struct buffer_slot {
    struct buffer_slot *next;
    uint32_t offset, size;
};
struct buffer_store {
    FILE *file;
    struct buffer_slot *first;
    uint32_t live;
    int failed;
};

static inline void buffer_discard(struct buffer_store *store, struct buffer_slot *slot)
{
    if (!slot->size) return;
    struct buffer_slot **p = &store->first;
    while (*p && *p != slot) p = &(*p)->next;
    if (*p) {
        *p = slot->next;
        store->live -= slot->size;
    }
    *slot = (struct buffer_slot){0};
}

// First fit reuses the space left by the previous level. Keep the resident
// copy on any failure, including a short write on a full card.
static inline int buffer_save(struct buffer_store *store, struct buffer_slot *slot,
                              const void *data, uint32_t size, const char *path)
{
    const uint32_t limit = 128u << 20;
    if (slot->size) return slot->size == size;
    if (store->failed || !size || size > limit) return 0;
    uint32_t offset = 0;
    struct buffer_slot **p = &store->first;
    while (*p && (*p)->offset - offset < size) {
        offset = (*p)->offset + (*p)->size;
        p = &(*p)->next;
    }
    if (size > limit - offset) return 0;
    if (!store->file) store->file = fopen(path, "w+b");
    if (!store->file || fseek(store->file, offset, SEEK_SET) ||
        fwrite(data, 1, size, store->file) != size || fflush(store->file)) {
        store->failed = 1;
        return 0;
    }
    *slot = (struct buffer_slot){ *p, offset, size };
    *p = slot;
    store->live += size;
    return 1;
}

static inline int buffer_load(struct buffer_store *store, const struct buffer_slot *slot, void *data)
{
    return store->file && slot->size && !fseek(store->file, slot->offset, SEEK_SET) &&
           fread(data, 1, slot->size, store->file) == slot->size;
}
