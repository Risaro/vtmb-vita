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
