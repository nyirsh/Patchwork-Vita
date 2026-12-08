// The C library (newlib) is linked, for the few string functions the plugin and badtoml use. Its
// memcpy and memset already call the system's sceClibMemcpy and sceClibMemset; this does the same
// for strlen, replacing newlib's, which is 200 bytes bigger.
//
// Not a hand-written loop: GCC compiles one into a call to strlen, here itself, once per character.

#include <string.h>
#include <psp2/kernel/clib.h>

size_t strlen(const char *s)
{
    return sceClibStrnlen(s, (SceSize)-1);
}
