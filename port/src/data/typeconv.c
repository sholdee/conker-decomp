/*
 * The generic byte-order converter (ADR 0013). It applies a struct's field layout, from the table that
 * port/tools/gentypes.py generates from the DWARF of the game's own types, to big-endian bytes: it reverses
 * each scalar of 2, 4 or 8 bytes and leaves bytes as they are. Hand-written rules (port/src/data/convert*.c) say
 * which type a file holds, and cover what the types do not describe.
 */
#include "port/typeconv.h"
#include "port/host.h"

#include <stdlib.h>
#include <string.h>

/*
 * The conversion map: a converter turns each byte of a file around at most once. While a map is open, each
 * scalar that port_convertScalars reverses marks its bytes with its width (bit 7 on its first byte). A second
 * conversion of the same scalar (same start, same width) is skipped, because its bytes are in host order
 * already. Any other overlap is a fatal error: two rules disagree about the width of one byte. Bytes outside
 * the open map are not tracked. Rules that swap bytes by hand (port/src/data/convert_audio.c) do not use the map.
 */
static unsigned char *gMapData;
static unsigned gMapSize, gMapDepth;
static unsigned char *gMap;

void port_convertBegin(void *data, unsigned size) {
    unsigned char *p = data;
    if (gMapDepth != 0) {
        /* a rule that a rule calls (for example a model inside a level's file): the same map */
        if (p < gMapData || size > gMapSize || (unsigned)(p - gMapData) > gMapSize - size) {
            port_fatal("type converter: a conversion map inside another does not lie within it");
        }
        gMapDepth++;
        return;
    }
    gMap = calloc(size != 0 ? size : 1, 1);
    if (gMap == NULL) {
        port_fatal("type converter: no memory for the conversion map of 0x%X bytes", size);
    }
    gMapData = p;
    gMapSize = size;
    gMapDepth = 1;
}

void port_convertEnd(void) {
    if (gMapDepth == 0) {
        port_fatal("type converter: port_convertEnd without port_convertBegin");
    }
    if (--gMapDepth == 0) {
        free(gMap);
        gMap = NULL;
        gMapData = NULL;
        gMapSize = 0;
    }
}

int port_convertDone(const void *data) {
    const unsigned char *p = data;
    return gMap != NULL && p >= gMapData && (unsigned)(p - gMapData) < gMapSize && gMap[p - gMapData] != 0;
}

/* Marks a scalar in the open map. Returns 1 if the caller must reverse it, 0 if it is converted already. */
static int claim(const unsigned char *p, unsigned width) {
    unsigned off, k;
    if (gMap == NULL || p < gMapData || (unsigned)(p - gMapData) >= gMapSize) {
        return 1;
    }
    off = (unsigned)(p - gMapData);
    if (width > gMapSize - off) {
        port_fatal("type converter: a %u-byte scalar at +0x%X runs past the end of the file (0x%X bytes)", width,
                   off, gMapSize);
    }
    if (gMap[off] == (0x80u | width)) {
        return 0;
    }
    for (k = 0; k < width; k++) {
        if (gMap[off + k] != 0) {
            port_fatal("type converter: the byte at +0x%X was converted as part of a %u-byte scalar, and a rule now "
                       "converts it as part of a %u-byte scalar at +0x%X",
                       off + k, gMap[off + k] & 0x7Fu, width, off);
        }
    }
    gMap[off] = (unsigned char)(0x80u | width);
    for (k = 1; k < width; k++) {
        gMap[off + k] = (unsigned char)width;
    }
    return 1;
}

void port_convertScalars(void *data, unsigned width, unsigned count) {
    unsigned char *p = data, t;
    unsigned i, k;
    if (width < 2) {
        return;
    }
    for (i = 0; i < count; i++, p += width) {
        if (!claim(p, width)) {
            continue;
        }
        for (k = 0; k < width / 2; k++) {
            t = p[k];
            p[k] = p[width - 1 - k];
            p[width - 1 - k] = t;
        }
    }
}

int port_typeFind(const char *name) {
    unsigned lo = 0, hi = port_typeNameCount;
    while (lo < hi) {
        unsigned mid = (lo + hi) / 2;
        int c = strcmp(port_typeNames[mid].name, name);
        if (c == 0) {
            return (int)port_typeNames[mid].type;
        }
        if (c < 0) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return -1;
}

static void convert(unsigned type, unsigned char *data) {
    const PortTypeDesc *d = &port_typeDescs[type];
    unsigned i, k;
    for (i = 0; i < d->opCount; i++) {
        const PortTypeOp *op = &port_typeOps[d->firstOp + i];
        if ((op->kind & 3) == PORT_OP_SWAP) {
            if (op->stride == op->width) {
                port_convertScalars(data + op->offset, op->width, op->count);
            } else {
                for (k = 0; k < op->count; k++) {
                    port_convertScalars(data + op->offset + k * op->stride, op->width, 1);
                }
            }
        } else {
            for (k = 0; k < op->count; k++) {
                convert((unsigned)op->type, data + op->offset + k * op->stride);
            }
        }
    }
}

unsigned port_convertType(const char *name, void *data, unsigned count) {
    int t = port_typeFind(name);
    unsigned i, size;
    if (t < 0) {
        port_fatal("type converter: no type %s", name);
    }
    if (port_typeDescs[t].flags & ~(unsigned)PORT_TYPE_FLEXIBLE) {
        port_fatal("type converter: the type %s needs a hand-written rule (flags 0x%X)", name, port_typeDescs[t].flags);
    }
    size = port_typeDescs[t].size;
    for (i = 0; i < count; i++) {
        convert((unsigned)t, (unsigned char *)data + i * size);
    }
    return size;
}
