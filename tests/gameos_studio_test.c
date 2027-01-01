// Host model-call test. Compile non-PIE so guest addresses fit in 32 bits.
#include <assert.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include "bl_vm.h"
#include "plat.h"
#include "llasm_cpu.h"
#include "bl_studio_detail.h"

void bl_studio_DrawModel(void *);
void StudioRender_DrawModelOrig(void *cpu) { (void)cpu; }

static uint32_t stack[6], info;
static _Alignas(16) unsigned char renderer[0xA00];
static char hdr[140] = "IDST";
static float origin[3];
static unsigned reduced, reports;

uint32_t bl_call_guest(void *cpu, uint32_t fn, enum bl_callconv conv, uint32_t self, int n, const uint32_t *args)
{
    assert(conv == BL_THISCALL && self == bl_h2g(renderer) && n == 5);
    assert(fn == bl_h2g(StudioRender_DrawModelOrig));
    assert(args[4] == (8u | (reduced ? 4u : 0u)));
    assert(renderer[0x9C8] == !reduced && renderer[0x9C9] == !reduced);
    assert(renderer[0x9CA] == 1);
    return 17;
}

void plat_log(const char *fmt, ...)
{
    if (strncmp(fmt, "[lod]", 5)) return;
    va_list ap;
    va_start(ap, fmt);
    assert(va_arg(ap, unsigned) == 2048);
    assert(va_arg(ap, unsigned) == 512);
    assert(va_arg(ap, unsigned) == 512);
    va_end(ap);
    reports++;
}

int main(void)
{
    assert(!bl_cinematic_model(""));
    assert(!bl_cinematic_model("c"));
    assert(!bl_cinematic_model("models"));
    assert(!bl_cinematic_model("models/cinematic"));
    assert(!bl_cinematic_model("models/cinematics/"));
    assert(bl_cinematic_model("Models\\CINEMATIC/a.mdl"));
    assert(bl_cinematic_model("Cinematic\\a.mdl"));
    setenv("BL_FRAME_STATS", "1", 1);
    setenv("BL_FACE_DIST", "300", 1);
    _cpu state = {0}, *cpu = &state;
    esp = bl_h2g(stack);
    ecx = bl_h2g(renderer);
    memset(renderer + 0x9C8, 1, 3);
    info = bl_h2g(hdr);
    stack[1] = bl_h2g(&info);
    stack[2] = bl_h2g(origin);
    stack[5] = 8;
    for (unsigned i = 0; i < 4096; i++) {
        origin[0] = 300 + (i & 1);
        strcpy(hdr + 12, i & 2 ? "models/Cinematic/a.mdl" : "props/a.mdl");
        reduced = (i & 3) == 1;
        bl_studio_DrawModel(cpu);
        assert(eax == 17 && stack[5] == 8);
        assert(renderer[0x9C8] == 1 && renderer[0x9C9] == 1);
    }
    assert(reports == 2);
}
