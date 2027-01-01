#include <assert.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
extern void copy16(uint32_t *cpu);
static unsigned tail_calls;
void x86_rep_movsd(uint32_t *cpu)
{
    uint32_t step = (cpu[8] & 1024) ? -4u : 4u;
    cpu[6] += step*cpu[1];
    cpu[7] += step*cpu[1];
    cpu[1] = 0;
}
void x86_rep_movsb(uint32_t *cpu)
{
    tail_calls++;
    assert(!cpu[1]);
}
int main(void)
{
    uint32_t state[32], expected[32];
    for (unsigned i = 0; i < 65536; i++) {
        for (unsigned j = 0; j < 32; ++j) state[j] = (i+j)*0x9e3779b9u;
        state[1] = i < 2 ? i : i * 0x7fffffffu;
        state[8] = (state[8] & ~1024u) | ((i&1)<<10);
        memcpy(expected, state, sizeof state);
        uint32_t bytes = state[1] << 4;
        expected[0] = bytes;
        expected[1] = 0;
        expected[6] += (i&1) ? -bytes : bytes;
        expected[7] += (i&1) ? -bytes : bytes;
        copy16(state);
        assert(!memcmp(expected,state,sizeof state));
    }
    printf("%u\n",tail_calls);
}
