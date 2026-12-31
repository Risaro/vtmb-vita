// Linux host test of the actual Win32 handlers. Link without PIE for 32-bit guest addresses.
#include <assert.h>
#include "bl_vm.h"
#include "plat.h"

uint32_t bl_k32_GetSystemInfo_c(uint32_t si);
uint32_t bl_k32_GlobalMemoryStatus_c(uint32_t ms);

int plat_gameos_active;
unsigned plat_gameos_cpus;
uint32_t plat_gameos_main_bytes;
static uint32_t free_bytes, si[9], ms[8];
uint32_t bl_guest_heap_free(void) { return free_bytes; }

int main(void)
{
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
    plat_gameos_main_bytes = 482u << 20;
    free_bytes = 241u << 20;
    bl_k32_GlobalMemoryStatus_c(bl_h2g(ms));
    assert(ms[0] == 32 && ms[1] == 50 && ms[2] == plat_gameos_main_bytes);
    assert(ms[3] == free_bytes && ms[4] == ms[2] && ms[5] == ms[3]);
    free_bytes = 0;
    bl_k32_GlobalMemoryStatus_c(bl_h2g(ms));
    assert(ms[1] == 100 && !ms[3]);
    free_bytes = 512u << 20;
    bl_k32_GlobalMemoryStatus_c(bl_h2g(ms));
    assert(!ms[1] && ms[3] == ms[2]);
    return 0;
}
