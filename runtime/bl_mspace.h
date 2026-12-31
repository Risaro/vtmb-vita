// Fixed, 16-byte aligned arenas backed by bl_heap_dl.c. Single owner or externally locked.
#pragma once
#include <stddef.h>
typedef void *mspace;
mspace create_mspace_with_base(void *base, size_t capacity, int locked);
void *mspace_malloc(mspace msp, size_t bytes);
void *mspace_realloc_in_place(mspace msp, void *mem, size_t newsize);
void mspace_free(mspace msp, void *mem);
size_t mspace_usable_size(const void *mem);
