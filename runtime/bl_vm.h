// Guest memory and CPU state for recompiled modules.
//
// The game and the host are both 32-bit: a guest address is the host address. The
// recompiled modules' code and data are linked into the executable; the guest heap is
// one or more blocks from the platform (plat_heap_reserve).
#ifndef BL_VM_H
#define BL_VM_H

#include <stddef.h>
#include <stdint.h>

struct _cpu_s;

// Maps the guest heap. Aborts with a message if it cannot.
void bl_vm_init(void);
int bl_heap_compact(void);  // set during VM initialization
#ifdef BL_GAMEOS
void bl_cache_main_cpu(void *cpu);
void bl_cache_window(unsigned frame);
#endif
uint32_t bl_cache_map_epoch(void);
void bl_occlude_map(const char *path);
void bl_cache_map_read(const char *map);
void bl_cache_present(void);  // advance the model eviction clock once per displayed frame

static inline void *bl_g2h(uint32_t guest) { return (void *)(uintptr_t)guest; }
static inline uint32_t bl_h2g(const void *host) { return (uint32_t)(uintptr_t)host; }

// Render scratch borrows unused RAM without cache eviction or touching the grow arena.
void *bl_scratch_alloc(size_t bytes);
void bl_scratch_free(void *ptr);

// Guest heap; returns guest addresses (0 on failure). Thread-safe.
uint32_t bl_guest_malloc(uint32_t size);
uint32_t bl_guest_calloc(uint32_t count, uint32_t size);
void bl_guest_free(uint32_t addr);
uint32_t bl_guest_realloc(uint32_t addr, uint32_t size);
uint32_t bl_guest_size(uint32_t addr);  // size requested at allocation
// Whether the block at addr can hold size bytes without moving (HeapReAlloc in place).
int bl_guest_fits(uint32_t addr, uint32_t size);
// Whether [addr, addr + len) lies in the part of the guest heap handed out so far.
int bl_guest_heap_has(uint32_t addr, uint32_t len);
// Bytes handed out from the reserved blocks so far, and the total reserved.
void bl_guest_heap_usage(uint32_t *used, uint32_t *total);
// Locked snapshot excluding any separate CDRAM arena.
void bl_guest_ram_usage(uint32_t *used, uint32_t *total);
// Arena i of the guest heap (the GPU maps them all): 0 on success, -1 past the last one.
int bl_heap_arena(int i, uint32_t *base, uint32_t *size);

// Guest string helpers.
uint32_t bl_guest_strdup(const char *s);

// One CPU state per host thread that runs guest code; stack lives in the guest heap.
void *bl_cpu_new(uint32_t stack_size);
// Gives a CPU state and its stack back to the guest heap; not while running on that stack.
void bl_cpu_free(void *cpu);

// The CPU state of this thread (its first bl_cpu_new), for import handlers that
// call back into guest code.
extern _Thread_local void *bl_thread_cpu;

// Calls a translated cdecl entry point (c_<name>) with 32-bit arguments; returns eax.
uint32_t bl_call_cdecl(void *cpu, void (*entry)(void *), int nargs, const uint32_t *args);

// Calls translated code by guest address (function pointers held in guest memory,
// or bl_h2g() of a translated proc). stdcall/thiscall callees pop their arguments;
// thiscall passes this_ptr in ecx. Returns eax.
enum bl_callconv { BL_CDECL, BL_STDCALL, BL_THISCALL };
uint32_t bl_call_guest(void *cpu, uint32_t fn, enum bl_callconv conv, uint32_t this_ptr, int nargs,
                       const uint32_t *args);

_Noreturn void bl_fatal(const char *fmt, ...);

#endif
