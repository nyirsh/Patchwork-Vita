// This file provides implementations for some common libc functions we need, since we dont want to link against libc proper

#include <string.h>
#include <psp2/kernel/clib.h>
#include "clib.h"

// The system's own: GCC compiles a hand-written strlen loop into a call to strlen, here itself,
// once per character
size_t strlen(const char *s)
{
    return sceClibStrnlen(s, (SceSize)-1);
}

int isspace(int c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\v' || c == '\f' || c == '\r';
}
