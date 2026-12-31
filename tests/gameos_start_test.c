// Host test against the upstream header. Only the two SDK calls are simulated.
#include <assert.h>
#include <stdlib.h>
#include <gameos_sdk.h>
#include "plat.h"

static GameosSdkInstallStatus status;
static int boots, result;

GameosSdkInstallStatus gameosSdkCheckInstallStatus(GameosProfile profile)
{
    assert(profile == GAMEOS_PROFILE_DEFAULT);
    return status;
}

int gameosSdkBootSelf(GameosProfile profile)
{
    assert(profile == GAMEOS_PROFILE_DEFAULT);
    boots++;
    return result;
}

void plat_log(const char *fmt, ...) { (void)fmt; }

int main(void)
{
    unsetenv("BL_GAMEOS");
    unsetenv("BL_GAMEOS_FAST");
    unsetenv("BL_RENDER_BATCH");
    unsetenv("BL_GXM");
    unsetenv("BL_DYNAMIC_LIGHTS");
    status = GAMEOS_SDK_STATUS_NOT_INSTALLED;
    plat_gameos_start();
    assert(!boots && !plat_gameos_active);
    status = GAMEOS_SDK_STATUS_LOADER_INACTIVE;
    plat_gameos_start();
    assert(!boots && !plat_gameos_active);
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
    status = GAMEOS_SDK_STATUS_IN_GAMEOS;
    setenv("BL_GAMEOS_FAST", "0", 1);
    plat_gameos_start();
    assert(!plat_gameos_fast && !getenv("BL_GXM") && !getenv("BL_RENDER_BATCH"));
    unsetenv("BL_GAMEOS_FAST");
    setenv("BL_GXM", "0", 1);
    plat_gameos_start();
    assert(boots == 2 && plat_gameos_active);
    assert(plat_gameos_fast && !strcmp(getenv("BL_GXM"), "0") && !strcmp(getenv("BL_RENDER_BATCH"), "16"));
    assert(!strcmp(getenv("BL_DYNAMIC_LIGHTS"), "0"));
    return 0;
}
