#pragma once
#include <psp2/types.h>

#define SCE_O_RDONLY 1
#define SCE_SEEK_SET 0
#define SCE_SEEK_CUR 1
#define SCE_SEEK_END 2

SceUID sceIoOpen(const char *path, int flags, int mode);
SceOff sceIoLseek(SceUID fd, SceOff offset, int whence);
int sceIoRead(SceUID fd, void *buffer, SceSize size);
int sceIoClose(SceUID fd);
