#pragma once
#include <psp2/types.h>

extern int stub_blocks_allocated; // memory blocks allocated and not freed
extern SceSize stub_last_block_size;
extern char stub_log[8192]; // everything logged with sceClibPrintf since stub_reset

void stub_reset(void);
