// Linux host test of the actual Win32 handlers. Link without PIE for 32-bit guest addresses.
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include "bl_vm.h"
#include "plat.h"

uint32_t bl_k32_GetSystemInfo_c(uint32_t si);
uint32_t bl_k32_GlobalMemoryStatus_c(uint32_t ms);

int plat_gameos_active;
unsigned plat_gameos_cpus;
uint32_t (*bl_heap_reclaim)(void);
static uint32_t si[9], ms[8], budget;
static _Alignas(16) unsigned char ram[320u << 20], cdram[40u << 20];
static int offered, cold_requests, deny_cold;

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

int main(int argc, char **argv)
{
    assert(argc == 2);
    int large = !strcmp(argv[1], "large");
    deny_cold = !strcmp(argv[1], "denied");
    assert(large || deny_cold || !strcmp(argv[1], "small"));
    budget = large ? sizeof ram : 240u << 20;
    unsetenv("BL_HEAP_MB");
    setenv("BL_GROW_MB", "40", 1);
    setenv("BL_SMALL_MB", "40", 1);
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
    uint32_t used, total;
    bl_guest_heap_usage(&used, &total);
    assert(total == budget + (large || deny_cold ? 0 : sizeof cdram));
    bl_k32_GlobalMemoryStatus_c(bl_h2g(ms));
    assert(ms[0] == 32 && ms[2] == budget && ms[4] == budget);
    assert(ms[3] <= budget && ms[3] == ms[5]);
    uint32_t before = ms[3];
    uint32_t block = bl_guest_malloc(8u << 20);
    assert(block);
    bl_k32_GlobalMemoryStatus_c(bl_h2g(ms));
    assert(ms[3] <= before - (8u << 20) && ms[1] == 100 - (uint64_t)ms[3] * 100 / budget);
    bl_guest_free(block);
    bl_k32_GlobalMemoryStatus_c(bl_h2g(ms));
    assert(ms[3] == before);
    return 0;
}
