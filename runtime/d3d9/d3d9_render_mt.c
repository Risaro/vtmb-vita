// Drawing on another core. The game's thread writes its draws to a ring: the state changed since the last command and
// snapshots or protected dynamic ranges for guest vertices and indices. The render thread runs
// the backend (be_*, d3d9_render_sel.c) on its own copy of the state.
//
// Readback, destruction and uploads without a stable copy wait for the queue to empty.
// BL_RENDER_THREAD=0 runs everything in place.
#include <pthread.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include "bl_bulk.h"
#include <unistd.h>

#include "bl_phase.h"
#include "bl_prof.h"
#include "bl_arch_bench.h"
#ifdef BL_TREE
#include "bl_tree.h"
#endif
#include "bl_vm.h"
#include "d3d9_objects.h"
#include "d3d9_render_mt.h"
#include "plat.h"
#include "plat_input.h"
#ifdef BL_VITA
#include <psp2/kernel/threadmgr.h>
#endif

static void mark_end(uint32_t *was) { bl_prof_mark(*was); }
#define MARK(id) __attribute__((cleanup(mark_end), unused)) uint32_t was_ = bl_prof_mark(id)

void bl_crash_thread_init(void);

const struct d3d_draw_data *d3d_draw_data;
int d3d_render_threaded, d3d_no_upload;

#define RING (1u << 20)
#define MAX_DATA (RING / 4)

enum op { OP_PAD, OP_STATE, OP_DRAW, OP_DRAW_UP, OP_CLEAR, OP_STRETCH, OP_PRESENT, OP_CALL, OP_IMAGE, OP_REPLAY, OP_WORLD };
enum { CAPTURE = 0x100, FIRST = 0x200 };
struct cmd { uint32_t size; uint32_t op; };
struct cmd_draw {
    struct cmd h;
    uint32_t type, min_index, nverts, start, count, index_format, stride;
    int32_t base_vertex;
    int indexed;
    uint32_t data, indices;  // ring offsets, or a guest index pointer for direct bit 16
    uint32_t streams;        // streams supplied by the queue
    uint32_t direct;         // guest ranges protected until the consumer retires the draw
    uintptr_t at[];
};
struct cmd_misc {
    struct cmd h;
    uint32_t count, flags, color, stencil, filter, has[2];
    float z;
    struct obj *src, *dst;
    uint32_t rects;  // ring offset
};
struct cmd_image { struct cmd h; struct obj *tex; uint32_t mem; };
struct cmd_call { struct cmd h; void (*fn)(void *); void *arg; };

static uint8_t *ring;
// Single producer and consumer. Do not bounce their counters between A9
// caches on every command. Publication still pairs with the sleep handshake.
static _Alignas(64) _Atomic uint32_t head;
static _Alignas(64) _Atomic uint32_t tail;
static _Alignas(64) uint32_t written, reclaimed;
static _Atomic int worker_asleep, game_waits;
static _Atomic uint32_t presented;
static uint32_t presents, window_;
static unsigned batch_size = 1, pending;
static uint32_t published;
static int stats, benchmark;
// Producer only. Time the entire slow path (including wakeup and lock
// acquisition) only when a wait predicate was true. A present that finds
// the previous frame complete therefore contributes zero.
enum queue_reason { Q_SPACE, Q_FRAME, Q_DRAIN, Q_IMAGE, Q_STREAM, Q_COUNT };
static struct { uint64_t us; unsigned count; } pressure[Q_COUNT];
static void queue_report(void)
{
    static uint32_t previous;
    plat_log("[queue] %u bytes %u count/us space %u/%llu frame %u/%llu drain %u/%llu image %u/%llu stream %u/%llu",
             (unsigned)presents, (unsigned)(written - previous),
             pressure[Q_SPACE].count, (unsigned long long)pressure[Q_SPACE].us,
             pressure[Q_FRAME].count, (unsigned long long)pressure[Q_FRAME].us,
             pressure[Q_DRAIN].count, (unsigned long long)pressure[Q_DRAIN].us,
             pressure[Q_IMAGE].count, (unsigned long long)pressure[Q_IMAGE].us,
             pressure[Q_STREAM].count, (unsigned long long)pressure[Q_STREAM].us);
    previous = written;
    memset(pressure, 0, sizeof pressure);
}

static unsigned long publications;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t work = PTHREAD_COND_INITIALIZER, done = PTHREAD_COND_INITIALIZER;
static pthread_t game_thread;
static struct d3d_state mine;  // the render thread's copy
extern struct d3d_state st;
static unsigned long nsync, nqueued;
// Why the game waited, since the last statistics line: calls and microseconds.
enum { W_DRAW, W_IMAGE, W_BUFFER, W_FREE, W_FREE_IDLE, W_STRETCH, W_FRAME, W_OTHER, W_N };
static struct { unsigned long n, us; } waits[W_N];
static const char *const wait_name[W_N] = { "draw", "image", "buffer", "free", "free-idle", "stretch", "frame", "other" };
static void waited(int why, uint64_t from)
{
    uint64_t us = plat_us() - from;
    waits[why].n++, waits[why].us += (unsigned long)us;
    bl_phase_time(why == W_FRAME ? PHASE_WAIT_FRAME : PHASE_WAIT_OTHER, us);
}

// --- render thread ------------------------------------------------------------------------

// Offsets in command payloads are relative to the original ring. On replay
// use the corresponding address in the saved copy, including for DrawUP.
#ifdef BL_ENGINE_TRIAL
extern void bl_engine_trial_frame(unsigned frame);
#endif
static int profile_queue, profile_drop;
static unsigned dropped;
static unsigned draw_serial;
unsigned bl_profile_draw_serial(void) { return draw_serial; }
static struct { uint64_t state, draw, images, buffers; unsigned states, commands, textures, meshes; } decode;
static struct { uint64_t us; unsigned draws; } encode;
extern void bl_studio_window(unsigned) __attribute__((weak));

static void encoded(uint64_t *since)
{
    if (profile_queue || bl_phases) {
        uint64_t us = plat_us() - *since;
        encode.us += us;
        encode.draws++;
        bl_phase_time(PHASE_SUBMIT, us);
    }
}

static void profile_image(struct obj *o)
{
    uint64_t start = profile_queue ? plat_us() : 0;
    be_image_changed(o);
    if (profile_queue) {
        decode.images += plat_us() - start;
        decode.textures++;
    }
}

static void profile_buffer(struct obj *o)
{
    uint64_t start = profile_queue ? plat_us() : 0;
    be_buffer_changed(o);
    if (profile_queue) {
        decode.buffers += plat_us() - start;
        decode.meshes++;
    }
}

static void decode_window(void)
{
    static unsigned frame;
    if (++frame % 60) return;
    plat_log("[decode] frame=%u states=%u state_us=%llu draws=%u draw_us=%llu textures=%u image_us=%llu meshes=%u buffer_us=%llu",
             frame, decode.states, (unsigned long long)decode.state, decode.commands, (unsigned long long)decode.draw,
             decode.textures, (unsigned long long)decode.images, decode.meshes, (unsigned long long)decode.buffers);
    memset(&decode, 0, sizeof decode);
}

static void run(struct cmd *c, uintptr_t base)
{
    struct cmd_draw *d = (struct cmd_draw *)c;
    struct cmd_misc *m = (struct cmd_misc *)c;
    uint64_t start;
    switch (c->op) {
    case OP_STATE:
        start = profile_queue ? plat_us() : 0;
        for (uint8_t *p = (uint8_t *)(c + 1), *e = (uint8_t *)c + c->size; p + 8 <= e;) {
            uint32_t off = ((uint32_t *)p)[0], n = ((uint32_t *)p)[1];
            if (!n) break;
            memcpy((uint8_t *)&mine + off, p + 8, n);
            p += 8 + ((n + 7) & ~7u);
        }
        if (profile_queue) {
            decode.state += plat_us() - start;
            decode.states++;
        }
        break;
    case OP_DRAW: {
        start = profile_queue ? plat_us() : 0;
        struct d3d_draw_data dd = {0};
        const uintptr_t *address = d->at;
        for (uint32_t mask = d->streams; mask; mask &= mask - 1) {
            unsigned i = __builtin_ctz(mask);
            uintptr_t origin = d->direct & (1u << i) ? 0 : base;
            dd.stream[i] = (const uint8_t *)(origin + *address++);
        }
        dd.indices = d->direct & (1u << 16) ? bl_g2h(d->indices) :
                     d->indices ? (const uint8_t *)(base + d->indices) : NULL;
        d3d_draw_data = &dd, d3d_no_upload = 1;
        if (profile_queue) {
            decode.draw += plat_us() - start;
            decode.commands++;
        }
        be_draw(&mine, d->type, d->base_vertex, d->min_index, d->nverts, d->start, d->count, d->indexed, 0, 0);
        d3d_draw_data = NULL, d3d_no_upload = 0;
        break;
    }
    case OP_DRAW_UP:
        d3d_no_upload = 1;
        be_draw_up(&mine, d->type, d->min_index, d->nverts, d->count, d->indices ? (uint32_t)(base + d->indices) : 0,
                   d->index_format, (uint32_t)(base + d->data), d->stride);
        d3d_no_upload = 0;
        break;
    case OP_CLEAR:
        be_clear(&mine, m->count, m->count ? (uint32_t)(base + m->rects) : 0, m->flags, m->color, m->z, m->stencil);
        break;
    case OP_STRETCH:
        be_stretch(m->src, m->has[0] ? (uint32_t)(base + m->rects) : 0, m->dst, m->has[1] ? (uint32_t)(base + m->rects + 16) : 0, m->filter);
        break;
    case OP_PRESENT:
        if (profile_queue) decode_window();
        be_present(&mine);
#ifdef BL_ARCH_BENCH
        if ((atomic_load(&presented)+1)%60 == 0) bl_arch_worker(atomic_load(&presented)+1);
#endif
        atomic_fetch_add(&presented, 1);
        break;
    case OP_WORLD:
        be_world_done(&mine);
        break;
    case OP_IMAGE: {
        // Stand-ins for the texture and its level, holding the pixels: the game may be locking the real ones by now.
        struct cmd_image *q = (struct cmd_image *)c;
        struct obj tex = *q->tex, level = *q->tex->subs[0], *one = &level;
        tex.subs = &one, level.owner = &tex, level.mem = q->mem, level.keep_mem = 0;
        profile_image(&level);
        if (level.mem) d3d_image_drop(&level);  // not sent: no GPU memory
        break;
    }
    case OP_CALL:
        ((struct cmd_call *)c)->fn(((struct cmd_call *)c)->arg);
        break;
    }
}

// In GameOS only the consumer writes and reads this buffer. A replay
// marker is ordered before the next capture, even if the producer is a
// frame ahead. No render-thread allocation or extra fence is needed.
static uint8_t *hud;
static uint32_t hud_used;
static uint32_t hud_replays, hud_bytes;  // producer counters
static void consume(struct cmd *c)
{
    if (c->op == OP_REPLAY) {
        for (uint32_t pos = 0; pos < hud_used;) {
            uint32_t offset = *(uint32_t *)(hud + pos);
            struct cmd *saved = (struct cmd *)(hud + pos + 16);
            run(saved, (uintptr_t)saved - offset);
            pos += 16 + saved->size;
        }
        return;
    }
    if (c->op & CAPTURE) {
        if (c->op & FIRST) hud_used = 0;
        c->op &= ~(CAPTURE | FIRST);
        *(uint32_t *)(hud + hud_used) = (uint32_t)((uint8_t *)c - ring);
        memcpy(hud + hud_used + 16, c, c->size);
        hud_used += 16 + c->size;
    }
    run(c, (uintptr_t)ring);
}

// The process is leaving: the render thread stops between two commands, before the exit handlers free what it uses.
static _Atomic int quitting, stopped;
static void stop_at_exit(void)
{
    if (pthread_equal(pthread_self(), game_thread)) {
        atomic_store(&quitting, 1);
        pthread_mutex_lock(&lock);
        pthread_cond_signal(&work);
        pthread_mutex_unlock(&lock);
        for (int i = 0; i < 500 && !atomic_load(&stopped); i++) usleep(1000);
    }
}

static void *render_main(void *arg)
{
    (void)arg;
#ifdef BL_TREE
    bl_tree_register(1);
#endif
#ifdef BL_VITA
    plat_vita_pin("render", 4);
#endif
    bl_crash_thread_init();
    uint32_t t = 0;
    for (;;) {
        if (atomic_load(&quitting)) {
            atomic_store(&stopped, 1);
            return NULL;
        }
        uint32_t limit = atomic_load(&head);
        // Pictures between the game's frames: also in the middle of a long run of draws.
        unsigned wait = be_idle();
        if (t == limit && wait) {
            usleep(wait < 250 ? wait : 250);
            continue;
        }
        if (t == limit) {
            pthread_mutex_lock(&lock);
            atomic_store(&worker_asleep, 1);
            while (t == atomic_load(&head) && !atomic_load(&quitting)) pthread_cond_wait(&work, &lock);
            atomic_store(&worker_asleep, 0);
            pthread_mutex_unlock(&lock);
            continue;
        }
        // Retire short runs together. Never pass the published boundary,
        // and signal a producer waiting on a call or present immediately.
        for (int i = 0; i < 8 && t != limit; i++) {
            struct cmd *c = (struct cmd *)(ring + t % RING);
            t += c->size;
            consume(c);
            if (c->op == OP_CALL || c->op == OP_PRESENT) break;
        }
        atomic_store(&tail, t);
        if (atomic_load(&game_waits)) {
            pthread_mutex_lock(&lock);
            pthread_cond_signal(&done);
            pthread_mutex_unlock(&lock);
        }
    }
    return NULL;
}

// --- the game's side -----------------------------------------------------------------------

static void kick(void)
{
    if (!atomic_load(&worker_asleep)) return;
    pthread_mutex_lock(&lock);
    pthread_cond_signal(&work);
    pthread_mutex_unlock(&lock);
}

#define WAIT_WHILE(reason, cond) do { \
        if (cond) { \
            uint64_t started_ = benchmark ? plat_us() : 0; \
            kick(); \
            pthread_mutex_lock(&lock); \
            atomic_store(&game_waits, 1); \
            while (cond) pthread_cond_wait(&done, &lock); \
            atomic_store(&game_waits, 0); \
            pthread_mutex_unlock(&lock); \
            if (benchmark) { \
                pressure[reason].count++; \
                pressure[reason].us += plat_us() - started_; \
            } \
        } \
    } while (0)

// Keep the producer's partial batch private until a single release of head.
// Publish before waiting for space or releasing references to queued objects.
static void publish(void)
{
    if (published == written) return;
    published = written;
    pending = 0;
    atomic_store(&head, written);
    publications++;
    kick();
}

static void drain(void)
{
    publish();
    WAIT_WHILE(Q_DRAIN, atomic_load(&tail) != written);
}

static void make_room(uint32_t end)
{
    if (end - reclaimed <= RING) return;
    reclaimed = atomic_load(&tail);
    if (end - reclaimed <= RING) return;
    publish();
    WAIT_WHILE(Q_SPACE, end - atomic_load(&tail) > RING);
    reclaimed = atomic_load(&tail);
}

// Room for a command of n bytes (a multiple of 16), all of it in one piece.
static void *room(uint32_t n)
{
    uint32_t h = written, left = RING - h % RING;
    if (left < n) {
        make_room(h + left);
        struct cmd *pad = (struct cmd *)(ring + h % RING);
        pad->size = left, pad->op = OP_PAD;
        h += left;
        written = h;
        publish();
    }
    make_room(h + n);
    return ring + h % RING;
}

// The interface's commands, kept to be drawn again in the next frame without running the code that paints it.
static struct { uint8_t *mem; uint32_t n, cap; int on, good; } tape;

static void keep_command(struct cmd *c)
{
    if (c->op == OP_CALL || c->op == OP_IMAGE || c->op == OP_PRESENT) {  // something had to be uploaded: not a frame to repeat
        tape.good = 0;
        return;
    }
    if (hud) {
        // Count on the producer so oversized lists simply repaint next frame.
        if (c->size + 16 > tape.cap - tape.n) {
            tape.good = 0;
            return;
        }
        c->op |= CAPTURE | (tape.n ? 0 : FIRST);
        tape.n += 16 + c->size;
        return;
    }
    if (tape.n + c->size + 16 > tape.cap) {
        tape.cap = (tape.n + c->size + 16) * 2;
        tape.mem = realloc(tape.mem, tape.cap);
        if (!tape.mem) bl_fatal("no memory for the interface's commands");
    }
    uint32_t *at = (uint32_t *)(tape.mem + tape.n);
    at[0] = (uint32_t)((const uint8_t *)c - ring), at[1] = at[2] = at[3] = 0;
    memcpy(at + 4, c, c->size);
    tape.n += 16 + c->size;
}

static void post(void *cmd, uint32_t op, uint32_t n)
{
    ((struct cmd *)cmd)->size = n, ((struct cmd *)cmd)->op = op;
    if (tape.on && tape.good) keep_command(cmd);
    written += n;
    // Bound latency for large dynamic vertex or image payloads as well.
    if (++pending >= batch_size || written - published >= 65536 || op == OP_CALL || op == OP_PRESENT)
        publish();
}
#define ALIGN(n) (((uint32_t)(n) + 15) & ~15u)

static int on_game_thread(void) { return pthread_equal(pthread_self(), game_thread); }

static int why_of(void (*fn)(void *));
// Runs fn on the render thread after everything queued, and waits for it.
static void call(void (*fn)(void *), void *arg)
{
    if (!d3d_render_threaded) {
        fn(arg);
        return;
    }
    struct cmd_call *c = room(ALIGN(sizeof *c));
    c->fn = fn, c->arg = arg;
    post(c, OP_CALL, ALIGN(sizeof *c));
    nsync++;
    uint64_t from = stats ? plat_us() : 0;
    drain();
    if (stats) waited(why_of(fn), from);
}

#define TOUCHES 192
static struct { uint32_t off, n; } touched[TOUCHES];
static int ntouched, touched_all = 1;
// Entries may be stale after send_state(). Verify the slot and exact offset
// before using it, so clearing the index between draws is unnecessary.
static uint8_t touch_slot[(sizeof st + 3) / 4];
_Static_assert(TOUCHES <= 256, "touch index must fit in one byte");

void d3d_touch(const void *p, uint32_t bytes)
{
    uint32_t off = (uint32_t)((const uint8_t *)p - (const uint8_t *)&st);
    if (touched_all || !bytes) return;
    if (ntouched && off <= touched[ntouched - 1].off + touched[ntouched - 1].n && off >= touched[ntouched - 1].off) {
        uint32_t end = off + bytes - touched[ntouched - 1].off;
        if (end > touched[ntouched - 1].n) touched[ntouched - 1].n = end;
        return;
    }
    unsigned i = touch_slot[off / 4];
    if (i < (unsigned)ntouched && touched[i].off == off) {
        if (bytes > touched[i].n) touched[i].n = bytes;
        return;
    }
    if (ntouched == TOUCHES) {
        touched_all = 1;
        return;
    }
    touch_slot[off / 4] = (uint8_t)ntouched;
    touched[ntouched].off = off, touched[ntouched++].n = bytes;
}

static void send_state(void)
{
    if (touched_all) touched[0].off = 0, touched[0].n = sizeof st, ntouched = 1;
    if (!ntouched) return;
    uint32_t n = sizeof(struct cmd) + 8;
    for (int i = 0; i < ntouched; i++) n += 8 + ((touched[i].n + 7) & ~7u);
    n = ALIGN(n);
    uint8_t *c = room(n), *p = c + sizeof(struct cmd);
    for (int i = 0; i < ntouched; i++) {
        ((uint32_t *)p)[0] = touched[i].off, ((uint32_t *)p)[1] = touched[i].n;
        memcpy(p + 8, (const uint8_t *)&st + touched[i].off, touched[i].n);
        p += 8 + ((touched[i].n + 7) & ~7u);
    }
    if (p + 8 <= c + n) ((uint32_t *)p)[0] = ((uint32_t *)p)[1] = 0;
    post(c, OP_STATE, n);
    ntouched = 0, touched_all = 0;
}

void d3d_world_done(void)
{
    static int on = -1;
    if (on < 0) on = getenv("BL_WARP") && atoi(getenv("BL_WARP"));
    if (!on || !d3d_render_threaded) return;
    send_state();
    post(room(16), OP_WORLD, 16);
}

void d3d_tape_begin(void)
{
    if (!d3d_render_threaded) return;
    tape.n = 0, tape.on = tape.good = 1;
    touched_all = 1;  // the commands start from a whole state: they are repeated after another one
}

void d3d_tape_end(void) { tape.on = 0; }

// Draws what was kept; 0: there is nothing that can be repeated.
int d3d_tape_play(void)
{
    if (!d3d_render_threaded || !tape.good || !tape.n) return 0;
    if (hud) {
        hud_replays++;
        hud_bytes += tape.n;
        post(room(16), OP_REPLAY, 16);
        touched_all = 1;
        return 1;
    }
    for (uint32_t i = 0; i < tape.n;) {
        const uint32_t *at = (const uint32_t *)(tape.mem + i);
        const struct cmd *k = (const struct cmd *)(at + 4);
        uint32_t n = k->size, op = k->op;
        uint8_t *c = room(n);
        memcpy(c, k, n);
        int32_t moved = (int32_t)((uint32_t)(c - ring) - at[0]);
        if (op == OP_DRAW || op == OP_DRAW_UP) {
            struct cmd_draw *d = (struct cmd_draw *)c;
            if (op == OP_DRAW_UP) d->data += (uint32_t)moved;
            if (d->indices) d->indices += (uint32_t)moved;
            if (op == OP_DRAW)
                for (unsigned j = 0, mask = d->streams; mask; ++j, mask &= mask - 1)
                    d->at[j] += (uintptr_t)moved;
        } else if (op == OP_CLEAR || op == OP_STRETCH) {
            ((struct cmd_misc *)c)->rects += (uint32_t)moved;
        }
        post(c, op, n);
        i += 16 + n;
    }
    touched_all = 1;  // the game's state, not the interface's, for what comes next
    return 1;
}

static uint32_t prim_verts(uint32_t type, uint32_t count)
{
    return type == 1 ? count : type == 2 ? 2 * count : type == 3 ? count + 1 : type == 5 || type == 6 ? count + 2 : 3 * count;
}

// Consecutive static buffer unlocks on map load need one rendezvous per
// batch. The game owns these objects until the synchronous flush. Never
// retain more than 512 KiB, or carry a pending write into a draw or relock.
static int batch_buffers;
static struct obj *buffers[32];
static unsigned nbuf;
static uint32_t queued_bytes;
static void buffer_now(void *o);
static void flush_buffers(void)
{
    call(buffer_now, NULL);
    nbuf = queued_bytes = 0;
}

// A dynamic buffer is writable only between Lock and Unlock. Let GXM
// read large slices directly on the render thread, then retire them with
// the command. The GPU still sees only its own fenced copy. HUD replay
// outlives the source buffer contents and must always take a snapshot.
// Only the producer accesses this table. Collisions use normal copies.
struct loan {
    struct obj *owner;
    uint32_t lo, hi, end, retry;
};
static struct loan loans[128];
static int direct_streams;
static uint32_t direct_bytes, direct_reads, direct_waits;
static uint64_t direct_us;

static struct loan *loan_slot(const struct obj *b)
{
    return &loans[b->serial % 128];
}

static int can_lend(struct obj *b, uint32_t size)
{
    if (!direct_streams || tape.on || !(b->usage & 0x200) || size < 512) return 0;
    struct loan *l = loan_slot(b);
    if (!l->owner) l->owner = b;
    return l->owner == b && (!l->retry || (int32_t)(presents - l->retry) >= 0);
}

static void lend(struct obj *b, uint32_t offset, uint32_t size, uint32_t end)
{
    struct loan *l = loan_slot(b);
    if (!l->hi || offset < l->lo) l->lo = offset;
    if (offset + size > l->hi) l->hi = offset + size;
    l->end = end;
    l->retry = 0;
    direct_bytes += size;
    direct_reads++;
}

void d3d_buffer_before_lock(struct obj *b, uint32_t offset, uint32_t size)
{
    struct loan *l = loan_slot(b);
    if (l->owner == b && l->hi && offset < l->hi && offset + size > l->lo) {
        // Use unsigned distances in the wrapping ring. A disjoint append
        // does not need to publish or wake the consumer.
        if (written - l->end < written - atomic_load(&tail)) {
            uint64_t start = stats ? plat_us() : 0;
            publish();
            WAIT_WHILE(Q_STREAM, written - l->end < written - atomic_load(&tail));
            if (stats) direct_us += plat_us() - start;
            direct_waits++;
            l->retry = presents + 8; // rapidly rewritten buffers are cheaper to copy
        }
        l->hi = 0;
    }
    for (unsigned i = 0; i < nbuf; i++)
        if (buffers[i] == b) {
            flush_buffers();
            return;
        }
}

// The game unlocks the mip levels of a new texture one by one. Both
// backends consume the whole chain. Retain at most one unfinished chain
// and submit it before its first draw, a texture switch or presentation.
static int batch_mips, async_images;
// Immutable until the renderer finishes. A slot retains at most 768 KiB
// of guest pixels. Collisions use the ordinary synchronous command.
struct upload_slot {
    _Atomic(struct obj *) owner;
    struct obj *surface;
};
static struct upload_slot initial[4];
static unsigned submitted, conflicts;
static uint64_t submitted_bytes, blocked_us;

static struct upload_slot *image_slot(struct obj *o)
{
    return &initial[(o->serial ^ (o->serial >> 3)) % 4];
}

static void upload_now(void *ptr)
{
    struct upload_slot *slot = ptr;
    profile_image(slot->surface);
    atomic_store(&slot->owner, NULL);
}

// Called on the guest side before touching storage or inspecting GPU state.
// The render thread itself must never wait for its own queue.
void d3d_image_before_access(struct obj *s)
{
    if (!async_images) return;
    struct obj *o = s->owner ? s->owner : s;
    if (o->type != OBJ_TEXTURE) return;
    struct upload_slot *slot = image_slot(o);
    if (atomic_load(&slot->owner) != o) return;
    if (!on_game_thread()) {
        while (atomic_load(&slot->owner) == o) usleep(50);
        return;
    }
    uint64_t start = stats ? plat_us() : 0;
    WAIT_WHILE(Q_IMAGE, atomic_load(&slot->owner) == o);
    if (stats) {
        conflicts++;
        blocked_us += plat_us() - start;
    }
}

static int queue_initial(struct obj *o, struct obj *s)
{
    struct upload_slot *slot = image_slot(o);
    if (atomic_load(&slot->owner) || !o->nsubs || s != o->subs[o->nsubs - 1]) return 0;
    uint32_t bytes = 0;
    for (uint32_t i = 0; i < o->nsubs; ++i) {
        struct obj *level = o->subs[i];
        if (!level || !level->mem || level->keep_mem || (level != s && !level->dirty) ||
            level->size > (768u << 10) - bytes) return 0;
        bytes += level->size;
    }
    if (bytes < 4096) return 0;
    struct cmd_call *c = room(ALIGN(sizeof *c));
    slot->surface = s;
    atomic_store(&slot->owner, o);
    c->fn = upload_now;
    c->arg = slot;
    post(c, OP_CALL, ALIGN(sizeof *c));
    submitted++;
    submitted_bytes += bytes;
    if (submitted == 1 || submitted == 100 || submitted == 1000)
        plat_log("[upload] %u initial textures queued, %u KiB", submitted, (unsigned)(submitted_bytes >> 10));
    return 1;
}

static struct obj *pending_level;
static void image_now(void *o);
static void flush_levels(void)
{
    struct obj *s = pending_level;
    pending_level = NULL;
    call(image_now, s);
}

// A bound texture still has to be uploaded.
static int textures_pending(void)
{
    if (nbuf) flush_buffers();
    if (pending_level) flush_levels();
    for (int i = 0; i < 16; i++) {
        struct obj *t = st.texture[i];
        if (!t || t->clean || (t->usage & 1)) continue;
        d3d_image_before_access(t);
        if (!t->gpu) return 1;
        if (t->stuck && presents - t->stuck < 30) continue;  // tried lately: waiting for each draw would not help
        for (uint32_t k = 0; k < t->nsubs; k++)
            if (t->subs[k] && t->subs[k]->dirty) return 1;
        t->clean = 1;
    }
    return 0;
}

// After a draw that waited: textures it still could not send whole are left alone for a while (or until they change).
static void note_stuck(void)
{
    for (int i = 0; i < 16; i++) {
        struct obj *t = st.texture[i];
        if (!t || (t->usage & 1)) continue;
        t->stuck = 0;
        for (uint32_t k = 0; k < t->nsubs; k++)
            if (t->subs[k] && t->subs[k]->dirty) t->stuck = presents ? presents : 1;
    }
}

struct draw_args { uint32_t a[10]; int32_t base; int up; };
static void draw_now(void *arg)
{
    struct draw_args *d = arg;
    if (d->up) be_draw_up(&mine, d->a[0], d->a[1], d->a[2], d->a[3], d->a[4], d->a[5], d->a[6], d->a[7]);
    else be_draw(&mine, d->a[0], d->base, d->a[1], d->a[2], d->a[3], d->a[4], (int)d->a[5], 0, 0);
}

void d3d_render_draw(struct d3d_state *s, uint32_t type, int32_t base_vertex, uint32_t min_index, uint32_t nverts,
                     uint32_t start, uint32_t count, int indexed, uint32_t unused0, uint32_t unused1)
{
    MARK(PROF_DRAW);
    if (profile_queue || bl_phases) ++draw_serial;
    if (profile_drop && presents >= 300) {
        ++dropped;
        return;
    }
    __attribute__((cleanup(encoded))) uint64_t started = profile_queue || bl_phases ? plat_us() : 0;
    if (!d3d_render_threaded) {
        be_draw(s, type, base_vertex, min_index, nverts, start, count, indexed, unused0, unused1);
        return;
    }
    if (!count) return;
    send_state();
    uint32_t verts = prim_verts(type, count), n = 0, header = sizeof(struct cmd_draw);
    uint32_t first = indexed ? min_index : 0, nv = indexed ? nverts : verts, copy[16][2], streams = 0, isize = 0, ioff = 0;
    uint32_t direct = 0;
    int now = textures_pending() || (indexed && !nverts) || (indexed && !s->indices);
    for (int i = 0; i < 16 && !now; i++) {
        struct obj *b = s->stream[i];
        if (!b || !b->mem) continue;
        int64_t from = (int64_t)s->stream_offset[i] + ((int64_t)base_vertex + first) * s->stream_stride[i];
        int64_t len = s->stream_stride[i] ? (int64_t)nv * s->stream_stride[i] : 64;
        if (from < 0 || from >= b->size) {
            now = 1;
            break;
        }
        if (from + len <= b->size && can_lend(b, (uint32_t)len)) direct |= 1u << i;
        if (from + len > b->size) len = b->size - from;
        copy[i][0] = (uint32_t)from, copy[i][1] = (uint32_t)len, streams |= 1u << i;
        header += sizeof(uintptr_t);
        if (!(direct & (1u << i))) n += ALIGN(len);
    }
    header = ALIGN(header);
    n += header;
    if (!now && indexed && s->indices->mem) {
        uint32_t w = s->indices->format == 102 ? 4 : 2;
        ioff = start * w, isize = verts * w;
        if ((uint64_t)ioff + isize > s->indices->size) now = 1;
        if (!now && can_lend(s->indices, isize)) direct |= 1u << 16;
        else n += ALIGN(isize);
    }
    if (now || n > MAX_DATA) {
        struct draw_args d = { { type, min_index, nverts, start, count, (uint32_t)indexed }, base_vertex, 0 };
        call(draw_now, &d);
        note_stuck();
        return;
    }
    struct cmd_draw *c = room(n);
    uint8_t *p = (uint8_t *)c + header;
    uintptr_t *address = c->at;
    c->type = type, c->base_vertex = base_vertex, c->min_index = min_index, c->nverts = nverts, c->start = start;
    c->count = count, c->indexed = indexed, c->streams = streams, c->indices = 0, c->direct = direct;
    for (uint32_t mask = streams; mask; mask &= mask - 1) {
        unsigned i = __builtin_ctz(mask);
        uintptr_t offset = (uintptr_t)first * s->stream_stride[i];
        if (direct & (1u << i)) {
            lend(s->stream[i], copy[i][0], copy[i][1], written + n);
            *address++ = (uintptr_t)bl_g2h(s->stream[i]->mem) + copy[i][0] - offset;
            continue;
        }
        bl_bulk_move(p, (const uint8_t *)bl_g2h(s->stream[i]->mem) + copy[i][0], copy[i][1]);
        *address++ = (uintptr_t)(p - ring) - offset;
        p += ALIGN(copy[i][1]);
    }
    if (direct & (1u << 16)) {
        lend(s->indices, ioff, isize, written + n);
        c->indices = s->indices->mem + ioff;
    } else if (isize) memcpy(p, (const uint8_t *)bl_g2h(s->indices->mem) + ioff, isize), c->indices = (uint32_t)(p - ring);
    post(c, OP_DRAW, n);
    nqueued++;
}

void d3d_render_draw_up(struct d3d_state *s, uint32_t type, uint32_t min_index, uint32_t nverts, uint32_t count,
                        uint32_t indices, uint32_t index_format, uint32_t data, uint32_t stride)
{
    MARK(PROF_DRAW_UP);
    if (profile_queue || bl_phases) ++draw_serial;
    if (profile_drop && presents >= 300) {
        ++dropped;
        return;
    }
    __attribute__((cleanup(encoded))) uint64_t started = profile_queue || bl_phases ? plat_us() : 0;
    if (!d3d_render_threaded) {
        be_draw_up(s, type, min_index, nverts, count, indices, index_format, data, stride);
        return;
    }
    if (!count) return;
    send_state();
    uint32_t verts = prim_verts(type, count), nv = indices ? min_index + nverts : verts;
    uint32_t vsize = nv * stride, isize = indices ? verts * (index_format == 102 ? 4 : 2) : 0;
    uint32_t n = ALIGN(sizeof(struct cmd_draw)) + ALIGN(vsize) + ALIGN(isize);
    if (textures_pending() || n > MAX_DATA || (indices && !nverts)) {
        struct draw_args d = { { type, min_index, nverts, count, indices, index_format, data, stride }, 0, 1 };
        call(draw_now, &d);
        note_stuck();
        return;
    }
    struct cmd_draw *c = room(n);
    uint8_t *p = (uint8_t *)c + ALIGN(sizeof *c);
    c->type = type, c->min_index = min_index, c->nverts = nverts, c->count = count, c->index_format = index_format;
    c->stride = stride, c->indices = 0;
    bl_bulk_move(p, bl_g2h(data), vsize), c->data = (uint32_t)(p - ring), p += ALIGN(vsize);
    if (isize) memcpy(p, bl_g2h(indices), isize), c->indices = (uint32_t)(p - ring);
    post(c, OP_DRAW_UP, n);
    nqueued++;
}

void d3d_render_clear(struct d3d_state *s, uint32_t count, uint32_t rects, uint32_t flags, uint32_t color, float z,
                      uint32_t stencil)
{
    MARK(PROF_CLEAR);
    if (!d3d_render_threaded) {
        be_clear(s, count, rects, flags, color, z, stencil);
        return;
    }
    send_state();
    if (!rects || count > 1024) count = 0;
    uint32_t n = ALIGN(sizeof(struct cmd_misc)) + 16 * count;
    struct cmd_misc *c = room(n);
    c->count = count, c->flags = flags, c->color = color, c->z = z, c->stencil = stencil;
    c->rects = (uint32_t)((uint8_t *)c - ring) + ALIGN(sizeof *c);
    if (count) memcpy(ring + c->rects, bl_g2h(rects), 16 * count);
    post(c, OP_CLEAR, n);
}

struct stretch_args { struct obj *src, *dst; uint32_t sr, dr, filter; };
static void stretch_now(void *arg)
{
    struct stretch_args *a = arg;
    be_stretch(a->src, a->sr, a->dst, a->dr, a->filter);
}

static int on_gpu(struct obj *o)
{
    return o && ((o->owner && (o->owner->usage & 1)) || (o->usage & 1) || o == st.back_buffer);
}

void d3d_render_stretch(struct obj *src, uint32_t src_rect, struct obj *dst, uint32_t dst_rect, uint32_t filter)
{
    MARK(PROF_STRETCH);
    if (!d3d_render_threaded || !on_gpu(src) || !on_gpu(dst)) {
        struct stretch_args a = { src, dst, src_rect, dst_rect, filter };
        call(stretch_now, &a);
        return;
    }
    uint32_t n = ALIGN(sizeof(struct cmd_misc)) + 32;
    struct cmd_misc *c = room(n);
    c->src = src, c->dst = dst, c->filter = filter, c->has[0] = src_rect != 0, c->has[1] = dst_rect != 0;
    c->rects = (uint32_t)((uint8_t *)c - ring) + ALIGN(sizeof *c);
    if (src_rect) memcpy(ring + c->rects, bl_g2h(src_rect), 16);
    if (dst_rect) memcpy(ring + c->rects + 16, bl_g2h(dst_rect), 16);
    post(c, OP_STRETCH, n);
}

// The engine's own clock readings of its frame (_Host_RunFrame, 20B42E60): where the game thread's time goes.
// Present happens inside "screen", so the last three phases are the frame before.
extern double loc_20B42E60[] __attribute__((weak));
static void phases(void)
{
    static const char *name[] = { "wait+input", NULL, "server", "client", "screen", "sound1", "sound", "sound2", "tail" };
    static double sum[9];
    static unsigned n;
    if (!loc_20B42E60) return;
    const double *t = loc_20B42E60;
    double at[10] = { t[0], t[0], t[2], t[3], t[4], t[5], t[6], t[7], t[8], t[9] };
    static double old[10];
#ifdef BL_ARCH_BENCH
    bl_arch_frame(presents, old, t);
    memcpy(old, at, sizeof old);
    return;
#endif
    if (profile_queue) {
        static double server, client, screen, rest;
        static unsigned samples;
        if (old[0] && t[0] > old[0] && old[2] <= old[3] && old[3] <= old[4] &&
            old[4] <= t[5] && t[5] <= t[0] && old[0] <= old[2]) {
            server += old[3] - old[2];
            client += old[4] - old[3];
            screen += t[5] - old[4];
            rest += old[2] - old[0] + t[0] - t[5];
            samples++;
        }
        if (!(presents % 60)) {
            plat_log("[phase60] last=%u samples=%u server_us=%u client_us=%u screen_us=%u rest_us=%u",
                     presents-1, samples, (unsigned)(server*1e6), (unsigned)(client*1e6),
                     (unsigned)(screen*1e6), (unsigned)(rest*1e6));
            samples = 0;
            server = client = screen = rest = 0;
        }
    }
    if (old[0] && t[0] > old[0]) {
        sum[0] += t[2] - t[0], sum[2] += t[3] - t[2], sum[3] += t[4] - t[3];
        sum[4] += at[5] - old[4];  // written after Present: the frame before
        for (int i = 5; i < 9; i++) sum[i] += at[i + 1] - at[i];
        n++;
    }
    memcpy(old, at, sizeof old);
    if (n < 300) return;
    char line[256];
    int k = 0;
    for (int i = 0; i < 9; i++)
        if (name[i]) k += snprintf(line + k, sizeof line - (size_t)k, " %s %.1f", name[i], sum[i] * 1000 / n);
    plat_log("[phase] ms:%s", line);
    memset(sum, 0, sizeof sum), n = 0;
}

#ifdef BL_TREE
static void tree_barrier(void *arg) { (void)arg; }
static void tree_sync(void) { call(tree_barrier, NULL); }
#endif

void d3d_render_present(struct d3d_state *s)
{
    MARK(PROF_PRESENT);
    if (nbuf) flush_buffers();
    if (pending_level) flush_levels();
    bl_prof_frame();
    if (!d3d_render_threaded) {
        be_present(s);
        return;
    }
    send_state();
    struct cmd *c = room(16);
    post(c, OP_PRESENT, 16);
    presents++;
#ifdef BL_ENGINE_TRIAL
    if (benchmark && (presents == 270 || presents == 300)) bl_engine_trial_frame(presents);
#endif
    uint64_t from = stats ? plat_us() : 0;
    WAIT_WHILE(Q_FRAME, presents - atomic_load(&presented) > 1);  // at most one frame behind
    if (stats) waited(W_FRAME, from);
    pin_frame(window_);
    if (stats) phases();
    if (bl_phases) {
        static unsigned drawn;
        bl_phase_frame(bl_thread_cpu, draw_serial - drawn), drawn = draw_serial;
    }
    if (benchmark && presents % 60 == 0) {
        queue_report();
#ifdef BL_TREE
        bl_tree_frame(presents,tree_sync);
#endif
        if (profile_queue) {
            plat_log("[encode] frame=%u calls=%u draw_us=%llu", presents, encode.draws, (unsigned long long)encode.us);
            if (profile_drop) {
                plat_log("[drop] frame=%u calls=%u", presents, dropped);
                dropped = 0;
            }
            memset(&encode, 0, sizeof encode);
            if (bl_studio_window) bl_studio_window(presents);
        }
#ifdef BL_GAMEOS
        bl_cache_window(presents);
#endif
    }
    if (stats && direct_streams && presents % 120 == 0) {
        plat_log("[streams] %u ranges, %u KiB off game thread, %u conflicts, %.2f ms blocked in 120 frames",
                 direct_reads, direct_bytes >> 10, direct_waits, direct_us / 1000.0);
        direct_reads = direct_bytes = direct_waits = 0;
        direct_us = 0;
    }
    if (stats && hud && presents % 120 == 0) {
        plat_log("[mt] HUD: %u replays, %u KiB in 120 frames", hud_replays, hud_bytes >> 10);
        hud_replays = hud_bytes = 0;
    }
    if (stats && presents % 600 == 0) {
        plat_log("[mt] per frame: %.1f draws queued, %.1f waits for the render thread, %.1f publications", nqueued / 600.0, nsync / 600.0, publications / 600.0);
        char line[320];
        int at = 0;
        for (int i = 0; i < W_N; i++)
            at += snprintf(line + at, sizeof line - (size_t)at, " %s %.1f/%.2f", wait_name[i], waits[i].n / 600.0, waits[i].us / 600000.0);
        plat_log("[mt] waits per frame, count/ms:%s", line);
        if (async_images)
            plat_log("[upload] total %u textures, %u KiB, %u access waits, %.2f ms blocked",
                     submitted, (unsigned)(submitted_bytes >> 10), conflicts, blocked_us / 1000.0);
        memset(waits, 0, sizeof waits);
        nqueued = nsync = publications = 0;
    }
}

// --- waiting calls ----------------------------------------------------------------------------

static void init_now(void *w) { be_init((uint32_t)(uintptr_t)w); }
static void size_now(void *a) { be_resize(((uint32_t *)a)[0], ((uint32_t *)a)[1]); }
static void windowed_now(void *a) { be_windowed(*(int *)a); }
static void fill_now(void *a) { uint32_t *u = ((void **)a)[1]; be_color_fill(((void **)a)[0], u[0], u[1]); }
static void read_now(void *o) { be_read_back(o); }
static void image_now(void *o) { profile_image(o); }
static void buffer_now(void *o)
{
    if (o) profile_buffer(o);
    else for (unsigned i = 0; i < nbuf; i++) profile_buffer(buffers[i]);
}
static void free_now(void *o) { be_free(o); }

static int why_of(void (*fn)(void *))
{
    return fn == draw_now ? W_DRAW : fn == image_now ? W_IMAGE : fn == buffer_now ? W_BUFFER : fn == free_now ? W_FREE
           : fn == stretch_now ? W_STRETCH : W_OTHER;
}

void d3d_render_init(uint32_t window)
{
    window_ = window;
    if (!ring) {
        const char *e = getenv("BL_RENDER_THREAD");
        const char *batch = getenv("BL_RENDER_BATCH");
        int n = batch ? atoi(batch) : 1;
        const char *bench = getenv("BL_BENCH");
        benchmark = bench && atoi(bench);
#ifdef BL_ENGINE_TRIAL
        bl_engine_trial_frame(0);
#endif
        const char *profile = getenv("BL_DRAW_PROFILE");
        profile_queue = benchmark && profile && atoi(profile);
        const char *mode = getenv("BL_BENCH_MODE");
        profile_drop = profile_queue && mode && !strcmp(mode, "no_draw_commands");
        stats = benchmark || getenv("BL_FRAME_STATS") != NULL;
        if (stats) bl_phase_start();
        batch_size = n < 1 ? 1 : n > 64 ? 64 : (unsigned)n;
        game_thread = pthread_self();
#ifdef BL_TREE
        bl_tree_register(0);
#endif
        uint32_t g = 0;
        if ((!e || atoi(e)) && be_threads()) g = bl_guest_malloc(RING + 64);
        if (g) {
            ring = bl_g2h((g + 63) & ~63u);
#ifdef BL_GAMEOS
            const char *direct = getenv("BL_RENDER_STREAMS");
            // Keep guest memory out of the default render queue. Opt in
            // separately from GameOS until hardware startup is verified.
            direct_streams = direct && atoi(direct);
            const char *buffers_on = getenv("BL_BUFFER_BATCH");
            const char *batch_levels = getenv("BL_MIP_BATCH");
            const char *images = getenv("BL_ASYNC_IMAGES"), *gxm = getenv("BL_GXM");
            // Allow direct measurements on stock firmware and Vita3K
            // without making the extra 512 KiB retention a stock default.
            batch_buffers = buffers_on ? (plat_gameos_active || (gxm && atoi(gxm))) && atoi(buffers_on)
                                       : plat_gameos_active && plat_gameos_fast;
            async_images = gxm && atoi(gxm) && (images ? atoi(images) : plat_gameos_fast);
            batch_mips = batch_levels ? atoi(batch_levels) : (plat_gameos_fast || async_images);
            const char *replay = getenv("BL_HUD_WORKER");
            if (plat_gameos_active && (replay ? atoi(replay) : plat_gameos_fast) && (plat_gameos_cpus & 4)) {
                uint32_t mem = bl_guest_malloc((RING / 2) + 16);
                if (mem) {
                    hud = bl_g2h((mem + 15u) & ~15u);
                    tape.cap = RING / 2;
                }
            }
#endif
            pthread_t t;
            pthread_attr_t a;
            pthread_attr_init(&a);
            pthread_attr_setstacksize(&a, 2u << 20);
            if (!pthread_create(&t, &a, render_main, NULL)) d3d_render_threaded = 1;
            pthread_attr_destroy(&a);
        }
        plat_log("[mt] drawing on %s", d3d_render_threaded ? "its own thread" : "the game's thread");
        if (d3d_render_threaded) plat_log("[mt] publish up to %u commands at once", batch_size);
        if (d3d_render_threaded && hud) plat_log("[mt] HUD capture and replay on render thread");
    }
    call(init_now, (void *)(uintptr_t)window);
    // After the driver has registered its own handlers: they run in reverse, and the thread must stop before them.
    static int once;
    if (d3d_render_threaded && !once++) atexit(stop_at_exit);
}

void d3d_render_resize(uint32_t width, uint32_t height) { uint32_t a[2] = { width, height }; call(size_now, a); }
void d3d_render_windowed(int windowed) { call(windowed_now, &windowed); }

void d3d_render_color_fill(struct obj *surf, uint32_t rect, uint32_t color)
{
    uint32_t u[2] = { rect, color };
    void *a[2] = { surf, u };
    call(fill_now, a);
}

struct pixels_args { const void *p; uint32_t w, h; int up; const int32_t *s, *d; };
static void pixels_now(void *arg) { struct pixels_args *a = arg; be_present_pixels(a->p, a->w, a->h, a->up, a->s, a->d); }

void d3d_render_present_pixels(const void *pixels, uint32_t w, uint32_t h, int bottom_up, const int32_t src_rect[4],
                               const int32_t dst_rect[4])
{
    struct pixels_args a = { pixels, w, h, bottom_up, src_rect, dst_rect };
    call(pixels_now, &a);
    if (d3d_render_threaded) pin_frame(window_);
}

void d3d_render_read_back(struct obj *rt) { call(read_now, rt); }

void d3d_image_changed(struct obj *s)
{
    MARK(PROF_IMAGE);
    if (!s) return;
    struct obj *o = s->owner;
    d3d_image_before_access(s);
    if (o) o->stuck = 0, o->clean = 0;
    if (nbuf && on_game_thread()) flush_buffers();
    if (batch_mips && d3d_render_threaded && on_game_thread()) {
        if (pending_level && pending_level->owner != o) flush_levels();
        if (o && o->type == OBJ_TEXTURE && o->nsubs > 1 && !o->gpu && !(o->usage & (1 | 0x200)) &&
            (o->pool == 0 || o->pool == 1) && !s->keep_mem && s->mem && s != o->subs[o->nsubs - 1]) {
            s->dirty = 1;
            pending_level = s;
            return;
        }
        // The normal upload below handles the last level and all dirty siblings.
        if (pending_level && pending_level->owner == o) pending_level = NULL;
    }
    // As gl_image_changed: what is not uploaded at once is only marked, and a draw that needs it waits for it.
    int later = !o || (o->type != OBJ_TEXTURE && o->type != OBJ_CUBETEXTURE) || (o->usage & 1) ||
                !(o->pool == 1 || (o->pool == 0 && !(o->usage & 0x200))) || (s->keep_mem && o->gpu);
    if (d3d_render_threaded && (later || !on_game_thread())) {
        s->dirty = 1;
        if (o) o->clean = 0;  // again: another thread may have looked in between
        return;
    }
    if (async_images && d3d_render_threaded && o->type == OBJ_TEXTURE && !o->gpu &&
        !(o->usage & (1 | 0x200)) && queue_initial(o, s)) return;
    // The only level of a texture that was drawn before (small pictures the game writes every frame): the pixels go along
    // with the command, nobody waits.
    if (d3d_render_threaded && o->type == OBJ_TEXTURE && o->nsubs == 1 && o->gpu && s->mem && !s->keep_mem) {
        struct cmd_image *c = room(ALIGN(sizeof *c));
        c->tex = o, c->mem = s->mem;
        s->mem = 0, s->dirty = 0;
        post(c, OP_IMAGE, ALIGN(sizeof *c));
        return;
    }
    call(image_now, s);
}

void d3d_buffer_changed(struct obj *b)
{
    MARK(PROF_BUFFER);
    if (d3d_render_threaded && (!b || !b->mem || (b->usage & 0x200) || b->pool == 2 || !on_game_thread())) return;
    if (batch_buffers && d3d_render_threaded) {
        if (pending_level) flush_levels();
        if (nbuf && b->size > (512u << 10) - queued_bytes) flush_buffers();
        if (b->size <= (512u << 10)) {
            buffers[nbuf++] = b;
            queued_bytes += b->size;
            if (nbuf == sizeof buffers / sizeof buffers[0]) flush_buffers();
            return;
        }
    }
    call(buffer_now, b);
}

void d3d_render_free(struct obj *o)
{
    if (o->type >= OBJ_DINPUT) return;
    d3d_image_before_access(o);
    if (o->type == OBJ_VERTEXBUFFER || o->type == OBJ_INDEXBUFFER) {
        d3d_buffer_before_lock(o, 0, o->size);
        struct loan *l = loan_slot(o);
        if (l->owner == o) *l = (struct loan){0};
    }
    if (pending_level && (pending_level == o || pending_level->owner == o)) pending_level = NULL;
    tape.good = 0;  // it may name this object
    if (o->gpu) call(free_now, o);
    else if (d3d_render_threaded && on_game_thread()) {  // a queued draw may still name it
        uint64_t from = stats ? plat_us() : 0;
        drain();
        if (stats) waited(W_FREE_IDLE, from);
    }
}
