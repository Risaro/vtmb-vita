#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "d3d9_buffer_store.h"

enum { N = 1525 };
static struct buffer_slot slots[N];
static unsigned traversed;
static unsigned char expected[N][64];

static void save(struct buffer_store *s, unsigned index, uint32_t size)
{
    struct buffer_slot *slot = &slots[index];
    uint32_t offset = 0;
    for (struct buffer_slot *p = s->first; p && p->offset - offset < size; p = p->next) {
        ++traversed;
        offset = p->offset + p->size;
    }
    for (unsigned j = 0; j < size; j++) expected[index][j] = (unsigned char)(index * 27 + j * 7 + size);
    assert(buffer_save(s, slot, expected[index], size, NULL));
    assert(slot->offset == offset && slot->size == size);
    assert(buffer_save(s, slot, expected[index], size, NULL));
    unsigned char data[64];
    assert(buffer_load(s, slot, data) && !memcmp(data, expected[index], size));
}

int main(void)
{
    struct buffer_store store = { .file = tmpfile() };
    assert(store.file);
    for (unsigned i = 0; i < N; i++) save(&store, i, 1 + i % 64);
    assert(traversed == N * (N-1) / 2);
    printf("contiguous reference visits %u\n", traversed);
#ifdef CHECK_APPEND
    assert(store.saved_steps == traversed);
#endif
    buffer_discard(&store, &slots[N-1]);
    save(&store, N-1, 34);
    uint32_t seed = 0x739ab;
    for (unsigned i = 0; i < 8192; i++) {
        seed = seed * 1664525u + 1013904223u;
        unsigned index = seed % N;
        if (slots[index].size) buffer_discard(&store, &slots[index]);
        else save(&store, index, 1 + (seed >> 26));
    }
    uint32_t live = 0;
    for (unsigned i = 0; i < N; i++) {
        if (!slots[i].size) continue;
        unsigned char data[64];
        assert(buffer_load(&store, &slots[i], data));
        assert(!memcmp(data, expected[i], slots[i].size));
        live += slots[i].size;
    }
    assert(live == store.live);
    for (unsigned i = N; i--;) buffer_discard(&store, &slots[i]);
    assert(!store.first && !store.live);
#ifdef CHECK_APPEND
    assert(!store.last && !store.count);
    printf("avoided %u of %u buffer visits\n",store.saved_steps,traversed);
#endif
    fclose(store.file);
}
