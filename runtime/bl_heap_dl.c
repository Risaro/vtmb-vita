// dlmalloc for the guest heap: mspaces over memory the platform gave (no mmap, no
// sbrk), 16-byte alignment, no locks (bl_vm.c holds its own).
#define ONLY_MSPACES 1
#define MSPACES 1
#define USE_LOCKS 0
#define HAVE_MMAP 0
#define HAVE_MORECORE 0
#define MALLOC_ALIGNMENT 16
// Fixed: newlib on the Vita has no real sysconf(_SC_PAGESIZE) (returns -1), which made
// init_mparams ABORT before the first allocation ("guest heap corrupted").
#define malloc_getpagesize ((size_t)4096U)
#define DEFAULT_GRANULARITY ((size_t)65536U)
#define NO_MALLOC_STATS 1
#define NO_MALLINFO 0
#define STRUCT_MALLINFO_DECLARED 1
#include "bl_heap_dl.h"
#define ABORT bl_heap_abort()
#include <stdlib.h>
void bl_fatal(const char *fmt, ...) __attribute__((noreturn));
static void bl_heap_abort(void) { bl_fatal("guest heap corrupted (dlmalloc)"); }
#include "../third_party/dlmalloc/malloc.c"

// Largest payload a fixed arena could serve now. Only for diagnostics on
// allocation failure. dlmalloc must retain a nonempty top after a split.
size_t bl_mspace_largest(mspace space)
{
    mstate arena = (mstate)space;
    size_t largest = arena->topsize ? (arena->topsize - 1) & ~CHUNK_ALIGN_MASK : 0;
    for (msegmentptr seg = &arena->seg; seg; seg = seg->next) {
        mchunkptr chunk = align_as_chunk(seg->base);
        while (segment_holds(seg, chunk) && chunk != arena->top && chunk->head != FENCEPOST_HEAD) {
            if (!is_inuse(chunk) && chunksize(chunk) > largest) largest = chunksize(chunk);
            chunk = next_chunk(chunk);
        }
    }
    return largest >= MIN_CHUNK_SIZE ? largest - CHUNK_OVERHEAD : 0;
}

void bl_mspace_walk(mspace space, void (*fn)(void *, size_t, int))
{
    mstate arena = (mstate)space;
    for (msegmentptr seg = &arena->seg; seg; seg = seg->next) {
        mchunkptr chunk = align_as_chunk(seg->base);
        while (segment_holds(seg, chunk) && chunk != arena->top && chunk->head != FENCEPOST_HEAD) {
            fn(chunk2mem(chunk), chunksize(chunk), is_inuse(chunk));
            chunk = next_chunk(chunk);
        }
    }
}
