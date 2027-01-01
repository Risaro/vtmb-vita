#include "bl_tree.h"
#include "plat.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#ifdef BL_VITA
#include <psp2/kernel/threadmgr.h>
#endif

#define DEPTH 256
#define SLOTS 8192
struct stack {
    _Atomic unsigned seq, n, entry[DEPTH];
    _Atomic unsigned unmatched, mismatch;
};
struct row { unsigned id, inclusive, self, last; };
struct lane {
    struct stack stack;
    struct row hist[SLOTS];
    unsigned ticks, unstable, deep, full, empty;
};
static struct lane lanes[2];
static _Thread_local struct stack *local;
#if defined(BL_VITA) && defined(__arm__)
static struct bounds { uintptr_t low, size; } bounds[2];
static _Atomic unsigned ready;

static inline uintptr_t stack_address(void)
{
    uintptr_t sp;
    __asm__ volatile ("mov %0, sp" : "=r"(sp));
    return sp;
}

static inline struct stack *current_stack(void)
{
    if (atomic_load_explicit(&ready, memory_order_acquire) != 3) return local;
    uintptr_t sp = stack_address();
    if (sp - bounds[0].low < bounds[0].size) return &lanes[0].stack;
    if (sp - bounds[1].low < bounds[1].size) return &lanes[1].stack;
    return local;
}
#else
static inline struct stack *current_stack(void) { return local; }
#endif
static _Atomic unsigned active;
static pthread_t sampler;
static uint64_t start;

void bl_tree_register(int lane)
{
    local = &lanes[lane].stack;
#if defined(BL_VITA) && defined(__arm__)
    SceKernelThreadInfo info = { .size = sizeof info };
    if (sceKernelGetThreadInfo(sceKernelGetThreadId(), &info) < 0 || !info.stack || info.stackSize <= 0) return;
    uintptr_t sp = stack_address(), base = (uintptr_t)info.stack, size = (uintptr_t)info.stackSize;
    if (sp - base >= size || base + size < base) return;
    bounds[lane] = (struct bounds){base,size};
    atomic_fetch_or_explicit(&ready, 1u << lane, memory_order_release);
    plat_log("[tree-stack] lane %u size %u", lane, (unsigned)size);
#endif
}

static inline void event(unsigned id, int entering)
{
    if (!atomic_load_explicit(&active, memory_order_relaxed)) return;
    struct stack *s = current_stack();
    if (!s) return;
    unsigned n = atomic_load_explicit(&s->n, memory_order_relaxed);
    unsigned seq = atomic_load_explicit(&s->seq, memory_order_relaxed);
    atomic_store_explicit(&s->seq, seq+1, memory_order_relaxed);
    atomic_thread_fence(memory_order_release);
    if (entering) {
        if (n < DEPTH) atomic_store_explicit(&s->entry[n], id, memory_order_relaxed);
        ++n;
    } else if (!n) {
        s->unmatched++;
    } else {
        --n;
        if (n < DEPTH && atomic_load_explicit(&s->entry[n],memory_order_relaxed) != id) {
            ++s->mismatch;
            n = 0;
        }
    }
    atomic_store_explicit(&s->n, n, memory_order_relaxed);
    atomic_store_explicit(&s->seq, seq+2, memory_order_release);
}

void bl_tree_guest_enter(void *fn) { event((uintptr_t)fn | 1u, 1); }
void bl_tree_guest_leave(void *fn) { event((uintptr_t)fn | 1u, 0); }
void __cyg_profile_func_enter(void *fn, void *caller) { (void)caller; event((uintptr_t)fn & ~1u, 1); }
void __cyg_profile_func_exit(void *fn, void *caller) { (void)caller; event((uintptr_t)fn & ~1u, 0); }

static void sample(struct lane *l)
{
    struct stack *s = &l->stack;
    unsigned ids[DEPTH], n;
    ++l->ticks;
    for (unsigned attempt = 0; ; ++attempt) {
        if (attempt == 4) { ++l->unstable; return; }
        unsigned seq = atomic_load_explicit(&s->seq, memory_order_acquire);
        if (seq & 1) continue;
        n = atomic_load_explicit(&s->n, memory_order_relaxed);
        if (n > DEPTH) { ++l->deep; return; }
        for (unsigned i=0; i<n; ++i) ids[i]=atomic_load_explicit(&s->entry[i], memory_order_relaxed);
        atomic_thread_fence(memory_order_acquire);
        if (seq == atomic_load_explicit(&s->seq, memory_order_relaxed)) break;
    }
    if (!n) ++l->empty;
    for (unsigned i=0; i<n; ++i) {
        unsigned h = ids[i]*2654435761u >> 19;
        unsigned limit = SLOTS;
        while (l->hist[h].id && l->hist[h].id != ids[i]) {
            if (!--limit) { ++l->full; return; }
            h = (h + 1) & (SLOTS-1);
        }
        struct row *r = &l->hist[h];
        r->id = ids[i];
        if (r->last != l->ticks) ++r->inclusive;
        r->last = l->ticks;
        if (i == n-1) ++r->self;
    }
}

static void *poll_tree(void *arg)
{
    (void)arg;
    while (atomic_load_explicit(&active, memory_order_acquire)) {
        sample(lanes);
        sample(lanes+1);
        usleep(1000);
    }
    return NULL;
}

void bl_tree_frame(unsigned frame)
{
    if (frame == 360) {
        const char *mode = getenv("BL_BENCH_MODE");
        if (!mode || strcmp(mode,"call_tree")) return;
        start = plat_us();
        atomic_store(&active, 1);
        if (pthread_create(&sampler,NULL,poll_tree,NULL)) atomic_store(&active,0);
    }
    if (frame != 540 || !atomic_exchange(&active,0)) return;
    uint64_t elapsed = plat_us()-start;
    pthread_join(sampler,NULL);
    plat_log("[tree] base %p us %llu frames 180", (void*)bl_tree_frame, (unsigned long long)elapsed);
    unsigned rows = 0;
    for (unsigned lane=0; lane<2; ++lane) {
        struct lane *l = lanes+lane;
        plat_log("[tree] lane %u ticks %u empty %u unstable %u deep %u full %u unmatched %u mismatch %u",
                 lane,l->ticks,l->empty,l->unstable,l->deep,l->full,l->stack.unmatched,l->stack.mismatch);
        for (unsigned i=0; i<SLOTS; ++i) {
            struct row *r = &l->hist[i];
            if (r->id) ++rows;
            if (r->id) plat_log("[tree-fn] %u %x %u %u",lane,r->id,r->inclusive,r->self);
        }
    }
    plat_log("[tree] end rows %u",rows);
}
