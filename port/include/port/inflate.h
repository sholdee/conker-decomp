/* The port's C equivalent of the game's inflate (port/src/data/inflate.c). */
#ifndef PORT_INFLATE_H
#define PORT_INFLATE_H

/* Unpacks a raw DEFLATE stream (RFC 1951) into dst. Returns the bytes written, or 0 if the stream is bad. */
unsigned port_inflate(const void *stream, void *dst);
/* The game's entry points (conker/include/conker/boot.h declares them for the game). */
int boot_decompress(void *src, void *dst, void *work);
void boot_initInflateFixedTables(void);

#endif
