#include "config.h"

#include <string.h>
#include <psp2/io/fcntl.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/sysmem.h>

#include "log.h"
#include "toml.h"

// Anything bigger isn't a Patchwork config, and isn't worth taking the game's memory for
#define MAX_CONFIG_SIZE (64 * 1024)

static void CheckValues(PatchworkConfig *out)
{
    // There's no default server: without one, the game is left talking to its own
    if (!out->serverUrl || !out->serverUrl[0])
    {
        PW_PRINTF("config: no server_url\n");
        out->serverUrl = NULL;
        return;
    }
    // Remove a trailing /, so the game doesn't format a double //
    if (out->serverUrl[strlen(out->serverUrl) - 1] == '/')
    {
        out->serverUrl[strlen(out->serverUrl) - 1] = '\0';
    }

    // resource_url is optional and defaults to the main server; an empty one counts as unset
    if (out->resourceUrl)
    {
        if (!out->resourceUrl[0])
            out->resourceUrl = NULL;
        else if (out->resourceUrl[strlen(out->resourceUrl) - 1] == '/')
            out->resourceUrl[strlen(out->resourceUrl) - 1] = '\0';
    }
}

int LoadConfig(const char* configFile, PatchworkConfig* out)
{
    out->memblock = -1;

    SceUID cfgFile = sceIoOpen(configFile, SCE_O_RDONLY, 0);
    if (cfgFile < 0)
    {
        PW_PRINTF("config: can't open %s (0x%08x)\n", configFile, (unsigned int)cfgFile);
        return 1;
    }
    SceOff size = sceIoLseek(cfgFile, 0, SCE_SEEK_END);
    if (size <= 0 || size > MAX_CONFIG_SIZE)
    {
        PW_PRINTF("config: %s is empty or over %d bytes\n", configFile, MAX_CONFIG_SIZE);
        sceIoClose(cfgFile);
        return 2;
    }
    sceIoLseek(cfgFile, 0, SCE_SEEK_SET);

    // One block holds the file's text. The parser works on it in place and leaves string values inside
    // it (NUL-terminated, decoded over themselves), so the block must live until FreeConfig. The +1
    // is the NUL that terminates the buffer; the rest of the page is already zeroed below.
    SceSize blockSize = ((SceSize)size + 1 + 0xFFF) & ~0xFFF;
    char *text = NULL;
    SceUID block = sceKernelAllocMemBlock("patchwork_config", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW, blockSize, NULL);
    if (block < 0 || sceKernelGetMemBlockBase(block, (void **)&text) < 0)
    {
        if (block >= 0)
            sceKernelFreeMemBlock(block);
        sceIoClose(cfgFile);
        return 3;
    }
    sceClibMemset(text, 0, blockSize);

    int read = sceIoRead(cfgFile, text, (SceSize)size);
    sceIoClose(cfgFile);
    if (read != (int)size)
    {
        PW_PRINTF("config: couldn't read %s\n", configFile);
        sceKernelFreeMemBlock(block);
        return 4;
    }

    // Unknown keys are ignored; absent keys keep the caller's zeroed defaults
    TOMLKey keys[] = {
        {MAIN_CONFIG_SECTION, "server_url", TOML_STRING, &out->serverUrl},
        {MAIN_CONFIG_SECTION, "resource_url", TOML_STRING, &out->resourceUrl},
        {MAIN_CONFIG_SECTION, "join_key", TOML_STRING, &out->joinKey},
        {MAIN_CONFIG_SECTION, "digest_key", TOML_STRING, &out->digestKey},
        {MAIN_CONFIG_SECTION, "enable_join_key", TOML_BOOL, &out->useJoinKey},
    };
    TOMLError err;
    TOMLResult result = TOMLParse(text, keys, sizeof(keys) / sizeof(keys[0]), &err);
    if (result != TOML_OK)
    {
        PW_PRINTF("config: parse error on line %d: %s\n", err.line, err.message);
        // Values may point into the block we're about to free: don't leave them dangling
        out->serverUrl = out->resourceUrl = out->joinKey = out->digestKey = NULL;
        sceKernelFreeMemBlock(block);
        return 4;
    }

    out->memblock = block;
    CheckValues(out);
    if (!out->serverUrl)
        return 5;
    PW_PRINTF("config: loaded %s (%d bytes), server %s\n", configFile, (int)size, out->serverUrl);
    return 0;
}

void FreeConfig(PatchworkConfig *config)
{
    if (config->memblock >= 0)
        sceKernelFreeMemBlock(config->memblock);
    sceClibMemset(config, 0, sizeof(*config));
    config->memblock = -1;
}
