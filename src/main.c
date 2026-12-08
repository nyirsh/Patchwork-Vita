#include <psp2/kernel/modulemgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/clib.h>

#include "clib.h"
#include "hooks.h"
#include "config.h"
#include "version.h"



// Games can't open files in ux0:data, so the config is in the game's own folder: rePatch puts
// ux0:rePatch/<title ID>/patchwork.yaml there
static const char* const CONFIG_FILE = "app0:patchwork.yaml";

void _start() __attribute__((weak, alias("module_start")));
int module_start(SceSize argc, const void *args)
{
    PW_PRINTF("starting, version %s\n", PATCHWORK_VERSION);
    PatchworkConfig config = {};
    int status = LoadConfig(CONFIG_FILE, &config);
    if (status != 0)
    {
        // Don't send the game, and the player's PSN ticket, anywhere they didn't choose
        PW_PRINTF("config loader failed (%d), not patching the game\n", status);
        FreeConfig(&config);
        return SCE_KERNEL_START_NO_RESIDENT;
    }

    PW_PRINTF("Hooking functions...\n");

    bool hooked = add_hooks(config);
    // The hooks keep their own copies of what they need
    FreeConfig(&config);

    // Nothing to keep the plugin in the game's memory for
    if (!hooked)
    {
        PW_PRINTF("nothing hooked, unloading\n");
        return SCE_KERNEL_START_NO_RESIDENT;
    }
    return SCE_KERNEL_START_SUCCESS;
}

int module_stop(SceSize argc, const void *args)
{
    remove_hooks();

    return SCE_KERNEL_STOP_SUCCESS;
}
