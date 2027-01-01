// dlmalloc 2.8.6 (public domain, third_party/dlmalloc) as mspaces for the guest heap.
#pragma once
#include "bl_mspace.h"
struct mallinfo {
    size_t arena, ordblks, smblks, hblks, hblkhd, usmblks, fsmblks, uordblks, fordblks, keepcost;
};
struct mallinfo mspace_mallinfo(mspace msp);
// Caller owns the arena lock. Includes holes below the high-water mark.
size_t bl_mspace_largest(mspace space);
// fn(memory, size, in use) for every chunk; the caller owns the arena lock.
void bl_mspace_walk(mspace space, void (*fn)(void *, size_t, int));
