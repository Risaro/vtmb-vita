// Guest heap and CPU state. See bl_vm.h.
#include "bl_vm.h"

#include <pthread.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "bl_bulk.h"
#include "bl_memstat.h"

#include "llasm_cpu.h"
#include "plat.h"

uint32_t X86_InterruptFlag;  // used by llasm_pushx.c (pushfd/popfd)

// The guest heap: a few big blocks from the platform, each a dlmalloc mspace
// (third_party/dlmalloc, bl_heap_dl.c), so freed memory coalesces and serves any later
// size. Each allocation has a 16-byte header: magic, the requested size.
#include "bl_heap_dl.h"
#define MAX_ARENAS 32
static struct { uint8_t *base, *end; mspace ms; } arenas[MAX_ARENAS];
static int narenas;
static int compact_heap, allow_pressure;
int bl_heap_compact(void) { return compact_heap; }
#define HDR 16
#define MAGIC 0xB10C4EA9u

_Noreturn void bl_fatal(const char *fmt, ...)
{
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    plat_log("bloodlines runtime: %s", buf);
    abort();
}

#if !defined(BL_HEAP_MB) && defined(BL_VITA)
#define BL_HEAP_MB 320  // the most: plat_heap_block gives what RAM allows
#endif
#ifndef BL_HEAP_MB
#define BL_HEAP_MB 1024
#endif
#ifdef BL_VITA
#define BL_GROW_MB_DEFAULT 40
#else
#define BL_GROW_MB_DEFAULT 0
#endif
#define GROW_MIN (4u << 20)  // a realloc to at least this size moves to the grow arena
static int grow_arena = -1, cdram_arena = -1;
#ifdef BL_VITA
#define BL_SMALL_MB_DEFAULT 40
#else
#define BL_SMALL_MB_DEFAULT 0
#endif
#define SMALL_MAX (256u << 10)  // allocations below this go to the small arena first
static int small_arena = -1, large_arena = -1;
#define LARGE_MIN (8u << 20)

void bl_vm_init(void)
{
    uint32_t want = (uint32_t)BL_HEAP_MB << 20, total = 0;
#ifdef BL_GAMEOS
    // plat_heap_block sizes each arena from actual free memory minus the renderer reserve.
    if (plat_gameos_active) want = UINT32_MAX;
#endif
    const char *env = getenv("BL_HEAP_MB");
    if (env && atoi(env) > 0) want = (uint32_t)atoi(env) << 20;
    while (total < want && narenas < MAX_ARENAS) {
        uint32_t got = 0;
        uint8_t *p = plat_heap_block(want - total, &got);
        if (!p || got < (4u << 20)) break;
        uint8_t *base = (uint8_t *)(((uintptr_t)p + 15) & ~(uintptr_t)15);
        arenas[narenas].base = base;
        arenas[narenas++].end = p + got;
        total += got;
    }
    if (!narenas) bl_fatal("could not reserve the guest heap");
    // BL_GROW_MB: an arena of its own for blocks that keep growing by realloc. vampire's
    // 382 KB-element CUtlRBTree reallocates up to ~30 MB step by step; in the shared arenas
    // each step needs old + new contiguous, which a fragmented console heap no longer has
    // (NULL -> crash while loading a map). Alone in its arena the block grows in place.
    uint32_t grow_mb = BL_GROW_MB_DEFAULT;
    const char *ge = getenv("BL_GROW_MB");
    if (ge) grow_mb = (uint32_t)atoi(ge);
    if (grow_mb > (UINT32_MAX >> 20) - 32u) grow_mb = 0;
    int use_cold = grow_mb && narenas < MAX_ARENAS;
#ifdef BL_GAMEOS
    // A cached grow arena frees CDRAM for GXM. Keep at least 280 MiB
    // for other allocations (including the small arena) on large heaps.
    if (plat_gameos_active && (size_t)(arenas[0].end - arenas[0].base) >> 20 >= 280u + grow_mb)
        use_cold = 0;
#endif
    uint8_t *cold = use_cold ? plat_cold_block(grow_mb << 20) : NULL;
    if (cold) {
        arenas[narenas].base = cold;
        arenas[narenas].end = cold + ((size_t)grow_mb << 20);
        grow_arena = narenas++;
        cdram_arena = grow_arena;
        total += grow_mb << 20;
    } else if (grow_mb && narenas < MAX_ARENAS && (uint32_t)(arenas[0].end - arenas[0].base) > ((grow_mb + 32u) << 20)) {
        arenas[narenas].base = arenas[0].end - ((size_t)grow_mb << 20);
        arenas[narenas].end = arenas[0].end;
        arenas[0].end = arenas[narenas].base;
        grow_arena = narenas++;
    }
    // BL_SMALL_MB: small allocations get an arena of their own. Mixed with the big ones
    // (models, the hunk, textures' RAM copies) they leave the big blocks' holes peppered,
    // and a 3 MB model no longer fits with 20 MB free in a thousand pieces.
    // A compact GXM heap needs room for level transitions while the
    // previous scene is still live. Leave larger GameOS heaps unchanged.
    const char *gxm = getenv("BL_GXM");
    compact_heap = gxm && atoi(gxm) && total >= (256u << 20) && total < (280u << 20);
    allow_pressure = compact_heap && !env;
    uint32_t small_mb = compact_heap ? 34 : BL_SMALL_MB_DEFAULT;
    const char *se = getenv("BL_SMALL_MB");
    if (se) {
        unsigned long value = strtoul(se, NULL, 10);
        if (value <= (UINT32_MAX >> 20) - 32u) small_mb = (uint32_t)value;
    }
    if (small_mb && narenas < MAX_ARENAS && (uint32_t)(arenas[0].end - arenas[0].base) > ((small_mb + 32u) << 20)) {
        arenas[narenas].base = arenas[0].end - ((size_t)small_mb << 20);
        arenas[narenas].end = arenas[0].end;
        arenas[0].end = arenas[narenas].base;
        small_arena = narenas++;
    }
    // A ~6 MiB animation can coexist with a 4,209,504 byte save buffer.
    // Keep a contiguous extent for both across scene changes. It
    // remains available to ordinary requests after cold cache entries are
    // reclaimed. Carve this from an existing block, never from GPU memory.
    const char *le = getenv("BL_LARGE_MB");
    unsigned long large_mb = le ? strtoul(le, NULL, 10) : compact_heap ? 11 : 0;
    if (large_mb > 8 && large_mb <= 64 && narenas < MAX_ARENAS &&
        (size_t)(arenas[0].end - arenas[0].base) > ((large_mb + 64u) << 20)) {
        arenas[narenas].base = arenas[0].end - (large_mb << 20);
        arenas[narenas].end = arenas[0].end;
        arenas[0].end = arenas[narenas].base;
        large_arena = narenas++;
    }
    for (int i = 0; i < narenas; i++) {
        arenas[i].ms = create_mspace_with_base(arenas[i].base, (size_t)(arenas[i].end - arenas[i].base), 0);
        if (!arenas[i].ms) bl_fatal("could not set up guest heap block %d", i);
    }
    plat_log("[heap] %d blocks, %u MiB", narenas, total >> 20);
    if (compact_heap) plat_log("[heap] compact GXM, small %u MiB, large %lu MiB",
                               small_arena >= 0 ? small_mb : 0, large_arena >= 0 ? large_mb : 0ul);
#ifdef BL_GAMEOS
    if (plat_gameos_active)
        plat_log("[gameos] guest RAM %u MiB, grow %u MiB in %s",
                 (total >> 20) - (cold ? grow_mb : 0), grow_arena < 0 ? 0 : grow_mb,
                 cold ? "CDRAM" : "RAM");
#endif
}

static pthread_mutex_t heap_lock = PTHREAD_MUTEX_INITIALIZER;
extern _Thread_local void *bl_thread_cpu;
static uint32_t bigs[4096], bigs_ret[4096][8];
static int nbig;
extern char __executable_start[] __attribute__((weak)), etext[] __attribute__((weak));

// Live tagged allocations (BL_HEAP_BIG), largest first.
static void heap_report_unlocked(void)
{
    uint64_t total = 0;
    for (int i = 0; i < nbig; i++) {
        int dup = 0;
        for (int j = i + 1; j < nbig && !dup; j++) dup = bigs[j] == bigs[i];  // the later entry is the live one
        if (dup) continue;
        uint8_t *b = (uint8_t *)bl_g2h(bigs[i]) - HDR;
        if (*(uint32_t *)b != MAGIC || !*(uint32_t *)(b + 12)) continue;
        total += *(uint32_t *)(b + 8);
        plat_log("[heapbig] %8u KiB ret %08x %08x %08x %08x %08x %08x %08x %08x", *(uint32_t *)(b + 8) >> 10,
                 bigs_ret[i][0], bigs_ret[i][1], bigs_ret[i][2], bigs_ret[i][3], bigs_ret[i][4], bigs_ret[i][5],
                 bigs_ret[i][6], bigs_ret[i][7]);
    }
    plat_log("[heapbig] total %u MiB", (uint32_t)(total >> 20));
}

void bl_heap_report(void)
{
    pthread_mutex_lock(&heap_lock);
    heap_report_unlocked();
    pthread_mutex_unlock(&heap_lock);
}
static uint64_t live_bytes, live_peak;  // requested bytes handed out, for the stats

static int arena_of(const uint8_t *p)
{
    for (int i = 0; i < narenas; i++)
        if (p >= arenas[i].base && p < arenas[i].end) return i;
    return -1;
}

// Only render-thread temporaries. Keep these out of the model eviction path
// and off the grow arena, which needs contiguous space for the item table.
void *bl_scratch_alloc(size_t bytes)
{
    void *p = NULL;
    pthread_mutex_lock(&heap_lock);
    for (int i = 0; i < narenas && !p; i++)
        if (i != grow_arena && i != small_arena && i != large_arena) p = mspace_malloc(arenas[i].ms, bytes);
    if (!p && small_arena >= 0) p = mspace_malloc(arenas[small_arena].ms, bytes);
    pthread_mutex_unlock(&heap_lock);
    return p;
}

void bl_scratch_free(void *ptr)
{
    if (!ptr) return;
    pthread_mutex_lock(&heap_lock);
    int i = arena_of(ptr);
    if (i < 0 || i == grow_arena) bl_fatal("invalid render scratch block");
    mspace_free(arenas[i].ms, ptr);
    pthread_mutex_unlock(&heap_lock);
}

static void heap_usage(uint32_t *used, uint32_t *total, int skip)
{
    uint64_t u = 0, t = 0;
    for (int i = 0; i < narenas; i++) {
        if (i == skip) continue;
        struct mallinfo mi = mspace_mallinfo(arenas[i].ms);
        u += mi.uordblks;
        t += arenas[i].end - arenas[i].base;
    }
    *used = (uint32_t)u;
    *total = (uint32_t)t;
}

void bl_guest_heap_usage(uint32_t *used, uint32_t *total)
{
    heap_usage(used, total, -1);
}

void bl_guest_ram_usage(uint32_t *used, uint32_t *total)
{
    pthread_mutex_lock(&heap_lock);
    heap_usage(used, total, cdram_arena);
    pthread_mutex_unlock(&heap_lock);
}

// One line per arena: how much of the slow CDRAM one (grow) is in use.
void bl_heap_arenas_log(void)
{
    pthread_mutex_lock(&heap_lock);
    for (int i = 0; i < narenas; i++) {
        struct mallinfo mi = mspace_mallinfo(arenas[i].ms);
        plat_log("[heap] arena %d%s: %u of %u KiB in use", i, i == grow_arena ? " (grow)" : i == small_arena ? " (small)" : i == large_arena ? " (large)" : "",
                 (unsigned)(mi.uordblks >> 10), (unsigned)((arenas[i].end - arenas[i].base) >> 10));
    }
    pthread_mutex_unlock(&heap_lock);
}

// Every chunk of every arena, for BL_MEM_STATS.
void bl_heap_walk(void (*fn)(void *, size_t, int))
{
    pthread_mutex_lock(&heap_lock);
    for (int i = 0; i < narenas; i++) bl_mspace_walk(arenas[i].ms, fn);
    pthread_mutex_unlock(&heap_lock);
}

int bl_heap_arena(int i, uint32_t *base, uint32_t *size)
{
    if (i < 0 || i >= narenas) return -1;
    *base = bl_h2g(arenas[i].base);
    *size = (uint32_t)(arenas[i].end - arenas[i].base);
    return 0;
}

void bl_guest_heap_stats(uint32_t *live, uint32_t *peak, uint32_t *bump)
{
    uint32_t total;
    pthread_mutex_lock(&heap_lock);
    bl_guest_heap_usage(bump, &total);
    *live = (uint32_t)live_bytes, *peak = (uint32_t)live_peak;
    pthread_mutex_unlock(&heap_lock);
}

static void bl_guest_free_unlocked(uint32_t addr);

// Small blocks: the small arena, then the rest. Big ones: the shared arenas, the grow
// arena and then the small arena. The reserved extent is available to
// large assets first and to other allocations as a last resort.
static uint8_t *arena_alloc(uint32_t size)
{
    size_t n = (size_t)size + HDR;
    uint8_t *block = NULL;
    if (small_arena >= 0 && size < SMALL_MAX) block = mspace_malloc(arenas[small_arena].ms, n);
    for (int i = 0; i < narenas && !block; i++)
        if (i != grow_arena && i != small_arena && i != large_arena) block = mspace_malloc(arenas[i].ms, n);
    if (!block && large_arena >= 0 && size >= LARGE_MIN) block = mspace_malloc(arenas[large_arena].ms, n);
    if (!block && grow_arena >= 0) block = mspace_malloc(arenas[grow_arena].ms, n);
    if (!block && small_arena >= 0 && size >= SMALL_MAX) block = mspace_malloc(arenas[small_arena].ms, n);
    return block;
}

static uint32_t bl_guest_malloc_unlocked(uint32_t size, uint32_t slack)
{
    if (size > 0x7fffffffu - HDR) return 0;
    uint8_t *block = slack ? arena_alloc(size + slack) : NULL;
    if (!block) block = arena_alloc(size);
    // Full: let the model cache (bl_cache.c) give back old entries, one at a time.
    extern uint32_t (*bl_heap_reclaim)(void);
    for (uint32_t victim; !block && bl_heap_reclaim && (victim = bl_heap_reclaim());) {
        bl_guest_free_unlocked(victim);
        block = arena_alloc(size);
    }
#if defined(BL_VITA) || defined(BL_TEST_PRESSURE)
    // Only the heap owner adds arenas. Preserve the contiguous extent
    // while a smaller request can be served by spare platform memory.
    if (!block && allow_pressure && size < LARGE_MIN && narenas < MAX_ARENAS) {
        uint32_t got = 0;
        uint8_t *base = plat_pressure_block(size + HDR + 4096u, &got);
        if (base) {
            mspace ms = create_mspace_with_base(base, got, 0);
            if (!ms) bl_fatal("cannot create pressure arena");
            arenas[narenas].base = base;
            arenas[narenas].end = base + got;
            arenas[narenas].ms = ms;
            narenas++;
            block = mspace_malloc(ms, (size_t)size + HDR);
        }
    }
#endif
    if (!block && large_arena >= 0 && size < LARGE_MIN)
        block = mspace_malloc(arenas[large_arena].ms, (size_t)size + HDR);
    if (!block) {
        uint32_t used, total;
        bl_guest_heap_usage(&used, &total);
        plat_log("[heap] full asking %u bytes: %u of %u MiB in use", size, used >> 20, total >> 20);
        for (int i = 0; i < narenas; i++) {
            struct mallinfo mi = mspace_mallinfo(arenas[i].ms);
            size_t largest = bl_mspace_largest(arenas[i].ms);
            plat_log("[heap]   arena %d%s: %u MiB, used %u MiB, free %u MiB in %u chunks, largest %u KiB", i,
                     i == grow_arena ? " (grow)" : i == small_arena ? " (small)" : i == large_arena ? " (large)" : "", (unsigned)((arenas[i].end - arenas[i].base) >> 20),
                     (unsigned)(mi.uordblks >> 20), (unsigned)(mi.fordblks >> 20), (unsigned)mi.ordblks,
                     (unsigned)(largest > HDR ? (largest - HDR) >> 10 : 0));
        }
        static int reported;
        if (!reported++ && getenv("BL_HEAP_BIG")) heap_report_unlocked();
        return 0;
    }
    *(uint32_t *)block = MAGIC;
    *(uint32_t *)(block + 8) = size;
    *(uint32_t *)(block + 12) = 0;
    live_bytes += size;
    // BL_HEAP_BIG=<bytes>: allocations at least that big are tagged with the guest
    // return address on top of the stack, and listed by bl_heap_report.
    static uint32_t big = 1;
    if (big == 1) big = getenv("BL_HEAP_BIG") ? (uint32_t)atol(getenv("BL_HEAP_BIG")) : 0;
    if (big && size >= big && bl_thread_cpu) {
        _cpu *cpu = bl_thread_cpu;
        *(uint32_t *)(block + 12) = *(uint32_t *)bl_g2h(esp);
        if (nbig == 4096) {  // full: keep only the live entries
            int n = 0;
            for (int i = 0; i < nbig; i++) {
                uint8_t *b = (uint8_t *)bl_g2h(bigs[i]) - HDR;
                if (*(uint32_t *)b == MAGIC && *(uint32_t *)(b + 12)) {
                    bigs[n] = bigs[i];
                    memcpy(bigs_ret[n++], bigs_ret[i], sizeof bigs_ret[0]);
                }
            }
            nbig = n;
        }
        if (nbig < 4096) {
            const uint32_t *sp = bl_g2h(esp);
            int k = 0;
            for (int w = 0; w < 512 && k < 8; w++)
                if (sp[w] >= (uintptr_t)__executable_start && sp[w] < (uintptr_t)etext) bigs_ret[nbig][k++] = sp[w];
            bigs[nbig++] = bl_h2g(block + HDR);
        }
    }
    if (live_bytes > live_peak) live_peak = live_bytes;
    return bl_h2g(block + HDR);
}

uint32_t bl_guest_calloc(uint32_t count, uint32_t size)
{
    uint64_t total = (uint64_t)count * size;
    if (total > UINT32_MAX) return 0;
    uint32_t g = bl_guest_malloc((uint32_t)total);
    if (g) {
#ifdef BL_GAMEOS
        if (total >= (128u << 10) && bl_bulk_split(bl_g2h(g), NULL, (uint32_t)total, 0)) return g;
#endif
        memset(bl_g2h(g), 0, (size_t)total);
    }
    return g;
}

uint32_t bl_guest_size(uint32_t addr)
{
    return *(uint32_t *)((uint8_t *)bl_g2h(addr) - HDR + 8);
}

int bl_guest_fits(uint32_t addr, uint32_t size)
{
    uint8_t *block = (uint8_t *)bl_g2h(addr) - HDR;
    return size + (uint64_t)HDR <= mspace_usable_size(block);
}

int bl_guest_heap_has(uint32_t addr, uint32_t len)
{
    uint8_t *p = bl_g2h(addr), *e = p + len;
    if (!addr || e < p) return 0;
    int i = arena_of(p);
    return i >= 0 && e <= arenas[i].end;
}

static void bl_guest_free_unlocked(uint32_t addr)
{
    if (!addr) return;
    uint8_t *block = (uint8_t *)bl_g2h(addr) - HDR;
    int i = arena_of(block);
    if (i < 0 || *(uint32_t *)block != MAGIC) bl_fatal("free of invalid guest pointer 0x%08x", addr);
    *(uint32_t *)block = 0;
    *(uint32_t *)(block + 12) = 0;
    live_bytes -= *(uint32_t *)(block + 8);
    mspace_free(arenas[i].ms, block);
}

// vampire.dll 1025C855 grows the item tree by whole 0x5f324-byte nodes.
// Reserve its tail on the first growth, before models and sound effects
// can split the grow arena. The reservation belongs to the allocation and
// is returned on free. The logical size remains what the client requested.
#define ITEM_NODE 0x5f324u
static uint32_t bl_guest_realloc_unlocked(uint32_t addr, uint32_t size)
{
    if (!addr) return bl_guest_malloc_unlocked(size, 0);
    uint8_t *block = (uint8_t *)bl_g2h(addr) - HDR;
    uint32_t old = *(uint32_t *)(block + 8);
    int a = arena_of(block);
    if (size > 0x7fffffffu - HDR) return 0;
    size_t need = (size_t)size + HDR, capacity = mspace_usable_size(block);
    // Keep small amounts of slack for frequent resizes. Return large tails
    // to the owning arena so neighbouring free chunks can coalesce.
    // Tables growing a few hundred bytes per insert otherwise move a
    // multi-megabyte block on each insert when adjacent chunks are busy.
    // Ask for slack only on actual growth. Never evict to obtain it.
    uint32_t slack = compact_heap && old >= (1u << 20) && size > old && size - old <= 4096 &&
                     size < (64u << 20) ? 65536 : 0;
    int item_tree = grow_arena >= 0 && old && size && !(old % ITEM_NODE) && !(size % ITEM_NODE);
    if (item_tree && a != grow_arena && size > old && size <= 96u * ITEM_NODE) {
        for (unsigned nodes = 96; nodes >= 80 && nodes * ITEM_NODE >= size; nodes -= 8) {
            uint8_t *nb = mspace_malloc(arenas[grow_arena].ms, nodes * ITEM_NODE + HDR);
            if (!nb) continue;
            memcpy(nb, block, HDR + old);
            *(uint32_t *)(nb + 8) = size;
            live_bytes += size;
            bl_guest_free_unlocked(addr);
            if (live_bytes > live_peak) live_peak = live_bytes;
            plat_log("[heap] item table reserved %u nodes, %u KiB", nodes, (nodes * ITEM_NODE) >> 10);
            return bl_h2g(nb + HDR);
        }
    }
    if (!item_tree && a >= 0 && size < old && capacity - need >= 4096)
        (void)mspace_realloc_in_place(arenas[a].ms, block, need);
    if (need <= capacity || (a >= 0 && ((slack && mspace_realloc_in_place(arenas[a].ms, block, need + slack)) ||
                                         mspace_realloc_in_place(arenas[a].ms, block, need)))) {
        live_bytes += (uint64_t)size - old;
        *(uint32_t *)(block + 8) = size;
        return addr;
    }
    if (grow_arena >= 0 && a != grow_arena && size >= GROW_MIN && size > old) {
        uint8_t *nb = mspace_malloc(arenas[grow_arena].ms, (size_t)size + HDR);
        if (nb) {
            memcpy(nb, block, HDR);
            *(uint32_t *)(nb + 8) = size;
            memcpy(nb + HDR, block + HDR, old);
            live_bytes += size;
            if (live_bytes > live_peak) live_peak = live_bytes;
            bl_guest_free_unlocked(addr);
            return bl_h2g(nb + HDR);
        }
    }
    uint32_t n = bl_guest_malloc_unlocked(size, slack);
    if (!n) return 0;
    memcpy(bl_g2h(n), bl_g2h(addr), old < size ? old : size);
    bl_guest_free_unlocked(addr);
    return n;
}

uint32_t bl_guest_malloc(uint32_t size)
{
    BL_MEM(MEM_MALLOC, size);
    pthread_mutex_lock(&heap_lock);
    uint32_t g = bl_guest_malloc_unlocked(size, 0);
    pthread_mutex_unlock(&heap_lock);
    return g;
}

uint32_t bl_guest_realloc(uint32_t addr, uint32_t size)
{
    BL_MEM(MEM_REALLOC, size);
    pthread_mutex_lock(&heap_lock);
    uint32_t g = bl_guest_realloc_unlocked(addr, size);
    pthread_mutex_unlock(&heap_lock);
    return g;
}

void bl_guest_free(uint32_t addr)
{
    BL_MEM(MEM_FREE, 0);
    pthread_mutex_lock(&heap_lock);
    bl_guest_free_unlocked(addr);
    pthread_mutex_unlock(&heap_lock);
}

_Thread_local void *bl_thread_cpu;

// The CPU state, and the guest heap block its stack was carved from. No guard page:
// the console cannot protect heap memory, so a canary at the stack bottom is checked
// instead when the CPU is freed.
struct cpu_alloc {
    _cpu cpu;
    uint32_t stack_block, self_block;
};
#define STACK_CANARY 0x5AFE57ACu

void *bl_cpu_new(uint32_t stack_size)
{
    // The registers are the most used memory of all: all eight in one 32-byte cache line.
    uint32_t self = bl_guest_malloc(sizeof(struct cpu_alloc) + 64), gcpu = (self + 63) & ~63u;
    _cpu *cpu = self ? memset(bl_g2h(gcpu), 0, sizeof(struct cpu_alloc)) : NULL;
    uint32_t block = bl_guest_malloc(stack_size + 64);
    if (!cpu || !block) bl_fatal("out of memory creating a guest CPU (stack %u)", stack_size);
    uint32_t stack = (block + 63) & ~63u;
    *(uint32_t *)bl_g2h(stack) = STACK_CANARY;
    ((struct cpu_alloc *)cpu)->stack_block = block, ((struct cpu_alloc *)cpu)->self_block = self;
    cpu->stack_bottom = bl_g2h(stack);
    cpu->stack_top = (uint8_t *)cpu->stack_bottom + stack_size;
    cpu->_st_cw = 0x037f;  // x87 default: round to nearest, 64-bit precision, all masked
    esp = (stack + stack_size - 16) & ~15u;
    eflags = 0x0202;
    if (!bl_thread_cpu) bl_thread_cpu = cpu;
    return cpu;
}

void bl_cpu_free(void *vcpu)
{
    _cpu *cpu = vcpu;
    if (*(uint32_t *)cpu->stack_bottom != STACK_CANARY) bl_fatal("guest stack overflow (cpu %p)", vcpu);
    bl_guest_free(((struct cpu_alloc *)cpu)->stack_block);
    if (bl_thread_cpu == cpu) bl_thread_cpu = NULL;
    bl_guest_free(((struct cpu_alloc *)cpu)->self_block);
}

uint32_t bl_call_cdecl(void *vcpu, void (*entry)(void *), int nargs, const uint32_t *args)
{
    _cpu *cpu = vcpu;
    for (int i = nargs - 1; i >= 0; i--) {
        esp -= 4;
        *(uint32_t *)bl_g2h(esp) = args[i];
    }
    uint32_t saved = esp;
    entry(cpu);  // c_<name> pushes its own return address and pops it on ret
    if (esp != saved) bl_fatal("cdecl call left esp off by %d", (int)(esp - saved));
    esp += 4 * nargs;
    return eax;
}

extern void c_bl_guest_invoke(void *cpu);

// Host -> guest calls active on this thread, innermost last (see bl_call_guest).
#define MAX_INVOCATIONS 256
struct invocation {
    uint32_t expect;  // guest esp once the call has returned
    jmp_buf jb;
};
static _Thread_local struct invocation invocations[MAX_INVOCATIONS];
static _Thread_local int ninvocations;

uint32_t bl_call_guest(void *vcpu, uint32_t fn, enum bl_callconv conv, uint32_t this_ptr, int nargs,
                       const uint32_t *args)
{
    _cpu *cpu = vcpu;
    if (fn == 0) bl_fatal("call to guest address 0");
    for (int i = nargs - 1; i >= 0; i--) {
        esp -= 4;
        *(uint32_t *)bl_g2h(esp) = args[i];
    }
    uint32_t expect = conv == BL_CDECL ? esp : esp + 4 * nargs;
    if (conv == BL_THISCALL) ecx = this_ptr;
    eax = fn;
    if (ninvocations == MAX_INVOCATIONS) bl_fatal("guest calls nested too deeply");
    struct invocation *self = &invocations[ninvocations++];
    self->expect = expect;
    if (!setjmp(self->jb)) {
        c_bl_guest_invoke(cpu);
        if (esp != expect) {
            // Translated code is tail calls only, so a guest `ret` to an outer
            // invocation's return address returns through the innermost host frame.
            // That happens when a C++ catch continues past a nested call such as an SEH
            // handler run by RaiseException; the outer invocation takes over.
            for (int i = ninvocations - 2; i >= 0; i--)
                if (invocations[i].expect == esp) {
                    ninvocations = i + 1;
                    longjmp(invocations[i].jb, 1);
                }
            bl_fatal("guest call 0x%08x left esp off by %d", fn, (int)(esp - expect));
        }
    }
    ninvocations = (int)(self - invocations);
    if (conv == BL_CDECL) esp += 4 * nargs;
    return eax;
}

uint32_t bl_guest_strdup(const char *s)
{
    size_t n = strlen(s) + 1;
    uint32_t g = bl_guest_malloc((uint32_t)n);
    if (!g) bl_fatal("out of guest memory");
    memcpy(bl_g2h(g), s, n);
    return g;
}

// This thread's guest esp, if it lies inside its stack (crash reports); else 0.
uint32_t bl_vm_esp(void)
{
    _cpu *cpu = bl_thread_cpu;
    return cpu && esp >= bl_h2g(cpu->stack_bottom) && esp < bl_h2g(cpu->stack_top) ? esp : 0;
}
