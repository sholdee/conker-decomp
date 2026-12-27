/*
 * The C versions of func_150183D0 and its private entry zone_buildCodeTree
 * (conker/src/game/Zone/CodeTree/codetree.s, ADR 0008). Bank 0x05 gives a
 * Huffman code table and a stream of coded rows (docs/formats/leveldata.md).
 * Each tree record has a symbol or -1 and two signed byte offsets.
 */
#include <stdint.h>
#include <ultra64.h>
#include "conker/heap.h"
#include "conker/zone.h"

typedef struct {
    s16 symbol;
    s16 child[2];
} CodeNode;

extern u8 *D_800BE5D4, *gBitmapCodeTree; /* propboxquery.c */

static void zone_buildCodeTree(const u32 *cells) {
    u8 *base = allocate_memory((s32)cells[0], 1, 0, 0);
    CodeNode *root = (CodeNode *)base;
    CodeNode *next = root + 1;

    gBitmapCodeTree = base;
    *root = (CodeNode){.symbol = -1};
    cells++;
    for (s32 symbol = 0; symbol < 256; symbol++) {
        u32 code = cells[2 * symbol];
        u32 length = cells[2 * symbol + 1];
        u32 remaining = length;
        CodeNode *node = root;

        while (remaining != 0) {
            u32 bit = (code >> (--remaining & 31)) & 1;
            if (node->symbol == -1) {
                if (node->child[bit] != 0) {
                    node = (CodeNode *)(base + node->child[bit]);
                    continue;
                }
            } else {
                /* A leaf stands in for its unused suffix. Split it one bit at a time until the codes differ. */
                u32 oldCode = cells[2 * (u16)node->symbol];
                u32 oldLength = cells[2 * (u16)node->symbol + 1];
                u32 oldBit = (oldCode >> ((oldLength - (length - remaining)) & 31)) & 1;
                CodeNode *old = next++;
                *old = *node;
                *node = (CodeNode){.symbol = -1};
                node->child[oldBit] = (s16)((u8 *)old - base);
                if (bit == oldBit) {
                    node = old;
                    continue;
                }
            }
            node->child[bit] = (s16)((u8 *)next - base);
            *next++ = (CodeNode){.symbol = (s16)symbol};
            break;
        }
    }
}

void func_150183D0(s32 stride, s32 height, u8 *bitmap, s32 *cells) {
    s32 row = 0, offset = -1, bit = 0;
    u32 byte = 0;
    u16 *rows;

    zone_buildCodeTree((const u32 *)cells);
    D_800BE5D0 = (s32)(uintptr_t)bitmap;
    rows = allocate_memory((s32)((u32)height << 2), 1, 0, 0);
    D_800BE5D4 = (u8 *)rows;
    do {
        s32 n = 0;
        *rows++ = (u16)offset;
        *rows++ = (u16)bit;
        do {
            const CodeNode *node = (const CodeNode *)gBitmapCodeTree;
            while (node->symbol < 0) {
                if (bit-- == 0) {
                    byte = bitmap[++offset];
                    bit = 7;
                }
                node = (const CodeNode *)(gBitmapCodeTree + node->child[(byte >> bit) & 1]);
            }
        } while (++n != stride);
    } while (++row != height);
}
