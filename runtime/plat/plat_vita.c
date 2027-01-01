// Platform layer for the PS Vita: vitaGL, SceCtrl/SceTouch input, SceAudio output.
//
// Files: ux0:vtmb (the game folder from the GOG installer: Bin/, Vampire/,
// Unofficial_Patch/...), ux0:data/vtmb/fonts (Liberation TTFs), log in ux0:data/vtmb/log.txt.
// Optional ux0:data/vtmb/config.txt: lines KEY=VALUE set as environment variables
// (BL_HEAP_MB=..., BL_KEYS=..., the BL_* traces).
//
// Controls (first pass):
//   left stick: W A S D        right stick: mouse look       front touch: cursor + click
//   R: left mouse (attack)     L: right mouse                cross: E (use)
//   triangle: space (jump)     circle: ctrl (crouch)         square: R
//   start: esc                 select: tab                   d-pad up/down: wheel, left/right: 1 / 2
#include <psp2/appmgr.h>
#include <psp2/apputil.h>
#include <psp2/audioout.h>
#include <psp2/ctrl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/cpu.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>
#include <psp2/touch.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vitaGL.h>

#include "plat.h"
#include "vita_quality.h"
#include "plat_input.h"
#include "vita_sticks.h"
#include "bl_input.h"

int bl_window_cursor_hidden(void);
#include "dialog_input.h"
#include "bl_vm.h"
#include "llasm_cpu.h"

int bl_main(const char *cmdline);

// vitasdk has only signal(), no sigcontext: dump the guest _cpu and the guest stack
// around esp (the system dump gives the native PC; the truncated .dmp has no stack).
static void plat_crash_handler(int sig)
{
    _cpu *cpu = bl_thread_cpu;
    plat_log("[crash] sig %d", sig);
    if (cpu) {
        plat_log("[crash] eax %08x ecx %08x edx %08x ebx %08x",
                 cpu->_eax, cpu->_ecx, cpu->_edx, cpu->_ebx);
        plat_log("[crash] esp %08x ebp %08x esi %08x edi %08x eflags %08x st_top %u",
                 cpu->_esp, cpu->_ebp, cpu->_esi, cpu->_edi, cpu->_eflags, cpu->_st_top);
        uintptr_t sp = cpu->_esp;
        if (sp >= (uintptr_t)cpu->stack_bottom && sp < (uintptr_t)cpu->stack_top) {
            for (int i = 0; i < 24; i++)
                plat_log("[crash] sp+%02x %08x", i * 4, ((const uint32_t *)sp)[i]);
        } else {
            plat_log("[crash] esp outside the guest stack [%p,%p)",
                     cpu->stack_bottom, cpu->stack_top);
        }
    } else {
        plat_log("[crash] no cpu on this thread");
    }
    signal(sig, SIG_DFL);
    raise(sig);
}

// RAM: the executable (~100 MB), newlib's heap for the runtime and vitaGL's own small
// allocations, then the guest heap as memory blocks sized to what is free (keeping
// RESERVE_MB for thread stacks and vitaGL's RAM pool), then vitaGL, created after it.
int _newlib_heap_size_user = 22 * 1024 * 1024;  // sp_theatre uses 14 MB with vitaGL; 16 ran out with GXM
unsigned int sceUserMainThreadStackSize = 4 * 1024 * 1024;
#define RESERVE_MB 40  // stacks + vitaGL's RAM pool (textures spill there once CDRAM is full)
#define PHYCONT_KEEP_MB 4
#define UPLOAD_POOL_BYTES (4u << 20)  // vitaGL scratch, split over the 2 display buffers

#define ROOT "ux0:data/vtmb"
#ifdef BL_ARCH_BENCH
#define RUN_ROOT ROOT "/arch46"
#elif defined(BL_WARP_DEVICE)
#define RUN_ROOT ROOT "/warp"
#else
#define RUN_ROOT ROOT
#endif
#define GAME_ROOT "ux0:vtmb"
#define GAME_MAX_DIRS 8  // 9 folders in all, with "vtmb"
static FILE *log_file;

static void shark_log(const char *msg, shark_log_level level, int line)
{
    plat_log("[shark] %s line %d: %s", level == SHARK_LOG_ERROR ? "error" : level == SHARK_LOG_WARNING ? "warning" : "info",
             line, msg);
}
static pthread_mutex_t log_lock = PTHREAD_MUTEX_INITIALIZER;

// The guest uses bits 0..3, VitaSDK uses bits 16..19. Only GameOS requests CPU3.
unsigned plat_vita_affinity(const char *role, unsigned mask)
{
    SceUID tid = sceKernelGetThreadId();
    int rc = sceKernelChangeThreadCpuAffinityMask(tid, mask * SCE_KERNEL_CPU_MASK_USER_0);
    int current = sceKernelGetThreadCpuAffinityMask(tid);
    unsigned actual = current < 0 ? 0 : ((unsigned)current / SCE_KERNEL_CPU_MASK_USER_0) & 15u;
    if (rc < 0 || current < 0 || actual != mask)
        plat_log("[cpu] %s requested %#x, got %#x (set %#x, read %#x)", role, mask, actual,
                 (unsigned)rc, (unsigned)current);
    else if (strcmp(role, "worker"))
        plat_log("[cpu] %s mask %#x", role, actual);
    return rc < 0 ? 0 : actual;
}

void *plat_heap_block(uint32_t want, uint32_t *got)
{
    SceKernelFreeMemorySizeInfo info = { .size = sizeof info };
    if (sceKernelGetFreeMemorySize(&info) < 0 || info.size_user < 0) {
        plat_log("[mem] cannot query free memory");
        return NULL;
    }
    // A replay can reserve the emulator's surplus USER_RW for this process lifetime.
    // Do it once before sizing the heap so later allocations see the same lower budget.
    static int checked;
    if (!checked) {
        checked = 1;
        const char *limit = getenv("BL_VITA_USER_MB");
        char *end;
        long mb = limit ? strtol(limit, &end, 10) : 0;
        if (mb >= 128 && mb <= 512 && !*end && ((unsigned)info.size_user >> 20) > (unsigned)mb) {
            uint32_t surplus = (((unsigned)info.size_user >> 20) - (unsigned)mb) << 20;
            SceUID block = sceKernelAllocMemBlock("vtmb_replay", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW, surplus, NULL);
            if (block < 0 || sceKernelGetFreeMemorySize(&info) < 0 || info.size_user < 0) {
                plat_log("[mem] cannot apply replay budget of %ld MiB", mb);
                return NULL;
            }
            plat_log("[mem] reserved %u MiB for replay", surplus >> 20);
        }
    }
    uint32_t free_ram = (uint32_t)info.size_user, reserve = RESERVE_MB << 20;
    uint32_t size = want, minimum = 16u << 20;
#ifdef BL_GAMEOS
    // Keep smaller fragments usable when the main allocation could not fit in one block.
    if (plat_gameos_active) minimum = 4u << 20;
#endif
    if (free_ram < reserve + minimum) size = 0;
    else if (size > free_ram - reserve) size = (free_ram - reserve) & ~((1u << 20) - 1);
    plat_log("[mem] free user RAM %u MB, CDRAM %u MB, phycont %u MB; guest heap block %u MB", free_ram >> 20,
             (uint32_t)info.size_cdram >> 20, (uint32_t)info.size_phycont >> 20, size >> 20);
#ifdef BL_GAMEOS
    // Keep PhyCont intact on Venezia profiles. GameOS guest RAM is USER_RW only.
    if (plat_gameos_active && size < minimum) {
        *got = 0;
        return NULL;
    }
#endif
    // Main RAM used up: the cached physically contiguous pool (~26 MB, which only
    // vitaGL's fallback would use) becomes another arena, keeping PHYCONT_KEEP_MB.
    static int phycont_done;
    if (size < minimum && !phycont_done) {
        phycont_done = 1;
        uint32_t pc = (uint32_t)info.size_phycont;
        if (pc > (PHYCONT_KEEP_MB << 20) + (8u << 20)) {
            uint32_t want_pc = (pc - (PHYCONT_KEEP_MB << 20)) & ~((1u << 20) - 1);
            for (; want_pc >= (8u << 20); want_pc -= 1u << 20) {
                SceUID b = sceKernelAllocMemBlock("vtmb_heap_pc", SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_RW, want_pc, NULL);
                if (b < 0) continue;
                void *p = NULL;
                sceKernelGetMemBlockBase(b, &p);
                plat_log("[mem] guest heap block %u MB from phycont", want_pc >> 20);
                *got = want_pc;
                return p;
            }
        }
    }
    const char *al = getenv("BL_HEAP_ALIGN");
    int align = al ? atoi(al) : 1;
#ifdef BL_GAMEOS
    // Let GameOS choose superpage alignment. Explicit alignment disables promotion.
    if (plat_gameos_active && !al) {
        align = 0;
        size &= ~((4u << 20) - 1);
    }
#endif
    for (; size >= minimum; size -= 4u << 20) {
        // 1 MB alignment lets the kernel map it with large pages, which the A9's small TLB needs. BL_HEAP_ALIGN=0: off.
        SceKernelAllocMemBlockOpt opt = { .size = sizeof opt, .attr = 4 /* has alignment */, .alignment = 1u << 20 };
        SceUID b = align ? sceKernelAllocMemBlock("vtmb_heap", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW, size, &opt) : -1;
        if (b >= 0) plat_log("[mem] heap block aligned to 1 MB");
        if (b < 0) b = sceKernelAllocMemBlock("vtmb_heap", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW, size, NULL);
        if (b < 0) continue;
        void *p = NULL;
        if (sceKernelGetMemBlockBase(b, &p) < 0 || !p) {
            sceKernelFreeMemBlock(b);
            continue;
        }
        plat_log("[mem] allocated %u MiB main RAM for guest", size >> 20);
        *got = size;
        return p;
    }
    *got = 0;
    return NULL;
}

// Called only after cache reclamation fails on a compact stock GXM
// heap. Each backing block has the same lifetime as the other arenas.
// Never promise memory to the guest before we own the actual block.
void *plat_pressure_block(uint32_t need, uint32_t *got)
{
#ifdef BL_GAMEOS
    if (plat_gameos_active) return NULL;
#endif
    static int borrowed, extended_pc;
    const uint32_t mb = 1u << 20;
    if (!borrowed && need <= 6 * mb) {
        uint32_t used = (uint32_t)mallinfo().uordblks;
        for (uint32_t size = 6 * mb; size >= 4 * mb && size >= need; size -= mb) {
            // Leave at least 4 MiB beyond the current native high load.
            if ((uint64_t)used + size + 4 * mb > (unsigned)_newlib_heap_size_user) continue;
            void *p = memalign(16, size);
            if (!p) continue;
            borrowed = 1;
            *got = size;
            plat_log("[mem] pressure: %u KiB from newlib, %u KiB previously used", size >> 10, used >> 10);
            return p;
        }
    }
    if (!extended_pc && need <= 3 * mb) {
        SceKernelFreeMemorySizeInfo fm = { .size = sizeof fm };
        if (sceKernelGetFreeMemorySize(&fm) < 0 || fm.size_phycont < (int)(4 * mb)) return NULL;
        SceUID id = sceKernelAllocMemBlock("vtmb_pc_spare", SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_RW, 3 * mb, NULL);
        if (id < 0) return NULL;
        void *p = NULL;
        if (sceKernelGetMemBlockBase(id, &p) < 0 || !p) {
            sceKernelFreeMemBlock(id);
            return NULL;
        }
        extended_pc = 1;
        *got = 3 * mb;
        plat_log("[mem] pressure: 3 MiB from phycont");
        return p;
    }
    return NULL;
}

// The grow arena (vampire's 30 MB item table, which only grows by realloc and is read now
// and then) lives in CDRAM: main RAM is what the maps run out of, while the GPU pool
// keeps enough for the textures. Allocated before vitaGL takes the rest of CDRAM.
void *plat_cold_block(uint32_t size)
{
    size = (size + 0x3FFFFu) & ~0x3FFFFu;
    SceUID b = sceKernelAllocMemBlock("vtmb_heap_cdram", SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, size, NULL);
    if (b < 0) {
        plat_log("[mem] no CDRAM block of %u MB (0x%08x)", size >> 20, (unsigned)b);
        return NULL;
    }
    void *p = NULL;
    if (sceKernelGetMemBlockBase(b, &p) < 0 || !p) {
        sceKernelFreeMemBlock(b);
        return NULL;
    }
    plat_log("[mem] guest heap block %u MB from CDRAM", size >> 20);
    return p;
}

void plat_mem_stats(void)
{
    SceKernelFreeMemorySizeInfo info;
    info.size = sizeof info;
    sceKernelGetFreeMemorySize(&info);
    struct mallinfo mi = mallinfo();
    plat_log("[mem] vitaGL VRAM free %u of %u MB, RAM free %u of %u MB; newlib heap used %u MB; kernel free user %u MB, "
             "CDRAM %u MB, phycont %u MB",
             (unsigned)(vglMemFree(VGL_MEM_VRAM) >> 20), (unsigned)(vglMemTotal(VGL_MEM_VRAM) >> 20),
             (unsigned)(vglMemFree(VGL_MEM_RAM) >> 20), (unsigned)(vglMemTotal(VGL_MEM_RAM) >> 20),
             (unsigned)(mi.uordblks >> 20), (unsigned)(info.size_user >> 20), (unsigned)(info.size_cdram >> 20),
             (unsigned)(info.size_phycont >> 20));
}

// The game folder sits at ux0:vtmb, not under ux0:data/vtmb: the console's file system
// takes at most 9 folders in a path, and the Unofficial Patch nests 9 deep on its own.
const char *plat_game_dir(void) { return GAME_ROOT; }
const char *plat_user_dir(void) { return ROOT; }

// exFAT ignores case. Paths with more than GAME_MAX_DIRS folders below the game folder
// have the extra ones joined with '#' into the last allowed one (tools/ftp_push.py
// lays the files out the same way).
void plat_fix_case(char *path, size_t keep)
{
    char *p = path + keep;
    while (*p == '/') p++;
    char *slash[64];
    int n = 0;
    for (char *q = p; *q && n < 64; q++)
        if (*q == '/') slash[n++] = q;  // n folders before the file name
    // slash[i] ends folder i; slash[n - 1] comes before the file name.
    for (int i = GAME_MAX_DIRS - 1; i < n - 1; i++) *slash[i] = '#';
}

void plat_log(const char *fmt, ...)
{
    char buf[2048];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    pthread_mutex_lock(&log_lock);
    if (log_file) {
        fprintf(log_file, "%s\n", buf);
        fflush(log_file);
    }
    pthread_mutex_unlock(&log_lock);
}

uint64_t plat_us(void) { return sceKernelGetProcessTimeWide(); }
uint64_t plat_ms(void) { return sceKernelGetProcessTimeWide() / 1000u; }

int plat_gl_open(uint32_t want_w, uint32_t want_h, uint32_t *w, uint32_t *h)
{
    (void)want_w, (void)want_h;
    static int up;
    if (!up) {
        // After the guest heap: vitaGL takes the RAM left above its threshold, CDRAM for textures.
        sceIoMkdir(ROOT "/shader_cache", 0777);
        vglSetShaderCachePath(ROOT "/shader_cache/");
        // The default 32 MB scratch pool did not fit vitaGL's RAM pool and went to CDRAM,
        // leaving the textures nothing (VRAM 0 of 56 MB free already in the menu).
        vglSetCircularPoolSize(UPLOAD_POOL_BYTES);
        // Memory over smoothness: two display buffers instead of three (one 2 MB colour buffer
        // back to the pools), and vitaGL keeps only 2 MB of system RAM free instead of 8.
        vglSetDisplayBufferCount(2);
        // sceGxm's parameter buffer defaults to 16 MB of CDRAM taken before vitaGL sizes its
        // VRAM pool. 8 MB: a big scene may flush mid-frame (slower), the textures get 8 MB more.
        vglSetParamBufferSize(8 * 1024 * 1024);
        vglInitExtended(0, 960, 544, 2 * 1024 * 1024, SCE_GXM_MULTISAMPLE_NONE);
        plat_log("[gl] vitaGL up: %s", (const char *)glGetString(GL_VERSION));
        // vitaGL compiles our GLSL (translated to Cg) inside glLinkProgram through vitashark;
        // its errors would go nowhere, and vitaGL crashes on a failed compile.
        shark_install_log_cb(shark_log);
        shark_set_warnings_level(SHARK_WARN_SILENT);
        // Our shaders pass 11 varyings (d3d9_glsl.c); vitaGL would give each a TEXCOORD and
        // runs out at 10. Diffuse/specular are D3D's colour registers anyway.
        static const char *const names[] = { "v_d0", "v_d1", "v_t0", "v_t1", "v_t2", "v_t3", "v_t4", "v_t5",
                                             "v_t6", "v_t7", "v_fog" };
        // The prototype takes `const GLchar *const *`, but vitaGL strcpy()s the argument
        // itself: pass the string, cast.
#define VGL_NAME(n) ((const GLchar *const *)(n))
        vglAddSemanticBinding(VGL_NAME(names[0]), 0, VGL_TYPE_COLOR);
        vglAddSemanticBinding(VGL_NAME(names[1]), 1, VGL_TYPE_COLOR);
        for (int i = 0; i < 9; i++) vglAddSemanticBinding(VGL_NAME(names[2 + i]), i, VGL_TYPE_TEXCOORD);
        up = 1;
    }
    *w = 960, *h = 544;
    return 1;
}

// vitaGL stages every compressed level in its per-frame scratch memory (the circular pool,
// ~10 MB per display buffer, then CPU-mapped blocks from its RAM/VRAM pools) and frees that
// only FRAME_PURGE_FREQ (4) buffer swaps later. A level load uploads tens of MB without a
// single swap, the fallback allocation returns NULL and vitaGL memcpy()s into it: Data abort
// in sceClibMemcpy (SceLibKernel+0x38) with R0=0. So count the scratch since the last swap
// and, before it runs out, swap enough times for the garbage collector to release it.
#define UPLOAD_FLUSH_BYTES (2u << 20)
#define UPLOAD_FLUSH_SWAPS 4
#define UPLOAD_MIN_FREE (3u << 20)  // headroom for vitaGL vertex scratch: its fallback is unchecked too
static uint32_t upload_scratch;
static int upload_oom;  // the pools ran dry this frame: skip further uploads without flushing again
static unsigned long upload_flushes, upload_skips;

void plat_gl_swap(void)
{
    vglSwapBuffers(GL_FALSE);
    upload_scratch = 0, upload_oom = 0;
}

// vglMemFree walks every block of the pools (in uncached memory): with a map loaded the calls for two
// lightmap uploads a frame took ~26 ms. Measured again after 2 MB of uploads or when what is left looks tight.
static uint32_t gpu_free_est, gpu_since;
static uint32_t gpu_free_bytes(void);
static uint32_t gpu_free_about(uint32_t bytes)
{
    if (!gpu_free_est || gpu_since + bytes > (2u << 20) || gpu_free_est < gpu_since + bytes + (8u << 20)) {
        gpu_free_est = gpu_free_bytes(), gpu_since = 0;
    }
    gpu_since += bytes;
    return gpu_free_est - (gpu_since < gpu_free_est ? gpu_since : gpu_free_est);
}

static uint32_t gpu_free_bytes(void)
{
    return (uint32_t)(vglMemFree(VGL_MEM_VRAM) + vglMemFree(VGL_MEM_RAM) + vglMemFree(VGL_MEM_PHYCONT));
}

int plat_gl_upload_guard(uint32_t bytes, int compressed)
{
    if (upload_oom) return 0;
    uint32_t need = bytes + UPLOAD_MIN_FREE;
    int scratch_full = compressed && upload_scratch + bytes > UPLOAD_FLUSH_BYTES;
    if (scratch_full || gpu_free_about(bytes) < need + (compressed ? bytes : 0)) {
        for (int i = 0; i < UPLOAD_FLUSH_SWAPS; i++) vglSwapBuffers(GL_FALSE);
        upload_scratch = 0, gpu_free_est = 0;
        if (++upload_flushes <= 8 || upload_flushes % 100 == 0)
            plat_log("[gl] upload flush #%lu (%s): GPU pools free %u MB", upload_flushes,
                     scratch_full ? "scratch" : "low memory", gpu_free_bytes() >> 20);
    }
    if (gpu_free_about(0) < need + (compressed ? bytes : 0)) {
        if (++upload_skips <= 16 || upload_skips % 100 == 0) {
            plat_log("[gl] out of GPU memory: skipped a %u KB level (#%lu), free %u KB", bytes >> 10, upload_skips,
                     gpu_free_bytes() >> 10);
            plat_mem_stats();
        }
        upload_oom = 1;
        return 0;
    }
    if (compressed) upload_scratch += bytes;
    return 1;
}

// --- input -----------------------------------------------------------------------

// Internal bits distinguish game and dialogue keys from ordinary menu buttons.
enum { FEED = 1u << 24, RELOAD = 1u << 25, INVENTORY = 1u << 26,
       HISTORY = 1u << 27, PAGE_UP = 1u << 28, PAGE_DOWN = 1u << 29 };
struct button_map { uint32_t button; const char *key; int mouse; };  // mouse: 1 left, 2 right, 0 key
static const struct button_map buttons[] = {
    { FEED, "f", 0 }, { RELOAD, "r", 0 }, { INVENTORY, "i", 0 },
    { HISTORY, "home", 0 }, { PAGE_UP, "pgup", 0 }, { PAGE_DOWN, "pgdn", 0 },
    { SCE_CTRL_RTRIGGER, NULL, 1 }, { SCE_CTRL_LTRIGGER, NULL, 2 }, { SCE_CTRL_CROSS, "e", 0 },
    { SCE_CTRL_TRIANGLE, "space", 0 }, { SCE_CTRL_CIRCLE, "ctrl", 0 }, { SCE_CTRL_SQUARE, "r", 0 },
    { SCE_CTRL_START, "esc", 0 }, { SCE_CTRL_SELECT, "tab", 0 }, { SCE_CTRL_LEFT, "1", 0 }, { SCE_CTRL_RIGHT, "2", 0 },
};

static void key_by_name(const char *name, int down)
{
    const struct pin_key_name *k = pin_key_by_name(name);
    if (k) pin_key(k->dik, k->vk, down, k->ch);
}

// The game accepts answers on digit key-up. Preserve ordinary controls
// outside the visible answer list and consume held buttons until release.
static const char *const digits[] = { NULL, "1", "2", "3", "4" };
static uint32_t reply_buttons(uint32_t raw, int count)
{
    static const uint32_t keys[] = {
        SCE_CTRL_LEFT | SCE_CTRL_CROSS, SCE_CTRL_RIGHT | SCE_CTRL_CIRCLE,
        SCE_CTRL_UP | SCE_CTRL_SQUARE, SCE_CTRL_DOWN | SCE_CTRL_TRIANGLE
    };
    static uint32_t last, held;
    static int answer;
    uint32_t pressed = raw & ~last;
    last = raw;
    held &= raw;
    if (answer && !(keys[answer-1] & held)) {
        key_by_name(digits[answer], 0);
        answer = 0;
    }
    if (count && !(raw & SCE_CTRL_SELECT)) {
        for (int i = 0; i < 4; i++) {
            if (!(pressed & keys[i])) continue;
            held |= pressed & keys[i];
            if (!answer && i < count) {
                answer = i+1;
                key_by_name(digits[answer], 1);
            }
        }
    }
    return raw & ~held;
}

#include "vita_keyboard.h"
#include "vita_actions.h"
#include "d3d9/d3d9_pack.h"
_Atomic unsigned vita_keyboard;


// All text passes through the game's keyboard path, including the terminal's
// own limits, password checks and command parsing.
static void keyboard_key(int key, int upper, int down, int russian)
{
    if (key == KB_HACK) {
        if (down) key_by_name("ctrl", 1);
        key_by_name("c", down);
        if (!down) key_by_name("ctrl", 0);
    } else if (key == KB_ENTER) key_by_name("enter", down);
    else if (key == KB_ESC) key_by_name("esc", down);
    else if (key == KB_SPACE) key_by_name("space", down);
    else if (key == 29) key_by_name("back", down);
    else {
        int base = kb_char(key, 0), vk = base;
        if (base >= 'a' && base <= 'z') vk -= 32;
        if (base == '-') vk = 0xbd;
        if (base == '.') vk = 0xbe;
        if (base == '/') vk = 0xbf;
        if (upper && down) key_by_name("shift", 1);
        pin_key(kb_scan(key), vk, down, kb_text(key, upper, russian));
        if (upper && !down) key_by_name("shift", 0);
    }
}

static int keyboard_poll(SceCtrlData *pad, SceTouchData *t, int gameplay)
{
    static int enabled = -1, active, russian, focus = 10, upper, top, contact, held = -1, held_shift;
    static uint32_t last, swallow;
    static uint64_t select_start;
    if (enabled < 0) enabled = getenv("BL_GXM") && atoi(getenv("BL_GXM"));
    if (!enabled) return 0;
    uint32_t raw = pad->buttons, pressed = raw & ~last;
    last = raw;
    swallow &= raw;
    if (held >= 0) keyboard_key(held, held_shift, 0, russian), held = -1;
    static int panel, selection, confirm = -1, action = -1, by_touch, ru_labels;
    if (action >= 0) {
        if (by_touch ? t->reportNum > 0 : (raw & SCE_CTRL_CROSS) != 0) {
            swallow |= raw;
            t->reportNum = pad->buttons = 0;
            pad->lx = pad->ly = pad->rx = pad->ry = 128;
            return 1;
        }
        key_by_name(vita_actions[action].key, 0);
        contact = t->reportNum > 0;
        action = -1;
    }
    if (!active && !panel && !vita_terminal_prompt) {
        if (pressed & SCE_CTRL_SELECT) select_start = plat_ms();
        if (raw & SCE_CTRL_SELECT) {
            pad->buttons &= ~SCE_CTRL_SELECT;
            if (!(swallow & SCE_CTRL_SELECT) && select_start && plat_ms() - select_start >= 400) active = 1;
        } else if (select_start && !(swallow & SCE_CTRL_SELECT)) {
            if (gameplay) {
                panel = 1;
                selection = 0;
                confirm = -1;
                pressed = 0;
                contact = t->reportNum > 0;
                const char *cp = getenv("BL_FONT_CODEPAGE");
                ru_labels = cp && atoi(cp) == 1251;
            } else pad->buttons |= SCE_CTRL_SELECT;
            select_start = 0;
        }
    }
    if (vita_terminal_prompt) panel = 0;
    if (panel) {
        int before = selection;
        if (pressed & SCE_CTRL_LEFT) selection = va_move(selection,-1,0);
        if (pressed & SCE_CTRL_RIGHT) selection = va_move(selection,1,0);
        if (pressed & SCE_CTRL_UP) selection = va_move(selection,0,-1);
        if (pressed & SCE_CTRL_DOWN) selection = va_move(selection,0,1);
        int hit = pressed & SCE_CTRL_CROSS ? selection : -1;
        int touch = t->reportNum && !contact;
        if (touch) hit = va_hit(t->report[0].x / 2, t->report[0].y / 2);
        contact = t->reportNum > 0;
        if (hit >= 0) selection = hit;
        if (selection != before) confirm = -1;
        if (!gameplay || (pressed & (SCE_CTRL_CIRCLE | SCE_CTRL_SELECT | SCE_CTRL_START))) panel = 0;
        else if (hit >= 0) {
            if (vita_actions[hit].confirm && confirm != hit) confirm = hit;
            else {
                panel = 0;
                if (vita_actions[hit].key) {
                    action = hit;
                    by_touch = touch;
                    key_by_name(vita_actions[hit].key, 1);
                    if (getenv("BL_FRAME_STATS")) plat_log("[action] %s", vita_actions[hit].en);
                }
            }
        }
        unsigned state = KB_ACTIVE | VA_PANEL | selection | (ru_labels ? VA_RU : 0)
                       | (confirm >= 0 ? VA_CONFIRM : 0);
        atomic_store_explicit(&vita_keyboard, panel ? state : 0, memory_order_relaxed);
        swallow = raw;
        pad->buttons = t->reportNum = 0;
        pad->lx = pad->ly = pad->rx = pad->ry = 128;
        return 1;
    }
    if (vita_terminal_prompt) {
        vita_terminal_prompt = 0;
        active = 1;
        pressed = 0;
        contact = t->reportNum > 0;
    }
    if (!active) {
        pad->buttons &= ~swallow;
        if (contact && t->reportNum) t->reportNum = 0;
        else contact = 0;
        return 0;
    }
    select_start = 0;
    swallow = raw;
    int key = -1;
    if (pressed & SCE_CTRL_LEFT) focus = kb_move(focus,-1,0);
    if (pressed & SCE_CTRL_RIGHT) focus = kb_move(focus,1,0);
    if (pressed & SCE_CTRL_UP) focus = kb_move(focus,0,-1);
    if (pressed & SCE_CTRL_DOWN) focus = kb_move(focus,0,1);
    if (pressed & SCE_CTRL_LTRIGGER) top ^= 1;
    if (pressed & SCE_CTRL_RTRIGGER) upper ^= 1;
    if (pressed & SCE_CTRL_CROSS) key = focus;
    if (pressed & SCE_CTRL_SQUARE) key = 29;
    if (pressed & SCE_CTRL_TRIANGLE) key = KB_SPACE;
    if (pressed & SCE_CTRL_START) key = KB_ENTER;
    if (pressed & SCE_CTRL_SELECT) key = KB_LANG;
    if (pressed & SCE_CTRL_CIRCLE) key = KB_ESC;
    if (t->reportNum && !contact) {
        key = kb_hit(t->report[0].x / 2, t->report[0].y / 2, top);
        if (key >= 0) focus = key;
    }
    contact = t->reportNum > 0;
    if (key == KB_SHIFT) upper ^= 1;
    else if (key == KB_LANG) russian ^= 1;
    else if (key == KB_HIDE) active = 0;
    else if (key >= 0) {
        keyboard_key(key, upper, 1, russian);
        held = key;
        held_shift = upper;
        if (key == KB_ENTER || key == KB_ESC) active = 0;
    }
    if (!active) upper = top = 0;
    unsigned state = active ? KB_ACTIVE | focus | (upper ? KB_UPPER : 0) | (top ? KB_TOP : 0)
                   | (russian ? KB_RU : 0) | (key == focus ? KB_PRESSED : 0) : 0;
    atomic_store_explicit(&vita_keyboard, state, memory_order_relaxed);
    pad->buttons = 0;
    pad->lx = pad->ly = pad->rx = pad->ry = 128;
    t->reportNum = 0;
    return 1;
}

void plat_input_poll(uint32_t hwnd)
{
    (void)hwnd;
    static uint32_t old;
    static int stick_keys;  // W A S D held by the left stick (bits 0-3)
    static struct pointer_tap tap;
    SceCtrlData pad = {0};
    if (sceCtrlPeekBufferPositive(0, &pad, 1) <= 0)
        pad.lx = pad.ly = pad.rx = pad.ry = 128;
    int replies = dialog_visible(&vita_replies, pin_frame_number());
    static int previous_count;
    if (replies != previous_count) {
        if (replies && getenv("BL_FRAME_STATS"))
            plat_log("[dialog] %d choices x %d..%d y %d..%d", replies, vita_replies.left, vita_replies.right,
                     vita_replies.y[0], vita_replies.y[replies]);
        previous_count = replies;
    }
    SceTouchData t = {0};
    sceTouchPeek(SCE_TOUCH_PORT_FRONT, &t, 1);
    int barter = vita_barter_frame && pin_frame_number() - vita_barter_frame <= 2;
    int gameplay = vita_camera_active(bl_window_cursor_hidden(), bl_input_mouse_exclusive(), replies, barter, 0);
    int keyboard = keyboard_poll(&pad, &t, gameplay);
    int camera = gameplay && !keyboard;
    static int ignored_touch, last_camera = -1;
    if (last_camera != camera && getenv("BL_FRAME_STATS"))
        plat_log("[input] camera %d, hidden %d, exclusive %d", camera, bl_window_cursor_hidden(), bl_input_mouse_exclusive());
    if (camera && last_camera == 0 && bl_cache_map_epoch())
        plat_log("[load] camera active at %u ms", (unsigned)plat_ms());
    last_camera = camera;
    if (!t.reportNum) ignored_touch = 0;
    if (ignored_touch) t.reportNum = 0;
    static uint32_t captured;
    captured &= pad.buttons;
    if (barter) captured |= pad.buttons & (SCE_CTRL_CROSS | SCE_CTRL_CIRCLE);
    uint32_t action = captured & pad.buttons;
    pad.buttons &= ~captured;
    static int touch_answer, touch_use;
    int x = 0, y = 0;
    if (t.reportNum > 0) {
        x = t.report[0].x * 854 / 1920;
        y = t.report[0].y * 480 / 1088;
        if (!tap.active && !touch_answer && !touch_use && !replies && !barter &&
            use_icon_hit(&vita_use_icon, pin_frame_number(), x, y)) {
            touch_use = 1;
            if (getenv("BL_FRAME_STATS")) plat_log("[use] tap %d,%d, icon %d,%d %dx%d",
                x, y, vita_use_icon.x, vita_use_icon.y, vita_use_icon.w, vita_use_icon.h);
        }
    } else touch_use = 0;
    // Keep ownership until lift, even if the use action opens a dialogue.
    uint32_t now = reply_buttons(pad.buttons, replies);
    if (touch_use) now |= SCE_CTRL_CROSS;
    // A held physical button keeps its original meaning through mode changes.
    // Wait for release before letting the next context use it.
    static uint32_t owned, mapped;
    const uint32_t physical = SCE_CTRL_SQUARE | SCE_CTRL_LEFT | SCE_CTRL_RIGHT |
                              SCE_CTRL_LTRIGGER | SCE_CTRL_RTRIGGER | SCE_CTRL_SELECT;
    const uint32_t raw = now & physical, fresh = raw & ~owned;
    owned = raw;
    if (camera) {
        if (fresh & SCE_CTRL_SQUARE) mapped |= FEED;
        if (fresh & SCE_CTRL_LEFT) mapped |= RELOAD;
        if (fresh & SCE_CTRL_RIGHT) mapped |= INVENTORY;
    } else if (replies) {
        if (fresh & SCE_CTRL_SELECT) mapped |= HISTORY;
        if (fresh & SCE_CTRL_LTRIGGER) mapped |= PAGE_UP;
        if (fresh & SCE_CTRL_RTRIGGER) mapped |= PAGE_DOWN;
    }
    if (!(raw & SCE_CTRL_SQUARE)) mapped &= ~FEED;
    if (!(raw & SCE_CTRL_LEFT)) mapped &= ~RELOAD;
    if (!(raw & SCE_CTRL_RIGHT)) mapped &= ~INVENTORY;
    if (!(raw & SCE_CTRL_SELECT)) mapped &= ~HISTORY;
    if (!(raw & SCE_CTRL_LTRIGGER)) mapped &= ~PAGE_UP;
    if (!(raw & SCE_CTRL_RTRIGGER)) mapped &= ~PAGE_DOWN;
    if (mapped & FEED) now &= ~SCE_CTRL_SQUARE;
    if (mapped & RELOAD) now &= ~SCE_CTRL_LEFT;
    if (mapped & INVENTORY) now &= ~SCE_CTRL_RIGHT;
    if (mapped & HISTORY) now &= ~SCE_CTRL_SELECT;
    if (mapped & PAGE_UP) now &= ~SCE_CTRL_LTRIGGER;
    if (mapped & PAGE_DOWN) now &= ~SCE_CTRL_RTRIGGER;
    now |= mapped;
    uint32_t changed = now ^ old;
    if ((changed & FEED) && getenv("BL_FRAME_STATS")) plat_log("[action] feed %d", !!(now & FEED));
    for (size_t i = 0; i < sizeof buttons / sizeof buttons[0]; i++) {
        if (!(changed & buttons[i].button)) continue;
        int down = (now & buttons[i].button) != 0;
        if (buttons[i].mouse) pin_button(buttons[i].mouse - 1, down);
        else key_by_name(buttons[i].key, down);
    }
    if ((changed & now) & SCE_CTRL_UP) pin_wheel(120);
    if ((changed & now) & SCE_CTRL_DOWN) pin_wheel(-120);
    old = now;

    int want = vita_movement(pad.lx - 128, pad.ly - 128, stick_keys);
    // Keep the modifier out of menus, dialogue and terminal typing.
    if (!camera) want &= ~STICK_WALK;
    if ((want ^ stick_keys) & STICK_WALK) key_by_name("shift", !!(want & STICK_WALK));
    static const char *const wasd[4] = { "w", "a", "s", "d" };
    for (int i = 0; i < 4; i++)
        if ((want ^ stick_keys) & (1 << i)) key_by_name(wasd[i], (want >> i) & 1);
    stick_keys = want;

    static struct vita_look look;
    int dx, dy;
    vita_look_step(&look, plat_us(), pad.rx - 128, pad.ry - 128, camera, &dx, &dy);
    if (dx || dy) pin_motion(dx, dy);

    // In mouse-look the game derives rotation from the absolute cursor
    // relative to screen centre. Never post a touch cursor or a mouse click
    // here. The use icon has already produced its normal Use key above.
    static int loot_held;
    if (keyboard || camera) {
        if (tap.down) pin_button(0, 0);
        tap = (struct pointer_tap){0};
        if (!t.reportNum) loot_held = 0;
        if (camera && t.reportNum && !touch_use && !touch_answer) ignored_touch = 1;
        if (!touch_answer) return;
    }
    if (touch_use) return;
    if (t.reportNum && !tap.active && !touch_answer && replies) {
        touch_answer = dialog_hit(&vita_replies, x, y);
        if (touch_answer) key_by_name(digits[touch_answer], 1);
    }
    if (touch_answer) {
        if (!t.reportNum) key_by_name(digits[touch_answer], 0), touch_answer = 0;
        return;
    }
    int contact = t.reportNum > 0;
    // Use VBarterUI's actual Action and Exit buttons. Leave disabled
    // controls, item validation and transfers to the client.
    if (barter && !contact && action) {
        x = action & SCE_CTRL_CIRCLE ? 545 : 308;
        y = 445;
        contact = 1;
    }
    if (!contact) loot_held = 0;
    if (barter && contact && !loot_held && !tap.active && (action || y >= 425 || x < 225 || x >= 670)) {
        vita_loot = (struct loot_press){ pin_frame_number(), x, y, 1 };
        loot_held = 1;
    }
    if (loot_held) return;
    int edge = pointer_step(&tap, pin_frame_number(), contact, x, y);
    if (tap.active || edge) pin_cursor_to(tap.x, tap.y);
    if (edge) {
        if (barter && getenv("BL_FRAME_STATS"))
            plat_log("[barter] pointer %d at %d,%d", edge, tap.x, tap.y);
        pin_button(0, edge > 0);
    }
}

// --- audio -----------------------------------------------------------------------

#define AUDIO_FRAMES 1024
static plat_audio_fill audio_fill;
static void *audio_user;

static int audio_thread(SceSize args, void *argp)
{
    (void)args, (void)argp;
#ifdef BL_GAMEOS
    if (plat_gameos_active) plat_vita_pin("audio", 8);
#endif
    int port = sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_BGM, AUDIO_FRAMES, 44100, SCE_AUDIO_OUT_MODE_STEREO);
    if (port < 0) {
        plat_log("[audio] no output port: 0x%08x", port);
        return 0;
    }
    static float mix[AUDIO_FRAMES * 2];
    static int16_t out[2][AUDIO_FRAMES * 2];
    int vol[2] = { SCE_AUDIO_VOLUME_0DB, SCE_AUDIO_VOLUME_0DB };
    sceAudioOutSetVolume(port, SCE_AUDIO_VOLUME_FLAG_L_CH | SCE_AUDIO_VOLUME_FLAG_R_CH, vol);
    for (int b = 0;; b ^= 1) {
        audio_fill(mix, AUDIO_FRAMES, audio_user);
        for (int i = 0; i < AUDIO_FRAMES * 2; i++) {
            float v = mix[i] * 32767.0f;
            out[b][i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
        }
        sceAudioOutOutput(port, out[b]);
    }
    return 0;
}

int plat_audio_open(plat_audio_fill fill, void *user)
{
    audio_fill = fill, audio_user = user;
    SceUID t = sceKernelCreateThread("vtmb_audio", audio_thread, 0x10000100, 0x10000, 0, 0, NULL);
    if (t < 0) return 0;
    sceKernelStartThread(t, 0, NULL);
    return 1;
}

// --- start -----------------------------------------------------------------------

static void read_config(void)
{
    FILE *f = fopen(RUN_ROOT "/config.txt", "r");
    if (!f) return;
    char line[1024];
    while (fgets(line, sizeof line, f)) {
        char *eq = strchr(line, '=');
        if (!eq || line[0] == '#') continue;
        *eq = 0;
        char *v = eq + 1;
        v[strcspn(v, "\r\n")] = 0;
        setenv(line, v, 1);
        plat_log("[config] %s=%s", line, v);
    }
    fclose(f);
}

int main(int argc, char **argv)
{
    (void)argc, (void)argv;
    sceIoMkdir(ROOT, 0777);
#if defined(BL_ARCH_BENCH) || defined(BL_WARP_DEVICE)
    sceIoMkdir(RUN_ROOT, 0777);
    sceIoMkdir(RUN_ROOT "/data", 0777);
#endif
    log_file = fopen(RUN_ROOT "/log.txt", "w");
    // The runtime's diagnostics ([loader], [guest], BL_IMPORT_TRACE, ...) go to stderr,
    // which goes nowhere on the console: keep them in stderr.txt, unbuffered.
    if (freopen(RUN_ROOT "/stderr.txt", "w", stderr)) setvbuf(stderr, NULL, _IONBF, 0);
    if (freopen(RUN_ROOT "/stdout.txt", "w", stdout)) setvbuf(stdout, NULL, _IOLBF, 0);
    // One eboot, two bubbles: VTMB00002 is the Russian build (Unofficial_Patch_RU). Its bitmap
    // text is Windows-1251 bytes: the game stays on 1252 (vgui caches glyphs by code < 256)
    // and only the font draws Cyrillic for 0xC0-0xFF (BL_FONT_CODEPAGE, bl_gdi.c).
    char title[32] = "";
    sceAppMgrAppParamGetString(0, 12, title, sizeof title);
    if (!strcmp(title, "VTMB00002") || !strcmp(title, "VTMB00462") || !strcmp(title, "VTMB00472")) {
        setenv("BL_GAME_MOD", "Unofficial_Patch_RU", 0);
        setenv("BL_FONT_CODEPAGE", "1251", 0);
    }
    plat_log("vtmb-vita starting (%s)", title[0] ? title : "?");
    read_config();
#ifdef BL_ARCH_BENCH
    setenv("BL_DATA_DIR", RUN_ROOT "/data", 1);
    setenv("BL_BENCH", "1", 1);
    setenv("BL_FRAME_STATS", "1", 1);
    setenv("BL_GXM","1",1);
    setenv("BL_CACHE_SLOTS","64",0);
    setenv("BL_DIRECT_UNIFORMS","1",0);
    setenv("BL_VS_REUSE","1",0);
    setenv("BL_RING_MB","3",0);
    setenv("BL_ASYNC_IMAGES","1",0);
    setenv("BL_BULK_WORKERS","1",0);
    setenv("BL_RENDER_STREAMS","0",0);
    setenv("BL_MESH_WORKERS","0",0);
    plat_log("[arch-build] cpu46 instrumentation=windows profile=%s",RUN_ROOT "/data");
#endif
#ifdef BL_WARP_DEVICE
    {  // A bubble of its own for trying BL_WARP on a console; config.txt in RUN_ROOT still wins.
        static const char *const set[][2] = { { "BL_DATA_DIR", RUN_ROOT "/data" }, { "BL_GXM", "1" }, { "BL_FRAME_STATS", "1" }, { "BL_WARP", "60" },
            { "BL_DYNAMIC_LIGHTS", "0" }, { "BL_SHADOW_LEVEL", "1" }, { "BL_BULK_WORKERS", "1" }, { "BL_ASYNC_IMAGES", "1" }, { "BL_RENDER_STREAMS", "0" },
            { "BL_MESH_WORKERS", "0" }, { "BL_RENDER_BATCH", "16" }, { "BL_RING_MB", "3" }, { "BL_VS_REUSE", "1" }, { "BL_DIRECT_UNIFORMS", "1" },
            { "BL_CACHE_FRAME", "1" }, { "BL_CACHE_SLOTS", "64" } };
        for (unsigned i = 0; i < sizeof set / sizeof *set; i++) setenv(set[i][0], set[i][1], 0);
        SceCtrlData pad;
        memset(&pad, 0, sizeof pad);
        sceCtrlPeekBufferPositive(0, &pad, 1);
        if (pad.buttons & SCE_CTRL_LTRIGGER) setenv("BL_WARP", "0", 1);
        if (pad.buttons & SCE_CTRL_RTRIGGER) setenv("BL_REPLAY", "0", 1);  // the picture shifted instead of drawn again
        plat_log("[warp-build] BL_WARP=%s BL_REPLAY=%s", getenv("BL_WARP"), getenv("BL_REPLAY") ? getenv("BL_REPLAY") : "1");
    }
#endif
    vita_quality();
#ifdef BL_GAMEOS
    plat_gameos_start();
    if (plat_gameos_active) d3d_pack_init();
    if (!plat_gameos_active)  // GameOS owns the clocks.
#endif
    {
        scePowerSetArmClockFrequency(444);
        scePowerSetBusClockFrequency(222);
        scePowerSetGpuClockFrequency(222);
        scePowerSetGpuXbarClockFrequency(166);
    }
    signal(SIGSEGV, plat_crash_handler);
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG_WIDE);
    sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT, SCE_TOUCH_SAMPLING_STATE_START);

    int r = bl_main(getenv("BL_CMDLINE"));
    plat_log("exit %d", r);
    sceKernelExitProcess(0);
    return r;
}

// pthreads-embedded's default stack for threads created without a size (vitasdk's newlib
// asks for it): 1 MB.
unsigned int _pthread_stack_default_user = 1 * 1024 * 1024;

// vita-elf-create puts about 4 KB of its own after the read-only segment, and fails ("segment 1 overlaps") when that happens to
// end just below a 64 KB boundary. If a link stops there, change this size.
__attribute__((used)) static const char link_room[8192] = "room";
