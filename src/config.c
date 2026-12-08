#include "config.h"

#include <stdio.h>
#include <string.h>
#include <psp2/io/fcntl.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/sysmem.h>

#include "clib.h"
#include "badtoml/toml.h"
#include "badtoml/keymap.h"
#include "badtoml/tokenizer.h"

// Anything bigger isn't a Patchwork config, and isn't worth taking the game's memory for
#define MAX_CONFIG_SIZE (64 * 1024)

static const char *DEFAULT_SERVER_URL = "http://lbp.lbpbonsai.com/lbp";

static void ApplyDefaults(PatchworkConfig *out)
{
    if (!out->serverUrl)
    {
        PW_PRINTF("missing server URL, defaulting to refresh\n");
        out->serverUrl = (char *)DEFAULT_SERVER_URL;
    }
    // Remove a trailing /, so the game doesn't format a double //
    else if (out->serverUrl[strlen(out->serverUrl) - 1] == '/')
    {
        out->serverUrl[strlen(out->serverUrl) - 1] = '\0';
    }

    if (!out->joinKey)
    {
        PW_PRINTF("missing joinKey, randomizing\n");
    }
    if (!out->digestKey)
    {
        PW_PRINTF("missing digestKey, not patching\n");
    }
}

// The parser copies string values into a fixed MAX_VALUE_SIZE buffer without checking their length
static int HasOversizedString(const char *buf)
{
    for (const char *p = buf; *p; p++)
    {
        if (*p != '"' && *p != '\'')
            continue;
        const char *start = ++p;
        while (*p && *p != start[-1] && *p != '\n')
            p++;
        if (p - start >= MAX_VALUE_SIZE)
            return 1;
        if (!*p)
            break;
    }
    return 0;
}

// Counts the file's lines through a small buffer, so the block can be sized before reading it
static SceSize CountLines(SceUID fd)
{
    char chunk[128];
    SceSize lines = 1;
    int got;
    while ((got = sceIoRead(fd, chunk, sizeof(chunk))) > 0)
        for (int i = 0; i < got; i++)
            if (chunk[i] == '\n')
                lines++;
    return lines;
}

int LoadConfig(const char* configFile, PatchworkConfig* out)
{
    out->memblock = -1;

    SceUID cfgFile = sceIoOpen(configFile, SCE_O_RDONLY, 0);
    if (cfgFile < 0)
    {
        PW_PRINTF("config: can't open %s (0x%08x)\n", configFile, (unsigned int)cfgFile);
        ApplyDefaults(out);
        return 1;
    }
    SceOff size = sceIoLseek(cfgFile, 0, SEEK_END);
    if (size <= 0 || size > MAX_CONFIG_SIZE)
    {
        PW_PRINTF("config: %s is empty or over %d bytes\n", configFile, MAX_CONFIG_SIZE);
        sceIoClose(cfgFile);
        ApplyDefaults(out);
        return 2;
    }
    sceIoLseek(cfgFile, 0, SEEK_SET);
    SceSize maxEntries = CountLines(cfgFile) + 1; // At most one entry per line, plus the end of the file

    // One block holds the file's text, then the parser's entries, which hold the config's strings:
    // it lives until FreeConfig. The extra `size` bytes at the end keep a too-long key or section
    // name, which the parser copies without checking, inside the block.
    SceSize textSize = ((SceSize)size + 1 + 7) & ~7;
    SceSize blockSize = (textSize + maxEntries * sizeof(TOMLEntry) + (SceSize)size + 0xFFF) & ~0xFFF;
    char *text = NULL;
    SceUID block = sceKernelAllocMemBlock("patchwork_config", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW, blockSize, NULL);
    if (block < 0 || sceKernelGetMemBlockBase(block, (void **)&text) < 0)
    {
        if (block >= 0)
            sceKernelFreeMemBlock(block);
        sceIoClose(cfgFile);
        ApplyDefaults(out);
        return 3;
    }
    sceClibMemset(text, 0, blockSize);

    sceIoLseek(cfgFile, 0, SEEK_SET);
    int read = sceIoRead(cfgFile, text, (SceSize)size);
    sceIoClose(cfgFile);
    if (read != (int)size || HasOversizedString(text))
    {
        PW_PRINTF("config unreadable, or a value is %d characters or longer\n", MAX_VALUE_SIZE);
        sceKernelFreeMemBlock(block);
        ApplyDefaults(out);
        return 4;
    }

    TOMLEntry *entries = (TOMLEntry *)(text + textSize);

    Lexer l = MakeLexer(text);
    TOMLReadBuffer(&l, entries, maxEntries);

    TOMLKeyMap key_map[] = {
        {MAIN_CONFIG_SECTION, "server_url", TOML_TYPE_STRING, &out->serverUrl},
        {MAIN_CONFIG_SECTION, "join_key", TOML_TYPE_STRING, &out->joinKey},
        {MAIN_CONFIG_SECTION, "digest_key", TOML_TYPE_STRING, &out->digestKey},
        {MAIN_CONFIG_SECTION, "enable_join_key", TOML_TYPE_BOOL, &out->useJoinKey},
    };

    TOMLApplyEntriesToKeyMap(entries, maxEntries, key_map, sizeof(key_map) / sizeof(key_map[0]));

    out->memblock = block;
    ApplyDefaults(out);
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
