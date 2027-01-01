// Host test against the upstream header. SDK calls are simulated.
#include <assert.h>
#include <stdlib.h>
#include <gameos_sdk.h>
#include "plat.h"

static GameosSdkInstallStatus status;
static int boots, result, bundled, offers;
static unsigned available = 15, affinity;
static int clamp;

unsigned plat_vita_affinity(const char *role, unsigned mask)
{
    assert(role);
    affinity = mask;
    if (clamp) return mask & available;
    return (mask & available) == mask ? mask : 0;
}

GameosSdkInstallStatus gameosSdkCheckInstallStatus(GameosProfile profile)
{
    assert(profile == GAMEOS_PROFILE_DEFAULT);
    return status;
}

int gameosSdkHasBundledPayloads(const char *dir)
{
    assert(!strcmp(dir, "app0:gameos_data"));
    return bundled;
}

int gameosSdkBootEx(const GameosSdkBootOptions *options)
{
    assert(options->size == sizeof *options && options->profile == GAMEOS_PROFILE_DEFAULT);
    assert(!options->self_path && !options->present_cb);
    if (status == GAMEOS_SDK_STATUS_READY) {
        assert(options->flags == GAMEOS_SDK_BOOT_FLAG_NONE);
        boots++;
    } else {
        assert(bundled && options->flags == GAMEOS_SDK_BOOT_FLAG_ALLOW_INSTALL);
        offers++;
    }
    return result;
}

void plat_log(const char *fmt, ...) { (void)fmt; }

int main(void)
{
    unsetenv("BL_GAMEOS");
    unsetenv("BL_GAMEOS_FAST");
    unsetenv("BL_GAME_PIN");
    unsetenv("BL_RENDER_BATCH");
    unsetenv("BL_GXM");
    unsetenv("BL_DYNAMIC_LIGHTS");
    unsetenv("BL_SHADOW_LEVEL");
    status = GAMEOS_SDK_STATUS_NOT_INSTALLED;
    plat_gameos_start();
    assert(!boots && !plat_gameos_active);
    status = GAMEOS_SDK_STATUS_LOADER_INACTIVE;
    plat_gameos_start();
    assert(!boots && !plat_gameos_active);
    bundled = 1;
    result = GAMEOS_SDK_ERR_CANCELED;
    status = GAMEOS_SDK_STATUS_NOT_INSTALLED;
    plat_gameos_start();
    assert(offers == 1 && !plat_gameos_active);
    status = GAMEOS_SDK_STATUS_LOADER_INACTIVE;
    plat_gameos_start();
    status = GAMEOS_SDK_STATUS_LOADER_OUTDATED;
    plat_gameos_start();
    assert(offers == 3 && !boots && !plat_gameos_active);
    setenv("BL_GAMEOS", "0", 1);
    plat_gameos_start();
    assert(offers == 3);
    unsetenv("BL_GAMEOS");
    status = GAMEOS_SDK_STATUS_READY;
    result = GAMEOS_SDK_ERR_CANCELED;
    plat_gameos_start();
    assert(boots == 1 && !plat_gameos_active);
    result = GAMEOS_SDK_ERR_BOOT_FAILED;
    plat_gameos_start();
    assert(boots == 2 && !plat_gameos_active);
    setenv("BL_GAMEOS", "0", 1);
    plat_gameos_start();
    assert(boots == 2 && !plat_gameos_active);
    assert(!getenv("BL_GXM") && !getenv("BL_RENDER_BATCH"));
    assert(!affinity);
    status = GAMEOS_SDK_STATUS_IN_GAMEOS;
    setenv("BL_GAMEOS_FAST", "0", 1);
    plat_gameos_start();
    assert(!plat_gameos_fast && !getenv("BL_GXM") && !getenv("BL_RENDER_BATCH"));
    assert(!getenv("BL_SHADOW_LEVEL"));
    unsetenv("BL_GAMEOS_FAST");
    setenv("BL_GXM", "0", 1);
    plat_gameos_start();
    assert(offers == 3 && boots == 2 && plat_gameos_active);
    assert(plat_gameos_fast && !strcmp(getenv("BL_GXM"), "0") && !strcmp(getenv("BL_RENDER_BATCH"), "16"));
    assert(!strcmp(getenv("BL_DYNAMIC_LIGHTS"), "0"));
    assert(!strcmp(getenv("BL_SHADOW_LEVEL"), "1"));
    setenv("BL_SHADOW_LEVEL", "3", 1);
    assert(plat_gameos_cpus == 15 && affinity == 15);
    setenv("BL_GAME_PIN", "1", 1);
    plat_gameos_start();
    assert(affinity == 1);
    unsetenv("BL_GAME_PIN");
    plat_vita_pin("audio", 8);
    assert(affinity == 8 && plat_aux_cpus() == 14);
    available = 7;
    plat_gameos_start();
    assert(!strcmp(getenv("BL_SHADOW_LEVEL"), "3"));
    assert(plat_gameos_cpus == 7 && affinity == 7);
    plat_vita_pin("audio", 8);
    assert(affinity == 6);
    available = 3;
    plat_gameos_start();
    assert(plat_gameos_cpus == 3);
    plat_vita_pin("render", 4);
    assert(affinity == 2);
    clamp = 1;
    available = 13;
    plat_gameos_start();
    assert(plat_gameos_cpus == 13);
    plat_vita_pin("mp3", 2);
    assert(affinity == 12);
    clamp = 0;
    available = 1;
    plat_gameos_start();
    assert(plat_gameos_cpus == 1 && plat_aux_cpus() == 1);
    return 0;
}
