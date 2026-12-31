// MP3 decoding on another core: the game decodes its music and radio on its main thread, inside the frame.
//
// mssmp3's ASI_stream_process (mssmp3_Decode) comes here. One worker thread runs the original on its own guest CPU,
// ahead of what the game asked for; the compressed bytes it reads were fetched beforehand on the game's thread, with
// the game's own callback, so the engine's file cache is only ever used from there. The decoder keeps scratch values
// in globals: every decode is the worker's, one stream at a time. BL_MP3_THREAD=0: the original, in place.
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

#include "bl_vm.h"
#include "llasm_cpu.h"
#include "plat.h"
#ifdef BL_VITA
#include <psp2/kernel/threadmgr.h>
#endif

extern void mssmp3_DecodeOrig(void *cpu), mssmp3_CloseOrig(void *cpu), mssmp3_SeekOrig(void *cpu), bl_mssmp3_fetch_stub(void *cpu);
void bl_crash_thread_init(void);

#define U32(a) (*(uint32_t *)bl_g2h(a))
#define IN_SIZE 16384    // compressed bytes held for a stream
#define IN_FRAME 6144    // enough for any frame, the search for its header (4096) included
#define OUT_SIZE 36864   // decoded bytes held for a stream
#define CHUNK 1152       // decoded at a time

struct mp3 {
    uint32_t stream, user, fetch;  // the game's stream, its callback and the callback's argument
    uint32_t in_at, in_n, out_at, out_n;
    int eof, done;                 // the game's callback had no more; the decoder gave less than a chunk
    int busy;                      // the worker is in this stream's decoder
    uint32_t guest;                // guest memory of a chunk
    uint32_t sum, total;           // BL_MP3_SUM
    struct mp3 *next;
    uint8_t in[IN_SIZE], out[OUT_SIZE];
};

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t work = PTHREAD_COND_INITIALIZER, ready = PTHREAD_COND_INITIALIZER;
static struct mp3 *streams, *current;
static uint16_t game_cw = 0x037f;

static int threaded(void)
{
    static int on = -1;
    if (on < 0) on = getenv("BL_MP3_THREAD") ? atoi(getenv("BL_MP3_THREAD")) : 1;
    return on;
}

static struct mp3 *find(uint32_t stream)
{
    struct mp3 *m = streams;
    while (m && m->stream != stream) m = m->next;
    return m;
}

// A chunk can be decoded without running out of input half way (the lock is held).
static int can_decode(const struct mp3 *m)
{
    return !m->done && m->out_n + CHUNK <= OUT_SIZE && (m->eof || m->in_n >= IN_FRAME);
}

// The decoder's read callback, on the worker: (user, buffer, bytes, offset), stdcall.
void bl_mssmp3_Fetch(void *vcpu)
{
    _cpu *cpu = vcpu;
    uint32_t *sp = bl_g2h(esp), to = sp[2], n = sp[3], got = 0;
    pthread_mutex_lock(&lock);
    struct mp3 *m = current;
    if (m) {
        got = n < m->in_n ? n : m->in_n;
        for (uint32_t i = 0; i < got;) {
            uint32_t run = IN_SIZE - m->in_at < got - i ? IN_SIZE - m->in_at : got - i;
            memcpy((uint8_t *)bl_g2h(to) + i, m->in + m->in_at, run);
            m->in_at = (m->in_at + run) % IN_SIZE, i += run;
        }
        m->in_n -= got;
    }
    pthread_mutex_unlock(&lock);
    eax = got;
    sp[4] = sp[0], esp += 16;
}

static void *worker(void *arg)
{
    (void)arg;
#ifdef BL_VITA
    sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), SCE_KERNEL_CPU_MASK_USER_1);
#endif
    bl_crash_thread_init();
    _cpu *cpu = bl_cpu_new(256u << 10);
    pthread_mutex_lock(&lock);
    for (;;) {
        struct mp3 *m = NULL;  // the stream with the least decoded
        for (struct mp3 *i = streams; i; i = i->next)
            if (can_decode(i) && (!m || i->out_n < m->out_n)) m = i;
        if (!m) {
            pthread_cond_wait(&work, &lock);
            continue;
        }
        current = m, m->busy = 1;
        cpu->_st_cw = game_cw;
        pthread_mutex_unlock(&lock);
        uint32_t a[3] = { m->stream, m->guest, CHUNK };
        uint32_t n = bl_call_guest(cpu, bl_h2g((void *)mssmp3_DecodeOrig), BL_STDCALL, 0, 3, a);
        pthread_mutex_lock(&lock);
        if (n > CHUNK) n = 0;
        const uint8_t *from = bl_g2h(m->guest);
        uint32_t end = (m->out_at + m->out_n) % OUT_SIZE, run = OUT_SIZE - end < n ? OUT_SIZE - end : n;
        memcpy(m->out + end, from, run);
        memcpy(m->out, from + run, n - run);
        m->out_n += n;
        if (n < CHUNK) m->done = 1;
        current = NULL, m->busy = 0;
        pthread_cond_broadcast(&ready);
    }
    return NULL;
}

// Reads ahead with the game's callback, on the game's thread; the lock is not held in the callback, and the worker
// only ever takes from the front.
static void read_ahead(_cpu *cpu, struct mp3 *m, uint32_t offset)
{
    static uint32_t buf;
    if (!buf) buf = bl_guest_malloc(4096);
    pthread_mutex_lock(&lock);
    m->eof = 0;
    while (IN_SIZE - m->in_n >= 4096) {
        pthread_mutex_unlock(&lock);
        uint32_t a[4] = { m->user, buf, 4096, offset }, n = bl_call_guest(cpu, m->fetch, BL_STDCALL, 0, 4, a);
        offset = 0xffffffffu;
        pthread_mutex_lock(&lock);
        if ((int32_t)n <= 0 || n > 4096) {
            m->eof = 1;
            break;
        }
        const uint8_t *from = bl_g2h(buf);
        uint32_t end = (m->in_at + m->in_n) % IN_SIZE, run = IN_SIZE - end < n ? IN_SIZE - end : n;
        memcpy(m->in + end, from, run);
        memcpy(m->in, from + run, n - run);
        m->in_n += n;
    }
    pthread_mutex_unlock(&lock);
}

static void check_sum(struct mp3 *m, const uint8_t *p, uint32_t n)
{
    static int on = -1;
    if (on < 0) on = getenv("BL_MP3_SUM") != NULL;
    if (!on) return;
    for (uint32_t i = 0; i < n; i++) {
        m->sum = (m->sum ^ p[i]) * 16777619u;
        if (++m->total % 4096 == 0) plat_log("[mp3] %u bytes, sum %08x", (unsigned)m->total, (unsigned)m->sum);
    }
}

// ASI_stream_process(stream, buffer, bytes): the bytes written; the rest is zeroed.
void bl_mssmp3_Decode(void *vcpu)
{
    _cpu *cpu = vcpu;
    uint32_t a[3], *sp = bl_g2h(esp);
    memcpy(a, sp + 1, sizeof a);
    sp[3] = sp[0], esp += 12;  // stdcall: the hook pops the return address
    struct mp3 *m = find(a[0]);
    if (!m) {
        m = calloc(1, sizeof *m);
        if (!m || !(m->guest = bl_guest_malloc(CHUNK))) bl_fatal("out of memory for an MP3 stream");
        m->stream = a[0], m->user = U32(a[0]), m->fetch = U32(a[0] + 4), m->sum = 2166136261u;
        if (threaded()) {
            U32(a[0] + 4) = bl_h2g((void *)bl_mssmp3_fetch_stub);
            read_ahead(cpu, m, U32(a[0] + 0xaa24));  // where the next read starts: 0 on a new stream, else -1
        }
        static int started;
        pthread_mutex_lock(&lock);
        m->next = streams, streams = m;
        pthread_mutex_unlock(&lock);
        pthread_t t;
        pthread_attr_t at;
        if (threaded() && !started++) {
            pthread_attr_init(&at);
            pthread_attr_setstacksize(&at, 512u << 10);
            if (pthread_create(&t, &at, worker, NULL)) bl_fatal("no MP3 thread");
            pthread_attr_destroy(&at);
        }
    } else if (threaded()) {
        read_ahead(cpu, m, 0xffffffffu);
    }
    if (!threaded()) {
        uint32_t n = bl_call_guest(cpu, bl_h2g((void *)mssmp3_DecodeOrig), BL_STDCALL, 0, 3, a);
        check_sum(m, bl_g2h(a[1]), n);
        eax = n;
        return;
    }
    uint8_t *to = bl_g2h(a[1]);
    uint32_t want = (int32_t)a[2] > 0 ? a[2] : 0, n = 0;
    pthread_mutex_lock(&lock);
    game_cw = cpu->_st_cw;
    if (m->done && m->in_n) m->done = 0;  // more input came after an end
    while (n < want) {
        uint32_t run = OUT_SIZE - m->out_at;
        if (run > m->out_n) run = m->out_n;
        if (run > want - n) run = want - n;
        if (run) {
            memcpy(to + n, m->out + m->out_at, run);
            m->out_at = (m->out_at + run) % OUT_SIZE, m->out_n -= run, n += run;
            continue;
        }
        if (m->busy || can_decode(m)) {
            pthread_cond_signal(&work);
            pthread_cond_wait(&ready, &lock);
            continue;
        }
        if (m->done || m->eof) break;
        pthread_mutex_unlock(&lock);
        read_ahead(cpu, m, 0xffffffffu);
        pthread_mutex_lock(&lock);
    }
    pthread_cond_signal(&work);
    pthread_mutex_unlock(&lock);
    memset(to + n, 0, want - n);
    check_sum(m, to, n);
    eax = n;
}

// ASI_stream_close(stream)
void bl_mssmp3_Close(void *vcpu)
{
    _cpu *cpu = vcpu;
    uint32_t *sp = bl_g2h(esp), stream = sp[1];
    sp[1] = sp[0], esp += 4;
    pthread_mutex_lock(&lock);
    struct mp3 *m = find(stream);
    if (m) {
        struct mp3 **p = &streams;
        while (*p != m) p = &(*p)->next;
        *p = m->next;
        while (m->busy) pthread_cond_wait(&ready, &lock);
    }
    pthread_mutex_unlock(&lock);
    if (m && m->total && getenv("BL_MP3_SUM")) plat_log("[mp3] closed at %u bytes, sum %08x", (unsigned)m->total, (unsigned)m->sum);
    if (m) bl_guest_free(m->guest), free(m);
    eax = bl_call_guest(cpu, bl_h2g((void *)mssmp3_CloseOrig), BL_STDCALL, 0, 1, &stream);
}

// ASI_stream_seek(stream, offset): what was read and decoded ahead goes. The game never calls it.
void bl_mssmp3_Seek(void *vcpu)
{
    _cpu *cpu = vcpu;
    uint32_t *sp = bl_g2h(esp), a[2] = { sp[1], sp[2] };
    sp[2] = sp[0], esp += 8;
    pthread_mutex_lock(&lock);
    struct mp3 *m = find(a[0]);
    int was = m ? m->done : 0;
    if (m) {
        m->done = 1;  // no new decode starts
        while (m->busy) pthread_cond_wait(&ready, &lock);
        m->in_n = m->in_at = m->out_n = m->out_at = 0;
    }
    pthread_mutex_unlock(&lock);
    uint32_t r = bl_call_guest(cpu, bl_h2g((void *)mssmp3_SeekOrig), BL_STDCALL, 0, 2, a);
    if (m && threaded()) {
        read_ahead(cpu, m, U32(a[0] + 0xaa24));
        pthread_mutex_lock(&lock);
        m->done = 0;
        pthread_mutex_unlock(&lock);
    } else if (m) {
        m->done = was;
    }
    eax = r;
}

// vaudio_miles 10001BC0, the engine's way to delete an MP3 stream: a bare operator delete, so the game never closed
// the decoder and lost 76 KB with every line of speech played. Closes it; the original's delete follows.
void bl_vaudio_CloseStream(void *vcpu)
{
    _cpu *cpu = vcpu;
    uint32_t p = ((uint32_t *)bl_g2h(esp))[1];
    if (!p) return;
    uint32_t close = U32(p + 0x28), stream = U32(p + 0x34);
    if (!close || !stream) return;
    U32(p + 0x34) = 0;
    bl_call_guest(cpu, close, BL_STDCALL, 0, 1, &stream);
}
