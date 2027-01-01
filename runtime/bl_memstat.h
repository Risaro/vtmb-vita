// BL_MEM_STATS=<frame>: who allocates, frees, copies and clears guest memory in play, and what the memory holds.
#pragma once
#include <stdint.h>
enum { MEM_MALLOC, MEM_FREE, MEM_REALLOC, MEM_MOVS, MEM_STOS, MEM_MEMCPY, MEM_KINDS };
extern int bl_mem_stats;  // 0 before the first counted frame and when off
void bl_mem_count(int kind, uint32_t bytes);
void bl_mem_frame(void);
#define BL_MEM(kind, bytes) do { if (__builtin_expect(bl_mem_stats, 0)) bl_mem_count(kind, bytes); } while (0)
#include <stddef.h>
void bl_heap_walk(void (*fn)(void *, size_t, int));
void bl_heap_arenas_log(void);
void bl_heap_report(void);
