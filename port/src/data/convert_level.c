/*
 * Hand-written rules for a level's model file (bank 0x04), path graph (bank 0x19), cylinder sets (bank 0x0C,
 * index 9) and aim points (bank 0x0C, index 3). The generic converter (ADR 0013) converts the parts that a type
 * describes. These rules say where each part is and how long it is.
 *
 * The model file (docs/formats/models.md) is a ROM table of (offset, info) pairs up to the entry whose info
 * has bit 31 set (rom_relocateTable). Each entry points to a ModelAsset: five (offset, size) pairs, vertices
 * (Vtx_t) up to the display list, the display list (two host-order words per command, up to G_ENDDL), normals
 * (bytes, which only G_MOVEMEM reads), collision materials (u32) and the VtxColorGroup list with its u16 vertex
 * indices. The colors are bytes.
 */
#include "port/convert.h"
#include "port/host.h"
#include "port/typeconv.h"

#include <string.h>

#define G_ENDDL_OPCODE 0xDF /* F3DEX2 */

static unsigned rd32(const unsigned char *p) {
    unsigned v;
    memcpy(&v, p, 4);
    return v;
}

static void need(unsigned off, unsigned len, unsigned size, const char *what) {
    if (off > size || len > size - off) {
        port_fatal("level models: %s at +0x%X (0x%X bytes) is outside the 0x%X-byte part", what, off, len, size);
    }
}

/* A display list: 8-byte commands, swapped as two words, up to and with G_ENDDL. Returns its size. */
static unsigned displayList(unsigned char *p, unsigned size) {
    unsigned off = 0;
    for (;;) {
        unsigned char op;
        need(off, 8, size, "a display list command");
        op = p[off];
        port_convertScalars(p + off, 4, 2);
        off += 8;
        if (op == G_ENDDL_OPCODE) {
            return off;
        }
    }
}

void port_convertModelAsset(unsigned char *a, unsigned size) {
    unsigned dl, mat, matSize, range, k;
    need(0, 0x28, size, "the ModelAsset header");
    port_convertScalars(a, 4, 10);
    dl = rd32(a);
    if (dl != 0) {
        need(0x28, dl - 0x28, size, "the vertices");
        port_convertType("Vtx_t", a + 0x28, (dl - 0x28) / 16);
        displayList(a + dl, size - dl);
    }
    mat = rd32(a + 0x10);
    matSize = rd32(a + 0x14);
    if (mat != 0) {
        need(mat, matSize, size, "the materials");
        port_convertScalars(a + mat, 4, matSize / 4);
    }
    range = rd32(a + 0x20);
    if (range != 0) {
        for (k = range;; k += 12) {
            unsigned idx, count;
            need(k, 12, size, "a VtxColorGroup");
            port_convertScalars(a + k, 4, 3);
            idx = rd32(a + k + 4);
            count = rd32(a + k + 8);
            if (rd32(a + k) == 0 && idx == 0 && count == 0) {
                break;
            }
            need(idx, count * 2, size, "the vertex indices of a VtxColorGroup");
            port_convertScalars(a + idx, 2, count);
        }
    }
}

int port_convertLevelModels(unsigned char *data, unsigned size) {
    unsigned i;
    for (i = 0;; i++) {
        unsigned off, info;
        need(i * 8, 8, size, "the model table");
        port_convertScalars(data + i * 8, 4, 2);
        off = rd32(data + i * 8);
        info = rd32(data + i * 8 + 4);
        if (off != 0xFFFFFFFFu && (info & 0x0FFFFFFFu) != 0) {
            need(off, info & 0x0FFFFFFFu, size, "a model");
            port_convertModelAsset(data + off, info & 0x0FFFFFFFu);
        }
        if (info & 0x80000000u) {
            return 1;
        }
    }
}

/* docs/formats/pathgraph.md: s16 count, s16 unk2, PathNode[count], then padding to 8 bytes. */
int port_convertPathGraph(unsigned char *data, unsigned size) {
    unsigned count, nodeSize;
    if (size < 4) {
        return 0;
    }
    count = (unsigned)data[0] << 8 | data[1];
    nodeSize = port_convertType("PathNode", NULL, 0);
    size -= 4; /* bytes after the header */
    if (count > 0x7FFF || count > size / nodeSize || size - count * nodeSize > 4) {
        return 0;
    }
    port_convertScalars(data, 2, 2);
    port_convertType("PathNode", data + 4, count);
    return 1;
}

/* The offset and the count of a big-endian BoundCylinderSet. */
static unsigned setOffset(const unsigned char *p) {
    return (unsigned)p[0] << 24 | (unsigned)p[1] << 16 | (unsigned)p[2] << 8 | p[3];
}

static unsigned setCount(const unsigned char *p) {
    return (unsigned)p[4] << 8 | p[5];
}

/* docs/formats/leveldata.md, "Cylinder sets": BoundCylinderSet {u32 offset; u16 count; u16 id} entries up to one
   with offset 0, then the BoundCylinder records that the offsets point at, relative to the file. The game reads
   the id of the last entry too (actor_clampToZoneSet), so the rule converts it. Returns 0 on a size or offset
   error, with the file unchanged. */
int port_convertCylinderSets(unsigned char *data, unsigned size) {
    const unsigned setSize = port_convertType("BoundCylinderSet", NULL, 0);
    const unsigned cylSize = port_convertType("BoundCylinder", NULL, 0);
    unsigned i, n, table;
    for (n = 0; (n + 1) * setSize <= size && setOffset(data + n * setSize) != 0; n++) {
    }
    if ((n + 1) * setSize > size) {
        return 0; /* no last entry */
    }
    table = (n + 1) * setSize;
    for (i = 0; i < n; i++) { /* check every set before any byte changes */
        unsigned off = setOffset(data + i * setSize), count = setCount(data + i * setSize);
        if (off < table || off > size || count > (size - off) / cylSize) {
            return 0;
        }
    }
    for (i = 0; i < n; i++) {
        port_convertType("BoundCylinder", data + setOffset(data + i * setSize), setCount(data + i * setSize));
    }
    port_convertType("BoundCylinderSet", data, n + 1);
    return 1;
}

/* docs/formats/leveldata.md, "Placement table": AimPointDef {f32 x, y, z, radius, unk10, unk14} records.
   aim_loadPoints reads size / sizeof(AimPointDef) of them and every field of each. All 25 files of the US ROM
   hold whole records. Returns 0 if the size is not a whole number of records, with the file unchanged. */
int port_convertAimPoints(unsigned char *data, unsigned size) {
    const unsigned recSize = port_convertType("AimPointDef", NULL, 0);
    if (size % recSize != 0) {
        return 0;
    }
    port_convertType("AimPointDef", data, size / recSize);
    return 1;
}
