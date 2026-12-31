// Platform layer for the PC bring-up build: 32-bit x86 Linux, headless EGL (Mesa
// surfaceless) with a GLES 2 context, no audio device, scripted input.
//
//   vtmb <game dir> [command line]
//   BL_USER_DIR      logs, saves, fonts (default: build/user)
//   BL_FRAMES=dir    write every BL_FRAME_EVERY'th presented frame (default 30) as PNG
//   BL_KEYS / BL_CLICKS  scripted input, see input.c
#include <dirent.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>

#define EGL_EGLEXT_PROTOTYPES
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STBIW_ASSERT(x) ((void)0)
#include "../../third_party/stb/stb_image_write.h"

#include "plat.h"

int bl_main(const char *cmdline);

static char game_dir[1024], user_dir[1024];
static FILE *log_file;

void *plat_heap_block(uint32_t want, uint32_t *got)
{
    for (uint32_t size = want; size >= (16u << 20); size -= 16u << 20) {
        // Guest pointers are uint32 (bl_g2h is identity): on a 64-bit host the arena
        // must land below 4 GB or every guest address loses its high half.
        void *hint = sizeof(void *) > 4 ? (void *)(uintptr_t)0x58000000u : NULL;
        void *p = mmap(hint, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
        if (p == hint && sizeof(void *) > 4) hint = NULL;  // occupied: let the kernel choose
        if (p != MAP_FAILED) {
            *got = size;
            return p;
        }
    }
    *got = 0;
    return NULL;
}

const char *plat_game_dir(void) { return game_dir; }
const char *plat_user_dir(void) { return user_dir; }

void plat_log(const char *fmt, ...)
{
    char buf[2048];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    fprintf(stderr, "%s\n", buf);
    if (log_file) fprintf(log_file, "%s\n", buf), fflush(log_file);
}

// Each component after `keep`: if it does not exist as written, the entry of its
// folder that matches it ignoring case.
void plat_fix_case(char *path, size_t keep)
{
    struct stat st;
    if (stat(path, &st) == 0) return;
    char *p = path + keep;
    while (*p == '/') p++;
    while (*p) {
        char *end = strchr(p, '/');
        char save = end ? *end : 0;
        if (end) *end = 0;
        if (stat(path, &st) != 0) {
            char dir[1024];
            size_t dl = (size_t)(p - path);
            snprintf(dir, sizeof dir, "%.*s", (int)(dl > 1 ? dl - 1 : dl), path);
            DIR *d = opendir(dl ? dir : ".");
            struct dirent *e;
            int found = 0;
            while (d && (e = readdir(d)))
                if (!strcasecmp(e->d_name, p) && strlen(e->d_name) == strlen(p)) {
                    memcpy(p, e->d_name, strlen(p));
                    found = 1;
                    break;
                }
            if (d) closedir(d);
            if (!found) {
                if (end) *end = save;
                return;
            }
        }
        if (!end) return;
        *end = save;
        p = end + 1;
    }
}

uint64_t plat_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u;
}
uint64_t plat_ms(void) { return plat_us() / 1000u; }

// --- GL ------------------------------------------------------------------------

static EGLDisplay dpy;
static EGLSurface surf;
static uint32_t gl_w, gl_h;
static unsigned long frame_no;  // swaps so far

int plat_gl_open(uint32_t want_w, uint32_t want_h, uint32_t *w, uint32_t *h)
{
    if (!dpy) {
        dpy = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, NULL);
        if (!dpy || !eglInitialize(dpy, NULL, NULL)) {
            plat_log("[gl] no EGL display");
            return 0;
        }
        eglBindAPI(EGL_OPENGL_ES_API);
        static const EGLint cfg_attr[] = { EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
                                           EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
                                           EGL_DEPTH_SIZE, 24, EGL_STENCIL_SIZE, 8, EGL_NONE };
        EGLConfig cfg;
        EGLint n = 0;
        if (!eglChooseConfig(dpy, cfg_attr, &cfg, 1, &n) || !n) {
            plat_log("[gl] no EGL config");
            return 0;
        }
        gl_w = want_w ? want_w : 960, gl_h = want_h ? want_h : 544;
        const EGLint pb[] = { EGL_WIDTH, (EGLint)gl_w, EGL_HEIGHT, (EGLint)gl_h, EGL_NONE };
        surf = eglCreatePbufferSurface(dpy, cfg, pb);
        static const EGLint ctx_attr[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
        EGLContext ctx = eglCreateContext(dpy, cfg, EGL_NO_CONTEXT, ctx_attr);
        if (!surf || !ctx || !eglMakeCurrent(dpy, surf, surf, ctx)) {
            plat_log("[gl] could not make a GLES 2 context current");
            return 0;
        }
        plat_log("[gl] %s / %s, %ux%u", glGetString(GL_RENDERER), glGetString(GL_VERSION), gl_w, gl_h);
    }
    *w = gl_w, *h = gl_h;
    return 1;
}

int plat_gl_upload_guard(uint32_t bytes, int compressed) { (void)bytes, (void)compressed; return 1; }

void plat_gl_swap(void)
{
    frame_no++;
    const char *dir = getenv("BL_FRAMES");
    int every = getenv("BL_FRAME_EVERY") ? atoi(getenv("BL_FRAME_EVERY")) : 30;
    if (dir && every > 0 && frame_no % (unsigned long)every == 0) {
        uint8_t *px = malloc((size_t)gl_w * gl_h * 4);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glReadPixels(0, 0, (GLsizei)gl_w, (GLsizei)gl_h, GL_RGBA, GL_UNSIGNED_BYTE, px);
        char path[1100];
        snprintf(path, sizeof path, "%s/frame%06lu.png", dir, frame_no);
        stbi_flip_vertically_on_write(1);
        stbi_write_png(path, (int)gl_w, (int)gl_h, 4, px, (int)gl_w * 4);
        free(px);
        plat_log("[gl] frame %lu -> %s", frame_no, path);
    }
    eglSwapBuffers(dpy, surf);
}

// --- input -----------------------------------------------------------------------

// No devices: input comes from the BL_KEYS / BL_CLICKS scripts (input.c).
void plat_input_poll(uint32_t hwnd) { (void)hwnd; }

int plat_audio_open(plat_audio_fill fill, void *user)
{
    (void)fill, (void)user;
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: %s <game dir> [command line]\n", argv[0]);
        return 2;
    }
    snprintf(game_dir, sizeof game_dir, "%s", argv[1]);
    size_t n = strlen(game_dir);
    if (n > 1 && game_dir[n - 1] == '/') game_dir[n - 1] = 0;
    const char *ud = getenv("BL_USER_DIR");
    snprintf(user_dir, sizeof user_dir, "%s", ud ? ud : "build/user");
    mkdir(user_dir, 0755);
    char lp[1100];
    snprintf(lp, sizeof lp, "%s/log.txt", user_dir);
    log_file = fopen(lp, "w");
    setvbuf(stdout, NULL, _IONBF, 0);
    return bl_main(argc > 2 ? argv[2] : NULL);
}

void *plat_cold_block(uint32_t size)
{
    (void)size;
    return NULL;
}

void plat_mem_stats(void) {}
