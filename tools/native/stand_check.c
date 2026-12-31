// PC stand, with a bridge run under BRIDGE_CHECK=1: reports each native function whose call into
// recompiled code came back with another esp (wrong arguments) or a changed ebx/esi/edi/ebp.
#include <stdint.h>
#include <stdio.h>

uint32_t nat_where;

void nat_check(uint32_t diff, uint32_t at, uint32_t target, uint32_t esp_off)
{
    static uint32_t seen[4096];
    if (__builtin_expect(!diff, 1)) return;
    at = ~at;  // stored inverted: the bridge refuses addresses spelt as numbers
    uint32_t h = (at * 2654435761u) >> 20;
    while (seen[h] && seen[h] != at) h = (h + 1) & 4095;
    if (seen[h]) return;
    seen[h] = at;
    fprintf(stderr, "[natcheck] %08X target %#x esp %+d\n", at, target, (int)esp_off);
}
