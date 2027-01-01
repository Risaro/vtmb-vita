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
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "bl_studio_detail.h"

#include "bl_vm.h"
#include "llasm_cpu.h"
#include "plat/plat.h"

#define HDR 0x5C
#define KEEP_FRAMES 30u

static _Atomic uint32_t frame_no, map_epoch;

uint32_t bl_cache_map_epoch(void)
{
    return atomic_load_explicit(&map_epoch, memory_order_relaxed);
}

void bl_cache_present(void)
{
    atomic_fetch_add_explicit(&frame_no, 1, memory_order_relaxed);
}

static uint32_t frame_now(void)
{
    return atomic_load_explicit(&frame_no, memory_order_relaxed);
}

#ifdef BL_GAMEOS
// Cache_Check can visit the same animation many times in a frame. Only
// remember which handles we already moved to the LRU head this frame.
// Always read the current guest pointer, never dereference a saved entry.
struct visit { uint32_t user, data, frame; };
struct visits { unsigned hits, checks, past_hits, past_checks; };
static _Thread_local struct visit worker_slots[64];
static struct visit main_slots[512];
static int wide_visits;
static _Thread_local struct visits worker_visits;
static struct visits game_visits;
static void *game_cpu;
static int skip_repeats, stats;

void bl_cache_window(unsigned frame)
{
    static unsigned old_hits, old_checks;
    if (!stats || !skip_repeats || !game_cpu || bl_thread_cpu != game_cpu) return;
    unsigned hits = game_visits.past_hits + game_visits.hits;
    unsigned checks = game_visits.past_checks + game_visits.checks;
    plat_log("[visits] frame %u slots %u checks %u hits %u", frame, wide_visits ? 512u : 64u,
             checks - old_checks, hits - old_hits);
    old_hits = hits;
    old_checks = checks;
}

void bl_cache_main_cpu(void *cpu)
{
    game_cpu = cpu;
}
#endif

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
    __atomic_store_n(g32(e->user), 0, __ATOMIC_RELEASE);
    unlink_ent(e);
    total -= e->size, count--;
    *(struct ent **)bl_g2h(e->sys + 0x48) = NULL;
}

// Called by the guest allocator with its lock held when a block does not fit: evicts one
// entry and returns its block for the allocator to free (0: nothing evictable).
static uint32_t reclaim(void)
{
    if (pthread_mutex_trylock(&lock)) return 0;
    uint32_t frame = frame_now(), sys = 0;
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
    pthread_mutexattr_destroy(&a);
#ifdef BL_GAMEOS
    const char *opt = getenv("BL_CACHE_FRAME");
    // The visit table only needs the guest pointer and the frame clock.
    // It works on stock firmware and Vita3K as well as under GameOS.
    skip_repeats = opt ? atoi(opt) : (!plat_gameos_active || plat_gameos_fast);
    stats = getenv("BL_FRAME_STATS") != NULL;
    const char *entries = getenv("BL_CACHE_SLOTS");
    wide_visits = entries && !strcmp(entries, "512");
#endif
    bl_heap_reclaim = reclaim;
}

// A bulk read from a different BSP marks a new working set. Retire
// unused scene-specific data before the next map populates the cache.
// Keep the usual protection window and pinned includes. Cache_Flush is
// reserved for the engine: active models can still reference their bones.
void bl_cache_map_read(const char *map)
{
    static char current[128];
    if (!map || !*map || strlen(map) >= sizeof current) return;
    pthread_once(&once, init);
    pthread_mutex_lock(&lock);
    if (strcasecmp(map, current)) {
        uint32_t now = frame_now(), bytes = 0, removed = 0;
        if (*current) {
            for (struct ent *e = head.prev, *prev; e != &head; e = prev) {
                prev = e->prev;
                if (e->pinned || now - e->last < KEEP_FRAMES) continue;
                if (!bl_cinematic_model(e->name) && strncasecmp(e->name, "models/scenery/", 15)) continue;
                uint32_t sys = e->sys;
                bytes += e->size;
                removed++;
                drop(e);
                free(e);
                bl_guest_free(sys);
            }
        }
        plat_log("[transition] %s -> %s: released %u cold entries, %u KiB; kept %u entries, %u KiB",
                 *current ? current : "start", map, removed, bytes >> 10, count, total >> 10);
        strcpy(current, map);
        atomic_fetch_add_explicit(&map_epoch, 1, memory_order_relaxed);
    }
    pthread_mutex_unlock(&lock);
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
    e->user = user, e->sys = sys, e->size = size, e->last = frame_now();
    e->pinned = strstr(nm, "shared/") != NULL;
    push_front(e);
    total += size, count++;
    __atomic_store_n(g32(user), sys + HDR, __ATOMIC_RELEASE);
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
        else __atomic_store_n(g32(user), 0, __ATOMIC_RELEASE);
        bl_guest_free(sys);
    }
    pthread_mutex_unlock(&lock);
}

// void *Cache_Check(cache_user_t *c)
void bl_engine_CacheCheck(_cpu *cpu)
{
    uint32_t user = arg(cpu, 1);
    uint32_t data = __atomic_load_n(g32(user), __ATOMIC_ACQUIRE);
    if (data) {
#ifdef BL_GAMEOS
        struct visit *v = NULL;
        if (skip_repeats) {
            struct visits *table = cpu == game_cpu ? &game_visits : &worker_visits;
            unsigned slot = ((user >> 4) ^ (user >> 10)) & 63;
            if (cpu != game_cpu) v = &worker_slots[slot];
            else if (wide_visits) v = &main_slots[((user >> 2) ^ (user >> 11)) & 511];
            else v = &main_slots[slot];
            if (stats && ++table->checks == 100000) {
                plat_log("[cache] skipped %u repeated LRU updates in %u checks", table->hits, table->checks - 1);
                table->past_checks += table->checks - 1;
                table->past_hits += table->hits;
                table->hits = 0;
                table->checks = 1;
            }
            if (v->data == data && v->user == user && v->frame == frame_now()) {
                if (stats) table->hits++;
                eax = data;
                return;
            }
        }
#endif
        pthread_once(&once, init);
        pthread_mutex_lock(&lock);
        // Reclamation may have run between the first read and taking the lock.
        data = *g32(user);
        struct ent *e = data ? ent_of(data) : NULL;
        if (e) {
            e->last = frame_now();
            if (head.next != e) unlink_ent(e), push_front(e);
#ifdef BL_GAMEOS
            if (v) *v = (struct visit){user, data, e->last};
#endif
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
