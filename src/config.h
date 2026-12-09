//
// Created by Henry Asbridge on 10/05/2026.
//

#ifndef PATCHWORK_VITA_CONFIG_H
#define PATCHWORK_VITA_CONFIG_H
#include <psp2/types.h>

typedef struct
{
    char* serverUrl;
    // Where resources (/r/<hash>) are fetched from; NULL means use serverUrl
    char* resourceUrl;
    char* joinKey;
    char* digestKey;
    // An int, not a bool: the parser writes booleans as ints
    int useJoinKey;
    // The memory block the strings above live in, or -1
    SceUID memblock;
} PatchworkConfig;

#define MAIN_CONFIG_SECTION "patchwork"

// Fills out from configFile, with defaults for whatever is missing even when it fails (non-zero)
int LoadConfig(const char* configFile, PatchworkConfig* out);
// Frees the config's memory: its strings can't be used afterwards
void FreeConfig(PatchworkConfig* config);

#endif //PATCHWORK_VITA_CONFIG_H
