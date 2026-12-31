// Called once, before the game owns GXM or reserves the guest heap.
#include "plat.h"
#include <gameos_sdk.h>
#include <stdlib.h>
#include <string.h>

int plat_gameos_active;
int plat_gameos_fast;
unsigned plat_gameos_cpus = 1;
uint32_t plat_gameos_main_bytes;

void plat_gameos_start(void)
{
    GameosSdkInstallStatus status = gameosSdkCheckInstallStatus(GAMEOS_PROFILE_DEFAULT);
    plat_gameos_active = status == GAMEOS_SDK_STATUS_IN_GAMEOS;
    const char *fast = getenv("BL_GAMEOS_FAST");
    plat_gameos_fast = plat_gameos_active && (!fast || atoi(fast));
    if (plat_gameos_active) {
        GameosSdkProfileInfo profile;
        if (gameosSdkGetProfileInfo(GAMEOS_PROFILE_DEFAULT, &profile) == GAMEOS_SDK_OK) {
            plat_gameos_main_bytes = profile.main_mib << 20;
            plat_log("[gameos] Default budget: main %u MiB, CDRAM %u MiB",
                     (unsigned)profile.main_mib, (unsigned)profile.cdram_mib);
        }
        // Check the permitted set before narrowing the main thread to CPU0.
        // An older kernel may reject CPU3 or silently mask it out.
        plat_gameos_cpus = plat_vita_affinity("available", 0xf);
        if (!plat_gameos_cpus) plat_gameos_cpus = plat_vita_affinity("fallback", 0x7);
        if (!plat_gameos_cpus) plat_gameos_cpus = 1;
        if (plat_gameos_cpus & 1) plat_vita_affinity("game", 1);
        if (plat_gameos_fast) {
            setenv("BL_GXM", "1", 0);
            setenv("BL_RENDER_BATCH", "16", 0);
            setenv("BL_DYNAMIC_LIGHTS", "0", 0);
        }
        plat_log("[gameos] active, performance defaults %s", plat_gameos_fast ? "on" : "off");
        return;
    }

    const char *prompt = getenv("BL_GAMEOS");
    if (prompt && !strcmp(prompt, "0")) return;

    GameosSdkBootOptions options;
    gameosSdkBootOptionsInit(&options, GAMEOS_PROFILE_DEFAULT);
    if (status != GAMEOS_SDK_STATUS_READY) {
        int installable = status == GAMEOS_SDK_STATUS_NOT_INSTALLED ||
                          status == GAMEOS_SDK_STATUS_LOADER_INACTIVE ||
                          status == GAMEOS_SDK_STATUS_LOADER_OUTDATED;
        if (!installable || !gameosSdkHasBundledPayloads("app0:gameos_data")) {
            plat_log("[gameos] stock, no prompt (SDK status %d)", status);
            return;
        }
        // Keep the SDK's confirmation, config backup and reboot prompts enabled.
        options.flags = GAMEOS_SDK_BOOT_FLAG_ALLOW_INSTALL;
        plat_log("[gameos] offering setup (SDK status %d)", status);
    }

    // The SDK asks for confirmation on stock. A warm boot starts a fresh process.
    // Declining or failing to boot leaves this process on stock firmware.
    int result = gameosSdkBootEx(&options);
    plat_log("[gameos] boot returned %d", result);
}
