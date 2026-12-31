// Engine 20108B50, PrecacheModel(name, preload). The game sometimes saves an item with a model name that points to
// memory given to something else (seen: item_w_zombie_fists, which has no model of its own). Loading that save then
// ended in Host_Error("Bad string") and a crash. A name no file can have is made empty: the item has no model.
#include <stdint.h>

#include "bl_vm.h"
#include "llasm_cpu.h"
#include "plat.h"

extern void engine_PrecacheModelOrig(void *cpu);

void bl_engine_PrecacheModel(void *vcpu)
{
    _cpu *cpu = vcpu;
    uint32_t a[2] = { ((uint32_t *)REG2PTR(esp))[1], ((uint32_t *)REG2PTR(esp))[2] };
    signed char *name = a[0] ? bl_g2h(a[0]) : 0;
    if (name && *name <= ' ') {
        if (*name) plat_log("[save] a damaged model name (%02x %02x %02x) is ignored", name[0] & 255, name[1] & 255, name[2] & 255), *name = 0;
        eax = 0;
        return;
    }
    eax = bl_call_guest(cpu, bl_h2g((void *)engine_PrecacheModelOrig), BL_STDCALL, 0, 2, a);
}
