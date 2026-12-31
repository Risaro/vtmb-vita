// Called once, before the game owns GXM or reserves the guest heap.
#include "plat.h"
#include <gameos_sdk.h>
#include <stdlib.h>
#include <string.h>

int plat_gameos_active;

void plat_gameos_start(void)
{
    GameosSdkInstallStatus status = gameosSdkCheckInstallStatus(GAMEOS_PROFILE_DEFAULT);
    plat_gameos_active = status == GAMEOS_SDK_STATUS_IN_GAMEOS;
    if (plat_gameos_active) {
        plat_log("[gameos] active");
        return;
    }

    const char *prompt = getenv("BL_GAMEOS");
    if (status != GAMEOS_SDK_STATUS_READY || (prompt && !strcmp(prompt, "0"))) {
        plat_log("[gameos] stock, no prompt (SDK status %d)", status);
        return;
    }

    // The SDK asks for confirmation on stock. A warm boot starts a fresh process.
    // Declining or failing to boot leaves this process on stock firmware.
    int result = gameosSdkBootSelf(GAMEOS_PROFILE_DEFAULT);
    plat_log("[gameos] boot returned %d", result);
}
