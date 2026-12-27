/*
 * libultra's private printf header, as its one user in the US build sees it (conker/src/libultra/libc/xlitob.c). The
 * game's formatter (conker/src/init/Libc/Xprintf/xprintf.c) passes its own _Pft (conker/include/conker/libc.h), in
 * which nchar is an unsigned int. The SDK's nchar is a size_t: the same 4 bytes on the N64, but 8 bytes in the
 * 64-bit build, which would move flags and qual.
 */
#ifndef _XSTDIO_H
#define _XSTDIO_H

#include "stdlib.h"
#include "stdarg.h"

typedef struct {
    union {
        long long ll;
        double ld; /* as in conker/libc.h: IDO has no long double */
    } v;
    unsigned char *s;
    int n0, nz0, n1, nz1, n2, nz2;
    int prec;
    int width;
    unsigned int nchar;
    unsigned int flags;
    char qual;
} _Pft;

_Static_assert(__builtin_offsetof(_Pft, flags) == 0x30 + sizeof(void *) - 4, "_Pft.flags as in conker/libc.h");
_Static_assert(sizeof(_Pft) == 0x30 + 2 * sizeof(void *), "_Pft as in conker/libc.h");

#define FLAGS_SPACE 1
#define FLAGS_PLUS 2
#define FLAGS_MINUS 4
#define FLAGS_HASH 8
#define FLAGS_ZERO 16

void _Litob(_Pft *px, char code);

#endif
