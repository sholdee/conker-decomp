/*
 * Hand-written rules for the files that are ROM tables of typed parts (ADR 0013). Such a file starts with
 * RomTableEntry pairs (offset, info), which rom_relocateTable turns into pointers. Each entry's offset is from
 * the start of the file, and bits 0-27 of its info are the part's size. A table either has a count that the
 * caller passes, or it ends at the entry whose info has bit 31 set (docs/formats/containers.md).
 *
 * The model files (docs/formats/models.md) are all such tables:
 * - bank 0x01, a character model (model_load): 7 entries (ModelHeader);
 * - bank 0x09, by the number of entries, as the format says: 3 an attachment model (AttachModelHeader), 4 a
 *   swarm model (ModelResource), 5 a model asset (ModelAsset); ids 0x1B0-0x1C4 are bone anchor sets, no table;
 * - bank 0x11, a model definition (model_loadDef): 2 entries, the ModelDef and the ExpressionRecord list
 *   (10 bytes each; absent for most models).
 * A vertex is a Vtx_t. A display list is 8-byte commands, kept as two host-order words, up to G_ENDDL; a list
 * that two parts share is converted once. Normals and level channels are bytes. A bone is u8 parent, u8 slot,
 * u8 channel, u8 flags, f32 offset[3] (16 bytes; "Bones").
 */
#include "port/convert.h"
#include "port/host.h"
#include "port/typeconv.h"

#include <stdlib.h>
#include <string.h>

static unsigned rd32(const unsigned char *p) {
    unsigned v;
    memcpy(&v, p, 4);
    return v;
}

unsigned port_convertTableFile(unsigned char *data, unsigned size, unsigned count, const char *what) {
    unsigned i;
    for (i = 0; count == 0 || i < count; i++) {
        if (i * 8 + 8 > size) {
            port_fatal("%s: the table entry %u is outside the 0x%X-byte file", what, i, size);
        }
        port_convertType("RomTableEntry", data + i * 8, 1);
        if (count == 0 && (rd32(data + i * 8 + 4) & 0x80000000u)) {
            return i + 1;
        }
    }
    return count;
}

unsigned char *port_tablePart(unsigned char *data, unsigned size, unsigned i, unsigned *partSize, const char *what) {
    unsigned off = rd32(data + i * 8), info = rd32(data + i * 8 + 4) & 0x0FFFFFFFu;
    *partSize = 0;
    if (off == 0xFFFFFFFFu || info == 0) {
        return NULL;
    }
    if (off > size || info > size - off) {
        port_fatal("%s: part %u at +0x%X (0x%X bytes) is outside the 0x%X-byte file", what, i, off, info, size);
    }
    *partSize = info;
    return data + off;
}

#define G_ENDDL_OPCODE 0xDF /* F3DEX2 */

/* The display lists of one file: a map of the commands already converted (one bit for each 8 bytes). */
typedef struct {
    unsigned char *data;
    unsigned size;
    unsigned char *done;
    const char *what;
} DlSet;

static void dlBegin(DlSet *set, unsigned char *data, unsigned size, const char *what) {
    set->data = data;
    set->size = size;
    set->what = what;
    set->done = calloc(size / 64 + 1, 1);
    if (set->done == NULL) {
        port_fatal("out of memory");
    }
}

/* Converts the display list at off, up to and with G_ENDDL, and returns the offset after it. It stops at a
   command that an earlier list converted (the tail that the two lists share). */
static unsigned dlConvert(DlSet *set, unsigned off) {
    for (;;) {
        unsigned char op;
        if ((off & 7) != 0 || off > set->size || set->size - off < 8) {
            port_fatal("%s: a display list command at +0x%X is outside the 0x%X-byte file", set->what, off, set->size);
        }
        if (set->done[off / 64] & (1u << (off / 8 % 8))) {
            return off;
        }
        set->done[off / 64] |= 1u << (off / 8 % 8);
        op = set->data[off];
        port_convertScalars(set->data + off, 4, 2);
        off += 8;
        if (op == G_ENDDL_OPCODE) {
            return off;
        }
    }
}

static void dlEnd(DlSet *set) {
    free(set->done);
}

static unsigned minPart(unsigned a, unsigned b) {
    return b != 0 && b < a ? b : a;
}

/* Converts the vertices from `from` up to `to`. */
static void vertices(unsigned char *data, unsigned from, unsigned to, const char *what) {
    if (to < from || (to - from) % 16 != 0) {
        port_fatal("%s: the vertices +0x%X-0x%X are not a whole number of Vtx", what, from, to);
    }
    port_convertType("Vtx_t", data + from, (to - from) / 16);
}

/* Converts the bone records of a part (16 bytes each: 4 bytes, then 3 floats). */
static void bones(unsigned char *part, unsigned size) {
    unsigned i;
    for (i = 0; i + 16 <= size; i += 16) {
        port_convertScalars(part + i + 4, 4, 3);
    }
}

/* Converts a table of u32 display list offsets (from the file start) and the lists. Returns the lowest list. */
static unsigned dlTable(DlSet *set, unsigned char *part, unsigned partSize, unsigned lowest) {
    unsigned i, off;
    port_convertScalars(part, 4, partSize / 4);
    for (i = 0; i + 4 <= partSize; i += 4) {
        memcpy(&off, part + i, 4);
        if (off != 0) {
            lowest = minPart(lowest, off);
            dlConvert(set, off);
        }
    }
    return lowest;
}

/* The offset of part i of a converted table, or 0 when it is missing. */
static unsigned partOff(unsigned char *data, unsigned i) {
    unsigned off = rd32(data + i * 8), info = rd32(data + i * 8 + 4) & 0x0FFFFFFFu;
    return off == 0xFFFFFFFFu || info == 0 ? 0 : off;
}

int port_convertCharacterModel(unsigned char *data, unsigned size) {
    const char *what = "character model";
    unsigned char *part;
    unsigned partSize, i, vtxEnd = size;
    DlSet set;
    port_convertTableFile(data, size, 7, what);
    for (i = 0; i < 7; i++) {
        vtxEnd = minPart(vtxEnd, partOff(data, i));
    }
    dlBegin(&set, data, size, what);
    if ((part = port_tablePart(data, size, 0, &partSize, what)) != NULL) { /* vtxIndices: s32 */
        port_convertScalars(part, 4, partSize / 4);
    }
    if ((part = port_tablePart(data, size, 1, &partSize, what)) != NULL) { /* dlists */
        vtxEnd = dlTable(&set, part, partSize, vtxEnd);
    }
    if ((part = port_tablePart(data, size, 5, &partSize, what)) != NULL) { /* shadowDlists */
        vtxEnd = dlTable(&set, part, partSize, vtxEnd);
    }
    if ((part = port_tablePart(data, size, 2, &partSize, what)) != NULL) {
        bones(part, partSize);
    }
    if ((part = port_tablePart(data, size, 3, &partSize, what)) != NULL) { /* ObjTexture */
        port_convertType("ObjTexture", part, partSize / port_convertType("ObjTexture", part, 0));
    }
    /* 4: the normals, 6: the level channels: bytes */
    dlEnd(&set);
    vertices(data, 0x38, vtxEnd, what);
    return 1;
}

/* Bank 0x09: the number of entries up to the one whose info has bit 31 set, read before the conversion. */
static unsigned rawEntries(const unsigned char *data, unsigned size) {
    unsigned i;
    for (i = 0; i < 8 && i * 8 + 8 <= size; i++) {
        if (data[i * 8 + 4] & 0x80) {
            return i + 1;
        }
    }
    return 0;
}

static void attachModel(unsigned char *data, unsigned size) {
    const char *what = "attachment model";
    unsigned char *part;
    unsigned partSize, vtxEnd = size, i;
    DlSet set;
    port_convertTableFile(data, size, 3, what);
    for (i = 0; i < 3; i++) {
        vtxEnd = minPart(vtxEnd, partOff(data, i));
    }
    dlBegin(&set, data, size, what);
    if ((part = port_tablePart(data, size, 0, &partSize, what)) != NULL) {
        /* attach_loadModel reads a table of u32 display list offsets; attach_loadModelDl (the player marker)
           calls the part itself as one display list. A part that ends with G_ENDDL is a display list. */
        static const unsigned char endDl[8] = {G_ENDDL_OPCODE, 0, 0, 0, 0, 0, 0, 0};
        if (partSize % 8 == 0 && partSize >= 8 && memcmp(part + partSize - 8, endDl, 8) == 0) {
            dlConvert(&set, (unsigned)(part - data));
        } else {
            vtxEnd = dlTable(&set, part, partSize, vtxEnd);
        }
    }
    if ((part = port_tablePart(data, size, 1, &partSize, what)) != NULL) {
        bones(part, partSize);
    }
    dlEnd(&set);
    vertices(data, 0x18, vtxEnd, what);
}

static void swarmModel(unsigned char *data, unsigned size) {
    const char *what = "swarm model";
    unsigned char *part;
    unsigned partSize, i;
    DlSet set;
    port_convertTableFile(data, size, 4, what);
    dlBegin(&set, data, size, what);
    for (i = 0; i < 4; i++) {
        if ((part = port_tablePart(data, size, i, &partSize, what)) == NULL) {
            continue;
        }
        if (i < 2) {
            vertices(data, (unsigned)(part - data), (unsigned)(part - data) + partSize, what);
        } else {
            dlConvert(&set, (unsigned)(part - data));
        }
    }
    dlEnd(&set);
}

int port_convertBank9(unsigned index, unsigned char *data, unsigned size) {
    unsigned i;
    if (index >= 0x1B0 && index <= 0x1C4) { /* a bone anchor set: u8 bone, 3 bytes, f32 x, y, z */
        for (i = 0; i + 16 <= size; i += 16) {
            port_convertScalars(data + i + 4, 4, 3);
        }
        return 1;
    }
    switch (rawEntries(data, size)) {
    case 3:
        attachModel(data, size);
        return 1;
    case 4:
        swarmModel(data, size);
        return 1;
    case 5:
        port_convertModelAsset(data, size);
        return 1;
    default:
        port_fatal("bank 0x09 file %u: a table of %u entries is not a format of docs/formats/models.md", index,
                   rawEntries(data, size));
        return 0;
    }
}

int port_convertModelDef(unsigned char *data, unsigned size) {
    unsigned partSize, recordSize;
    unsigned char *part;
    port_convertTableFile(data, size, 2, "model definition");
    part = port_tablePart(data, size, 0, &partSize, "model definition");
    if (part != NULL) {
        if (partSize < port_convertType("ModelDef", part, 0)) {
            port_fatal("model definition: the ModelDef has 0x%X bytes", partSize);
        }
        port_convertType("ModelDef", part, 1);
    }
    part = port_tablePart(data, size, 1, &partSize, "model definition");
    if (part != NULL) {
        recordSize = port_convertType("ExpressionRecord", part, 0);
        port_convertType("ExpressionRecord", part, partSize / recordSize);
    }
    return 1;
}
