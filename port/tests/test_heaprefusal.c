/*
 * Tests of the heap refusal list in replay (port/src/replay/heaprefusal.c) on a small
 * recording and lists made here. The check accepts a list whose row count is the recording's heap_alloc_failures
 * and whose binding words are the recording's, and refuses each other list. The walk refuses exactly the listed
 * calls, and stops on a listed call with other fields, on an unlisted call that the game's rule refuses, and at the
 * end of a frame whose listed call was not reached. Built with HREFUSE_WIDE (the 64-bit build, and the test
 * heaprefusal_wide in every build), testSizeRule checks the size rule: a listed call matches on its
 * frame and ordinal when the port's size is at least the listed one; without it, it checks that the size must be
 * equal.
 */
#include "../src/replay/heaprefusal.h"

#include <stdio.h>
#include <string.h>

static int gFailures;
#define CHECK(c) ((c) ? (void)0 : (void)(fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c), gFailures++))

enum { FIXED = 48, FIRST = FIXED + 1, K_PADS = 2, K_STATE = 6, K_END = 255 };

static unsigned gRec[128], gN;
static unsigned gList[64], gListN;
static char gWhy[320];

static void rec(unsigned kind, unsigned thread, unsigned words, const unsigned *payload) {
    unsigned i;
    gRec[gN++] = kind | words << 8 | thread << 24;
    for (i = 0; i < words; i++) {
        gRec[gN++] = payload[i];
    }
}

/* zlib's CRC32, for the expected pads_crc. */
static unsigned crc(unsigned c, const unsigned *w, unsigned n) {
    const unsigned char *p = (const unsigned char *)w;
    unsigned i, k;
    c = ~c;
    for (i = 0; i < 4 * n; i++) {
        c ^= p[i];
        for (k = 0; k < 8; k++) {
            c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1)));
        }
    }
    return ~c;
}

/* Logic frames 0 to 3, each a PADS and a STATE record of the main thread, with a PADS record of thread 4 that
   pads_crc leaves out; failures heap_alloc failures; frames_run 14 and a recipe. Returns pads_crc. */
static unsigned makeRecording(unsigned failures) {
    unsigned f, pads = 0, other[5] = {7, 7, 7, 7, 7}, end[2] = {14, 0};
    memset(gRec, 0, sizeof(gRec));
    gN = FIRST;
    gRec[9] = 14;          /* frames_run */
    gRec[36] = failures;   /* heap_alloc_failures */
    for (f = 0; f < 8; f++) {
        gRec[38 + f] = 0x11111111u * (f + 1); /* recipe_sha256 */
    }
    for (f = 0; f < 4; f++) {
        unsigned p[5] = {0, 0, 0, 0, 0}, s[4] = {0, 0, 0, 0};
        p[0] = (f + 1) << 16;
        s[0] = f;
        rec(K_PADS, 3, 5, p);
        pads = crc(pads, gRec + gN - 6, 6);
        rec(K_STATE, 3, 4, s);
    }
    rec(K_PADS, 4, 5, other);
    rec(K_END, 0, 2, end);
    return pads;
}

static void makeList(unsigned pads, unsigned count, const unsigned (*rows)[6]) {
    unsigned i, k;
    gListN = 0;
    gList[gListN++] = HREFUSE_MAGIC;
    gList[gListN++] = HREFUSE_VERSION;
    gList[gListN++] = count;
    gList[gListN++] = 14;
    gList[gListN++] = pads;
    for (i = 0; i < 8; i++) {
        gList[gListN++] = 0x11111111u * (i + 1);
    }
    for (i = 0; i < count; i++) {
        for (k = 0; k < 6; k++) {
            gList[gListN++] = rows[i][k];
        }
    }
}

static const unsigned kRows[2][6] = {
    {1, 2, 0x240, 1 | 2 << 8, 0x10003C5C, 0x151D5DD0}, /* frame 1, call 2: size 0x240, tag 1, align 2 */
    {2, 0, 0x34, 1, 0x15167A9C, 0},                     /* frame 2, call 0: size 0x34, tag 1 */
};

static int check(void) {
    return hrefuse_check(gList, gListN, gRec, gN, FIRST, gWhy, sizeof(gWhy));
}

static void testCheck(void) {
    unsigned pads = makeRecording(2), i;
    unsigned rows[2][6];
    makeList(pads, 2, kRows);
    CHECK(check() == 0);
    /* the row count must be heap_alloc_failures, both ways */
    makeList(pads, 1, kRows);
    CHECK(check() == 1 && strstr(gWhy, "1 rows, and 2 heap allocations failed"));
    makeRecording(0);
    makeList(pads, 2, kRows);
    CHECK(check() == 1 && strstr(gWhy, "2 rows, and 0 heap allocations failed"));
    makeRecording(2);
    /* each binding word */
    for (i = 3; i < 13; i++) {
        makeList(pads, 2, kRows);
        gList[i] ^= 0x100;
        CHECK(check() == 1 && strstr(gWhy, "belongs to another recording"));
        CHECK(strstr(gWhy, i == 3 ? "frames_run" : i == 4 ? "pads_crc" : "recipe_sha256") != NULL);
    }
    /* other controller input: pads_crc */
    makeList(pads, 2, kRows);
    gRec[FIRST + 1] ^= 1;
    CHECK(check() == 1 && strstr(gWhy, "pads_crc"));
    gRec[FIRST + 1] ^= 1;
    CHECK(check() == 0);
    /* magic, version, size */
    gList[0] ^= 1;
    CHECK(check() == 1 && strstr(gWhy, "not a heap refusal list"));
    gList[0] ^= 1;
    gList[1] = 2;
    CHECK(check() == 1 && strstr(gWhy, "not a heap refusal list"));
    gList[1] = HREFUSE_VERSION;
    CHECK(hrefuse_check(gList, gListN - 1, gRec, gN, FIRST, gWhy, sizeof(gWhy)) == 1 && strstr(gWhy, "words for 2 rows"));
    CHECK(hrefuse_check(gList, gListN + 6, gRec, gN, FIRST, gWhy, sizeof(gWhy)) == 1 && strstr(gWhy, "words for 2 rows"));
    gList[2] = 0x80000000u;
    CHECK(check() == 1 && strstr(gWhy, "rows"));
    /* the rows: frame 0, a frame at or past the last STATE record, order, align and fromEnd */
    memcpy(rows, kRows, sizeof(rows));
    rows[0][0] = 0;
    makeList(pads, 2, (const unsigned (*)[6])rows);
    CHECK(check() == 1 && strstr(gWhy, "row 0 is in logic frame 0"));
    memcpy(rows, kRows, sizeof(rows));
    rows[1][0] = 4;
    makeList(pads, 2, (const unsigned (*)[6])rows);
    CHECK(check() == 1 && strstr(gWhy, "logic frame 4 of a recording with 4 STATE records"));
    memcpy(rows, kRows, sizeof(rows));
    rows[1][0] = 1;
    rows[1][1] = 2;
    makeList(pads, 2, (const unsigned (*)[6])rows);
    CHECK(check() == 1 && strstr(gWhy, "not after the row before it"));
    rows[1][1] = 1;
    makeList(pads, 2, (const unsigned (*)[6])rows);
    CHECK(check() == 1 && strstr(gWhy, "not after the row before it"));
    memcpy(rows, kRows, sizeof(rows));
    rows[1][3] = 1 | 5 << 8;
    makeList(pads, 2, (const unsigned (*)[6])rows);
    CHECK(check() == 1 && strstr(gWhy, "out of range"));
    rows[1][3] = 1 | 2 << 16;
    makeList(pads, 2, (const unsigned (*)[6])rows);
    CHECK(check() == 1 && strstr(gWhy, "out of range"));
}

static int call(HeapRefusals *h, unsigned frame, unsigned size, unsigned tag, unsigned align, int own) {
    return hrefuse_call(h, frame, size, tag, align, 0, own, gWhy, sizeof(gWhy));
}

static void testWalk(void) {
    HeapRefusals h;
    /* the listed calls are refused, whatever the game's rule says; the others go on */
    hrefuse_init(&h, &kRows[0][0], 2, 1);
    CHECK(call(&h, 1, 0x100, 1, 0, 0) == 0);
    CHECK(call(&h, 1, 0x100, 1, 0, 0) == 0);
    CHECK(call(&h, 1, 0x240, 1, 2, 0) == 1);
    CHECK(call(&h, 1, 0x100, 1, 0, 0) == 0);
    CHECK(hrefuse_endFrame(&h, 1, gWhy, sizeof(gWhy)) == 0);
    CHECK(call(&h, 2, 0x34, 1, 0, 1) == 1);
    CHECK(hrefuse_endFrame(&h, 2, gWhy, sizeof(gWhy)) == 0);
    CHECK(h.next == 2);
    /* the ordinal starts again in each frame */
    hrefuse_init(&h, &kRows[0][0], 2, 1);
    CHECK(call(&h, 0, 0x100, 1, 0, 0) == 0 && call(&h, 0, 0x100, 1, 0, 0) == 0 && call(&h, 0, 0x100, 1, 0, 0) == 0);
    CHECK(call(&h, 1, 0x100, 1, 0, 0) == 0 && call(&h, 1, 0x100, 1, 0, 0) == 0);
    CHECK(call(&h, 1, 0x240, 1, 2, 0) == 1);
    /* a listed call with other fields */
    hrefuse_init(&h, &kRows[0][0], 2, 1);
    call(&h, 1, 0x100, 1, 0, 0);
    call(&h, 1, 0x100, 1, 0, 0);
    CHECK(call(&h, 1, 0x200, 1, 2, 0) == -1 && strstr(gWhy, "listed refusal differs at frame 1 call 2"));
    hrefuse_init(&h, &kRows[0][0], 2, 1);
    call(&h, 1, 0x100, 1, 0, 0);
    call(&h, 1, 0x100, 1, 0, 0);
    CHECK(call(&h, 1, 0x240, 3, 2, 0) == -1 && strstr(gWhy, "listed refusal differs"));
    hrefuse_init(&h, &kRows[0][0], 2, 1);
    call(&h, 1, 0x100, 1, 0, 0);
    call(&h, 1, 0x100, 1, 0, 0);
    CHECK(hrefuse_call(&h, 1, 0x240, 1, 2, 1, 0, gWhy, sizeof(gWhy)) == -1 && strstr(gWhy, "listed refusal differs"));
    /* an unlisted call that the game's rule refuses: with a list it goes on and is counted, and the walk goes on */
    hrefuse_init(&h, &kRows[0][0], 2, 1);
    CHECK(h.overridden == 0);
    CHECK(call(&h, 1, 0x100, 1, 0, 1) == 0 && h.overridden == 1);
    CHECK(call(&h, 1, 0x100, 1, 0, 1) == 0 && h.overridden == 2);
    CHECK(call(&h, 1, 0x240, 1, 2, 1) == 1 && h.overridden == 2);
    CHECK(call(&h, 3, 0x100, 1, 0, 1) == -1 && strstr(gWhy, "not reached at frame 2 call 0"));
    /* a list with no rows still decides */
    hrefuse_init(&h, NULL, 0, 1);
    CHECK(call(&h, 5, 0x100, 1, 0, 1) == 0 && h.overridden == 1);
    /* without a list it stops the run */
    hrefuse_init(&h, NULL, 0, 0);
    CHECK(call(&h, 5, 0x100, 1, 0, 0) == 0);
    CHECK(call(&h, 5, 0x100, 1, 0, 1) == -1 && strstr(gWhy, "refusal not in the reference at frame 5 call 1"));
    CHECK(h.overridden == 0);
    /* a listed call that the frame did not reach */
    hrefuse_init(&h, &kRows[0][0], 2, 1);
    call(&h, 1, 0x100, 1, 0, 0);
    call(&h, 1, 0x100, 1, 0, 0);
    CHECK(hrefuse_endFrame(&h, 1, gWhy, sizeof(gWhy)) == 1 && strstr(gWhy, "not reached at frame 1 call 2"));
    hrefuse_init(&h, &kRows[0][0], 2, 1);
    CHECK(hrefuse_endFrame(&h, 0, gWhy, sizeof(gWhy)) == 0);
    CHECK(hrefuse_endFrame(&h, 1, gWhy, sizeof(gWhy)) == 1 && strstr(gWhy, "not reached at frame 1 call 2"));
    hrefuse_init(&h, &kRows[0][0], 2, 1);
    CHECK(call(&h, 2, 0x34, 1, 0, 0) == -1 && strstr(gWhy, "not reached at frame 1 call 2"));
}

/* The taken count and the kept unlisted calls that went on. */
static void testCounts(void) {
    HeapRefusals h;
    unsigned i;
    hrefuse_init(&h, &kRows[0][0], 2, 1);
    CHECK(h.taken == 0 && h.overridden == 0);
    CHECK(call(&h, 1, 0x100, 1, 0, 0) == 0);
    CHECK(call(&h, 1, 0x180, 1, 0, 1) == 0);
    CHECK(call(&h, 1, 0x240, 1, 2, 1) == 1 && h.taken == 1);
    CHECK(h.overridden == 1 && h.kept[0][0] == 1 && h.kept[0][1] == 1 && h.kept[0][2] == 0x180);
    for (i = 0; i < HREFUSE_KEPT + 3; i++) {
        CHECK(call(&h, 1, 0x200 + i, 1, 0, 1) == 0);
    }
    CHECK(h.overridden == HREFUSE_KEPT + 4);
    CHECK(h.kept[1][0] == 1 && h.kept[1][1] == 3 && h.kept[1][2] == 0x200);
    CHECK(h.kept[HREFUSE_KEPT - 1][1] == HREFUSE_KEPT + 1 && h.kept[HREFUSE_KEPT - 1][2] == 0x200 + HREFUSE_KEPT - 2);
    CHECK(call(&h, 2, 0x34, 1, 0, 0) == 1 && h.taken == 2);
    hrefuse_init(&h, &kRows[0][0], 2, 1);
    CHECK(h.taken == 0 && h.overridden == 0);
}

/* port_heapRefuses: free play keeps the game's rule; in replay a call off the main thread stops, and a call of the
   main thread is the walk. */
static void testDecide(void) {
    HeapRefusals h;
    hrefuse_init(&h, &kRows[0][0], 2, 1);
    gWhy[0] = 0;
    CHECK(hrefuse_decide(&h, 0, 5, 3, 1, 0x100, 1, 0, 0, 0, gWhy, sizeof(gWhy)) == 0);
    CHECK(hrefuse_decide(&h, 0, 5, 3, 1, 0x100, 1, 0, 0, 1, gWhy, sizeof(gWhy)) == 1);
    CHECK(hrefuse_decide(&h, 0, 3, 3, 1, 0x100, 1, 0, 0, 7, gWhy, sizeof(gWhy)) == 1);
    CHECK(h.ordinal == 0 && h.next == 0 && h.overridden == 0 && gWhy[0] == 0);
    CHECK(hrefuse_decide(&h, 1, 5, 3, 1, 0x100, 1, 0, 0, 0, gWhy, sizeof(gWhy)) == -1 &&
          strstr(gWhy, "a mode 1 heap_alloc call of thread 5 in frame 1 (size 0x100, tag 1)"));
    CHECK(h.ordinal == 0);
    CHECK(hrefuse_decide(&h, 1, 3, 3, 1, 0x100, 1, 0, 0, 0, gWhy, sizeof(gWhy)) == 0);
    CHECK(hrefuse_decide(&h, 1, 3, 3, 1, 0x100, 1, 0, 0, 1, gWhy, sizeof(gWhy)) == 0 && h.overridden == 1);
    CHECK(hrefuse_decide(&h, 1, 3, 3, 1, 0x240, 1, 2, 0, 0, gWhy, sizeof(gWhy)) == 1);
    CHECK(hrefuse_decide(&h, 1, 3, 3, 2, 0x30, 1, 0, 0, 0, gWhy, sizeof(gWhy)) == -1 &&
          strstr(gWhy, "listed refusal differs at frame 2 call 0"));
    hrefuse_init(&h, NULL, 0, 0);
    CHECK(hrefuse_decide(&h, 1, 3, 3, 4, 0x100, 1, 0, 0, 1, gWhy, sizeof(gWhy)) == -1 &&
          strstr(gWhy, "refusal not in the reference at frame 4 call 0"));
}

/* The size rule of a listed call. With HREFUSE_WIDE a call matches on its frame and ordinal
   when its size is at least the listed size, and the walk keeps both sizes; a smaller size, other fields and a call
   of another ordinal stop by name. Without it a larger size stops too. */
static void testSizeRule(void) {
    HeapRefusals h;
#ifdef HREFUSE_WIDE
    /* a match: equal and larger sizes are refused, and the walk keeps both sizes */
    hrefuse_init(&h, &kRows[0][0], 2, 1);
    CHECK(h.listedSize == 0 && h.portSize == 0);
    call(&h, 1, 0x100, 1, 0, 0);
    call(&h, 1, 0x100, 1, 0, 0);
    CHECK(call(&h, 1, 0x240, 1, 2, 0) == 1 && h.listedSize == 0x240 && h.portSize == 0x240);
    CHECK(call(&h, 2, 0x68, 1, 0, 0) == 1 && h.listedSize == 0x34 && h.portSize == 0x68);
    CHECK(hrefuse_endFrame(&h, 2, gWhy, sizeof(gWhy)) == 0 && h.next == 2 && h.taken == 2);
    /* a smaller size stops by name */
    hrefuse_init(&h, &kRows[0][0], 2, 1);
    call(&h, 1, 0x100, 1, 0, 0);
    call(&h, 1, 0x100, 1, 0, 0);
    CHECK(call(&h, 1, 0x23C, 1, 2, 0) == -1 &&
          strstr(gWhy, "listed refusal differs at frame 1 call 2: the reference refused size 0x240") &&
          strstr(gWhy, "the port asks for size 0x23C") && strstr(gWhy, "at least the reference's"));
    /* a larger size with another tag, align or fromEnd stops by name */
    hrefuse_init(&h, &kRows[0][0], 2, 1);
    call(&h, 1, 0x100, 1, 0, 0);
    call(&h, 1, 0x100, 1, 0, 0);
    CHECK(call(&h, 1, 0x300, 1, 3, 0) == -1 && strstr(gWhy, "listed refusal differs at frame 1 call 2"));
    hrefuse_init(&h, &kRows[0][0], 2, 1);
    call(&h, 1, 0x100, 1, 0, 0);
    call(&h, 1, 0x100, 1, 0, 0);
    CHECK(hrefuse_call(&h, 1, 0x300, 1, 2, 1, 0, gWhy, sizeof(gWhy)) == -1 && strstr(gWhy, "listed refusal differs"));
    /* a call of another ordinal: the listed call 2 is not met by call 1, and call 3 comes after it */
    hrefuse_init(&h, &kRows[0][0], 2, 1);
    call(&h, 1, 0x100, 1, 0, 0);
    CHECK(call(&h, 1, 0x240, 1, 2, 0) == 0 && h.next == 0);
    CHECK(hrefuse_endFrame(&h, 1, gWhy, sizeof(gWhy)) == 1 && strstr(gWhy, "not reached at frame 1 call 2"));
    hrefuse_init(&h, &kRows[0][0], 2, 1);
    call(&h, 1, 0x100, 1, 0, 0);
    call(&h, 1, 0x100, 1, 0, 0);
    h.ordinal = 3;
    CHECK(call(&h, 1, 0x240, 1, 2, 0) == -1 && strstr(gWhy, "listed refusal not reached at frame 1 call 2"));
#else
    /* the 32-bit rule: a larger size stops as any other difference */
    hrefuse_init(&h, &kRows[0][0], 2, 1);
    call(&h, 1, 0x100, 1, 0, 0);
    call(&h, 1, 0x100, 1, 0, 0);
    CHECK(call(&h, 1, 0x248, 1, 2, 0) == -1 && strstr(gWhy, "listed refusal differs at frame 1 call 2") &&
          strstr(gWhy, "at least") == NULL);
    hrefuse_init(&h, &kRows[0][0], 2, 1);
    CHECK(call(&h, 1, 0x100, 1, 0, 0) == 0 && call(&h, 1, 0x100, 1, 0, 0) == 0 && call(&h, 1, 0x240, 1, 2, 0) == 1);
#endif
}

/* port_heapExhausted: free play returns NULL as on the N64; a replay stops by name. */
static void testExhausted(void) {
    gWhy[0] = 0;
    CHECK(hrefuse_exhausted(0, 7, 0x100, 1, 2, 1, 2, gWhy, sizeof(gWhy)) == 0 && gWhy[0] == 0);
    CHECK(hrefuse_exhausted(1, 7, 0x100, 1, 2, 1, 2, gWhy, sizeof(gWhy)) == 1 &&
          strstr(gWhy, "heap: out of memory at frame 7: heap_alloc mode 2 found no free block for size 0x100 "
                       "(tag 1, align 2, fromEnd 1)"));
}

int main(void) {
    testCheck();
    testWalk();
    testCounts();
    testDecide();
    testSizeRule();
    testExhausted();
    if (gFailures != 0) {
        fprintf(stderr, "%d failures\n", gFailures);
        return 1;
    }
#ifdef HREFUSE_WIDE
    printf("heap refusal list (64-bit size rule): all checks passed\n");
#else
    printf("heap refusal list: all checks passed\n");
#endif
    return 0;
}
