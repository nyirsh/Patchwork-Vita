// The Vita system functions the tested code calls, done with the computer's: files are its files,
// memory blocks are malloc'd and counted, and the log is kept in a buffer.
#include "stubs.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

#include <psp2/io/fcntl.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/sysmem.h>

#define MAX_HANDLES 8

static FILE *files[MAX_HANDLES];
static void *blocks[MAX_HANDLES];
int stub_blocks_allocated;
SceSize stub_last_block_size;
char stub_log[8192];

void stub_reset(void)
{
    stub_log[0] = '\0';
    stub_last_block_size = 0;
}

int sceClibPrintf(const char *format, ...)
{
    size_t used = strlen(stub_log);
    va_list args;
    va_start(args, format);
    int n = vsnprintf(stub_log + used, sizeof(stub_log) - used, format, args);
    va_end(args);
    return n;
}

// Handles start at 1, as a Vita's are positive
static int free_handle(void **table)
{
    for (int i = 1; i < MAX_HANDLES; i++)
        if (table[i] == NULL)
            return i;
    return -1;
}

SceUID sceIoOpen(const char *path, int flags, int mode)
{
    (void)flags;
    (void)mode;
    int fd = free_handle((void **)files);
    FILE *file = fd > 0 ? fopen(path, "rb") : NULL;
    if (file == NULL)
        return (SceUID)0x80010002; // SCE_ERROR_ERRNO_ENOENT
    files[fd] = file;
    return fd;
}

SceOff sceIoLseek(SceUID fd, SceOff offset, int whence)
{
    if (fseek(files[fd], (long)offset, whence) != 0)
        return -1;
    return ftell(files[fd]);
}

int sceIoRead(SceUID fd, void *buffer, SceSize size)
{
    return (int)fread(buffer, 1, size, files[fd]);
}

int sceIoClose(SceUID fd)
{
    fclose(files[fd]);
    files[fd] = NULL;
    return 0;
}

SceUID sceKernelAllocMemBlock(const char *name, int type, SceSize size, void *options)
{
    (void)name;
    (void)type;
    (void)options;
    // The Vita only allocates whole 4 KB pages for user blocks
    if (size == 0 || (size & 0xFFF) != 0)
        return (SceUID)0x80020006; // SCE_KERNEL_ERROR_ILLEGAL_SIZE
    int uid = free_handle(blocks);
    if (uid < 0)
        return -1;
    blocks[uid] = malloc(size);
    // Not zeroed, as the Vita's aren't
    memset(blocks[uid], 0xAA, size);
    stub_blocks_allocated++;
    stub_last_block_size = size;
    return uid;
}

int sceKernelGetMemBlockBase(SceUID uid, void **base)
{
    *base = blocks[uid];
    return 0;
}

int sceKernelFreeMemBlock(SceUID uid)
{
    free(blocks[uid]);
    blocks[uid] = NULL;
    stub_blocks_allocated--;
    return 0;
}
