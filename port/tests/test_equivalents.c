/*
 * Tests of the C equivalents of hand-written assembly (ADR 0008) and of the port's C library routines:
 * asm/rand64.c, mathasm.c, the collision files of asm/, paging.c and libc.c. The expected values were worked out from the MIPS
 * instructions of each .s file with a separate model in Python, which rounds to single precision after each
 * operation, so they are exact bits. The inflate vectors were made with Python's zlib (raw deflate).
 */
#include "port/inflate.h"
#include "port/libc.h"
#include "port/mathasm.h"
#include "port/memory.h"
#include "port/paging.h"
#include "port/rand64.h"
#include "structs.h"
#include "conker/collision.h"
#include "conker/gfx.h"
#include "port/host.h"

#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* The game globals that the collision files of src/asm read and write (game/Collision/Floor/floor.c defines them). */
void *gMapTriTables[4], *gMapTriXZBounds[4], *gMapTriYBounds[4];
struct QuadNode *gMapQuadTrees[4];
s32 gMapTriCounts[4], gCurMapTriCount, gCurMap;
MeshTri *gCurMapTris;
struct XZRange *gCurMapTriXZBounds;
struct YRange *gCurMapTriYBounds;
ZoneNode *gCurMapQuadTree;
s32 D_800BE5D0;
s16 gViewCameraZones[4];
f32 gDefaultNear;
u8 gMeshBuilt;
WorldObject *db_Object_array;
s32 gWorldObjectCount;
u8 gDrawBufferIndex;
void **gObjectBlocks;
u8 *gObjectBlockDelays;
MtxF gObjectIdentityMtxs[2];
Actor movement_obj[26];
u8 gCurrentActorSlot;
u16 gModelTriCounts[187];
VtxTri *gModelTris[187];
/* collision_transformPropTris calls it; the equivalence tool tests that routine (equiv_runner.c), not this file. */
void heap_free(void *ptr) {
    (void)ptr;
    __builtin_trap();
}
static jmp_buf gVisibilityStop;
static int gExpectVisibilityStop;
static int gReplay; /* the answer of port_replayActive (src/replay/oracle.c), which decides row 0 */
int port_replayActive(void) {
    return gReplay;
}
void port_fatal(const char *fmt, ...) {
    if (gExpectVisibilityStop &&
        strcmp(fmt, "check: collision_applyCameraZoneVisibility: camera in zone 0, and its N64 data is not known") == 0) {
        longjmp(gVisibilityStop, 1);
    }
    __builtin_trap();
}
void collision_setCurMap(s32 map);
/* collision_castRayWorld calls it and reads gMeshTriMaterials; the equivalence tool tests that routine, not this
   file. */
void collision_selectMap(s32 map) {
    (void)map;
    __builtin_trap();
}
u32 *gMeshTriMaterials;

static int gFailures;

#define CHECK(cond)                                                       \
    do {                                                                  \
        if (!(cond)) {                                                    \
            fprintf(stderr, "%s:%d: failed: %s\n", __FILE__, __LINE__, #cond); \
            gFailures++;                                                  \
        }                                                                 \
    } while (0)

/* Word k of an Mtx, without type punning. */
static u32 word(const Mtx *m, int k) {
    u32 w;
    memcpy(&w, (const unsigned char *)m + 4 * k, 4);
    return w;
}

static u32 bitsOf(f32 f) {
    u32 u;
    memcpy(&u, &f, 4);
    return u;
}

/* The fakes that the code under test calls. */
unsigned port_romSourceOf(const void *p) {
    (void)p;
    return 0xFFFFFFFFu;
}
int port_convertUnpacked(unsigned src, void *data, unsigned size) {
    (void)src, (void)data, (void)size;
    return 0;
}
static unsigned char gHeap[0x10000] __attribute__((aligned(16)));
static unsigned gHeapUsed, gHeapFailFor;
void *heap_alloc(s32 size, s32 tag, s32 align, s32 fromEnd, s32 mode) {
    void *p;
    (void)tag, (void)align, (void)fromEnd, (void)mode;
    if ((unsigned)size == gHeapFailFor || gHeapUsed + (unsigned)size > sizeof(gHeap)) {
        return 0;
    }
    p = gHeap + gHeapUsed;
    gHeapUsed += ((unsigned)size + 15) & ~15u;
    return p;
}
void *allocate_memory(s32 size, s32 tag, s32 align, s32 mode) {
    return heap_alloc(size, tag, align, 0, mode);
}

static void testRandom(void) {
    gRandomState = 0xAB8D9F7781280783ull;
    CHECK(math_random() == 0x40EC37CFu);
    CHECK(math_random() == 0x630AEDD7u);
    CHECK(math_randomU8() == 0x1F58071E); /* the whole word, not 0x1E */
    CHECK(gRandomState == 0x11F58071Eull);
    CHECK(bitsOf(math_randomFloat()) == 0x3F6372E3u);
    math_seedRandom(-5);
    CHECK(gRandomState == 0xFFFFFFFFFFFFFFFCull);
    /* Through the game's declaration (conker/collision.h, compiled here with NATIVE_PORT): a word with bit 31 set
       compares as a negative int, as slt does in the IDO callers. Without the port edit, the u8 declaration
       conflicts with port/rand64.h and this file does not compile. */
    gRandomState = 0xFDDE372ull;
    CHECK(math_randomU8() == (s32)0xD9D9DC24u);
    gRandomState = 0xFDDE372ull;
    CHECK(math_randomU8() < 0);
    CHECK(math_distance3D(3, -40, 5) == 41);
    CHECK(math_distance3D(-1000, 200, -300) == 1153);
    CHECK(math_distance2D(0, 0, 10, -4) == 12);
    CHECK(math_distance2D(5, 5, -20, 30) == 38);
}

static void testSin(void) {
    CHECK(bitsOf(math_sin(0.5f)) == 0x3EF57744u);
    CHECK(bitsOf(math_sin(3.0f)) == 0x3E1081CBu);
    CHECK(bitsOf(math_sin(-100.0f)) == 0x3F01A165u);
    CHECK(bitsOf(math_sin(1e-5f)) == 0x3727C5ACu);
    CHECK(bitsOf(math_sin(1.25f)) == 0x3F72F0A8u);
    CHECK(bitsOf(math_sin(1e9f)) == 0);
    CHECK(bitsOf(math_cos(1.0f)) == 0x3F0A5140u);
}

static void testMatrices(void) {
    static const u32 f2l[16] = { 0xFFFDFFFD, 0xFFFEFFFE, 0xFFFEFFFF, 0xFFFF0000, 0x0, 0x10001, 0x10002, 0x20003,
                                 0x8000DEB8, 0x3D719C29, 0xFAE1599A, 0xB852170A, 0x75C3D47B, 0x333391EC,
                                 0xF0A44F5C, 0xAE140CCD };
    static const u32 mul[16] = { 0xC0200000, 0xC00C0000, 0xBFF00000, 0xBFC80000, 0x3F000000, 0x3EA00000,
                                 0x3E000000, 0xBD800000, 0x40600000, 0x40340000, 0x40080000, 0x3FB80000,
                                 0x40D00000, 0x40AA0000, 0x40840000, 0x403C0000 };
    MtxF a, b, o;
    Mtx m;
    f32 x, y, z, w;
    int k;
    for (k = 0; k < 16; k++) {
        a[k / 4][k % 4] = (f32)k * 0.37f - 2.5f;
    }
    guMtxF2L(a, &m);
    for (k = 0; k < 16; k++) {
        CHECK(word(&m, k) == f2l[k]);
    }
    for (k = 0; k < 16; k++) {
        a[k / 4][k % 4] = (f32)k * 0.25f - 1.0f;
        b[k / 4][k % 4] = 1.5f - (f32)k * 0.125f;
    }
    math_mtxMulF(a, b, o);
    for (k = 0; k < 16; k++) {
        CHECK(bitsOf(o[k / 4][k % 4]) == mul[k]);
    }
    math_mtxMulF(a, b, a); /* out may be a */
    for (k = 0; k < 16; k++) {
        CHECK(bitsOf(a[k / 4][k % 4]) == mul[k]);
    }
    math_mtxIdentity(&m);
    CHECK(word(&m, 0) == 0x00010000u && word(&m, 2) == 1u && word(&m, 5) == 0x00010000u &&
          word(&m, 7) == 1u && word(&m, 1) == 0 && word(&m, 8) == 0);
    math_mtxTranslateF(a, 1.0f, 2.0f, 3.0f);
    math_mtxScaleF(b, 2.0f, 2.0f, 2.0f);
    math_mtxMulF(b, a, o); /* scale, then translate */
    math_transformPointW(o, 1.0f, 1.0f, 1.0f, &x, &y, &z, &w);
    CHECK(x == 3.0f && y == 4.0f && z == 5.0f && w == 1.0f);
    {
        f32 u[3] = { 1, 0, 0 }, v[3] = { 0, 1, 0 }, c[3];
        math_cross3(u, v, c);
        CHECK(c[0] == 0 && c[1] == 0 && c[2] == 1);
        CHECK(math_dot3(u, v) == 0 && math_length3(c) == 1);
    }
}

/* p with a top half that is not 0 in a 64-bit build, as an address word passed through a declaration with no
   prototype can arrive (its register or stack slot keeps stale upper bits). p itself in a 32-bit build. */
static void *withStaleTop(void *p) {
    uintptr_t u = (uintptr_t)p;
    if (sizeof(u) > 4) {
        u |= (uintptr_t)0xA5A5A5A5u << (sizeof(u) * 4);
    }
    return (void *)u;
}

static void testInflate(void) {
    static const unsigned char fixedStream[] = {
        0x0B, 0xC9, 0x48, 0x55, 0x28, 0xC8, 0x2F, 0x2A, 0x51, 0xC8, 0xCC, 0x4B, 0xCB, 0x49, 0x2C, 0x49, 0x2D,
        0x56, 0x28, 0xAA, 0xCA, 0x2C, 0x50, 0x28, 0x2E, 0x29, 0x4A, 0x4D, 0xCC, 0x2D, 0xD6, 0x53, 0x08, 0xC1,
        0x2B, 0xAF, 0x90, 0x98, 0x9E, 0x98, 0x99, 0xA7, 0x90, 0x98, 0x97, 0x02, 0x61, 0xE9, 0x01, 0x00
    };
    static const unsigned char dynamicStream[] = {
        0x1D, 0x91, 0x49, 0x0E, 0x04, 0x51, 0x08, 0x42, 0xAF, 0xE2, 0xD5, 0x14, 0xA7, 0xC4, 0xE4, 0x9B, 0x78,
        0xFF, 0x45, 0x53, 0xBD, 0xAB, 0x41, 0x05, 0x1E, 0x15, 0xB6, 0xBB, 0xD8, 0xA8, 0xB9, 0xF7, 0xAC, 0xED,
        0x2C, 0x0A, 0xD7, 0x5D, 0x2D, 0x90, 0x27, 0x28, 0x5F, 0xA4, 0xC9, 0x8B, 0xBC, 0x8E, 0x5C, 0x40, 0xE4,
        0x39, 0x2A, 0x4E, 0xE4, 0xEE, 0x2A, 0x5C, 0x66, 0xC0, 0x95, 0xA8, 0x78, 0x32, 0x71, 0x65, 0xAA, 0x7B,
        0x26, 0xA9, 0xC9, 0xC1, 0xC1, 0x8A, 0xC0, 0x31, 0x75, 0x48, 0xDE, 0xE2, 0x8B, 0xC5, 0x83, 0xD8, 0x43,
        0xA5, 0xD5, 0x75, 0xC9, 0x14, 0x24, 0x38, 0xDB, 0xCF, 0x76, 0x2C, 0x4E, 0xA5, 0x6D, 0xCF, 0xC7, 0x74,
        0x72, 0x66, 0x7D, 0x22, 0x2E, 0x4A, 0x28, 0x61, 0xEE, 0x26, 0xD1, 0x0B, 0x55, 0xF3, 0x13, 0x6D, 0x78,
        0xAA, 0x59, 0x27, 0x52, 0x2E, 0x42, 0x96, 0xCB, 0x23, 0x81, 0x2D, 0x55, 0x9E, 0x7E, 0x95, 0x4C, 0xB0,
        0xBA, 0xCD, 0x6F, 0x0E, 0xD1, 0xAC, 0xCE, 0xEE, 0xA7, 0xB1, 0x1E, 0xF4, 0xF2, 0x3C, 0xF9, 0x03, 0xAE,
        0xB3, 0xC6, 0xED, 0xD7, 0x62, 0x8E, 0x48, 0xF8, 0x13, 0x2B, 0xDB, 0xEC, 0x00, 0x23, 0x16, 0x74, 0x2C,
        0x41, 0xD5, 0x8C, 0x9B, 0x92, 0xC7, 0xF1, 0xB0, 0xB7, 0x1D, 0xCD, 0x74, 0x1E, 0x8C, 0x61, 0x26, 0xD2,
        0xE4, 0x36, 0xB9, 0x7A, 0x9E, 0x41, 0x42, 0xC4, 0x00, 0xEF, 0x0F, 0x17, 0xCF, 0x69, 0x59, 0xC5, 0x00,
        0x6F, 0xCA, 0xC4, 0x61, 0xB7, 0xA8, 0x47, 0x02, 0xB2, 0x13, 0xEA, 0x09, 0x14, 0x88, 0xE1, 0x59, 0x52,
        0x5C, 0xFD, 0xE8, 0xCB, 0xD7, 0x35, 0x27, 0x4A, 0xAD, 0xD4, 0x8D, 0xA8, 0x79, 0x93, 0x11, 0x29, 0xB4,
        0x04, 0x72, 0x17, 0x99, 0x49, 0x58, 0xF7, 0x5D, 0x09, 0x9C, 0x54, 0x7F, 0x0A, 0xC6, 0x47, 0x8F, 0x7E,
        0x04, 0xF5, 0xE8, 0x48, 0x30, 0xF2, 0xA0, 0x36, 0xFF, 0xD2, 0xD8, 0x0F, 0xED, 0xB1, 0x46, 0xB7, 0x31,
        0x66, 0x75, 0x6D, 0x95, 0x11, 0x71, 0x03, 0x7A, 0x26, 0x84, 0x34, 0x39, 0x57, 0x4D, 0x92, 0x60, 0x09,
        0xEF, 0xF8, 0x06, 0x28, 0xC2, 0x42, 0x4A, 0x6E, 0x58, 0xDA, 0x52, 0xCE, 0x30, 0x4D, 0xA7, 0xBE, 0xCF,
        0xBC, 0x6D, 0x3A, 0xE9, 0x2A, 0xA3, 0x2E, 0xBF, 0x2A, 0xB9, 0xFA, 0x32, 0xC2, 0x52, 0x7E
    };
    static const char text[] = "The port inflates rzip streams. The port inflates rzip streams again and again.";
    unsigned char storedStream[5 + sizeof(text) - 1], out[1024], want[600];
    unsigned s = 1, i;
    memcpy(storedStream, "\x01\x4F\x00\xB0\xFF", 5);
    memcpy(storedStream + 5, text, sizeof(text) - 1);
    CHECK(port_inflate(storedStream, out) == sizeof(text) - 1 && memcmp(out, text, sizeof(text) - 1) == 0);
    CHECK(port_inflate(fixedStream, out) == sizeof(text) - 1 && memcmp(out, text, sizeof(text) - 1) == 0);
    for (i = 0; i < 600; i++) {
        s = (s * 1103515245u + 12345u) & 0x7FFFFFFFu;
        want[i] = (unsigned char)"abcdefgh  conker"[(s >> 16) % 16];
    }
    CHECK(port_inflate(dynamicStream, out) == 600 && memcmp(out, want, 600) == 0);
    {
        /* an rzip: the size word (host order after the ROM converter), then the stream. The buffers are static,
           because a 64-bit build of boot_decompress keeps only the low 32 bits of its addresses, and this test links
           its globals below 4 GB (PORT_TEST_LOW_LINK). */
        static unsigned char rzip[4 + sizeof(fixedStream)], dst[1024];
        unsigned size = sizeof(text) - 1;
        memcpy(rzip, &size, 4);
        memcpy(rzip + 4, fixedStream, sizeof(fixedStream));
        CHECK(boot_decompress(rzip, dst, 0) == (int)(sizeof(text) - 1) && memcmp(dst, text, sizeof(text) - 1) == 0);
    }
    {
        /* The game calls boot_decompress through a () declaration, so at 64 bits the top halves of its 3 addresses are
           undefined. Stale top halves on all 3 must not matter. The dynamic block builds its
           code tables in the work area, so the work address is used too. */
        static unsigned char rzip[4 + sizeof(dynamicStream)], dst[1024], work[0x4000];
        unsigned size = 600;
        memcpy(rzip, &size, 4);
        memcpy(rzip + 4, dynamicStream, sizeof(dynamicStream));
        CHECK(boot_decompress(withStaleTop(rzip), withStaleTop(dst), withStaleTop(work)) == 600 &&
              memcmp(dst, want, 600) == 0);
    }
    out[0] = 0x07; /* block type 3 is invalid */
    CHECK(port_inflate(out, out + 512) == 0);
}

static void testPaging(void) {
    u8 *bitmap;
    gHeapUsed = 0;
    gHeapFailFor = 0;
    gPagePoolCount = 0;
    boot_initPaging(13);
    CHECK(gPagePoolCount == 13);
    CHECK((u32)gPagePool == ((u32)(uintptr_t)gHeap & 0x0FFFFFFFu));
    bitmap = (u8 *)port_hostPtr((u32)gPageFreeBitmap);
    CHECK(gPageFreeBitmapEnd == bitmap + 1);
    boot_resetPageBitmap();
    CHECK(bitmap[0] == 0xFF && bitmap[1] == 0x1F); /* 13 pages: 8 + 5 bits */
    gHeapUsed = 0;
    gHeapFailFor = 20 << 12; /* the heap cannot give 20 pages: the pool keeps the old count */
    boot_initPaging(20);
    CHECK(gPagePoolCount == 13);
}

static void testLibc(void) {
    char buf[16] = "abcdefgh";
    bcopy(buf, buf + 2, 6); /* overlapping, forwards */
    CHECK(memcmp(buf, "ababcdef", 8) == 0);
    bcopy(buf + 2, buf, 6);
    CHECK(memcmp(buf, "abcdefef", 8) == 0);
    bzero(buf, 4);
    CHECK(buf[0] == 0 && buf[3] == 0 && buf[4] == 'e');
}

static void testCollision(void) {
    static char tris[2], xz[2], y[2], quad[2];
    gMapTriTables[1] = &tris[1];
    gMapTriXZBounds[1] = &xz[1];
    gMapTriYBounds[1] = &y[1];
    gMapQuadTrees[1] = (struct QuadNode *)&quad[1];
    gMapTriCounts[1] = 77;
    collision_setCurMap(1);
    CHECK((void *)gCurMapTris == &tris[1] && (void *)gCurMapTriXZBounds == &xz[1]);
    CHECK((void *)gCurMapTriYBounds == &y[1] && (void *)gCurMapQuadTree == &quad[1]);
    CHECK(gCurMapTriCount == 77 && gCurMap == 1);
}

extern u8 *D_800BE5D4, *gBitmapCodeTree;

/* Row 0 as the builder stores it (offset -1 and bit 0, func_150183D0). Free play reads it from the first byte of the
   stream; the byte that the N64 reads, 64 KiB further, gives other bits here. */
static void testVisibilityRowZero(void) {
    static u16 row[2] = {0xFFFF, 0};
    static u8 bitmap[0x10001];
    static s16 code[9] = {-1, 6, 12, 0xA5, 0, 0, 0x3C, 0, 0}; /* bit 0: 0xA5, bit 1: 0x3C */
    static const u8 want[9] = {1, 0, 1, 0, 0, 1, 0, 1, 0};    /* 0xA5 from bit 0 up, then bit 0 of 0x3C */
    ZoneNode nodes[9] = {{0}};
    s32 i;
    for (i = 0; i < 9; i++) {
        nodes[i].hiddenViews = (s16)0xFFF5;
        nodes[i].next = i < 8 ? (s16)sizeof(ZoneNode) : 0;
    }
    bitmap[0] = 0x40;
    bitmap[0xFFFF] = bitmap[0x10000] = 0xBF;
    D_800BE5D0 = (s32)(uintptr_t)bitmap;
    D_800BE5D4 = (u8 *)row;
    gBitmapCodeTree = (u8 *)code;
    gViewCameraZones[1] = 0;
    gCurMapQuadTree = nodes;
    gExpectVisibilityStop = 1;
    if (setjmp(gVisibilityStop) == 0) {
        collision_applyCameraZoneVisibility(1);
        for (i = 0; i < 9; i++) {
            CHECK((u16)nodes[i].hiddenViews == (want[i] ? 0xFFF7 : 0xFFF5));
        }
    } else {
        fputs("test_equivalents: zone zero stopped the program in free play\n", stderr);
        gFailures++;
    }
    gExpectVisibilityStop = 0;
    gCurMapQuadTree = NULL;
}

/* A strict replay keeps the named stop. */
static void testVisibilityRowStop(void) {
    /* The initial row from the builder. The buffer and empty tree make a normal return safe too. */
    static u16 row[2] = {0xFFFF, 0};
    static u8 bitmap[0x10000];
    D_800BE5D0 = (s32)(uintptr_t)bitmap;
    D_800BE5D4 = (u8 *)row;
    gViewCameraZones[0] = 0;
    gCurMapQuadTree = NULL;
    gReplay = 1;
    gExpectVisibilityStop = 1;
    if (setjmp(gVisibilityStop) == 0) {
        collision_applyCameraZoneVisibility(0);
        fputs("test_equivalents: zone zero returned without the named stop\n", stderr);
        gFailures++;
    }
    gExpectVisibilityStop = gReplay = 0;
}

int main(void) {
    testRandom();
    testSin();
    testMatrices();
    testInflate();
    testPaging();
    testLibc();
    testCollision();
    testVisibilityRowZero();
    testVisibilityRowStop();
    if (gFailures != 0) {
        fprintf(stderr, "test_equivalents: %d failures\n", gFailures);
        return 1;
    }
    puts("test_equivalents: pass");
    return 0;
}
