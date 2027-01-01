// Starts the game the way Vampire.exe does: loads launcher.dll and calls
// LauncherMain(hInstance, hPrevInstance, lpCmdLine, nCmdShow) (cdecl). Everything after
// that is the game's own start-up, recompiled.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "bl_vm.h"
#include "bl_win32.h"
#include "plat.h"

uint32_t bl_k32_GetModuleHandleA_c(uint32_t name);

// Shared by both platforms: a stable small number per thread.
static _Thread_local uint64_t thread_number;
static uint64_t next_thread_number = 1;

#include <pthread.h>
#include <unistd.h>
static void *ticker(void *arg)
{
    for (unsigned i = 1; i <= 300; i++) sleep(1), plat_log("[tick] %u", i);
    return arg;
}
void bl_prof_frame(void);
int pthread_threadid_np(pthread_t thread, uint64_t *id)
{
    (void)thread;
    if (!thread_number) thread_number = __atomic_fetch_add(&next_thread_number, 1, __ATOMIC_RELAXED);
    *id = thread_number;
    return 0;
}

uint32_t bl_reg_get_dword(const char *path, const char *name, uint32_t def);
void bl_reg_set_dword(const char *path, const char *name, uint32_t value);

// The Unofficial Patch's video mode: 854x480 full screen (scaled to the screen at present)
// unless a valid mode from its whitelist is already stored.
static void seed_video_mode(void)
{
    static const char *key = "HKCU\\Software\\Troika\\Vampire\\ResPatch";
    uint32_t w = bl_reg_get_dword(key, "ScreenWidth", 0), h = bl_reg_get_dword(key, "ScreenHeight", 0);
    if (getenv("BL_RES_KEEP") && w >= 640 && w <= 1280 && h >= 360 && h <= 720) return;
    bl_reg_set_dword(key, "ScreenWidth", 854);
    bl_reg_set_dword(key, "ScreenHeight", 480);
    bl_reg_set_dword(key, "ScreenBPP", 32);
    bl_reg_set_dword(key, "ScreenWindowed", 0);
}

// Performance defaults accept whitelisted values. An explicit console command
// takes precedence, including when the player uses mixed case.
static void video_option(char *cmd, size_t cap, const char *name, const char *env, char max)
{
    const char *value = getenv(env);
    if (!value) return;
    if (max == '.') {
        if (strcmp(value, "0.5") && strcmp(value, "1")) return;
    } else if (value[0] < '0' || value[0] > max || value[1]) return;
    size_t n = strlen(name);
    for (const char *p = cmd; (p = strchr(p, '+')); p++)
        if (!strncasecmp(p + 1, name, n) && (!p[n + 1] || p[n + 1] == ' ' || p[n + 1] == '\t')) return;
    size_t used = strlen(cmd);
    if (cap - used >= n + strlen(value) + 4) snprintf(cmd + used, cap - used, " +%s %s", name, value);
    else plat_log("[boot] command line too long to set %s", name);
}

int bl_main(const char *cmdline_in)
{
    seed_video_mode();
    bl_vm_init();
    // The engine also stages shared animation files in the level hunk.
    // A cold sp_tutorial_1 load needs more than 20 MiB for move_and_ranged.
#ifdef BL_VITA
    const char *defaults = " -heapsize 24576";
#else
    const char *defaults = " ";
#endif
    char cmdline[512];
    char up[1024];
    struct stat st;
    // BL_GAME_MOD: the mod folder to run (Unofficial_Patch_RU for the Russian build).
    const char *mod = getenv("BL_GAME_MOD") && *getenv("BL_GAME_MOD") ? getenv("BL_GAME_MOD") : "Unofficial_Patch";
    snprintf(up, sizeof up, "%s/%s", plat_game_dir(), mod);
    if (cmdline_in && *cmdline_in)
        snprintf(cmdline, sizeof cmdline, "%s", cmdline_in);
    else if (stat(up, &st) == 0 && S_ISDIR(st.st_mode))
        snprintf(cmdline, sizeof cmdline, "-game %s%s", mod, defaults);
    else
        snprintf(cmdline, sizeof cmdline, "%s", defaults + 1);
    video_option(cmdline, sizeof cmdline, "r_dynamic", "BL_DYNAMIC_LIGHTS", '1');
    video_option(cmdline, sizeof cmdline, "cl_v_shadows", "BL_SHADOW_LEVEL", '3');
    video_option(cmdline, sizeof cmdline, "cl_v_geometric_detail", "BL_GEOMETRY_DETAIL", '5');
    video_option(cmdline, sizeof cmdline, "particle_scale", "BL_PARTICLE_SCALE", '.');
    plat_log("boot: game %s, user %s, command line \"%s\"", plat_game_dir(), plat_user_dir(), cmdline);
    // BL_TICK=1: a line each second from a thread of its own; BL_START_DELAY=<s>: nothing else until then.
    if (getenv("BL_TICK")) {
        pthread_t tick;
        pthread_create(&tick, NULL, ticker, NULL);
    }
    if (getenv("BL_START_DELAY")) sleep((unsigned)atoi(getenv("BL_START_DELAY")));
    void *cpu = bl_cpu_new(1u << 20);
#ifdef BL_GAMEOS
    bl_cache_main_cpu(cpu);
#endif
    bl_win32_init(plat_game_dir(), cmdline);
    bl_loader_init();

    uint32_t launcher = bl_load_module("launcher.dll");
    if (!launcher) {
        plat_log("boot: launcher.dll did not load");
        return 1;
    }
    uint32_t launcher_main = bl_module_export(launcher, "LauncherMain");
    if (!launcher_main) {
        plat_log("boot: launcher.dll has no LauncherMain");
        return 1;
    }
    uint32_t args[4] = { bl_k32_GetModuleHandleA_c(0), 0, bl_guest_strdup(cmdline), 1 /* SW_SHOWNORMAL */ };
    bl_prof_frame();  // BL_PROF: from the start, to see a hang before the first frame
    uint32_t ret = bl_call_guest(cpu, launcher_main, BL_CDECL, 0, 4, args);
    plat_log("boot: LauncherMain returned %u", ret);
    return (int)ret;
}
