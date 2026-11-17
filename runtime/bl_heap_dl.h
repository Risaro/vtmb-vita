// dlmalloc 2.8.6 (public domain, third_party/dlmalloc) as mspaces for the guest heap.
#pragma once
#include <stddef.h>
typedef void *mspace;
struct mallinfo {
    size_t arena, ordblks, smblks, hblks, hblkhd, usmblks, fsmblks, uordblks, fordblks, keepcost;
};
mspace create_mspace_with_base(void *base, size_t capacity, int locked);
void *mspace_malloc(mspace msp, size_t bytes);
void *mspace_realloc_in_place(mspace msp, void *mem, size_t newsize);
void mspace_free(mspace msp, void *mem);
size_t mspace_usable_size(const void *mem);
struct mallinfo mspace_mallinfo(mspace msp);
