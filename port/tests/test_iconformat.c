/*
 * The icon format of text_parseFormat. The game's icon format is the literal "#", 2 bytes.
 * The parser skips two characters after '#', so it then reads the byte after the string. On the N64 that byte is
 * IDO's zero padding, and the line ends. The port edit gives the read that value.
 *
 * The test runs the game's textqueue.c, built with the game's flags (and the address sanitizer in Debug). It defines
 * the three symbols that text_parseFormat needs, and reads each node in the block that allocate_memory returns.
 */
#include <ultra64.h>
#include "structs.h"
#include "conker/heap.h"
#include "conker/libc.h"
#include "conker/save.h"
#include "conker/text.h"
#include <stdio.h>
#include <string.h>

#define NODES 8
#define NODE_SIZE 256

s8 gHumanCount = 1;

static u8 sNodes[NODES][NODE_SIZE];
static s32 sNodeSize;
static int sAllocations;

void *allocate_memory(s32 size, s32 tag, s32 align, s32 mode) {
    (void)tag, (void)align, (void)mode;
    if (size > NODE_SIZE || sAllocations == NODES) {
        return NULL;
    }
    sNodeSize = size;
    return sNodes[sAllocations++];
}

s32 func_151EFF94(u8 *buf, u8 *fmt, ...) {
    (void)fmt;
    buf[0] = 0;
    return 0;
}

static int contains(const u8 *node, u8 value) {
    return memchr(node, value, (size_t)sNodeSize) != NULL;
}

/* Parse `format` with the first argument word `icon`. Expect one node, with the icon and without `absent`. */
static int parseOne(const char *name, const u8 *format, u8 icon, u8 present, u8 absent) {
    s32 words[16] = { icon };
    int first = sAllocations;

    text_parseFormat((u8 *)format, words);
    if (sAllocations != first + 1) {
        fprintf(stderr, "test_iconformat: %s: %d nodes, expected 1\n", name, sAllocations - first);
        return 0;
    }
    if (!contains(sNodes[first], icon) || (present != 0 && !contains(sNodes[first], present)) ||
            contains(sNodes[first], absent)) {
        fprintf(stderr, "test_iconformat: %s: the node has the wrong icon or text\n", name);
        return 0;
    }
    return 1;
}

int main(void) {
    /* The game's form: a 2-byte object. Without the edit, Debug stops at the read past it. */
    static const char icon[] = "#";
    /* The same string with a byte after it that is not 0. Without the edit, the node gets the text "Z". */
    static const u8 followed[] = { '#', 0, 'Z', 0 };
    /* "#?" skips the character after '#', as on the N64. */
    static const u8 skipped[] = { '#', 'Q', 'A', 0 };

    if (!parseOne("\"#\"", (const u8 *)icon, 0x1A, 0, 'Z') ||
            !parseOne("\"#\" then 'Z'", followed, 0x2B, 0, 'Z') ||
            !parseOne("\"#QA\"", skipped, 0x3C, 'A', 'Q')) {
        return 1;
    }
    puts("test_iconformat: 3 icon formats, one node each");
    return 0;
}
