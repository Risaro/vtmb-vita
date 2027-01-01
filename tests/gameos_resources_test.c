// Linux host test of the actual Win32 handlers. Link without PIE for 32-bit guest addresses.
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include "bl_vm.h"
#include "bl_heap_dl.h"
#include "plat.h"

uint32_t bl_k32_GetSystemInfo_c(uint32_t si);
uint32_t bl_k32_GlobalMemoryStatus_c(uint32_t ms);

int plat_gameos_active;
unsigned plat_gameos_cpus;
uint32_t (*bl_heap_reclaim)(void);
static uint32_t si[9], ms[8], budget;
static _Alignas(16) unsigned char ram[320u << 20], cdram[40u << 20];
static int offered, cold_requests, deny_cold, pressure;
#ifdef BL_TEST_PRESSURE
static _Alignas(16) unsigned char spare[6u << 20], extra[3u << 20];
static unsigned loans;
void *plat_pressure_block(uint32_t need, uint32_t *got)
{
    assert(pressure);
    if (!loans && need <= sizeof spare) {
        loans++;
        *got = sizeof spare;
        return spare;
    }
    if (loans == 1 && need <= sizeof extra) {
        loans++;
        *got = sizeof extra;
        return extra;
    }
    return NULL;
}
#endif

void plat_log(const char *fmt, ...) { (void)fmt; }

void *plat_heap_block(uint32_t want, uint32_t *got)
{
    if (offered++) return NULL;
    assert(want >= budget);
    *got = budget;
    return ram;
}

void *plat_cold_block(uint32_t size)
{
    assert(size == sizeof cdram);
    cold_requests++;
    return deny_cold ? NULL : cdram;
}

static uint32_t unexpected_reclaim(void)
{
    abort();
}

static void scratch_test(void)
{
    bl_heap_reclaim = unexpected_reclaim;
    uint32_t used, total, before, budget;
    bl_guest_ram_usage(&before, &budget);
    void *blocks[1024];
    for (unsigned i = 0; i < 1024; i++) {
        blocks[i] = bl_scratch_alloc(8192);
        assert(blocks[i] && !((uintptr_t)blocks[i] & 15));
        memset(blocks[i], i, 8192);
    }
    bl_guest_ram_usage(&used, &total);
    assert(total == budget && used >= before + (8u << 20));
    for (int i = 1023; i >= 0; i--) {
        assert(((unsigned char *)blocks[i])[8191] == (unsigned char)i);
        bl_scratch_free(blocks[i]);
    }
    bl_scratch_free(NULL);
    assert(!bl_scratch_alloc(budget));
    // Fill the main arenas. No scratch block may spill into the item table.
    unsigned n = 0;
    while ((blocks[n] = bl_scratch_alloc(1u << 20))) assert(++n < 1024);
    assert(n < (budget >> 20) - (cold_requests && !deny_cold ? 0 : 39));
    // Every ordinary arena is full. Large assets still fit without any
    // eviction or loan from the arena for growing allocations.
    uint32_t base, length, reserve = (bl_heap_compact() ? 11u : 10u) << 20;
    int i = 0;
    while (bl_heap_arena(i, &base, &length) == 0 && length != reserve) i++;
    assert(length == reserve);
#ifdef BL_TEST_PRESSURE
    uint32_t grow = 0, medium = 0, smaller = 0;
    if (pressure) {
        bl_heap_reclaim = NULL;
        grow = bl_guest_malloc(39u << 20);
        assert(grow && !loans);
        medium = bl_guest_malloc(5u << 20);
        assert(medium && loans == 1 && bl_guest_heap_has(medium, 5u << 20));
        smaller = bl_guest_malloc(2u << 20);
        assert(smaller && loans == 2 && bl_guest_heap_has(smaller, 2u << 20));
    }
#endif
    uint32_t asset = bl_guest_malloc(9300669);
    assert(asset >= base && asset - base < length);
    bl_guest_free(asset);
#ifdef BL_TEST_PRESSURE
    if (pressure) {
        // The level save overlaps an animation on leaving the apartment.
        uint32_t anim = bl_guest_malloc(6u << 20);
        uint32_t save = bl_guest_malloc(4209504);
        assert(anim && save && anim != save);
        bl_guest_free(save);
        bl_guest_free(anim);
        bl_guest_free(grow);
        bl_guest_free(medium);
        bl_guest_free(smaller);
        assert(bl_heap_arena(4, &base, &length) == 0 && length == sizeof spare);
        assert(bl_heap_arena(5, &base, &length) == 0 && length == sizeof extra);
    }
#endif
    while (n) bl_scratch_free(blocks[--n]);
    bl_guest_ram_usage(&used, &total);
    if (pressure) {
        assert(used >= before && used - before < 16384);
        assert(total == budget + (9u << 20));
    } else assert(used == before && total == budget);
    bl_heap_reclaim = NULL;
}

int main(int argc, char **argv)
{
    static _Alignas(16) unsigned char storage[65536];
    mspace pool = create_mspace_with_base(storage, sizeof storage, 0);
    size_t capacity = bl_mspace_largest(pool);
    assert(capacity && !mspace_malloc(pool, capacity + 1));
    void *first = mspace_malloc(pool, 40960);
    void *second = mspace_malloc(pool, 16384);
    assert(first && second && bl_mspace_largest(pool) < 16384);
    mspace_free(pool, first);
    size_t hole = bl_mspace_largest(pool);
    assert(hole >= 40960 && !mspace_malloc(pool, hole + 1));
    assert(mspace_malloc(pool, hole) == first);
    mspace_free(pool, first);
    mspace_free(pool, second);
    assert(bl_mspace_largest(pool) == capacity);
    assert(mspace_malloc(pool, capacity));

    assert(argc == 2);
    int large = !strcmp(argv[1], "large");
    deny_cold = !strcmp(argv[1], "denied");
#ifdef BL_TEST_PRESSURE
    pressure = !strcmp(argv[1], "pressure") || !strcmp(argv[1], "transition");
#endif
    int stock = !strcmp(argv[1], "pressure") || !strcmp(argv[1], "stock");
    int compact = pressure || stock || !strcmp(argv[1], "compact");
    assert(large || deny_cold || compact || !strcmp(argv[1], "small"));
    budget = large ? sizeof ram : 240u << 20;
    unsetenv("BL_HEAP_MB");
    setenv("BL_GROW_MB", "40", 1);
    setenv("BL_GXM", "1", 1);
    if (compact) {
        budget = (stock ? 221u : 233u) << 20;
        unsetenv("BL_SMALL_MB");
        unsetenv("BL_LARGE_MB");
    } else {
        setenv("BL_SMALL_MB", "40", 1);
        setenv("BL_LARGE_MB", "10", 1);
    }
    assert(bl_g2h(bl_h2g(si)) == si && bl_g2h(bl_h2g(ms)) == ms);
    bl_k32_GetSystemInfo_c(bl_h2g(si));
    bl_k32_GlobalMemoryStatus_c(bl_h2g(ms));
    assert(si[4] == 1 && si[5] == 1 && ms[2] == (1u << 30));

    plat_gameos_active = 1;
    for (unsigned cores = 1; cores <= 4; cores++) {
        plat_gameos_cpus = (1u << cores) - 1;
        bl_k32_GetSystemInfo_c(bl_h2g(si));
        assert(si[4] == plat_gameos_cpus && si[5] == cores);
    }
    bl_vm_init();
    assert(cold_requests == !large);
    assert(bl_heap_compact() == compact);
    if (compact) {
        uint32_t base, size;
        assert(!bl_heap_arena(2, &base, &size) && size == (34u << 20));
    }
    scratch_test();
    if (pressure) budget += 9u << 20;
    uint32_t used, total;
    bl_guest_heap_usage(&used, &total);
    assert(total == budget + (large || deny_cold ? 0 : sizeof cdram));
    bl_k32_GlobalMemoryStatus_c(bl_h2g(ms));
    assert(ms[0] == 32 && ms[2] == budget && ms[4] == budget);
    assert(ms[3] <= budget && ms[3] == ms[5]);
    if (compact) {
        const uint32_t node = 389924;
        uint32_t items = bl_guest_malloc(node);
        assert(items);
        memset(bl_g2h(items), 0x74, node);
        items = bl_guest_realloc(items, node * 2);
        assert(items && bl_guest_fits(items, node * 96));
        uint32_t model = bl_guest_malloc(6u << 20);
        for (int level = 0; level < 4; level++) {
            for (unsigned n = 75; n <= 96; n++)
                assert(bl_guest_realloc(items, node * n) == items);
            assert(bl_guest_realloc(items, node * 64) == items);
        }
        assert(((unsigned char *)bl_g2h(items))[node-1] == 0x74);
        bl_guest_free(model);
        bl_guest_free(items);
    }
    uint32_t before = ms[3];
    uint32_t block = bl_guest_malloc(8u << 20);
    assert(block);
    bl_k32_GlobalMemoryStatus_c(bl_h2g(ms));
    assert(ms[3] <= before - (8u << 20) && ms[1] == 100 - (uint64_t)ms[3] * 100 / budget);
    memset(bl_g2h(block), 0x7b, 1u << 20);
    assert(bl_guest_realloc(block, 1u << 20) == block);
    assert(!bl_guest_fits(block, 8u << 20));
    if (compact) {
        uint32_t grown = bl_guest_realloc(block, (1u << 20) + 256);
        assert(grown && bl_guest_fits(grown, (1u << 20) + 8192));
        assert(bl_guest_realloc(grown, (1u << 20) + 512) == grown);
        assert(bl_guest_size(grown) == (1u << 20) + 512);
        assert(bl_guest_fits(grown, (1u << 20) + 8192));
        block = grown;
    }
    assert(!bl_guest_realloc(block, UINT32_MAX));
    assert(((unsigned char *)bl_g2h(block))[(1u << 20) - 1] == 0x7b);
    bl_k32_GlobalMemoryStatus_c(bl_h2g(ms));
    assert(ms[3] > before - (2u << 20));
    bl_guest_free(block);
    bl_k32_GlobalMemoryStatus_c(bl_h2g(ms));
    assert(ms[3] == before);
    return 0;
}
