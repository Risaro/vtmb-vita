// BL_MEM_STATS=<frame>: from that frame on, counts for 120 frames the guest's allocations, frees, bulk copies and clears
// with their callers (the guest return addresses on the stack), then logs them and what the heap and the modules' data
// hold. A diagnostic: it slows the counted frames. Nothing runs without the variable.
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bl_heap_dl.h"
#include "bl_memstat.h"
#include "bl_vm.h"
#include "llasm_cpu.h"
#include "plat.h"

#define FRAMES 120u
#define DEPTH 6
#define SLOTS 4096u
static const char *const names[MEM_KINDS] = { "malloc", "free", "realloc", "movs", "stos", "memcpy" };
static struct who { uint32_t at[DEPTH], n; uint64_t bytes; int kind; } who[SLOTS];
static struct { uint64_t bytes; uint32_t n, other, log2[32]; } sum[MEM_KINDS];
static uint32_t nwho, lost;
static void *game;
int bl_mem_stats;
extern _Thread_local void *bl_thread_cpu;
extern char __executable_start[], etext[];

static uint32_t text_end(void) { return (uint32_t)(uintptr_t)etext; }

void bl_mem_count(int kind, uint32_t bytes)
{
    _cpu *cpu = bl_thread_cpu;
    if (!cpu || cpu != game) { __atomic_fetch_add(&sum[kind].other, 1, __ATOMIC_RELAXED); return; }
    sum[kind].n++, sum[kind].bytes += bytes, sum[kind].log2[bytes ? 31 - __builtin_clz(bytes) : 0]++;
    struct who w = { .kind = kind };
    const uint32_t *sp = bl_g2h(esp);
    uint32_t lo = (uint32_t)(uintptr_t)__executable_start, hi = text_end(), h = (uint32_t)kind * 31;
    for (int i = 0, k = 0; i < 160 && k < DEPTH && (const void *)(sp + i) < cpu->stack_top; i++)
        if (sp[i] >= lo && sp[i] < hi) w.at[k++] = sp[i], h = (h ^ sp[i]) * 2654435761u;
    for (uint32_t i = h >> 20, t = 0; t < 64; t++, i = (i + 1) % SLOTS) {
        if (!who[i].n) { if (nwho > SLOTS * 3 / 4) break; who[i] = w, nwho++; }
        else if (who[i].kind != kind || memcmp(who[i].at, w.at, sizeof w.at)) continue;
        who[i].n++, who[i].bytes += bytes;
        return;
    }
    lost++;
}

static int by_count(const void *a, const void *b)
{
    const struct who *x = a, *y = b;
    return x->n < y->n ? 1 : x->n > y->n ? -1 : 0;
}
static int by_bytes(const void *a, const void *b)
{
    const struct who *x = a, *y = b;
    return x->bytes < y->bytes ? 1 : x->bytes > y->bytes ? -1 : 0;
}

static void callers(const char *how, int kinds, int most)
{
    for (uint32_t i = 0, k = 0; i < SLOTS && (int)k < most && who[i].n; i++) {
        if (!(kinds >> who[i].kind & 1)) continue;
        k++;
        plat_log("[memwho] %s %s %.1f/frame %u B/frame %x %x %x %x %x %x", how, names[who[i].kind], who[i].n / (double)FRAMES,
                 (unsigned)(who[i].bytes / FRAMES), who[i].at[0], who[i].at[1], who[i].at[2], who[i].at[3], who[i].at[4], who[i].at[5]);
    }
}

static uint32_t zero_pages(const uint8_t *p, size_t size)
{
    uint32_t n = 0;
    for (const uint8_t *e = p + size; p + 4096 <= e; p += 4096) {
        const uint64_t *w = (const void *)p;
        int i = 0;
        while (i < 512 && !w[i]) i++;
        n += i == 512;
    }
    return n;
}

static uint32_t chunks[32], chunk_kib[32], zero_kib;
static void chunk(void *p, size_t size, int used)
{
    if (!used) return;
    int l = 31 - __builtin_clz((unsigned)size | 1);
    chunks[l]++, chunk_kib[l] += (uint32_t)(size >> 10);
    uint32_t z = zero_pages((const uint8_t *)(((uintptr_t)p + 7) & ~(uintptr_t)7), size - 8) * 4;
    zero_kib += z;
    if (size >= (1u << 20)) plat_log("[membig] %p %u KiB, %u KiB of it zero", p, (unsigned)(size >> 10), z);
}

// What one malloc + free costs in the live heap, against a round of the same loop without them.
static void bench(void)
{
    enum { N = 20000, HELD = 64 };
    uint32_t held[HELD] = { 0 }, seed = 1;
    uint64_t t0 = plat_us();
    for (int i = 0; i < N; i++) {
        seed = seed * 1664525 + 1013904223;
        uint32_t *h = &held[seed >> 26];
        if (*h) bl_guest_free(*h);
        *h = bl_guest_malloc(8 + (seed >> 8 & 127));
    }
    uint64_t t1 = plat_us();
    for (int i = 0; i < HELD; i++) if (held[i]) bl_guest_free(held[i]);
    plat_log("[mem] %d pairs of malloc and free: %u ns a pair", N, (unsigned)((t1 - t0) * 1000 / N));
}

static void report(void)
{
    for (int k = 0; k < MEM_KINDS; k++) {
        char line[256];
        int at = 0;
        for (int i = 0; i < 32; i++)
            if (sum[k].log2[i]) at += snprintf(line + at, sizeof line - (size_t)at, " 2^%d:%.1f", i, sum[k].log2[i] / (double)FRAMES);
        line[at] = 0;
        plat_log("[mem] %s: %.1f/frame on the game thread, %u B/frame, %.1f/frame on others;%s", names[k], sum[k].n / (double)FRAMES,
                 (unsigned)(sum[k].bytes / FRAMES), sum[k].other / (double)FRAMES, line);
    }
    plat_log("[mem] %u call paths, %u not kept", nwho, lost);
    qsort(who, SLOTS, sizeof who[0], by_count);
    callers("calls", 1 << MEM_MALLOC | 1 << MEM_REALLOC, 40);
    callers("calls", 1 << MEM_MOVS | 1 << MEM_STOS | 1 << MEM_MEMCPY, 12);
    qsort(who, SLOTS, sizeof who[0], by_bytes);
    callers("bytes", 1 << MEM_MOVS | 1 << MEM_STOS | 1 << MEM_MEMCPY, 20);
    bl_heap_arenas_log();
    bl_heap_walk(chunk);
    for (int i = 0; i < 32; i++)
        if (chunks[i]) plat_log("[mem] heap blocks from 2^%d: %u, %u KiB", i, chunks[i], chunk_kib[i]);
    plat_log("[mem] all-zero pages inside live heap blocks: %u KiB", zero_kib);
    if (getenv("BL_HEAP_BIG")) bl_heap_report();
    bench();
}

void bl_mem_frame(void)
{
    static int start = -1;
    static unsigned frame;
    if (start < 0) start = getenv("BL_MEM_STATS") ? atoi(getenv("BL_MEM_STATS")) : 0;
    if (!start) return;
    frame++;
    if (frame == (unsigned)start) game = bl_thread_cpu, bl_mem_stats = 1;
    else if (frame == (unsigned)start + FRAMES) bl_mem_stats = 0, report();
}
