// A repeated check must see frees and must renew eviction protection after presentation.
#include <assert.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include "bl_vm.h"
#include "plat.h"
#include "llasm_cpu.h"

extern uint32_t (*bl_heap_reclaim)(void);
void bl_engine_CacheAlloc(_cpu *);
void bl_engine_CacheCheck(_cpu *);
void bl_engine_CacheFree(_cpu *);
void bl_engine_CacheFlush(_cpu *);

int plat_gameos_active = 1, plat_gameos_fast = 1;
static _Alignas(16) uint8_t block[256];
static uint32_t stack[4], handle;
static int allocated;

static unsigned skipped;
void plat_log(const char *fmt, ...)
{
    if (strstr(fmt, "skipped %u repeated LRU")) {
        va_list args;
        va_start(args, fmt);
        skipped = va_arg(args, unsigned);
        va_end(args);
    }
}
_Noreturn void bl_fatal(const char *fmt, ...) { abort(); }
uint32_t bl_guest_malloc(uint32_t n)
{
    assert(n <= sizeof block && !allocated);
    allocated = 1;
    return bl_h2g(block);
}
void bl_guest_free(uint32_t a)
{
    assert(allocated && a == bl_h2g(block));
    allocated = 0;
}
int main(int argc, char **argv)
{
    _cpu state = {0}, *cpu = &state;
    if (argc < 2) bl_cache_main_cpu(cpu);
    esp = bl_h2g(stack);
    stack[1] = bl_h2g(&handle);
    stack[2] = 128;
    int enabled = argc < 2 || strcmp(argv[1], "off");
    if (argc > 1) plat_gameos_active = plat_gameos_fast = 0;
    setenv("BL_FRAME_STATS", "1", 1);
    if (enabled) unsetenv("BL_CACHE_FRAME");
    else setenv("BL_CACHE_FRAME", "0", 1);
    bl_engine_CacheAlloc(cpu);
    for (unsigned i = 0; i < 100000; i++) {
        bl_engine_CacheCheck(cpu);
        assert(eax && eax == handle);
    }
    assert(skipped == (enabled ? 99998 : 0));
    bl_engine_CacheFree(cpu);
    bl_engine_CacheCheck(cpu);
    assert(!eax && !handle);
    bl_engine_CacheAlloc(cpu);  // same address, same frame
    for (unsigned i = 0; i < 29; i++) bl_cache_present();
    bl_engine_CacheCheck(cpu);
    for (unsigned i = 0; i < 29; i++) bl_cache_present();
    assert(!bl_heap_reclaim());
    bl_cache_present();
    bl_guest_free(bl_heap_reclaim());
    bl_engine_CacheCheck(cpu);
    assert(!eax && !handle);
    bl_engine_CacheAlloc(cpu);
    bl_engine_CacheCheck(cpu);
    bl_engine_CacheFlush(cpu);
    bl_engine_CacheCheck(cpu);
    assert(!eax && !handle && !allocated);
    stack[3] = bl_h2g("models/cinematic/Courtroom/Actor.mdl");
    bl_cache_map_read("sp_theatre.bsp");
    assert(bl_cache_map_epoch() == 1);
    bl_engine_CacheAlloc(cpu);
    bl_cache_map_read("sp_tutorial_1.bsp");
    assert(handle && allocated); // protected by the last-use window
    for (unsigned i = 0; i < 30; i++) bl_cache_present();
    bl_cache_map_read("SP_TUTORIAL_1.BSP");
    assert(bl_cache_map_epoch() == 2);
    assert(handle && allocated); // another stream of the same map
    bl_cache_map_read("sm_hub_1.bsp");
    assert(!handle && !allocated);
    stack[3] = bl_h2g("models/cinematic/shared/anim.mdl");
    bl_engine_CacheAlloc(cpu);
    for (unsigned i = 0; i < 30; i++) bl_cache_present();
    bl_cache_map_read("sp_theatre.bsp");
    assert(handle && allocated && !bl_heap_reclaim());
    bl_engine_CacheFlush(cpu);
    return 0;
}
