/* The chapter resource table (bank 0x08, port/src/data/convert.c chapterResources) as tasktable.c reads it, built as the
   game build builds it. rom_loadPathTable returns the table after rom_relocateTable: 8-byte RomTableEntry words
   {offset, info}, each offset now a 32-bit address. Slot 0 is the name, and slots 1.. point at resource blocks. A
   block starts with its own fixup list (a score list and a dependency list). script_loadResourceTable rebases that
   list, and script_areResourceDepsLoaded reads the first dependency, the start score and the done bits.
   The original structs ResourceSlot and LoadedResource hold typed pointers. At 64 bits they become 16 and 32 bytes
   wide, and the game read slot i at byte 16 * i: its pointer was one entry's address with the size in the same
   entry in the upper half. The chapter select page faulted there. The 32-bit builds pass
   either way.
   The data here is made up: no ROM bytes. */
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "conker/rom.h"
#include "conker/script.h"

static int gFailures;
#define CHECK(c) ((c) ? (void)0 : (void)(fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c), gFailures++))

/* What tasktable.c needs from the rest of the game. */
ResourceDescriptor gTaskManifest[RESOURCE_COUNT];
u8 gTaskStates[TASK_COUNT];
static u8 gDoneBits[0x40];
u8 *gTaskDoneBits = gDoneBits;

/* Statics: the test program is linked without PIE (port/CMakeLists.txt), so each address fits in 32 bits, as the
   game's heap does. */
static _Alignas(16) u8 gTable[0x100];
static s32 gCategory = -1;
static s32 gFreed;

#define SLOTS 4 /* the name and 3 resources */
#define BLOCK(i) (0x20 + (i) * 0x20)

static void put32(u32 off, u32 v) {
    memcpy(gTable + off, &v, 4);
}

static void put16(u32 off, u32 v) {
    u16 h = (u16)v;
    memcpy(gTable + off, &h, 2);
}

static u32 get32(u32 off) {
    u32 v;
    memcpy(&v, gTable + off, 4);
    return v;
}

/* A resource block: two fixup pairs relative to the block, the start score, then the dependency ids. */
static void block(u32 i, s32 score, const u16 *deps, u32 n) {
    u32 b = BLOCK(i), k;
    put32(b + 0x0, 0x10);
    put32(b + 0x4, 2);
    put32(b + 0x8, 0x12);
    put32(b + 0xC, 0x80000000u | (n * 2)); /* the last pair; the size in bytes is twice the count */
    put16(b + 0x10, (u32)score);
    for (k = 0; k < n; k++) {
        put16(b + 0x12 + k * 2, deps[k]);
    }
}

void *rom_loadPathTable(u32 *size, s32 count, s32 *countOut, s32 depth, ...) {
    static const u16 deps1[] = {5, 9};
    static const u16 deps2[] = {40};
    static const u16 deps3[] = {200};
    va_list args;
    u32 base = (u32)(size_t)gTable, i;

    (void)size;
    va_start(args, depth);
    CHECK(depth == 3);
    CHECK(va_arg(args, s32) == 8);
    CHECK(va_arg(args, s32) == 0);
    gCategory = va_arg(args, s32);
    va_end(args);
    CHECK(count == 0);
    memset(gTable, 0, sizeof(gTable));
    memcpy(gTable + 0x80, "name", 5);
    block(0, 100, deps1, 2);
    block(1, -3, deps2, 1);
    block(2, 7, deps3, 1);
    /* the table as rom_relocateTable leaves it: each offset rebased onto the table, each info masked to its size */
    put32(0, base + 0x80);
    put32(4, 5);
    for (i = 1; i < SLOTS; i++) {
        put32(i * 8, base + BLOCK(i - 1));
        put32(i * 8 + 4, 0x1A);
    }
    *countOut = SLOTS;
    return gTable;
}

void heap_free(void *ptr) {
    CHECK(ptr == gTable);
    gFreed++;
}

static void onFault(int sig) {
    static const char text[] = "script_loadResourceTable or script_areResourceDepsLoaded faulted (a slot read at its "
                               "64-bit struct offset)\n";
    ssize_t written = write(2, text, sizeof(text) - 1);

    (void)sig;
    (void)written;
    _exit(1);
}

int main(void) {
    u32 base = (u32)(size_t)gTable, i;
    s32 count = -1, first, score;

    signal(SIGSEGV, onFault);
    signal(SIGBUS, onFault);
    gDoneBits[5 >> 3] |= 1 << (5 & 7);
    gDoneBits[9 >> 3] |= 1 << (9 & 7);
    gDoneBits[40 >> 3] |= 1 << (40 & 7);

    CHECK(script_loadResourceTable(3, &count) == 1);
    CHECK(gCategory == 3);
    CHECK(count == SLOTS - 1);
    /* slot 0's info becomes the resource count; the slots keep their 8-byte stride */
    CHECK(get32(0) == base + 0x80);
    CHECK(get32(4) == SLOTS - 1);
    for (i = 1; i < SLOTS; i++) {
        u32 b = BLOCK(i - 1);
        CHECK(get32(i * 8) == base + b);
        CHECK(get32(i * 8 + 4) == 0x1A);
        /* the block's fixups: rebased onto the block once, flags masked, the dependency size halved to a count */
        CHECK(get32(b + 0x0) == base + b + 0x10);
        CHECK(get32(b + 0x4) == 2);
        CHECK(get32(b + 0x8) == base + b + 0x12);
        CHECK(get32(b + 0xC) == (i == 1 ? 2u : 1u));
    }

    first = score = -1;
    CHECK(script_areResourceDepsLoaded(3, 0, &first, &score) == 1);
    CHECK(first == 5);
    CHECK(score == 100);
    first = score = -1;
    CHECK(script_areResourceDepsLoaded(3, 1, &first, &score) == 1);
    CHECK(first == 40);
    CHECK(score == -3);
    first = score = -1;
    CHECK(script_areResourceDepsLoaded(3, 2, &first, NULL) == 0); /* dependency 200 is not done */
    CHECK(first == 200);
    CHECK(script_areResourceDepsLoaded(3, 2, NULL, &score) == 0);
    CHECK(score == 7);

    script_freeResourceTable();
    CHECK(gFreed == 1);
    /* with no table, the front end's fallback (debug 0xBD) */
    first = score = -1;
    CHECK(script_areResourceDepsLoaded(3, 0, &first, &score) == 0);
    CHECK(first == 0xBF);
    CHECK(score == 0);

    if (gFailures != 0) {
        fprintf(stderr, "%d failures\n", gFailures);
        return 1;
    }
    printf("resource_table: ok (%u-bit)\n", (unsigned)(sizeof(void *) * 8));
    return 0;
}
