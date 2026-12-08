#pragma once

#include <psp2/kernel/clib.h>

// A line on the TTY (which catlog sends over the network), marked as Patchwork's so tools/vita.py
// listen can pick it out
#define PW_PRINTF(format, ...) sceClibPrintf("patchwork: " format, ##__VA_ARGS__)

int isspace(int c);
