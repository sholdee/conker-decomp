/*
 * Tests of the game's reads of the mapped ROM (ADR 0012, "The mapped ROM holds each part in the form of its
 * type"), on an image made here. No ROM bytes.
 * - rom_copyUncached, the game's own function (conker/src/init/Rom/RomDma/romdma.c, built as the game build
 *   builds it): from every ROM address, with bit 1 set or not, and every size, the copy holds the image's
 *   bytes, in file order and in host form alike. An early form of the path for bit 1 gave the halves of each
 *   word in the other order.
 * - The level files of bank 0x0C that the game reads as structs (link groups, trigger zones and camera poses) are
 *   in host form. Before the camera pose rule, the host read each CamPose coordinate with its bytes reversed.
 * - The HUD water shape (bank 0x18) has host-order coordinates and unchanged color bytes.
 *   The front-end strings (bank 0x1C) are known files and keep their byte order.
 * - The context texts of bank 0x1A, packed and stored, are in host form: the two table entries that
 *   rom_relocateTable reads and the voice ids. A packed text with id 0 is a whole text, not the text part of a
 *   stored one. Before the rule, a packed text kept its file order, and the
 *   relocated text pointer of the Windy replay was 0x10000000 past the file.
 * - The camera shake tables of bank 0x1B, packed, are in host form: each CamOffset is six f32. Before the rule, they
 *   kept their file order, and in the seg12 replay a shake added values up to 2.9e+32 and NaN to the camera.
 * - The cartridge check of collision_allocQuadTree: IO_READ(D_80000308 | 0xB0000D24), the game's expression,
 *   reads the boot code word that the N64 reads, after port_convertBootCode. Before it, the host read the
 *   word with its bytes reversed, and the game doubled its quad tree buffer.
 */
#include <ultra64.h>
#include "structs.h"

#include "port/convert.h"
#include "port/host.h"
#include "port/memory.h"
#include "port/rom.h"

#include <stdio.h>
#include <string.h>

/* The SDK's IO_READ, with PORT_H (port/memory.h). */
#undef IO_READ
#define IO_READ(addr) PORT_IO_READ(addr)

void rom_copyUncached(u32 romAddr, void *dest, u32 size);

static int gFailures;
#define CHECK(c) ((c) ? (void)0 : (void)(fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c), gFailures++))

/* What romdma.c needs from the rest of the game and the SDK. rom_copyUncached reads the PI status register
   (the page at PORT_PI_REGS reads 0) and osRomBase, and restarts the PI thread only if gPiThreadStopped. */
s32 D_80000308 = (s32)PORT_ROM_BASE;
OSThread D_80035910;
OSThread *__osRunningThread;
void osCreatePiManager(OSPri pri, OSMesgQueue *cmdQ, OSMesg *cmdBuf, s32 cmdMsgCnt) {
    (void)pri, (void)cmdQ, (void)cmdBuf, (void)cmdMsgCnt;
}
void osCreateMesgQueue(OSMesgQueue *mq, OSMesg *msg, s32 count) {
    (void)mq, (void)msg, (void)count;
}
s32 osRecvMesg(OSMesgQueue *mq, OSMesg *msg, s32 flag) {
    (void)mq, (void)msg, (void)flag;
    return 0;
}
s32 osPiStartDma(OSIoMesg *mb, s32 pri, s32 dir, u32 devAddr, void *vAddr, u32 nbytes, OSMesgQueue *mq) {
    (void)mb, (void)pri, (void)dir, (void)devAddr, (void)vAddr, (void)nbytes, (void)mq;
    return 0;
}
void osInvalDCache(void *vaddr, s32 nbytes) {
    (void)vaddr, (void)nbytes;
}
static int gThreadStarts;
void osStartThread(OSThread *t) {
    (void)t;
    gThreadStarts++;
}

/* The synthetic ROM has no audio bank. */
void port_convertAudio(void) {
}
int port_convertBankFile(unsigned src, void *data, unsigned size) {
    (void)src, (void)data, (void)size;
    return 0; /* not a file of the audio bank */
}

#define IMAGE 0xAC0000u

static unsigned char *rom(void) {
    return (unsigned char *)port_hostPtr(PORT_ROM_BASE);
}

/* The image: bytes that differ from each other, in the file order of the ROM. */
static void fill(void) {
    unsigned i;
    for (i = 0; i < 0x2000; i++) {
        rom()[i] = (unsigned char)(i * 7 + 1 + (i >> 8));
    }
}

static void testCopy(const char *what) {
    unsigned char dest[64 + 8];
    unsigned addr, size, bad = 0, bit1Bad = 0;
    for (addr = 0x1000; addr < 0x1010; addr += 2) {
        /* with bit 1 set, a size of 2 or less underflows the game's count and reads on: no caller passes one */
        for (size = (addr & 2) ? 3 : 1; size <= 64; size++) {
            unsigned n = (size + 1) & ~1u; /* the game rounds the size up to even */
            memset(dest, 0xEE, sizeof(dest));
            rom_copyUncached(addr, dest, size);
            if (memcmp(dest, rom() + addr, n) != 0) {
                bad++;
                bit1Bad += (addr & 2) != 0;
                if (bad <= 3) {
                    fprintf(stderr, "%s: rom_copyUncached(0x%X, %u): not the image's bytes\n", what, addr, size);
                }
            }
            CHECK(dest[n] == 0xEE); /* nothing written past the rounded size */
        }
    }
    CHECK(bad == 0);
    CHECK(bit1Bad == bad);
    CHECK(gThreadStarts == 0);
}

static void testCartridgeCheck(void) {
    /* 0x98CCE31A is the constant of collision_allocQuadTree; written here in the ROM's order. */
    rom()[0xD24] = 0x98;
    rom()[0xD25] = 0xCC;
    rom()[0xD26] = 0xE3;
    rom()[0xD27] = 0x1A;
    rom()[0x340] = 0x12;
    rom()[0x341] = 0x34;
    rom()[0x342] = 0x56;
    rom()[0x343] = 0x78;
    port_convertBootCode();
    CHECK(IO_READ(D_80000308 | 0xB0000D24) == 0x98CCE31A);
    CHECK(port_romWord(PORT_ROM_BASE | 0xD24) == 0x98CCE31Au);
    CHECK(port_romWord(PORT_ROM_BASE | 0x340) == 0x12345678u);
    CHECK(port_romIsConverted(0x40) && port_romIsConverted(0xFFC) && !port_romIsConverted(0x1000));
    CHECK(!port_romIsConverted(0x3C));
}

static void writeWord(unsigned off, unsigned value) {
    rom()[off] = (unsigned char)(value >> 24);
    rom()[off + 1] = (unsigned char)(value >> 16);
    rom()[off + 2] = (unsigned char)(value >> 8);
    rom()[off + 3] = (unsigned char)value;
}

/* A chapter category has a title and a resource with two lists of halfwords. */
static void writeChapterCategory(unsigned root, unsigned bank) {
    unsigned table = bank + 8, file = table + 8, block = file + 24;
    writeWord(root + 8 * 8, bank - root);
    writeWord(root + 8 * 8 + 4, 64);
    writeWord(bank, table - bank);
    writeWord(bank + 4, 56);
    writeWord(table, file - table);
    writeWord(table + 4, 48);
    writeWord(file, 16);
    writeWord(file + 4, 6);
    writeWord(file + 8, 24);
    writeWord(file + 12, 0x80000018);
    memcpy(rom() + file + 16, "title", 6);
    writeWord(block, 16);
    writeWord(block + 4, 2);
    writeWord(block + 8, 20);
    writeWord(block + 12, 0x80000004);
    writeWord(block + 16, 0x89ABCDEF); /* signed score and padding */
    writeWord(block + 20, 0x12345678); /* two dependency IDs */
}

static void checkChapterCategory(unsigned bank) {
    unsigned file = bank + 16, block = file + 24;
    u32 header[4];
    u16 lists[4];
    rom_copyUncached(file, header, sizeof(header));
    CHECK(header[0] == 16 && header[1] == 6 && header[2] == 24 && header[3] == 0x80000018);
    CHECK(memcmp(rom() + file + 16, "title", 6) == 0);
    rom_copyUncached(block, header, sizeof(header));
    CHECK(header[0] == 16 && header[1] == 2 && header[2] == 20 && header[3] == 0x80000004);
    rom_copyUncached(block + 16, lists, sizeof(lists));
    CHECK(lists[0] == 0x89AB && lists[2] == 0x1234 && lists[3] == 0x5678);
    CHECK(rom()[block + 18] == 0xCD && rom()[block + 19] == 0xEF);
}

/* A context text: the table (text at 0x10, voice ids after it), "Hi", a page break, "yo", the zero fill and three
   voice ids, in the ROM's order. */
static const unsigned char gContextText[32] = {
    0, 0, 0, 0x10, 0, 0, 0, 8, 0, 0, 0, 0x18, 0x80, 0, 0, 6,
    'H', 'i', 0xBD, 'y', 'o', 0, 0, 0, 0x12, 0x34, 0x05, 0x67, 0, 0, 0, 0
};

/* Bank 0x1A [language][text id]: language 0 lists a packed text as id 0 and a stored one as id 1. The walk lists
   the stored text's two entries as files with the same indexes, 0 and 1, one table level deeper. */
static unsigned writeContextTexts(unsigned root, unsigned bank) {
    unsigned langs = bank + 8, packed = langs + 16, stored = packed + 16;
    writeWord(root + 0x1A * 8, bank - root);
    writeWord(root + 0x1A * 8 + 4, 8 + 16 + 16 + 32);
    writeWord(bank, langs - bank);
    writeWord(bank + 4, 16 + 16 + 32);
    writeWord(langs, packed - langs);
    writeWord(langs + 4, 0x10000010); /* an rzip of 16 bytes */
    writeWord(langs + 8, stored - langs);
    writeWord(langs + 12, 0x80000000 | sizeof(gContextText));
    writeWord(packed, 32); /* its unpacked size, then a stream that the test does not inflate */
    memcpy(rom() + stored, gContextText, sizeof(gContextText));
    return packed;
}

/* The table, the text and the voice ids as rom_relocateTable and text_playNextSound read them. */
static void checkContextText(const unsigned char *data, const char *what) {
    u32 table[4];
    u16 ids[3];
    memcpy(table, data, sizeof(table));
    memcpy(ids, data + 0x18, sizeof(ids));
    if (!(table[0] == 0x10 && table[1] == 8 && table[2] == 0x18 && table[3] == 0x80000006u)) {
        fprintf(stderr, "%s: table %08X %08X %08X %08X\n", what, table[0], table[1], table[2], table[3]);
        gFailures++;
    }
    CHECK(memcmp(data + 0x10, gContextText + 0x10, 8) == 0);
    CHECK(ids[0] == 0x1234 && ids[1] == 0x0567 && ids[2] == 0);
}

static void testContextTexts(unsigned packed, unsigned stored) {
    unsigned char copy[sizeof(gContextText)];
    unsigned char unpacked[sizeof(gContextText)];
    rom_copyUncached(stored, copy, sizeof(copy));
    checkContextText(copy, "stored context text");
    memcpy(unpacked, gContextText, sizeof(unpacked));
    CHECK(port_convertUnpacked(packed, unpacked, sizeof(unpacked)) == 1);
    checkContextText(unpacked, "packed context text");
}

/* One packed file. The walk sees only the stub of 16 bytes: its unpacked size, then a stream that the
   test does not inflate. Bank 0x1C has a language table above the file table. */
static unsigned writePackedFile(unsigned root, unsigned id, unsigned bank, unsigned size) {
    writeWord(root + id * 8, bank - root);
    writeWord(root + id * 8 + 4, id == 0x1C ? 32 : 24);
    if (id == 0x1C) {
        writeWord(bank, 8);
        writeWord(bank + 4, 24);
        bank += 8;
    }
    unsigned packed = bank + 8;
    writeWord(bank, packed - bank);
    writeWord(bank + 4, 0x10000010); /* an rzip of 16 bytes */
    writeWord(packed, size);
    writeWord(packed + 4, 0x5A5A0000 | id); /* distinct stubs for port_romFindRzip */
    return packed;
}

static void testWaterShape(unsigned packed) {
    unsigned char unpacked[] = {
        0xFF, 0xD3, 0, 0x12, 0x01, 0x23, 1, 2, 3, 4,
        0x00, 0x36, 0xFE, 0xDC, 0xFF, 0xFE, 5, 6, 7, 8
    };
    WaterBase shape[2];
    _Static_assert(sizeof(shape) == sizeof(unpacked), "two 10-byte WaterBase records");
    CHECK(port_convertUnpacked(packed, unpacked, sizeof(unpacked)) == 1);
    memcpy(shape, unpacked, sizeof(shape));
    CHECK(shape[0].ob[0] == -45 && shape[0].ob[1] == 18 && shape[0].ob[2] == 0x123);
    CHECK(shape[1].ob[0] == 54 && shape[1].ob[1] == -0x124 && shape[1].ob[2] == -2);
    for (unsigned i = 0; i < 4; i++) {
        CHECK(shape[0].cn[i] == i + 1 && shape[1].cn[i] == i + 5);
    }
}

static void testFrontEndText(unsigned packed) {
    unsigned char unpacked[] = {'A', 'B', 'C', 0};
    CHECK(port_convertUnpacked(packed, unpacked, sizeof(unpacked)) == 1);
    CHECK(memcmp(unpacked, "ABC", sizeof(unpacked)) == 0);
}

/* Two CamOffset records {Vec3f pos; Vec3f rot;}, made up here, unpacked in the ROM's order: camera_loadShakeTables
   reads size / sizeof(CamOffset) of them, and camera_buildViewMatrix adds each field as an f32. */
static void testShakeTables(unsigned packed) {
    static const float value[2][6] = {{1.5f, -2.25f, 0.125f, 3.0f, -0.5f, 1e-5f},
                                      {-640.0f, 0.0f, 13.75f, -0.0625f, 90.0f, -1.0f}};
    unsigned char unpacked[2 * sizeof(CamOffset)];
    CamOffset offsets[2];
    unsigned i, k;
    CHECK(sizeof(CamOffset) == 24);
    for (i = 0; i < 2; i++) {
        for (k = 0; k < 6; k++) {
            unsigned v;
            memcpy(&v, &value[i][k], 4);
            unpacked[i * 24 + k * 4] = (unsigned char)(v >> 24);
            unpacked[i * 24 + k * 4 + 1] = (unsigned char)(v >> 16);
            unpacked[i * 24 + k * 4 + 2] = (unsigned char)(v >> 8);
            unpacked[i * 24 + k * 4 + 3] = (unsigned char)v;
        }
    }
    CHECK(port_convertUnpacked(packed, unpacked, sizeof(unpacked)) == 1);
    memcpy(offsets, unpacked, sizeof(offsets));
    for (i = 0; i < 2; i++) {
        const CamOffset *o = &offsets[i];
        CHECK(o->pos.x == value[i][0] && o->pos.y == value[i][1] && o->pos.z == value[i][2]);
        CHECK(o->rot.x == value[i][3] && o->rot.y == value[i][4] && o->rot.z == value[i][5]);
    }
}

/* The game copies the link groups, trigger zones and camera poses (bank 0x0C, indices 4, 5 and 8)
   straight from the mapped ROM into their runtime arrays. */
static void testAssetBanks(void) {
    unsigned root = 0xAB1950, bank = root + 30 * 8, level = bank + 8;
    unsigned groupFile = level + 9 * 8, file = groupFile + sizeof(ObjGroup);
    unsigned i;
    ObjGroup group;
    TriggerZone zones[2];
    CamPose poses[2];
    unsigned poseFile = file + sizeof(zones);
    unsigned levelBytes = 9 * 8 + sizeof(group) + sizeof(zones) + sizeof(poses);
    unsigned chapterBank = poseFile + sizeof(poses);
    unsigned panel = chapterBank + 128, shortFile = panel + 16, contextBank = shortFile + 16, contextPacked;
    unsigned shakeBank = contextBank + 8 + 16 + 16 + 32, shakePacked;
    unsigned waterPacked, textPacked;
    u16 panelIds[2];
    unsigned char packed[16];
    static const unsigned char record[0x34] = {
        0xff, 0xfe, 0x01, 0x23, 0xfe, 0xdc, 0x00, 0x29, 0x00, 0xa8, 0x00, 0x58, /* position and size */
        0x3f, 0x80, 0, 0, 0xc0, 0x20, 0, 0, 1, 14, 6, 3,                 /* angles and byte fields */
        0, 0, 0, 4, 0x12, 0x34, 0x56, 0x78, 0x89, 0xab, 0xcd, 0xef,      /* parameters */
        0x3f, 0, 0, 0, 0xbf, 0, 0, 0, 0x3e, 0x80, 0, 0, 0xbe, 0x80, 0, 0 /* angle cache */
    };
    static const unsigned char pose[0x18] = {
        0xf7, 0xbd, 0x00, 0x9f, 0xf5, 0x72, /* x -2115, y 159, z -2702 */
        1, 2, 3, 4, 5, 6,                   /* pad6, which no reader reads */
        0x3f, 0x80, 0, 0, 0xc0, 0x20, 0, 0, 0x3f, 0, 0, 0 /* pitch 1, yaw -2.5, roll 0.5 */
    };
    writeWord(root, bank - root);
    writeWord(root + 0x0C * 8, bank - root);
    writeWord(root + 0x0C * 8 + 4, 8 + levelBytes);
    writeWord(bank, level - bank);
    writeWord(bank + 4, levelBytes);
    writeWord(level, groupFile - level);
    writeWord(level + 4 * 8, groupFile - level);
    writeWord(level + 4 * 8 + 4, sizeof(group));
    writeWord(level + 5 * 8, file - level);
    writeWord(level + 5 * 8 + 4, sizeof(zones));
    writeWord(level + 8 * 8, poseFile - level);
    writeWord(level + 8 * 8 + 4, sizeof(poses));
    writeWord(groupFile, 0xfffe0002);      /* signed field and member count */
    writeWord(groupFile + 4, 0x12345678);
    writeWord(groupFile + 8, 0x20073003);  /* object 7 and aim point 3 */
    writeWord(groupFile + 20, 0x0000bcde);
    memcpy(rom() + file, record, sizeof(record));
    memcpy(rom() + file + sizeof(record), record, sizeof(record));
    memcpy(rom() + poseFile, pose, sizeof(pose));
    memcpy(rom() + poseFile + sizeof(pose), pose, sizeof(pose));
    writeChapterCategory(root, chapterBank);
    writeWord(root + 0x1D * 8, panel - root);
    writeWord(root + 0x1D * 8 + 4, 4);
    writeWord(panel, 0x02340567); /* two save-slot preview texture ids */
    writeWord(root + 0x0F * 8, shortFile - root);
    writeWord(root + 0x0F * 8 + 4, 0x1000000D);
    writeWord(shortFile, 32);
    writeWord(shortFile + 4, 0x12345678);
    writeWord(shortFile + 8, 0xABABABAB);
    writeWord(shortFile + 12, 0x34000000); /* final byte and alignment padding */
    contextPacked = writeContextTexts(root, contextBank);
    shakePacked = writePackedFile(root, 0x1B, shakeBank, 2 * sizeof(CamOffset));
    waterPacked = writePackedFile(root, 0x18, shakePacked + 16, 2 * sizeof(WaterBase));
    textPacked = writePackedFile(root, 0x1C, waterPacked + 16, 4);
    port_convertRom();
    testContextTexts(contextPacked, contextPacked + 16);
    testShakeTables(shakePacked);
    testWaterShape(waterPacked);
    testFrontEndText(textPacked);
    rom_copyUncached(panel, panelIds, sizeof(panelIds));
    CHECK(panelIds[0] == 0x234 && panelIds[1] == 0x567);
    rom_copyUncached(shortFile, packed, sizeof(packed));
    CHECK(port_romFindRzip(packed) == shortFile);
    packed[7] ^= 1;
    CHECK(port_romFindRzip(packed) == 0xFFFFFFFFu);
    checkChapterCategory(chapterBank);
    rom_copyUncached(groupFile, &group, sizeof(group));
    CHECK(group.unk0 == -2 && group.count == 2 && group.unk4 == 0x12345678);
    CHECK(group.members[0] == 0x2007 && group.members[1] == 0x3003 && group.members[7] == 0xbcde);
    rom_copyUncached(file, zones, sizeof(zones));
    for (i = 0; i < 2; i++) {
        const TriggerZone *z = &zones[i];
        CHECK(z->x == -2 && z->y == 0x123 && z->z == -0x124);
        CHECK(z->xSize == 41 && z->ySize == 168 && z->zSize == 88);
        CHECK(z->pitch == 1.0f && z->yaw == -2.5f);
        CHECK(z->inactive == 1 && z->kind == 14 && z->flags == 6 && z->subTypeData == 3);
        CHECK(z->data1 == 4 && z->data2 == 0x12345678 && z->data3 == 0x89abcdefu);
        CHECK(z->sinPitch == 0.5f && z->cosPitch == -0.5f && z->sinYaw == 0.25f && z->cosYaw == -0.25f);
    }
    rom_copyUncached(poseFile, poses, sizeof(poses));
    for (i = 0; i < 2; i++) {
        const CamPose *c = &poses[i];
        CHECK(c->x == -2115 && c->y == 159 && c->z == -2702);
        CHECK(memcmp(c->pad6, pose + 6, sizeof(c->pad6)) == 0);
        CHECK(c->pitch == 1.0f && c->yaw == -2.5f && c->roll == 0.5f);
    }
}

int main(void) {
    host_mapFixed(PORT_ROM_BASE, IMAGE, 3, "the test ROM");
    host_mapFixed(PORT_PI_REGS, 0x1000, 1, "the PI registers");
    port_romAttach(IMAGE);
    fill();
    testCopy("file order");
    testCartridgeCheck();
    /* A part in host form (as a converter leaves it) is copied as it is too. */
    port_romConvertWord(0x1004);
    port_romConvertWord(0x1008);
    testCopy("host form");
    testAssetBanks();
    if (gFailures != 0) {
        fprintf(stderr, "test_romwords: %d failures\n", gFailures);
        return 1;
    }
    printf("test_romwords: pass\n");
    return 0;
}
