/*
 * Tests of the hand-written converter rules (ADR 0013) on small files made here in big-endian order,
 * as docs/formats describes them. No ROM bytes.
 */
#include "port/convert.h"
#include "port/typeconv.h"

#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
#include "nocore.h"

static int gFailures;
#define CHECK(c) ((c) ? (void)0 : (void)(fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c), gFailures++))

static _Alignas(4) unsigned char gFile[0x400];

static void be32(unsigned off, unsigned v) {
    gFile[off] = (unsigned char)(v >> 24);
    gFile[off + 1] = (unsigned char)(v >> 16);
    gFile[off + 2] = (unsigned char)(v >> 8);
    gFile[off + 3] = (unsigned char)v;
}

static void be16(unsigned off, unsigned v) {
    gFile[off] = (unsigned char)(v >> 8);
    gFile[off + 1] = (unsigned char)v;
}

static unsigned h32(unsigned off) {
    unsigned v;
    memcpy(&v, gFile + off, 4);
    return v;
}

static unsigned h16(unsigned off) {
    unsigned short v;
    memcpy(&v, gFile + off, 2);
    return v;
}

/* Two bank slots share one bank. Its percussion and first instrument share one header. */
static void testAudioBank(void) {
    memset(gFile, 0, sizeof(gFile));
    be16(0, 0x4231);
    be16(2, 2);
    be32(4, 0x10);
    be32(8, 0x10);
    be16(0x10, 2);
    gFile[0x12] = 0x5A;
    be32(0x14, 32000);
    be32(0x18, 0x24);
    be32(0x1C, 0x24);
    be32(0x20, 0xFEDCBA01u);
    be16(0x30, 0x0123);
    be16(0x32, 2);
    be32(0x34, 0x89ABCDEFu);
    be32(0x38, 0x76543211u);
    port_convertBankHeader(gFile, 0x3C);
    CHECK(h16(0) == 0x4231 && h16(2) == 2 && h32(4) == 0x10 && h32(8) == 0x10);
    CHECK(h16(0x10) == 2 && gFile[0x12] == 0x5A && h32(0x14) == 32000);
    CHECK(h32(0x18) == 0x24 && h32(0x1C) == 0x24 && h32(0x20) == 0xFEDCBA01u);
    CHECK(h16(0x30) == 0x123 && h16(0x32) == 2);
    CHECK(h32(0x34) == 0x89ABCDEFu && h32(0x38) == 0x76543211u);
}

static void entry(unsigned i, unsigned off, unsigned size, int last) {
    be32(i * 8, off);
    be32(i * 8 + 4, size | (last ? 0x80000000u : 0));
}

/* Bank 0x11: a ModelDef at 0x10 and two ExpressionRecords at 0x50. */
static void testModelDef(void) {
    memset(gFile, 0, sizeof(gFile));
    entry(0, 0x10, 0x40, 0);
    entry(1, 0x50, 20, 1);
    be16(0x10, 0x1234);     /* aimHeight */
    be32(0x10 + 0x34, 77);  /* impactSound */
    gFile[0x10 + 0x3B] = 9; /* swapTextureDefault[0], a byte */
    be16(0x50 + 6, 500);    /* the first record's actionParam */
    be16(0x5A + 6, 600);
    CHECK(port_convertModelDef(gFile, 0x64) == 1);
    CHECK(h32(0) == 0x10 && h32(12) == (20 | 0x80000000u));
    CHECK(h16(0x10) == 0x1234 && h32(0x44) == 77 && gFile[0x4B] == 9);
    CHECK(h16(0x56) == 500 && h16(0x60) == 600);
}

/* Bank 0x0F: two entries that share one event list, a reaction, a hit reaction and one script. */
static void testAnimTable(void) {
    float f = 999.0f;
    unsigned w;
    memset(gFile, 0, sizeof(gFile));
    memcpy(&w, &f, 4);
    be32(0x0, 0xC0); /* scripts */
    be32(0x4, 0x60); /* hits */
    be32(0x8, 0x48); /* reactions */
    be32(0xC, 0x18);
    be16(0x10, 4), be16(0x12, 7), be32(0x14, 0x18); /* entry 0: events at table + 0x18 */
    be16(0x18, 6), be32(0x1C, 0x18);                 /* entry 1: the same list */
    be16(0x20, 999);
    be32(0x28, 0x3F800000u), gFile[0x2F] = 3, be32(0x30, 42); /* event: time 1.0, id 3, parameter 42 */
    be32(0x34, w);                                            /* time 999.0 ends the list */
    be32(0x48 + 4, 0x1234), be16(0x48 + 0xA, 11), be16(0x48 + 0x12, 13);
    be32(0x60 + 0x18, 0x40000000u); /* HitReaction.yVelocity, 2.0 */
    be32(0xC0, 0x78);               /* script 0 at table + 0x78 (0x88-0xBF), before the list */
    /* the script's bytes, right after the last hit record (0x60 + 0x28), as in Conker's table, where the
       object scripts start right after the 22nd hit record. They stay in file order. A rule that ended the hit
       records at the script list (0xC0) would swap them as a second HitReaction (its sound at 0x8C). */
    gFile[0x8C] = 0x23, gFile[0x8D] = 0x01, gFile[0x8E] = 0xD3, gFile[0x8F] = 0xF7;
    CHECK(port_convertAnimTable(gFile, 0xD0) == 1);
    CHECK(h32(0) == 0xC0 && h32(0xC) == 0x18);
    CHECK(h16(0x10) == 4 && h16(0x12) == 7 && h32(0x14) == 0x18 && h16(0x20) == 999);
    CHECK(h32(0x28) == 0x3F800000u && gFile[0x2F] == 3 && h32(0x30) == 42 && h32(0x34) == w);
    CHECK(h32(0x4C) == 0x1234 && h16(0x52) == 11 && h16(0x5A) == 13);
    CHECK(h32(0x78) == 0x40000000u);
    CHECK(gFile[0x8C] == 0x23 && gFile[0x8D] == 0x01 && gFile[0x8E] == 0xD3 && gFile[0x8F] == 0xF7);
    CHECK(h32(0xC0) == 0x78 && h32(0xC8) == 0);
}

/*
 * Bank 0x0F: an event list that starts inside another list, as at Conker's table offsets 0x1FD4 and 0x207C.
 * The inner list is first in the table, then second. Each event is converted once, the walk stops at the
 * terminator, and the word after it stays in file order.
 */
static void testOverlappingLists(int innerFirst) {
    memset(gFile, 0, sizeof(gFile));
    be16(0x10, 1), be32(0x14, innerFirst ? 0x24 : 0x18); /* the inner list: the second event of the outer */
    be16(0x18, 2), be32(0x1C, innerFirst ? 0x18 : 0x24);
    be16(0x20, 999);
    be32(0x28, 0x3F800000u), gFile[0x2F] = 1, be32(0x30, 10); /* time 1.0 */
    be32(0x34, 0x40000000u), gFile[0x3B] = 2, be32(0x3C, 20); /* time 2.0 */
    be32(0x40, 0x4479C000u);                                  /* time 999.0 ends both lists */
    be32(0x4C, 0x01020304u);
    CHECK(port_convertAnimTable(gFile, 0x50) == 1);
    CHECK(h32(0x28) == 0x3F800000u && gFile[0x2F] == 1 && h32(0x30) == 10);
    CHECK(h32(0x34) == 0x40000000u && gFile[0x3B] == 2 && h32(0x3C) == 20 && h32(0x40) == 0x4479C000u);
    CHECK(gFile[0x4C] == 1 && gFile[0x4D] == 2 && gFile[0x4E] == 3 && gFile[0x4F] == 4);
}

/*
 * Bank 0x0F: the slots between one named event list's end marker and the next named list of the bank.
 * A gap of whole TimedEvent slots is converted. A gap that is not whole slots and the bytes after the last
 * list stay in file order.
 */
static void testEventGaps(void) {
    memset(gFile, 0, sizeof(gFile));
    be16(0x10, 1), be32(0x14, 0x20); /* list A at 0x30 */
    be16(0x18, 2), be32(0x1C, 0x50); /* list B at 0x60 */
    be16(0x20, 3), be32(0x24, 0x64); /* list C at 0x74 */
    be16(0x28, 999);
    be32(0x30, 0x3F800000u), gFile[0x37] = 5, be32(0x38, 0x01020304u); /* A: time 1.0, then its end marker */
    be32(0x3C, 0x4479C000u);
    be32(0x48, 0x40000000u), gFile[0x4F] = 6, be32(0x50, 0x0A0B0C0Du); /* a gap of 2 slots: time 2.0, then 999.0 */
    be32(0x54, 0x4479C000u), be32(0x5C, 0x01020304u);
    be32(0x60, 0x4479C000u);                          /* B: only an end marker */
    be32(0x6C, 0x11223344u), be32(0x70, 0x55667788u); /* a gap of 8 bytes, not whole slots */
    be32(0x74, 0x40400000u), gFile[0x7B] = 7, be32(0x7C, 30); /* C: time 3.0, then its end marker */
    be32(0x80, 0x4479C000u);
    be32(0x8C, 0x40800000u), gFile[0x93] = 8, be32(0x94, 0x01020304u); /* a tail slot after the last list */
    CHECK(port_convertAnimTable(gFile, 0x98) == 1);
    CHECK(h32(0x30) == 0x3F800000u && h32(0x38) == 0x01020304u && h32(0x3C) == 0x4479C000u);
    CHECK(h32(0x48) == 0x40000000u && gFile[0x4F] == 6 && h32(0x50) == 0x0A0B0C0Du);
    CHECK(h32(0x54) == 0x4479C000u && h32(0x5C) == 0x01020304u);
    CHECK(h32(0x60) == 0x4479C000u && h32(0x74) == 0x40400000u && h32(0x7C) == 30 && h32(0x80) == 0x4479C000u);
    CHECK(gFile[0x6C] == 0x11 && gFile[0x6F] == 0x44 && gFile[0x70] == 0x55 && gFile[0x73] == 0x88);
    CHECK(gFile[0x8C] == 0x40 && gFile[0x8F] == 0 && gFile[0x93] == 8);
    CHECK(gFile[0x94] == 1 && gFile[0x95] == 2 && gFile[0x96] == 3 && gFile[0x97] == 4);
}

/*
 * Bank 0x0F: a gap after a list that starts inside another list. Both lists end at the same marker, and the gap
 * after it is converted once, with the inner list first in the table, then second.
 */
static void testNestedListGap(int innerFirst) {
    memset(gFile, 0, sizeof(gFile));
    be16(0x10, 1), be32(0x14, innerFirst ? 0x2C : 0x20); /* the inner list: the second event of the outer */
    be16(0x18, 2), be32(0x1C, innerFirst ? 0x20 : 0x2C);
    be16(0x20, 3), be32(0x24, 0x5C); /* the next list at 0x6C */
    be16(0x28, 999);
    be32(0x30, 0x3F800000u), gFile[0x37] = 1, be32(0x38, 10); /* time 1.0 */
    be32(0x3C, 0x40000000u), gFile[0x43] = 2, be32(0x44, 20); /* time 2.0 */
    be32(0x48, 0x4479C000u);                                  /* time 999.0 ends both lists */
    be32(0x54, 0x40800000u), gFile[0x5B] = 7, be32(0x5C, 0x01020304u); /* the gap: time 4.0, then 999.0 */
    be32(0x60, 0x4479C000u);
    be32(0x6C, 0x4479C000u); /* the next list: only an end marker */
    CHECK(port_convertAnimTable(gFile, 0x78) == 1);
    CHECK(h32(0x30) == 0x3F800000u && h32(0x38) == 10 && h32(0x3C) == 0x40000000u && h32(0x44) == 20);
    CHECK(h32(0x48) == 0x4479C000u && h32(0x6C) == 0x4479C000u);
    CHECK(h32(0x54) == 0x40800000u && gFile[0x5B] == 7 && h32(0x5C) == 0x01020304u && h32(0x60) == 0x4479C000u);
}

/*
 * Bank 0x0F: one gap that holds two event runs, each with its own end marker (four tables of the census have such
 * gaps). The table names each list twice, out of file order. Every gap slot is converted once.
 */
static void testTwoRunGap(void) {
    memset(gFile, 0, sizeof(gFile));
    be16(0x10, 1), be32(0x14, 0x84); /* list B at 0x94 */
    be16(0x18, 2), be32(0x1C, 0x30); /* list A at 0x40 */
    be16(0x20, 3), be32(0x24, 0x84);
    be16(0x28, 4), be32(0x2C, 0x30);
    be16(0x30, 999);
    be32(0x40, 0x3F800000u), gFile[0x47] = 1, be32(0x48, 0x01020304u); /* A: time 1.0, then its end marker */
    be32(0x4C, 0x4479C000u);
    be32(0x58, 0x40000000u), gFile[0x5F] = 2, be32(0x60, 0x05060708u); /* run 1: time 2.0, then 999.0 */
    be32(0x64, 0x4479C000u), be32(0x6C, 0x11121314u);
    be32(0x70, 0x40400000u), gFile[0x77] = 3, be32(0x78, 0x090A0B0Cu); /* run 2: times 3.0 and 4.0, then 999.0 */
    be32(0x7C, 0x40800000u), gFile[0x83] = 4, be32(0x84, 0x0D0E0F10u);
    be32(0x88, 0x4479C000u);
    be32(0x94, 0x4479C000u); /* B: only an end marker */
    CHECK(port_convertAnimTable(gFile, 0xA0) == 1);
    CHECK(h32(0x40) == 0x3F800000u && h32(0x48) == 0x01020304u && h32(0x4C) == 0x4479C000u);
    CHECK(h32(0x58) == 0x40000000u && gFile[0x5F] == 2 && h32(0x60) == 0x05060708u);
    CHECK(h32(0x64) == 0x4479C000u && h32(0x6C) == 0x11121314u);
    CHECK(h32(0x70) == 0x40400000u && gFile[0x77] == 3 && h32(0x78) == 0x090A0B0Cu);
    CHECK(h32(0x7C) == 0x40800000u && gFile[0x83] == 4 && h32(0x84) == 0x0D0E0F10u);
    CHECK(h32(0x88) == 0x4479C000u && h32(0x94) == 0x4479C000u);
}

/* The conversion map: a second conversion of the same scalar does nothing, and a rule that converts a
   converted byte at another width stops the program (in a child process). */
static void testConversionMap(void) {
    int status = 0;
    pid_t pid;
    memset(gFile, 0, sizeof(gFile));
    be32(0, 0x11223344u);
    port_convertBegin(gFile, 8);
    port_convertScalars(gFile, 4, 1);
    port_convertScalars(gFile, 4, 1);
    CHECK(h32(0) == 0x11223344u && port_convertDone(gFile + 3) && !port_convertDone(gFile + 4));
    port_convertEnd();
    CHECK(!port_convertDone(gFile));
    fflush(NULL);
    pid = fork();
    if (pid == 0) {
        test_noCoreFile();
        fprintf(stderr, "test_convert: the next fatal error is expected\n");
        port_convertBegin(gFile, 8);
        port_convertScalars(gFile, 4, 1);
        port_convertScalars(gFile + 2, 2, 1);
        _exit(0);
    }
    CHECK(pid > 0 && waitpid(pid, &status, 0) == pid);
    CHECK(!(WIFEXITED(status) && WEXITSTATUS(status) == 0));
}

/* Bank 0x09: an attachment model whose entry 0 is one display list, and an anchor set. */
static void testBank9(void) {
    memset(gFile, 0, sizeof(gFile));
    entry(0, 0x38, 0x10, 0);
    entry(1, 0, 0, 0);
    entry(2, 0, 0, 1);
    be16(0x18, 0xFFF0); /* the first vertex's x */
    be16(0x28, 5);
    be32(0x38, 0x01020040u), be32(0x3C, 0x01000000u); /* G_VTX */
    be32(0x40, 0xDF000000u);                          /* G_ENDDL */
    CHECK(port_convertBank9(0x10, gFile, 0x48) == 1);
    CHECK(h16(0x18) == 0xFFF0 && h16(0x28) == 5);
    CHECK(h32(0x38) == 0x01020040u && h32(0x3C) == 0x01000000u && h32(0x40) == 0xDF000000u);
    memset(gFile, 0, sizeof(gFile));
    gFile[0] = 7, be32(4, 0x3F800000u);
    CHECK(port_convertBank9(0x1B0, gFile, 16) == 1);
    CHECK(gFile[0] == 7 && h32(4) == 0x3F800000u);
}

/* Bank 0x01: vertices, one display list, a bone and a texture. */
static void testCharacterModel(void) {
    memset(gFile, 0, sizeof(gFile));
    entry(1, 0x48, 4, 0);  /* dlists */
    entry(2, 0x4C, 16, 0); /* bones */
    entry(3, 0x5C, 12, 0); /* textures */
    be16(0x38, 300);       /* the only vertex */
    be32(0x48, 0x68);
    gFile[0x4C] = 0xFF, be32(0x50, 0x3F800000u);
    be32(0x5C, 0x12), be32(0x60, 0x12), be16(0x64, 32), be16(0x66, 16);
    be32(0x68, 0xDF000000u);
    CHECK(port_convertCharacterModel(gFile, 0x70) == 1);
    CHECK(h16(0x38) == 300 && h32(0x48) == 0x68 && gFile[0x4C] == 0xFF && h32(0x50) == 0x3F800000u);
    CHECK(h32(0x60) == 0x12 && h16(0x64) == 32 && h16(0x66) == 16 && h32(0x68) == 0xDF000000u);
}

/* Bank 0x19: two linked path nodes, with signed coordinates and four trailing padding bytes. */
static void testPathGraph(void) {
    static const unsigned char nodeBytes[][10] = {
        {3, 42, 8, 1, 0xFF, 0xFF, 0xFF, 0xFF, 4, 9},
        {1, 73, 8, 0, 0xFF, 0xFF, 0xFF, 0xFF, 2, 5},
    }; /* layer, id, unk8, links, type, param */
    static const unsigned char padding[] = {0x11, 0x22, 0x33, 0x44};
    be16(0, 2);
    be16(2, 0xABCD);
    be16(4, 0xFEDC), be16(6, 0x1234), be16(8, 0x8000);
    memcpy(gFile + 10, nodeBytes[0], sizeof(nodeBytes[0]));
    be16(20, 0x7FFF), be16(22, 0xEEDD), be16(24, 0x4567);
    memcpy(gFile + 26, nodeBytes[1], sizeof(nodeBytes[1]));
    memcpy(gFile + 36, padding, sizeof(padding));
    CHECK(port_convertPathGraph(gFile, 40) == 1);
    CHECK(h16(0) == 2 && h16(2) == 0xABCD);
    CHECK(h16(4) == 0xFEDC && h16(6) == 0x1234 && h16(8) == 0x8000);
    CHECK(h16(20) == 0x7FFF && h16(22) == 0xEEDD && h16(24) == 0x4567);
    CHECK(memcmp(gFile + 10, nodeBytes[0], sizeof(nodeBytes[0])) == 0);
    CHECK(memcmp(gFile + 26, nodeBytes[1], sizeof(nodeBytes[1])) == 0);
    CHECK(memcmp(gFile + 36, padding, sizeof(padding)) == 0);
}

static void testEmptyPathGraph(void) {
    static const unsigned char padding[] = {0x11, 0x22, 0x33, 0x44};
    be16(0, 0);
    be16(2, 0x1234);
    memcpy(gFile + 4, padding, sizeof(padding));
    CHECK(port_convertPathGraph(gFile, 8) == 1);
    CHECK(h16(0) == 0 && h16(2) == 0x1234);
    CHECK(memcmp(gFile + 4, padding, sizeof(padding)) == 0);
}

static void testMalformedPathGraphs(void) {
    static const struct { unsigned size, count; } bad[] = {
        {0, 1}, {1, 1}, {2, 1}, {3, 1}, /* a missing or short header */
        {19, 1},                       /* one truncated node */
        {24, 2},                       /* fewer nodes than the count */
        {40, 1},                       /* more nodes than the count */
        {24, 0xFFFF},                  /* a negative count */
    };
    unsigned char before[sizeof(gFile)];
    unsigned i;
    memset(gFile, 0xA5, sizeof(gFile));
    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        be16(0, bad[i].count);
        be16(2, 0x1234);
        memcpy(before, gFile, sizeof(before));
        CHECK(port_convertPathGraph(gFile, bad[i].size) == 0);
        CHECK(memcmp(gFile, before, sizeof(gFile)) == 0);
    }
}

/* Bank 0x0C, index 9: two cylinder sets, the last entry (offset 0) with an id, and padding. */
static void testCylinderSets(void) {
    static const unsigned char padding[] = {0x11, 0x22};
    memset(gFile, 0, sizeof(gFile));
    be32(0, 0x18), be16(4, 2), be16(6, 0x0102); /* set 0x0102: two cylinders at 0x18 */
    be32(8, 0x2C), be16(12, 1), be16(14, 0x0304); /* set 0x0304: one cylinder at 0x2C */
    be32(16, 0), be16(20, 0xA1B2), be16(22, 0xC3D4); /* the last entry */
    be16(0x18, 0xFEDC), be16(0x1A, 0x1234), be16(0x1C, 0x8001), be16(0x1E, 0x0200), be16(0x20, 0x80F0);
    be16(0x22, 0x0102), be16(0x24, 0x0304), be16(0x26, 0x0506), be16(0x28, 0x0708), be16(0x2A, 0x090A);
    be16(0x2C, 0xF00D), be16(0x2E, 0x0BAD), be16(0x30, 0x7FFF), be16(0x32, 0x0001), be16(0x34, 0x0123);
    memcpy(gFile + 0x36, padding, sizeof(padding));
    CHECK(port_convertCylinderSets(gFile, 0x38) == 1);
    CHECK(h32(0) == 0x18 && h16(4) == 2 && h16(6) == 0x0102);
    CHECK(h32(8) == 0x2C && h16(12) == 1 && h16(14) == 0x0304);
    CHECK(h32(16) == 0 && h16(20) == 0xA1B2 && h16(22) == 0xC3D4);
    CHECK(h16(0x18) == 0xFEDC && h16(0x1A) == 0x1234 && h16(0x1C) == 0x8001 && h16(0x1E) == 0x0200);
    CHECK(h16(0x20) == 0x80F0 && h16(0x22) == 0x0102 && h16(0x2A) == 0x090A);
    CHECK(h16(0x2C) == 0xF00D && h16(0x30) == 0x7FFF && h16(0x34) == 0x0123);
    CHECK(memcmp(gFile + 0x36, padding, sizeof(padding)) == 0);
}

static void testMalformedCylinderSets(void) {
    static const struct { unsigned off, count, size; } bad[] = {
        {0x10, 1, 0x40}, /* no last entry: the table runs to the end of the file */
        {0x08, 1, 0x40}, /* a set inside the table */
        {0x10, 4, 0x30}, /* a set past the end of the file */
        {0x50, 1, 0x40}, /* an offset past the end of the file */
    };
    unsigned char before[sizeof(gFile)];
    unsigned i;
    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        memset(gFile, 0xA5, sizeof(gFile));
        be32(0, bad[i].off), be16(4, bad[i].count), be16(6, 7);
        if (i != 0) {
            be32(8, 0);
        }
        memcpy(before, gFile, sizeof(before));
        CHECK(port_convertCylinderSets(gFile, bad[i].size) == 0);
        CHECK(memcmp(gFile, before, sizeof(gFile)) == 0);
    }
}

static void bef(unsigned off, float f) {
    unsigned v;
    memcpy(&v, &f, 4);
    be32(off, v);
}

static float hf(unsigned off) {
    float f;
    memcpy(&f, gFile + off, 4);
    return f;
}

/* Bank 0x0C, index 3: two AimPointDef records {f32 x, y, z, radius, unk10, unk14}. */
static void testAimPoints(void) {
    static const float rec[2][6] = {{-256.0f, 55.5f, -2627.0f, 300.0f, 0.0f, 0.0f},
                                    {467.0f, -1993.0f, 1598.25f, 150.0f, 2.0f, 3.0f}};
    unsigned i, k;
    memset(gFile, 0xA5, sizeof(gFile));
    for (i = 0; i < 2; i++) {
        for (k = 0; k < 6; k++) {
            bef(i * 0x18 + k * 4, rec[i][k]);
        }
    }
    CHECK(port_convertAimPoints(gFile, 0x30) == 1);
    for (i = 0; i < 2; i++) {
        for (k = 0; k < 6; k++) {
            CHECK(hf(i * 0x18 + k * 4) == rec[i][k]);
        }
    }
    CHECK(gFile[0x30] == 0xA5);
}

static void testMalformedAimPoints(void) {
    static const unsigned bad[] = {0x17, 0x19, 0x2C};
    unsigned char before[sizeof(gFile)];
    unsigned i;
    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        memset(gFile, 0xA5, sizeof(gFile));
        bef(0, 1.0f);
        memcpy(before, gFile, sizeof(before));
        CHECK(port_convertAimPoints(gFile, bad[i]) == 0);
        CHECK(memcmp(gFile, before, sizeof(gFile)) == 0);
    }
    CHECK(port_convertAimPoints(gFile, 0) == 1); /* no aim points: gAimPointCount 0 */
}

int main(void) {
    testAudioBank();
    testModelDef();
    testAnimTable();
    testOverlappingLists(1);
    testOverlappingLists(0);
    testEventGaps();
    testNestedListGap(1);
    testNestedListGap(0);
    testTwoRunGap();
    testConversionMap();
    testBank9();
    testCharacterModel();
    testPathGraph();
    testEmptyPathGraph();
    testMalformedPathGraphs();
    testCylinderSets();
    testMalformedCylinderSets();
    testAimPoints();
    testMalformedAimPoints();
    if (gFailures != 0) {
        fprintf(stderr, "test_convert: %d failures\n", gFailures);
        return 1;
    }
    printf("test_convert: pass\n");
    return 0;
}
