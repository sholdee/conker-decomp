/* The port's C equivalents of the SDK's hand-written libc routines (port/src/platform/libc.c). */
#ifndef PORT_LIBC_H
#define PORT_LIBC_H

void bzero(void *dst, int size);
void bcopy(const void *src, void *dst, int size);

#endif
