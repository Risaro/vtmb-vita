// Platform layer: what differs between the PC bring-up build (linux32: i686, EGL/GLES2
// headless) and the console (vita: vitasdk, vitaGL). Everything above it is shared.
#pragma once
#include <stddef.h>
#include <stdint.h>

#if defined(BL_VITA) || defined(BL_GAMEOS)
unsigned plat_vita_affinity(const char *role, unsigned mask);
#endif

#ifdef BL_GAMEOS
void plat_gameos_start(void);
extern int plat_gameos_active;
extern int plat_gameos_fast;
extern unsigned plat_gameos_cpus;
#endif

#if defined(BL_VITA) || defined(BL_GAMEOS)
// Keep auxiliary work off the game core when another CPU is available.
#ifdef BL_GAMEOS
static inline unsigned plat_aux_cpus(void)
{
    unsigned mask = plat_gameos_cpus & ~1u;
    return mask ? mask : plat_gameos_cpus;
}
#endif
static inline void plat_vita_pin(const char *role, unsigned preferred)
{
#ifdef BL_GAMEOS
    if (plat_gameos_active) {
        preferred &= plat_gameos_cpus;
        if (!preferred) preferred = plat_aux_cpus();
    }
#endif
    plat_vita_affinity(role, preferred);
}
#endif

// Memory for the guest heap: one block of up to `want` bytes (16-byte aligned);
// *got is what was reserved. NULL when nothing could be reserved.
void *plat_heap_block(uint32_t want, uint32_t *got);
// Memory outside the main RAM for rarely touched big blocks (the Vita's CDRAM), or NULL.
void *plat_cold_block(uint32_t size);
#if defined(BL_VITA) || defined(BL_TEST_PRESSURE)
void *plat_pressure_block(uint32_t need, uint32_t *got);
#endif
void plat_mem_stats(void);  // logs what the platform has left (GPU pools, system heap)

// Folder holding the game's files (Bin/, Vampire/, Unofficial_Patch/...), no trailing slash.
const char *plat_game_dir(void);
// Windows paths are case-insensitive: on a case-sensitive file system, rewrite the
// components of `path` after its first `keep` bytes to the case found on disk.
void plat_fix_case(char *path, size_t keep);
// Folder for logs, saves and caches the runtime writes.
const char *plat_user_dir(void);

// Log line (printf style) to stderr and/or the log file.
void plat_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

// Rendering surface. plat_gl_open makes a GL ES 2 context current for the window
// size it reports (the console: always 960x544).
int plat_gl_open(uint32_t want_w, uint32_t want_h, uint32_t *w, uint32_t *h);
void plat_gl_swap(void);
// Called before a texture level of `bytes` goes to the GPU. Returns 0 when it must be
// skipped (no GPU memory even after flushing); the console flushes the GL driver's
// per-frame scratch memory here when a loading burst would exhaust it.
int plat_gl_upload_guard(uint32_t bytes, int compressed);

// Input: polls the pad/touch (or nothing on the PC) and feeds bl_input_*/window messages.
void plat_input_poll(uint32_t hwnd);

// Audio: `fill` is called on the audio thread for `frames` stereo float frames at 44100 Hz.
typedef void (*plat_audio_fill)(float *out, uint32_t frames, void *user);
int plat_audio_open(plat_audio_fill fill, void *user);

// Milliseconds since some fixed point (monotonic) and microseconds.
uint64_t plat_ms(void);
uint64_t plat_us(void);
