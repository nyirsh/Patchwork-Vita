#pragma once

#include <psp2/kernel/clib.h>

// A line on the TTY (which catlog sends over the network), marked as Patchwork's so tools/vita.py
// listen can pick it out
#define PW_PRINTF(format, ...) sceClibPrintf("patchwork: " format, ##__VA_ARGS__)

char *strcpy(char *dest, const char *src);

int isspace(int c);

void* realloc(void* ptr, size_t size);
void free(void* ptr);