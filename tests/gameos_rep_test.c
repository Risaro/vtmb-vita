// Compare complete guest state and bytes against the original SR routines.
#include <assert.h>
#include <string.h>
#include "llasm_cpu.h"

void CCALL x86_rep_movsd(CPU);
void CCALL x86_rep_stosd(CPU);
uint32_t CCALL x86_repe_cmpsb(CPU);
void CCALL bl_scalar_movsd(CPU);
void CCALL bl_scalar_stosd(CPU);
uint32_t CCALL bl_scalar_cmpsb(CPU);

static uint8_t arena[8192], initial[8192], expected[8192];

static void compare(_cpu state, int op)
{
    _cpu ref = state;
    uint32_t a = 0, b = 0;
    memcpy(arena, initial, sizeof arena);
    if (op == 0) bl_scalar_movsd(&ref);
    if (op == 1) bl_scalar_stosd(&ref);
    if (op == 2 && ref._ecx) a = bl_scalar_cmpsb(&ref);
    memcpy(expected, arena, sizeof arena);
    memcpy(arena, initial, sizeof arena);
    if (op == 0) x86_rep_movsd(&state);
    if (op == 1) x86_rep_stosd(&state);
    if (op == 2) b = x86_repe_cmpsb(&state);
    assert(a == b && !memcmp(&ref, &state, sizeof ref));
    assert(!memcmp(expected, arena, sizeof arena));
}

int main(void)
{
    static const int offsets[] = {-8, -3, -1, 0, 1, 3, 4, 8, 63, 3000, 3001};
    static const unsigned counts[] = {0, 1, 2, 3, 4, 5, 7, 8, 9, 15, 16, 17, 24, 31, 32, 63, 128, 511};
    for (unsigned i = 0; i < sizeof initial; i++) initial[i] = (uint8_t)(i * 43 + i / 7);
    for (int dir = 0; dir < 2; dir++)
        for (int align = 0; align < 4; align++)
            for (unsigned k = 0; k < sizeof counts / sizeof counts[0]; k++) {
                uint32_t src = 2304 + align, n = counts[k];
                _cpu state = {._eax = 0x8103ff00, ._ecx = n, ._eflags = dir ? DF | 3 : 3,
                              ._esi = PTR2REG(arena + src), ._edi = PTR2REG(arena + src + 3000)};
                compare(state, 1);
                unsigned start = dir && n ? src + 1 - n : src;
                memcpy(initial + start + 3000, initial + start, n);
                compare(state, 2);
                for (unsigned j = 0; j < n; j++) {
                    initial[start + 3000 + j] ^= 0x80;
                    compare(state, 2);
                    initial[start + 3000 + j] ^= 0x80;
                }
                for (unsigned j = 0; j < sizeof offsets / sizeof offsets[0]; j++) {
                    state._edi = state._esi + offsets[j];
                    compare(state, 0);
                }
            }
    return 0;
}
