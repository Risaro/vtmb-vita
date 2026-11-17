// The engine's model cache (Quake's Cache_Alloc/Free/Check/Flush, engine.dll 0x201147F0,
// 0x201146F0, 0x20114780, 0x201143A0), moved out of the hunk into the guest heap.
//
// On the PC the hunk (-heapsize) is ~100 MB and nearly all of it is this cache: 13 MB of
// level data plus whatever models were loaded. When the hunk is smaller the cache evicts by
// LRU, and the engine still holds pointers into evicted models (the bone-name compare in
// 0x20172C50 crashed on freed include models), so the console cannot just shrink it.
// Here each cache entry is its own heap block, so the hunk only holds level data and the
// models share the heap with everything else. Entries are evicted only when the heap is
// full (bl_heap_reclaim, from the allocator), oldest first, never the shared animation
// includes and never one used in the last frames.
//
// The block keeps the engine's cache_system_t header (0x5C bytes: size, user, name) in
// front of the data, since the engine never reads it but debug tools do.
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bl_vm.h"
#include "llasm_cpu.h"
#include "plat/plat.h"

#define HDR 0x5C
#define KEEP_FRAMES 30u

volatile uint32_t bl_frame_no;  // presented frames (d3d9_render_gl.c)

struct ent {
    struct ent *prev, *next;  // most recently used first
    uint32_t user, sys, size, last;
    int pinned;
    char name[64];
};

static struct ent head = {&head, &head};
static pthread_mutex_t lock;
static pthread_once_t once = PTHREAD_ONCE_INIT;
static uint32_t total, count, evicted;

uint32_t (*bl_heap_reclaim)(void);

static uint32_t arg(_cpu *cpu, int n) { return *(const uint32_t *)REG2PTR(esp + 4 * n); }
static uint32_t *g32(uint32_t g) { return (uint32_t *)bl_g2h(g); }

static void unlink_ent(struct ent *e) { e->prev->next = e->next, e->next->prev = e->prev; }
static void push_front(struct ent *e) { e->next = head.next, e->prev = &head, head.next->prev = e, head.next = e; }

static struct ent *ent_of(uint32_t data) { return *(struct ent **)bl_g2h(data - HDR + 0x48); }

static void drop(struct ent *e)
{
    *g32(e->user) = 0;
    unlink_ent(e);
    total -= e->size, count--;
    *(struct ent **)bl_g2h(e->sys + 0x48) = NULL;
}

// Called by the guest allocator with its lock held when a block does not fit: evicts one
// entry and returns its block for the allocator to free (0: nothing evictable).
static uint32_t reclaim(void)
{
    if (pthread_mutex_trylock(&lock)) return 0;
    uint32_t frame = bl_frame_no, sys = 0;
    for (struct ent *e = head.prev; e != &head; e = e->prev) {
        if (e->pinned || frame - e->last < KEEP_FRAMES) continue;
        plat_log("[cache] evict %s (%u KiB; %u entries, %u MiB left)", e->name, e->size >> 10, count - 1,
                 (total - e->size) >> 20);
        sys = e->sys;
        drop(e);
        free(e);
        evicted++;
        break;
    }
    pthread_mutex_unlock(&lock);
    return sys;
}

static void init(void)
{
    pthread_mutexattr_t a;
    pthread_mutexattr_init(&a);
    pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&lock, &a);
    bl_heap_reclaim = reclaim;
}

// void *Cache_Alloc(cache_user_t *c, int size, const char *name)
void bl_engine_CacheAlloc(_cpu *cpu)
{
    pthread_once(&once, init);
    uint32_t user = arg(cpu, 1), size = arg(cpu, 2), name = arg(cpu, 3);
    const char *nm = name ? (const char *)bl_g2h(name) : "";
    if (*g32(user)) bl_fatal("Cache_Alloc: already allocated (%s)", nm);
    if ((int32_t)size <= 0) bl_fatal("Cache_Alloc: size %d (%s)", (int)size, nm);
    struct ent *e = calloc(1, sizeof *e);
    if (!e) bl_fatal("Cache_Alloc: out of host memory");
    pthread_mutex_lock(&lock);
    uint32_t sys = bl_guest_malloc(HDR + size);
    if (!sys) {
        pthread_mutex_unlock(&lock);
        bl_fatal("Cache_Alloc: out of memory for %s (%u bytes; cache %u entries, %u MiB)", nm, size, count,
                 total >> 20);
    }
    memset(bl_g2h(sys), 0, HDR);
    *g32(sys) = HDR + size;
    *g32(sys + 4) = user;
    strncpy((char *)bl_g2h(sys + 8), nm, 63);
    *(struct ent **)bl_g2h(sys + 0x48) = e;
    strncpy(e->name, nm, 63);
    e->user = user, e->sys = sys, e->size = size, e->last = bl_frame_no;
    e->pinned = strstr(nm, "shared/") != NULL;
    push_front(e);
    total += size, count++;
    *g32(user) = sys + HDR;
    pthread_mutex_unlock(&lock);
    eax = sys + HDR;
}

// void Cache_Free(cache_user_t *c)
void bl_engine_CacheFree(_cpu *cpu)
{
    pthread_once(&once, init);
    uint32_t user = arg(cpu, 1);
    pthread_mutex_lock(&lock);
    uint32_t data = *g32(user);
    if (data) {
        struct ent *e = ent_of(data);
        uint32_t sys = data - HDR;
        if (e) drop(e), free(e);
        else *g32(user) = 0;
        bl_guest_free(sys);
    }
    pthread_mutex_unlock(&lock);
}

// void *Cache_Check(cache_user_t *c)
void bl_engine_CacheCheck(_cpu *cpu)
{
    uint32_t user = arg(cpu, 1);
    uint32_t data = *g32(user);
    if (data) {
        pthread_once(&once, init);
        pthread_mutex_lock(&lock);
        struct ent *e = ent_of(data);
        if (e) {
            e->last = bl_frame_no;
            if (head.next != e) unlink_ent(e), push_front(e);
        }
        pthread_mutex_unlock(&lock);
    }
    eax = data;
}

// void Cache_Flush(void)
void bl_engine_CacheFlush(_cpu *cpu)
{
    (void)cpu;
    pthread_once(&once, init);
    pthread_mutex_lock(&lock);
    uint32_t n = count, mb = total >> 20;
    while (head.next != &head) {
        struct ent *e = head.next;
        uint32_t sys = e->sys;
        drop(e);
        free(e);
        bl_guest_free(sys);
    }
    pthread_mutex_unlock(&lock);
    plat_log("[cache] flush: %u entries, %u MiB (evicted so far %u)", n, mb, evicted);
}
