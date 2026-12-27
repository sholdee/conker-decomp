/*
 * Byte-order converters (ADR 0005), from docs/formats/containers.md:
 * - "Asset table tree": a table is an array of RomTableEntry {s32 offset; s32 info;}, big-endian. The offset is
 *   relative to the table; info bits 0-27 are the size (0: missing, as is an offset of -1), bits 28-30 the
 *   compression (1: rzip). The first offset divided by 8 is the entry count. Each retail bank has a fixed depth
 *   (the "levels" column), so the converter knows which entries point to tables and which to files. As in the
 *   viewer's walk (viewer/src/core/romtable.ts), a compressed entry is a file at any depth.
 * - "rzip": a big-endian u32 unpacked size, then a raw DEFLATE stream. The game reads the size word itself
 *   (rom_loadInto, rom_getPathSize), so the converter turns it into host order. boot_decompress reads it too.
 * The conversion runs once, on the ROM image in memory, before the game starts. The tables are read in place,
 * through DMA and through IO_READ, so both paths see host-order words.
 */
#include "port/convert.h"
#include "port/typeconv.h"
#include "port/host.h"
#include "port/inflate.h"
#include "port/memory.h"
#include "port/rom.h"

#include <stdlib.h>
#include <string.h>

#define ROOT_US 0xAB1950u /* assets_offsets_table_ROM_START (src/data/layout.ld) */
#define SPAWNS_US 0x1A33F0u /* D_1A33F0 (src/data/layout.ld) */
#define POOL_US 0x1A37E0u /* compressed_ROM_START: the texture pool, up to the root table */
#define BOOT_START 0x40u  /* the boot code (IPL3), up to the game's first segment */
#define BOOT_END 0x1000u

/* The depth of each retail bank below the root (containers.md, "Asset table tree", the "levels" column). */
static const unsigned char kBankDepth[] = {
    1, 1, 2, 1, 1, 1, 2, 1, 2, 1, 2, 1, 2, 1, 1, 1, /* 00-0F */
    1, 1, 1, 3, 1, 2, 1, 1, 1, 1, 3, 1, 2, 0,       /* 10-1D */
};

static unsigned gTables, gEntries, gRzips;

/* Each file that the tree lists: its ROM offset and its bank, sorted by offset, for port_convertUnpacked. */
typedef struct {
    unsigned off;
    unsigned bank;
    unsigned index; /* the file's index in the table that lists it */
    unsigned level; /* the levels left below the table that lists it: 1 in the bank's deepest tables, 0 at the root */
    unsigned rzip;  /* its size, if it is an rzip; else 0 */
} FileRef;
static FileRef *gFiles;
static unsigned gFileCount, gFileCap;

static unsigned gRuled;
int port_rawUnpack;

/*
 * A cutscene (bank 0x06; docs/formats/cutscene.md, "File layout"). The file is a table of (offset, info) pairs relative
 * to the file, up to the entry whose info has bit 31 set (rom_relocateTable). Entry 0 is the SeqFileHeader. Then come
 * numTracks SeqPathKey lists, numTracks SeqTrackInfo entries, numChannelLists SeqChannelKey lists, numEventLists
 * SeqEvent lists and numTexts texts (bytes). Each list has (info & 0x0FFFFFFF) >> 3 elements. SeqFileHeader and
 * SeqChannelKey are local to sequence.c, so the generated table does not have them: the rule swaps them by hand.
 */
static int cutscene(unsigned char *data, unsigned size) {
    unsigned n, i, k, part, end;
    unsigned short count[4];
    for (n = 0;; n++) {
        unsigned info;
        if (n * 8 + 8 > size) {
            port_fatal("cutscene: the table runs past the 0x%X-byte file", size);
        }
        port_convertScalars(data + n * 8, 4, 2);
        memcpy(&info, data + n * 8 + 4, 4);
        if (info & 0x80000000u) {
            n++;
            break;
        }
    }
    for (i = 0; i < n; i++) {
        unsigned off, len;
        memcpy(&off, data + i * 8, 4);
        memcpy(&len, data + i * 8 + 4, 4);
        len &= 0x0FFFFFFFu;
        if (off != 0xFFFFFFFFu && len != 0 && (off > size || len > size - off)) {
            port_fatal("cutscene: entry %u at +0x%X (0x%X bytes) is outside the 0x%X-byte file", i, off, len, size);
        }
    }
    {
        unsigned off, len;
        memcpy(&off, data, 4);
        memcpy(&len, data + 4, 4);
        if (off == 0xFFFFFFFFu || (len & 0x0FFFFFFFu) < 8) {
            port_fatal("cutscene: entry 0 is not a SeqFileHeader");
        }
        port_convertScalars(data + off, 2, 4);
        memcpy(count, data + off, 8);
    }
    /* part 0: path keys, 1: track infos, 2: channel keys, 3: events, 4: texts */
    k = 1;
    for (part = 0; part < 5; part++) {
        unsigned lists = part < 2 ? count[0] : count[part - 1];
        for (end = k + lists; k < end; k++) {
            unsigned off, len;
            unsigned char *p;
            if (k >= n) {
                port_fatal("cutscene: the header names %u entries; the table has %u", end, n);
            }
            memcpy(&off, data + k * 8, 4);
            memcpy(&len, data + k * 8 + 4, 4);
            len = (len & 0x0FFFFFFFu) >> 3;
            if (off == 0xFFFFFFFFu || len == 0) {
                continue;
            }
            p = data + off;
            switch (part) {
            case 0:
                port_convertType("SeqPathKey", p, len);
                break;
            case 1:
                port_convertType("SeqTrackInfo", p, len);
                break;
            case 2: /* SeqChannelKey {f32 value; u8 interp; u8 channel; s16 time;} */
                for (i = 0; i < len; i++) {
                    port_convertScalars(p + i * 8, 4, 1);
                    port_convertScalars(p + i * 8 + 6, 2, 1);
                }
                break;
            case 3:
                port_convertType("SeqEvent", p, len);
                break;
            default: /* a text: bytes */
                break;
            }
        }
    }
    if (k != n) {
        port_fatal("cutscene: the header names %u entries; the table has %u", k, n);
    }
    return 1;
}

/* Bank 0x08 (docs/formats/script.md). Slot zero is a string. Each US resource has
   two relative offset/size pairs for the score and dependency lists that tasktable.c reads. */
static int chapterResources(unsigned char *data, unsigned size) {
    const char *what = "chapter resource table";
    unsigned slots = port_convertTableFile(data, size, 0, what);
    for (unsigned slot = 1; slot < slots; slot++) {
        unsigned blockSize;
        unsigned char *block = port_tablePart(data, size, slot, &blockSize, what);
        if (block == NULL || port_convertTableFile(block, blockSize, 0, what) != 2) {
            port_fatal("%s: slot %u needs a score list and a dependency list", what, slot);
        }
        for (unsigned i = 0; i < 2; i++) {
            unsigned bytes;
            unsigned char *list = port_tablePart(block, blockSize, i, &bytes, what);
            if (list == NULL || bytes % 2 != 0) {
                port_fatal("%s: invalid halfword list %u in slot %u", what, i, slot);
            }
            port_convertScalars(list, 2, bytes / 2);
        }
    }
    return 1;
}

/* Bank 0x1A, the context texts (docs/formats/text.md, "Context text"). text_openContextText loads a resource
   with rom_loadPathTable, which relocates it into a TextResource: entry 0 is the text (bytes) and entry 1, the
   last, is the voice ids (u16). A packed resource is one file, which a language table lists (level 2). A stored
   resource looks like a ROM table to the walk, which converts its table and lists its two entries as files of
   their own (level 1): index 0 the text and index 1 the voice ids. */
static int contextText(unsigned index, unsigned level, unsigned char *data, unsigned size) {
    const char *what = "context text";
    unsigned bytes;
    unsigned char *sounds;
    if (level == 1 && index == 0) {
        return 1;
    }
    if (level == 1 && index == 1) {
        if (size % 2 != 0) {
            port_fatal("%s: a voice id list of 0x%X bytes", what, size);
        }
        port_convertScalars(data, 2, size / 2);
        return 1;
    }
    if (level != 2) {
        port_fatal("%s: a file at level %u, index %u, is neither a text nor a part of one", what, level, index);
    }
    if (port_convertTableFile(data, size, 0, what) != 2) {
        port_fatal("%s %u: the table needs two entries, the text and the voice ids", what, index);
    }
    sounds = port_tablePart(data, size, 1, &bytes, what);
    if (bytes % 2 != 0) {
        port_fatal("%s %u: a voice id list of 0x%X bytes", what, index, bytes);
    }
    if (sounds != NULL) {
        port_convertScalars(sounds, 2, bytes / 2);
    }
    return 1;
}

static int spawnPaths(unsigned char *data, unsigned size) {
    unsigned table = size, i, off;
    for (i = 0; i * 8 + 8 <= table; i++) {
        port_convertScalars(data + i * 8, 4, 2);
        memcpy(&off, data + i * 8, 4);
        if (off != 0 && off < table) {
            table = off;
        }
    }
    if (table % 8 != 0) {
        port_fatal("spawn paths: the first path is at +0x%X", table);
    }
    port_convertScalars(data + table, 2, (size - table) / 2);
    return 1;
}

/*
 * The hand-written rules: which type each kind of file holds (ADR 0013). The generic converter
 * (port/src/data/typeconv.c) applies the type's layout. A rule returns 1 if it converted the file.
 */
static int rule(unsigned bank, unsigned index, unsigned level, unsigned char *data, unsigned size) {
    switch (bank) {
    case 0x01: /* a character model (model_load; port/src/data/convert_model.c) */
        return port_convertCharacterModel(data, size);
    case 0x08: /* chapter-select categories (script_loadResourceTable) */
        return chapterResources(data, size);
    case 0x09: /* attachment, swarm and particle models, and bone anchor sets (port/src/data/convert_model.c) */
        return port_convertBank9(index, data, size);
    case 0x04: /* the level's models (level_loadModels; port/src/data/convert_level.c) */
        return port_convertLevelModels(data, size);
    case 0x03: /* an object model (level_spawnObjects, displayList 0): one ModelAsset (port/src/data/convert_level.c) */
        port_convertModelAsset(data, size);
        return 1;
    case 0x05: /* quadtree bitmap (even) and Huffman code table (odd; docs/formats/leveldata.md) */
        if (index & 1) {
            port_convertScalars(data, 4, size / 4);
        }
        return 1;
    case 0x06: /* a cutscene (cutscene_loadFile, cutscene_start): a table of its parts */
        return cutscene(data, size);
    case 0x0B: /* a level's object placements (level_spawnObjects): ObjectSpawn records */
        port_convertType("ObjectSpawn", data, size / port_convertType("ObjectSpawn", data, 0));
        return 1;
    case 0x0C: /* a level's data (docs/formats/leveldata.md). Index 10: ParticleResource {u16 id; u16 flags;} for
                  each of the 15 particle slots (sprite_initParticleSlots). Index 6: SpawnPoint for each of the level's
                  spawn points (player_loadSpawnPoints). Index 2: the grouped object placements, ObjectSpawn records
                  (level_spawnObjects). Index 3: the level's aim points, AimPointDef records (aim_loadPoints).
                  Index 8: the level's camera poses, CamPose records (camera_initViews).
                  Index 9: the cylinder sets that confine actors (collision_loadCylinderSets) */
        if (index == 2) {
            port_convertType("ObjectSpawn", data, size / port_convertType("ObjectSpawn", data, 0));
            return 1;
        }
        if (index == 3) { /* port/src/data/convert_level.c. A file left big-endian would be read silently: stop instead. */
            if (!port_convertAimPoints(data, size))
                port_fatal("aim points: the 0x%X-byte file is not a whole number of AimPointDef records", size);
            return 1;
        }
        if (index == 4) { /* player_loadLinkGroups reads counts and member indices from ObjGroup. */
            port_convertType("ObjGroup", data, size / port_convertType("ObjGroup", data, 0));
            return 1;
        }
        if (index == 5) { /* zone_loadObjects reads an array of TriggerZone records. */
            port_convertType("TriggerZone", data, size / port_convertType("TriggerZone", data, 0));
            return 1;
        }
        if (index == 6) {
            port_convertType("SpawnPoint", data, size / port_convertType("SpawnPoint", data, 0));
            return 1;
        }
        if (index == 8) {
            port_convertType("CamPose", data, size / port_convertType("CamPose", data, 0));
            return 1;
        }
        if (index == 9) { /* actor_clampToZoneSet (port/src/data/convert_level.c). An unconverted file is read silently. */
            if (!port_convertCylinderSets(data, size))
                port_fatal("cylinder sets: the 0x%X-byte file is not a valid set table", size);
            return 1;
        }
        if (index == 10) {
            port_convertType("ParticleResource", data, size / port_convertType("ParticleResource", data, 0));
            return 1;
        }
        return 0;
    case 0x0E: /* a level's spawn records (level_loadSpawnTable), after the base records */
        port_convertType("SpawnRecord", data, size / port_convertType("SpawnRecord", data, 0));
        return 1;
    case 0x0F: /* a model's animation table (model_loadAnimTable; port/src/data/convert_anim.c) */
        return port_convertAnimTable(data, size);
    case 0x10: /* a level's spawn paths (level_allocSpawnPaths; docs/formats/spawn.md): PathTableEntry {s32 offset;
                  s32 count;} for each level spawn record, up to the first path, then PathPoint {s16 x, y, z; u16} */
        return spawnPaths(data, size);
    case 0x12: /* a model type's sound table (level_collectSpawnModelTypes): u32 sound commands */
        port_convertScalars(data, 4, size / 4);
        return 1;
    case 0x11: /* a model definition (model_loadDef; port/src/data/convert_model.c) */
        return port_convertModelDef(data, size);
    case 0x13: /* anim_morphVertices reads a signed x, y, z halfword per vertex. */
        port_convertScalars(data, 2, size / 2);
        return 1;
    case 0x14: /* a task (script_loadTask; docs/formats/script.md): its IdRecord, the code as u16 from 0x20 to
                  DataOffset (a long immediate is two halves, which the interpreter joins: port/src/asm/scriptinterp.c),
                  then the data as words, which the script reads with lw and sw */
        if (size >= 0x20) {
            unsigned end = (unsigned)data[8] << 8 | data[9]; /* DataOffset, big-endian; 0 when there is no data */
            if (end == 0) {
                end = size;
            }
            if (end < 0x20 || end > size || (end & 1)) {
                return 0;
            }
            port_convertType("IdRecord", data, 1);
            port_convertScalars(data + 0x20, 2, (end - 0x20) / 2);
            port_convertScalars(data + end, 4, (size - end) / 4);
            return 1;
        }
        return 0;
    case 0x15: /* a map's settings (collision_loadMapSettings): its LevelHeader, then its task ids (u16) */
        if (index == 0 && size >= 0x4C) {
            port_convertType("LevelHeader", data, 1);
            return 1;
        }
        if (index == 1) {
            port_convertScalars(data, 2, size / 2);
            return 1;
        }
        return 0;
    case 0x17: /* the MP3 decoder's Huffman tables (mp3_playStream; docs/formats/voice.md). Index 4: s32 treeOffset[34]
                  and 8 zero bytes, which mp3_initTables relocates. Index 5, the lookup tables, and index 6, the trees,
                  are bytes: mp3huffman.s reads them with lbu and lb, so they stay as they are. The other indexes are
                  the audio files of port/src/data/convert_audio.c */
        if (index == 4) {
            port_convertScalars(data, 4, size / 4);
            return 1;
        }
        return index == 5 || index == 6;
    case 0x18: /* hud_updateWaterSurface blends the three s16 coordinates of each WaterBase. The colors are bytes. */
        port_convertType("WaterBase", data, size / port_convertType("WaterBase", data, 0));
        return 1;
    case 0x19: /* a level's path graph (path_load; port/src/data/convert_level.c) */
        return port_convertPathGraph(data, size);
    case 0x1A: /* a context text (text_openContextText) */
        return contextText(index, level, data, size);
    case 0x1B: /* the camera shake tables (camera_loadShakeTables): CamOffset {Vec3f pos; Vec3f rot;}, six f32 */
        port_convertType("CamOffset", data, size / port_convertType("CamOffset", data, 0));
        return 1;
    case 0x1C: /* save_loadTextBank loads front-end strings as bytes. */
        return 1;
    case 0x1D: /* hud_drawImagePanel indexes a u16 texture id by the save slot's checkpoint level. */
        port_convertScalars(data, 2, size / 2);
        return 1;
    default:
        return 0;
    }
}

/* Applies the rule of a file with the file's conversion map open (port/src/data/typeconv.c): each byte of the file
   is turned around at most once, whatever the rule's parts read. */
static int applyRule(unsigned bank, unsigned index, unsigned level, unsigned char *data, unsigned size) {
    int done;
    port_convertBegin(data, size);
    done = rule(bank, index, level, data, size);
    port_convertEnd();
    return done;
}

static unsigned be32At(unsigned off) {
    const unsigned char *p = (const unsigned char *)port_hostPtr(PORT_ROM_BASE + off);
    return (unsigned)p[0] << 24 | (unsigned)p[1] << 16 | (unsigned)p[2] << 8 | p[3];
}

static unsigned word(unsigned off) {
    return port_romIsConverted(off) ? port_romHostWord(off) : be32At(off);
}

static void addFile(unsigned off, unsigned info, unsigned bank, unsigned index, unsigned level) {
    if (off + (info & 0x0FFFFFFFu) > port_romSize() || off + (info & 0x0FFFFFFFu) < off) {
        port_fatal("bank 0x%02X: a file at ROM 0x%X (0x%X bytes) is outside the ROM", bank, off, info & 0x0FFFFFFFu);
    }
    if (((info >> 28) & 7) == 1) {
        if (!port_romIsConverted(off)) {
            gRzips++;
        }
        port_romConvertWord(off);
    }
    if (gFileCount == gFileCap) {
        gFileCap = gFileCap ? gFileCap * 2 : 4096;
        gFiles = realloc(gFiles, gFileCap * sizeof(*gFiles));
        if (gFiles == NULL) {
            port_fatal("out of memory");
        }
    }
    gFiles[gFileCount].off = off;
    gFiles[gFileCount].bank = bank;
    gFiles[gFileCount].index = index;
    gFiles[gFileCount].level = level;
    gFiles[gFileCount].rzip = ((info >> 28) & 7) == 1 ? info & 0x0FFFFFFFu : 0;
    gFileCount++;
    if (((info >> 28) & 7) == 0 && !port_romIsConverted(off)) {
        /* stored as it is: its rule converts it in the ROM image, once */
        if (applyRule(bank, index, level, (unsigned char *)port_hostPtr(PORT_ROM_BASE + off), info & 0x0FFFFFFFu)) {
            port_romMarkConverted(off);
            gRuled++;
        }
    }
}

static void walk(unsigned table, unsigned depth, unsigned bank) {
    unsigned n, i;
    if ((table & 3) != 0 || table + 8 > port_romSize()) {
        port_fatal("bank 0x%02X: ROM table at 0x%X: not aligned or outside the ROM", bank, table);
    }
    if (port_romIsConverted(table)) {
        return; /* a table that two entries share */
    }
    n = word(table);
    if ((int)n <= 0 || n % 8 != 0) {
        return; /* no entries (romtable.ts entryCount) */
    }
    n /= 8;
    if (table + n * 8 > port_romSize()) {
        port_fatal("ROM table at 0x%X: bad entry count %u", table, n);
    }
    for (i = 0; i < n * 2; i++) {
        port_romConvertWord(table + i * 4);
    }
    gTables++;
    gEntries += n;
    for (i = 0; i < n; i++) {
        int off = (int)port_romHostWord(table + i * 8);
        unsigned info = port_romHostWord(table + i * 8 + 4);
        if (off == -1 || (info & 0x0FFFFFFFu) == 0) {
            continue;
        }
        if (depth > 1 && ((info >> 28) & 7) != 1) { /* a compressed entry is always a file */
            walk(table + (unsigned)off, depth - 1, bank);
        } else {
            addFile(table + (unsigned)off, info, bank, i, depth);
        }
    }
}

/* Converts the ROM image from start to end as an array of a type, and marks its words. */
static void romType(const char *type, unsigned start, unsigned end) {
    unsigned size = port_convertType(type, NULL, 0), off;
    if ((end - start) % size != 0 || (start & 3) != 0) {
        port_fatal("ROM 0x%X-0x%X is not an array of %s", start, end, type);
    }
    port_convertBegin(port_hostPtr(PORT_ROM_BASE + start), end - start);
    port_convertType(type, port_hostPtr(PORT_ROM_BASE + start), (end - start) / size);
    port_convertEnd();
    for (off = start; off < end; off += 4) {
        port_romMarkConverted(off);
    }
}

static void checkRules(void);

static int byOffset(const void *a, const void *b) {
    unsigned x = ((const FileRef *)a)->off, y = ((const FileRef *)b)->off;
    return x < y ? -1 : x > y;
}

void port_convertBootCode(void) {
    unsigned off;
    for (off = BOOT_START; off < BOOT_END; off += 4) {
        port_romConvertWord(off);
    }
}

void port_convertRom(void) {
    unsigned banks = be32At(ROOT_US) / 8, b;
    port_convertBootCode();
    if (banks != sizeof(kBankDepth)) {
        port_fatal("the root table has %u banks; the US ROM has %u", banks, (unsigned)sizeof(kBankDepth));
    }
    for (b = 0; b < banks * 2; b++) {
        port_romConvertWord(ROOT_US + b * 4);
    }
    gTables = 1;
    gEntries = banks;
    for (b = 0; b < banks; b++) {
        int off = (int)port_romHostWord(ROOT_US + b * 8);
        unsigned info = port_romHostWord(ROOT_US + b * 8 + 4);
        if (off == -1 || (info & 0x0FFFFFFFu) == 0) {
            continue;
        }
        if (kBankDepth[b] == 0 || ((info >> 28) & 7) == 1) {
            addFile(ROOT_US + (unsigned)off, info, b, b, 0);
        } else {
            walk(ROOT_US + (unsigned)off, kBankDepth[b], b);
        }
    }
    qsort(gFiles, gFileCount, sizeof(*gFiles), byOffset);
    /* The base spawn records in the debugger segment, which level_loadSpawnTable reads with rom_read from
       D_1A33F0 up to D_1A34E0, and from D_1A34E0 up to the texture pool (src/data/layout.ld). */
    romType("SpawnRecord", SPAWNS_US, POOL_US);
    if (host_getenv("PORT_CHECK_RULES") != NULL) {
        checkRules();
    }
    port_convertAudio();
}

unsigned port_romFile(unsigned bank, unsigned index, unsigned *size) {
    unsigned table = ROOT_US + port_romHostWord(ROOT_US + bank * 8);
    unsigned info = port_romHostWord(table + index * 8 + 4);
    if (index >= port_romHostWord(table) / 8 || (info & 0x0FFFFFFFu) == 0) {
        port_fatal("ROM file 0x%02X/%u does not exist", bank, index);
    }
    *size = info & 0x0FFFFFFFu;
    return table + port_romHostWord(table + index * 8);
}

void port_convertCounts(unsigned *tables, unsigned *entries, unsigned *rzips) {
    *tables = gTables;
    *entries = gEntries;
    *rzips = gRzips;
}

/* The bank of the file that starts at ROM offset off, or -1. */
static int bankOf(unsigned off) {
    unsigned lo = 0, hi = gFileCount;
    while (lo < hi) {
        unsigned mid = (lo + hi) / 2;
        if (gFiles[mid].off < off) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return lo < gFileCount && gFiles[lo].off == off ? (int)gFiles[lo].bank : -1;
}

/* The file at ROM offset src (call only when bankOf found it). */
static const FileRef *fileAt(unsigned src) {
    unsigned lo = 0, hi = gFileCount;
    while (lo < hi) {
        unsigned mid = (lo + hi) / 2;
        if (gFiles[mid].off < src) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return &gFiles[lo];
}

/* PORT_CHECK_RULES=1: unpack every rzip of a bank that has a rule and convert it once, in a scratch buffer,
   so that a file whose layout a rule does not accept stops the program at start, not when the game loads it. */
static void checkRules(void) {
    unsigned i, n = 0, done = 0, bad = 0, size;
    unsigned char *buf;
    for (i = 0; i < gFileCount; i++) {
        const FileRef *f = &gFiles[i];
        if (f->rzip == 0) {
            continue;
        }
        buf = port_romUnpack(f->off, &size);
        if (buf == NULL) {
            bad++;
        } else if (applyRule(f->bank, f->index, f->level, buf, size)) {
            done++;
        }
        free(buf);
        n++;
    }
    port_log("rule check: %u of %u packed files have a rule, and each converted; %u did not unpack to their size",
             done, n, bad);
}

unsigned char *port_romUnpack(unsigned off, unsigned *size) {
    const unsigned char *p = (const unsigned char *)port_hostPtr(PORT_ROM_BASE + off);
    unsigned char *buf;
    memcpy(size, p, 4); /* the size word, in host order */
    *size &= 0x7FFFFFFFu;
    buf = malloc(*size + 0x10000);
    if (buf == NULL) {
        port_fatal("out of memory");
    }
    if (port_inflate(p + ((p[3] << 8 | p[2]) == 0x1172 ? 2 : 4), buf) != *size) {
        free(buf);
        return NULL;
    }
    return buf;
}

unsigned port_romFindRzip(const void *packed) {
    unsigned i, found = 0xFFFFFFFFu;
    for (i = 0; i < gFileCount; i++) {
        const FileRef *f = &gFiles[i];
        /* rom_loadAlloc and rom_loadInto round their ROM read up to 16 bytes,
           including the padding after a short compressed animation table. */
        if (f->rzip != 0 && f->off <= port_romSize() - 16 &&
            memcmp(packed, (const void *)port_hostPtr(PORT_ROM_BASE + f->off), 16) == 0) {
            if (found != 0xFFFFFFFFu && bankOf(found) != (int)f->bank) {
                port_fatal("an rzip read with no DMA matches files of banks 0x%02X and 0x%02X", bankOf(found), f->bank);
            }
            found = f->off;
        }
    }
    return found;
}

int port_convertUnpacked(unsigned src, void *data, unsigned size) {
    int bank = bankOf(src);
    if (src >= POOL_US && src < ROOT_US) {
        /* A file of the texture pool (docs/formats/textures.md, "Texture pool files"): texels and palettes,
           which only the RDP reads (texture_getAddress is the pool's only reader). They keep the ROM's byte
           order, and the renderer reads them as the RDP does. */
        return 1;
    }
    if (port_convertBankFile(src, data, size)) {
        return 1;
    }
    if (bank >= 0 && applyRule((unsigned)bank, fileAt(src)->index, fileAt(src)->level, data, size)) {
        return 1;
    }
    if (port_rawUnpack) {
        return 0;
    }
    if (host_getenv("PORT_STRICT_FILES") != NULL) {
        port_fatal("unpacked file at ROM 0x%X (bank 0x%02X, 0x%X bytes): no converter yet", src, bank, size);
    }
    if (host_getenv("PORT_TRACE_FILES") != NULL) {
        port_log("unpacked file at ROM 0x%X (bank 0x%02X, 0x%X bytes): no converter yet", src, bank, size);
    }
    return 0;
}
