/*
 * The user's ROM, in host form. port_romLoad maps the ROM file at PORT_ROM_BASE, the address of the
 * cartridge's PI domain in KSEG1, where the game's IO_READ reads it (rom_copyUncached and the anti-tamper reads).
 * Then the converters of port/src/data/convert.c turn the parts whose format they know into host byte order, in
 * place (ADR 0005). A bitmap marks each converted word, so port_romWord can give the value that the N64 reads
 * from any word.
 */
#include "port/rom.h"
#include "port/convert.h"
#include "port/host.h"
#include "port/memory.h"
#include "stale.h"

#include <stdlib.h>
#include <string.h>

static unsigned gRomSize;
static unsigned char *gConverted; /* one bit per ROM word: 1 if the word is in host byte order */

#define COPY_RING 64
static struct {
    const void *dst;
    unsigned src;
} gCopies[COPY_RING];
static unsigned gCopyNext;

static unsigned char *rom(void) {
    return (unsigned char *)port_hostPtr(PORT_ROM_BASE);
}

unsigned port_romSize(void) {
    return gRomSize;
}

static unsigned be32(const unsigned char *p) {
    return (unsigned)p[0] << 24 | (unsigned)p[1] << 16 | (unsigned)p[2] << 8 | p[3];
}

int port_romIsConverted(unsigned off) {
    return (gConverted[off >> 5] >> ((off >> 2) & 7)) & 1;
}

void port_romConvertWord(unsigned off) {
    unsigned v;
    if (off + 4 > gRomSize || (off & 3) != 0) {
        port_fatal("a converter reached ROM offset 0x%X, outside the ROM or not aligned", off);
    }
    if (port_romIsConverted(off)) {
        return;
    }
    v = be32(rom() + off);
    memcpy(rom() + off, &v, 4);
    gConverted[off >> 5] |= (unsigned char)(1u << ((off >> 2) & 7));
}

void port_romMarkConverted(unsigned off) {
    gConverted[off >> 5] |= (unsigned char)(1u << ((off >> 2) & 7));
}

unsigned port_romHostWord(unsigned off) {
    unsigned v;
    if (!port_romIsConverted(off)) {
        port_fatal("ROM word 0x%X is read as converted, but no converter has converted it", off);
    }
    memcpy(&v, rom() + off, 4);
    return v;
}

void port_romLoad(const char *path) {
    host_mapFixed(PORT_ROM_BASE, PORT_ROM_MAX, 3, "the ROM");
    gRomSize = host_readFileTo(path, PORT_ROM_BASE, PORT_ROM_MAX);
    if (gRomSize < 0x1000 || be32(rom()) != 0x80371240u) {
        port_fatal("%s is not a big-endian (.z64) N64 ROM", path);
    }
    if (memcmp(rom() + 0x20, "CONKER BFD", 10) != 0 || rom()[0x3E] != 'E') {
        port_fatal("%s is not the US ROM of Conker's Bad Fur Day", path);
    }
    port_romAttach(gRomSize);
    port_convertRom();
}

void port_romAttach(unsigned size) {
    gRomSize = size;
    free(gConverted);
    gConverted = calloc(PORT_ROM_MAX / 32, 1);
    if (gConverted == NULL) {
        port_fatal("out of memory");
    }
}

void port_romCopy(void *dst, unsigned devAddr, unsigned size) {
    unsigned off = devAddr & 0x0FFFFFFFu;
    if (off + size > gRomSize || off + size < off) {
        port_fatal("a ROM read of 0x%X bytes at 0x%X is outside the ROM", size, off);
    }
    /* A DMA writes the destination: it is no longer stale picture memory. */
    port_staleWritten(dst, size);
    port_staleSuspend();
    memcpy(dst, rom() + off, size);
    port_staleResume();
    gCopies[gCopyNext % COPY_RING].dst = dst;
    gCopies[gCopyNext % COPY_RING].src = off;
    gCopyNext++;
}

unsigned port_romSourceOf(const void *dst) {
    unsigned i;
    for (i = 1; i <= COPY_RING && i <= gCopyNext; i++) {
        unsigned k = (gCopyNext - i) % COPY_RING;
        /* a caller can unpack from a few bytes into the copy: texture_getAddress reads an rzip at an odd ROM
           offset from the even offset before it, and unpacks from the second byte */
        unsigned delta = (unsigned)((const unsigned char *)dst - (const unsigned char *)gCopies[k].dst);
        /* the heap can give a later buffer the address of an old one: check the bytes too */
        if (delta < 4 && gCopies[k].src + delta + 16 <= gRomSize &&
            memcmp(dst, rom() + gCopies[k].src + delta, 16) == 0) {
            return gCopies[k].src + delta;
        }
    }
    /* rom_read copies a read of less than 200 bytes on the main thread with CPU reads (rom_copyUncached), which
       the port does not see: find the file by its first bytes */
    return port_romFindRzip(dst);
}

unsigned port_romWord(unsigned devAddr) {
    unsigned off = devAddr & 0x0FFFFFFCu;
    if (off + 4 > gRomSize) {
        port_fatal("a ROM word read at 0x%X is outside the ROM", off);
    }
    return port_romIsConverted(off) ? port_romHostWord(off) : be32(rom() + off);
}
