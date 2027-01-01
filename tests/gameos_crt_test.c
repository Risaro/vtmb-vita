// The statically linked MSVC helpers fold only ASCII and return a normalized
// result. Test every byte pair with and without a comparison length.
#include <assert.h>
#include <stdint.h>
#include "bl_vm.h"
#include "llasm_cpu.h"

void bl_crt_stricmp_c(_cpu *);
void bl_crt_strnicmp_c(_cpu *);
static uint32_t stack[4];
static uint8_t a[] = "Skin/a0", b[] = "skin/B0";

static int fold(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

int main(void)
{
    _cpu state = {0}, *cpu = &state;
    esp = bl_h2g(stack);
    stack[1] = bl_h2g(a);
    stack[2] = bl_h2g(b);
    for (int i = 0; i < 256; i++) {
        for (int j = 0; j < 256; j++) {
            a[5] = i;
            b[5] = j;
            int expected = (fold(i) > fold(j)) - (fold(i) < fold(j));
            bl_crt_stricmp_c(cpu);
            assert((int32_t)eax == expected);
            stack[3] = 5;
            bl_crt_strnicmp_c(cpu);
            assert(!eax);
            stack[3] = 6;
            bl_crt_strnicmp_c(cpu);
            assert((int32_t)eax == expected);
        }
    }
    stack[1] = stack[2] = stack[3] = 0;
    bl_crt_strnicmp_c(cpu);
    assert(!eax);
    return 0;
}
