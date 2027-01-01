#include <assert.h>
#include <stdlib.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "bl_vm.h"
#include "plat.h"
#include "llasm_cpu.h"

void bl_engine_CacheAlloc(_cpu *);
void bl_engine_CacheCheck(_cpu *);
void bl_engine_CacheFlush(_cpu *);
_Thread_local void *bl_thread_cpu;
int plat_gameos_active = 1, plat_gameos_fast = 1;
static _Alignas(2048) uint32_t handles[64];
static _Alignas(16) uint8_t pool[64][256];
static uint32_t stack[4];
static unsigned allocated, reported, expected, slots;

void plat_log(const char *fmt, ...)
{
    if (strncmp(fmt,"[visits]",8)) return;
    va_list ap;
    va_start(ap,fmt);
    unsigned frame = va_arg(ap,unsigned);
    assert(frame == 60 * ++reported);
    assert(slots == va_arg(ap,unsigned));
    unsigned checks = va_arg(ap,unsigned), hits = va_arg(ap,unsigned);
    assert(checks == 64 * 2048);
    printf("%u slots, %u locked checks of %u\n",slots, checks-hits, checks);
    assert(checks - hits == expected);
    va_end(ap);
}
_Noreturn void bl_fatal(const char *fmt, ...) { abort(); }
uint32_t bl_guest_malloc(uint32_t n)
{
    assert(n <= sizeof pool[0] && allocated < 64);
    return bl_h2g(pool[allocated++]);
}
void bl_guest_free(uint32_t addr) { assert(addr && allocated); --allocated; }

int main(int argc, char **argv)
{
    assert(argc == 2);
    slots = atoi(argv[1]);
    assert(slots == 64 || slots == 512);
    setenv("BL_FRAME_STATS","1",1);
    setenv("BL_CACHE_SLOTS",argv[1],1);
    setenv("BL_CACHE_FRAME","1",1);
    _cpu state = {0}, *cpu = &state;
    bl_thread_cpu = cpu;
    bl_cache_main_cpu(cpu);
    esp = bl_h2g(stack);
    stack[2] = 128;
    for (unsigned i = 0; i < 64; ++i) {
        stack[1] = bl_h2g(handles+i);
        bl_engine_CacheAlloc(cpu);
    }
    expected = slots == 64 ? 64*2048 : 64;
    for (unsigned pass = 1; pass <= 2; ++pass) {
        for (unsigned i = 0; i < 64*2048; ++i) {
            stack[1] = bl_h2g(handles+(i%64));
            bl_engine_CacheCheck(cpu);
            assert(eax == handles[i%64] && eax != 0);
        }
        bl_cache_window(60*pass);
        for (unsigned j = 0; j < 60; ++j) bl_cache_present();
    }
    assert(reported == 2);
    bl_engine_CacheFlush(cpu);
    assert(!allocated);
    bl_engine_CacheCheck(cpu);
    assert(!eax);
    return 0;
}
