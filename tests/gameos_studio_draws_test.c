// Standalone non-PIE producer test. Exercise a serial wrap and nested
// DrawModel calls, including a third-level unclassified model.
#include <assert.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "bl_vm.h"
#include "plat.h"
#include "llasm_cpu.h"

void bl_studio_DrawModel(void *);
void bl_studio_window(unsigned);
void StudioRender_DrawModelOrig(void *cpu) {}

static unsigned serial, depth, windows;
static uint32_t stack[6], info;
static _Alignas(16) uint8_t renderer[0xA00];
static char hdr[2][244] = {"IDST", "IDST"};

uint64_t plat_us(void) { static uint64_t t; return ++t; }
unsigned bl_profile_draw_serial(void) { return serial; }
void plat_log(const char *fmt, ...)
{
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    puts(line);
    if (!strncmp(line, "[studio-draws]", 14)) {
        if (++windows == 2)
            assert(strstr(line, "frame 120 producer 15 attributed 10 prop 3 other 4 unknown 3 overflow 0 names 2"));
        if (windows == 3)
            assert(strstr(line, "frame 180 producer 0 attributed 0 prop 0 other 0 unknown 0 overflow 0 names 0"));
    }
}

uint32_t bl_call_guest(void *cpu, uint32_t fn, enum bl_callconv conv, uint32_t self, int n, const uint32_t *args)
{
    if (depth == 2) {
        serial += 3;
    } else {
        serial += 2;
        uint32_t old = info;
        info = depth ? 0 : bl_h2g(hdr[1]);
        depth++;
        bl_studio_DrawModel(cpu);
        depth--;
        info = old;
        serial += depth + 1;
    }
    return 17;
}

int main(void)
{
    _cpu state = {0}, *cpu = &state;
    setenv("BL_STUDIO_STATS", "2", 1);
    ecx = bl_h2g(renderer);
    esp = bl_h2g(stack);
    info = bl_h2g(hdr[0]);
    stack[1] = bl_h2g(&info);
    for (unsigned i = 0; i < 2; i++) {
        memcpy(hdr[i] + 4, &(uint32_t){2531}, 4);
        memcpy(hdr[i] + 140, &(uint32_t){244}, 4);
        strcpy(hdr[i] + 12, i ? "character/inner" : "scenery/outer");
    }
    hdr[0][228] = 0x10;
    serial = UINT_MAX - 5;
    bl_studio_window(60);
    serial++;
    bl_studio_DrawModel(cpu);
    assert(eax == 17);
    serial += 4;
    bl_studio_window(120);
    bl_studio_window(180);
    assert(windows == 3);
}
