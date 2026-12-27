/*
 * C equivalents of the SDK's hand-written bzero and bcopy (conker/src/libultra/libc/bzero.s, bcopy.s; ADR 0008).
 * bcopy copies overlapping ranges correctly, as the SDK's does (it copies backward when the destination is
 * above the source). port/tools/equiv (spec libc.py) compares both with the originals.
 */
#include "port/libc.h"

void bzero(void *dst, int size) {
    unsigned char *d = dst;
    while (size-- > 0) {
        *d++ = 0;
    }
}

void bcopy(const void *src, void *dst, int size) {
    const unsigned char *s = src;
    unsigned char *d = dst;
    if (size <= 0 || d == s) {
        return;
    }
    if (d < s || d >= s + size) {
        while (size-- > 0) {
            *d++ = *s++;
        }
    } else {
        d += size;
        s += size;
        while (size-- > 0) {
            *--d = *--s;
        }
    }
}
