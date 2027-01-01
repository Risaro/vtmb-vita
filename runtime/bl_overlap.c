// A measurement, off by default: could the server's simulation run beside the rest of the frame? It notes which memory changes
// while ServerGameDLL's GameFrame runs, which changes outside it (client, screen, sending), and what changes in both: two cores
// writing that at once would corrupt it. Changed values only: writes of the same value and plain reads are not seen, so the
// answer can be "no", never "yes".
//   BL_OVERLAP=<present>:<game frames>   watch from there; at the end also times empty jobs on the helper threads
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bl_bulk.h"
#include "bl_vm.h"
#include "llasm_cpu.h"
#include "plat.h"

#ifdef BL_VITA
extern char vampire_CreateInterface[], __data_start[], _end[];
extern void bl_overlap_frame(void *cpu);
int bl_vm_arena(int i, uint8_t **base, uint8_t **end);
unsigned bl_parallel_parts(void (*fn)(void *, unsigned, unsigned), void *arg);

enum { SERVER = 1, REST = 2 };
static struct region { const uint8_t *base; uint32_t shift, n; uint32_t *sum; uint8_t *who; const char *name; } regions[10];
static int nregions, left, first = 1;
static uint32_t original, from, count, mine[2];
static uint64_t server_us, rest_us, ended;
static unsigned calls;

static uint32_t sum_of(const uint8_t *p, uint32_t n)
{
    const uint32_t *w = (const uint32_t *)p;
    uint32_t h = 2166136261u;
    for (uint32_t i = 0; i < n / 4; i++) h = (h ^ w[i]) * 16777619u, h ^= h >> 15;
    return h;
}

static void look(unsigned who)
{
    for (int i = 0; i < nregions; i++) {
        struct region *r = &regions[i];
        for (uint32_t k = 0; k < r->n; k++) {
            const uint8_t *p = r->base + ((size_t)k << r->shift);
            if ((uintptr_t)p - mine[0] < mine[1]) continue;
            uint32_t h = sum_of(p, 1u << r->shift);
            if (h != r->sum[k] && !first) r->who[k] |= (uint8_t)who;
            r->sum[k] = h;
        }
    }
    first = 0;
}

static void nothing(void *arg, unsigned part, unsigned parts) { (void)arg, (void)part, (void)parts; }

static void report(void)
{
    plat_log("[overlap] %u server frames: inside %.2f ms, between %.2f ms", calls, server_us / 1000.0 / calls, rest_us / 1000.0 / calls);
    for (int i = 0; i < nregions; i++) {
        struct region *r = &regions[i];
        unsigned n[4] = { 0 };
        for (uint32_t k = 0; k < r->n; k++) n[r->who[k] & 3]++;
        plat_log("[overlap] %s %p, pieces of %u: server alone %u, rest alone %u, both %u", r->name, r->base, 1u << r->shift, n[SERVER], n[REST], n[3]);
        char line[240];
        int at = 0;
        unsigned shown = 0;
        for (uint32_t k = 0; k < r->n && shown < 3000; k++) {
            if (r->who[k] != 3) continue;
            const uint8_t *p = r->base + ((size_t)k << r->shift);
            if (i) {  // in the heap: the object it lies in, by the last word before it that points at code or constants
                const uint32_t *w = (const uint32_t *)p;
                uint32_t d = 0;
                while (d < 2048 && (const uint8_t *)(w - d) > r->base && !(w[-(int)d] >= 0x81000000u && w[-(int)d] < (uint32_t)(uintptr_t)__data_start)) d++;
                at += snprintf(line + at, sizeof line - (size_t)at, " %x<%x+%x", (unsigned)(uintptr_t)p, d < 2048 ? (unsigned)w[-(int)d] : 0u, (unsigned)d * 4);
            } else at += snprintf(line + at, sizeof line - (size_t)at, " %x", (unsigned)(uintptr_t)p);
            shown++;
            if (at > 200) plat_log("[both%d]%s", i, line), at = 0;
        }
        if (at) plat_log("[both%d]%s", i, line);
    }
    uint32_t t[5] = { 0 };
    for (int i = 0; i < 2000; i++) {
        uint64_t a = plat_us();
        if (!bl_parallel_parts(nothing, NULL)) { t[4]++; continue; }
        uint64_t us = plat_us() - a;
        t[us < 20 ? 0 : us < 50 ? 1 : us < 200 ? 2 : 3]++;
    }
    plat_log("[overlap] 2000 empty jobs on the helpers: under 20 us %u, 50 us %u, 200 us %u, longer %u, refused %u", t[0], t[1], t[2], t[3], t[4]);
}

void bl_overlap_frame_c(void *vcpu)
{
    _cpu *cpu = vcpu;
    uint32_t a = ((uint32_t *)REG2PTR(esp))[1], self = ecx;
    if (left > 0) {
        if (ended) rest_us += plat_us() - ended;
        look(REST);
    }
    uint64_t t = plat_us();
    eax = bl_call_guest(cpu, original, BL_THISCALL, self, 1, &a);
    if (left > 0) {
        server_us += plat_us() - t, calls++;
        uint32_t result = eax;
        look(SERVER);
        if (!--left) report();
        eax = result;
        ended = plat_us();
    }
}

static void region(const char *name, const uint8_t *base, const uint8_t *end, uint32_t shift)
{
    struct region *r = &regions[nregions++];
    *r = (struct region){ (const uint8_t *)(((uintptr_t)base + 15) & ~(uintptr_t)15), shift, 0, NULL, NULL, name };
    r->n = (uint32_t)(end - r->base) >> shift;
}

static void attach(void *cpu)
{
    uint32_t args[2] = { bl_guest_malloc(32), 0 };
    strcpy(bl_g2h(args[0]), "ServerGameDLL002");
    uint32_t it = bl_call_guest(cpu, bl_h2g(vampire_CreateInterface), BL_CDECL, 0, 2, args);
    if (!it) { plat_log("[overlap] no server"); return; }
    region("data", (uint8_t *)__data_start, (uint8_t *)_end, 4);
    uint8_t *base, *end;
    for (int i = 0; nregions < 10 && bl_vm_arena(i, &base, &end); i++) region("heap", base, end, 7);
    uint32_t bytes = 64;
    for (int i = 0; i < nregions; i++) bytes += regions[i].n * 5 + 16;
    mine[0] = bl_guest_malloc(bytes), mine[1] = bytes;
    if (!mine[0]) { plat_log("[overlap] no memory for %u KiB", bytes >> 10); return; }
    uint8_t *p = (uint8_t *)(((uintptr_t)bl_g2h(mine[0]) + 15) & ~(uintptr_t)15);
    memset(bl_g2h(mine[0]), 0, bytes);
    for (int i = 0; i < nregions; i++) {
        struct region *r = &regions[i];
        r->sum = (uint32_t *)p, r->who = p + r->n * 4, p += (r->n * 5 + 15) & ~15u;
    }
    // A copy of the table, whose slot 5 is GameFrame(simulating).
    const uint32_t *table = bl_g2h(*(uint32_t *)bl_g2h(it));
    uint32_t copy = bl_guest_malloc(64 * 4), *t = bl_g2h(copy);
    memcpy(t, table - 1, 64 * 4);
    original = t[1 + 5], t[1 + 5] = bl_h2g((void *)bl_overlap_frame);
    *(uint32_t *)bl_g2h(it) = copy + 4;
    left = (int)count;
    plat_log("[overlap] watching %u server frames, %u KiB of notes", count, bytes >> 10);
}

void bl_overlap_present(void *cpu, uint32_t presents)
{
    static int on = -1;
    if (on < 0) {
        const char *e = getenv("BL_OVERLAP");
        on = e && sscanf(e, "%u:%u", &from, &count) == 2 && count;
    }
    if (on && presents == from) on = 0, attach(cpu);
}
#else
void bl_overlap_present(void *cpu, uint32_t presents) { (void)cpu, (void)presents; }
void bl_overlap_frame_c(void *cpu) { (void)cpu; }
#endif
