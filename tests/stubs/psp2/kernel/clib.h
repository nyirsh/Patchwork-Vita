#pragma once
#include <string.h>
#include <psp2/types.h>

// Logged lines are kept, for tests to check, instead of printed: see stubs.c
int sceClibPrintf(const char *format, ...);
#define sceClibMemset memset
#define sceClibMemcpy memcpy
#define sceClibStrcmp strcmp
