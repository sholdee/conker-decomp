/*
 * The C versions of the hand-written routines of conker/src/game/Audio/Mp3Decoder/mp3huffman.s (ADR 0008): the MP3
 * decoder's bit reader and its Huffman decoders. The equivalence tool (port/tools/equiv, spec mp3huffman.py)
 * compares them with the originals.
 *
 * The routines:
 *
 * - mp3_getBits(buf, &bit, n) reads n bits of buf from bit position bit, as a big-endian bit string, and moves bit
 *   on by n. It loads the four bytes from buf + bit / 8 (`lwl`, `lwr`), shifts the word left by bit & 7, then right
 *   by (32 - n) & 31 (`srlv` takes the low five bits). So n = 0 gives the whole shifted word, not 0: the game's
 *   callers test n first (GET_BITS in mp3decoder.c). n above 25 reads bits that the word does not hold, as 0.
 * - mp3_getBitsReg is the same read for the routines of this file: the byte pointer in $a0, the bit position in $t0
 *   and n in $s1. It moves $a0 on by ((bit & 7) + n) / 8. The C passes the two as a cursor (getBitsReg).
 * - mp3_decodeHuffCode decodes one Huffman code. Inputs: the cursor ($a0, $t0), the table number ($a2), the lookup
 *   file (gMp3HuffLookup, in $s5) and the table's tree ($s0). It takes the next 8 bits of the stream. If the length
 *   table (lookup + 0x2200 + table * 256) gives a length that is not 0, the code is at most 8 bits: the value table
 *   (lookup + table * 256) gives x in its low nibble and y in its high nibble. Else it walks the tree from the root
 *   one bit at a time. A node is 4 bytes: the step to the child for a 0 bit and for a 1 bit, in nodes, then x and y
 *   as signed bytes. x = -1 marks an inner node. The root is never tested as a leaf. It returns x in $v0 and y in
 *   $t1.
 * - mp3_decodeBigValues decodes the pairs of the big-values region from `line` up to `end`: x, its linbits if
 *   linbits is not 0 and x is 15, the sign bit of x if x is not 0, then the same for y. It writes each pair as two
 *   s16 to *val and the two signs as two bytes to *sign, and returns the line after the last pair.
 * - mp3_decodeCount1 decodes the quadruples of the count1 region while the bit position is below `end` and `line`
 *   below 576: four values of one bit (bits 3 to 0 of the code), then one sign bit for each value that is not 0. It
 *   reads four sign bits and gives back the ones that it did not use.
 *
 * What the originals do that the C must keep:
 * - Every bit position is a 32-bit sum, and the position of a byte is the position shifted right without sign. The
 *   `add`, `addi` and `sub` instructions trap on an overflow on the N64; the C wraps (class `overflow`).
 * - A sign bit is read through `lb` and `srlv`, which gives the same bit as an unsigned byte.
 * - mp3_decodeCount1 first stores the four sign bits as one byte at sign[0], then stores the first sign over it.
 *   Only the second store is left in memory, so the C writes only that one.
 * - The tree walk of mp3_decodeHuffCode has no end of its own: a tree with no leaf on a path runs on. The game's
 *   trees come from the ROM (bank 0x17 file 6) and end in leaves.
 *
 * Register hazards: the internal entries take their inputs in registers that the caller sets just before ($a0, $t0,
 * $a2, $s0, $s5, $s1). No routine reads a register that its caller does not set. mp3_getBitsReg leaves $v0 and the
 * cursor; mp3_decodeBigValues keeps x in $s7 across it and takes it back. port/tools/hasmtrace/mp3probe.py measured
 * the reference attract run (docs/research/hasm-equiv.md, "mp3_getBits").
 */
#include "port/memory.h"
#include <ultra64.h>
#include "structs.h"
#include "conker/mp3.h"

extern void *gMp3HuffLookup; /* mp3player.c: bank 0x17 file 5, the value tables, then the length tables at 0x2200 */

/* The bit cursor of the internal entries: the byte pointer ($a0) and the bit position ($t0). */
typedef struct {
    const u8 *p;
    s32 bit;
} BitCursor;

static u32 be32(const u8 *p) {
    return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | (u32)p[3];
}

s32 mp3_getBits(void *buf, s32 *bitPos, s32 n) {
    s32 bit = *bitPos;
    const u8 *p = (const u8 *)buf + ((u32)bit >> 3);
    u32 w = be32(p) << ((u32)bit & 7);

    *bitPos = (s32)((u32)bit + (u32)n);
    return (s32)(w >> ((32u - (u32)n) & 31));
}

/* mp3_getBitsReg: n bits at the cursor. The byte pointer moves on by the whole bytes that the read passes. */
static u32 getBitsReg(BitCursor *c, s32 n) {
    u32 w = be32(c->p);

    c->p += (((u32)c->bit & 7) + (u32)n) >> 3;
    w <<= (u32)c->bit & 7;
    c->bit = (s32)((u32)c->bit + (u32)n);
    return w >> ((32u - (u32)n) & 31);
}

/* mp3_decodeHuffCode: returns x, and y through *y. */
static s32 decodeHuffCode(BitCursor *c, s32 table, const u8 *lookup, const u8 *tree, s32 *y) {
    u32 off = (u32)c->bit & 7;
    u32 cur = c->p[0];
    s32 idx = (s32)((u32)table << 8) + (s32)((((cur << 8) | c->p[1]) >> (8 - off)) & 0xFF);
    u32 len = lookup[0x2200 + idx];
    const u8 *node;
    u32 mask;
    s32 x;

    if (len != 0) {
        u32 v;
        c->bit = (s32)((u32)c->bit + len);
        c->p += (off + len) >> 3;
        v = lookup[idx];
        *y = (s32)(v >> 4);
        return (s32)(v & 0xF);
    }
    node = tree;
    mask = 0x80u >> off;
    do {
        node += (u32)((cur & mask) != 0 ? node[1] : node[0]) << 2;
        mask >>= 1;
        if (mask == 0) {
            mask = 0x80;
            c->p++;
            cur = c->p[0];
        }
        x = (s8)node[2];
        c->bit = (s32)((u32)c->bit + 1);
    } while (x == -1);
    *y = (s8)node[3];
    return x;
}

/* The sign bit of a value of mp3_decodeBigValues: one bit at the cursor. */
static u8 signBit(BitCursor *c) {
    u32 off = (u32)c->bit & 7;
    u32 b = ((u32)c->p[0] >> (7 - off)) & 1;

    c->p += (off + 1) >> 3;
    c->bit = (s32)((u32)c->bit + 1);
    return (u8)b;
}

s32 mp3_decodeBigValues(void *buf, s32 *bitPos, s32 table, s32 line, s32 linbits, s32 end, s16 **val, u8 **sign) {
    BitCursor c;
    const u8 *tree = (const u8 *)port_hostPtr((u32)gMp3HuffTreeRoots[table]);
    const u8 *lookup = gMp3HuffLookup;
    s16 *v = *val;
    u8 *s = *sign;

    c.bit = *bitPos;
    c.p = (const u8 *)buf + ((u32)c.bit >> 3);
    if ((s32)((u32)end - (u32)line) > 0) {
        do {
            s32 y;
            s32 x = decodeHuffCode(&c, table, lookup, tree, &y);

            if (linbits != 0 && x == 15) {
                x = (s32)(getBitsReg(&c, linbits) + 15);
            }
            s[0] = x == 0 ? 0 : signBit(&c);
            if (linbits != 0 && y == 15) {
                y = (s32)(getBitsReg(&c, linbits) + 15);
            }
            v[0] = (s16)x;
            v[1] = (s16)y;
            v += 2;
            s[1] = y == 0 ? 0 : signBit(&c);
            line = (s32)((u32)line + 2);
            s += 2;
        } while ((s32)((u32)end - (u32)line) > 0);
    }
    *bitPos = c.bit;
    *val = v;
    *sign = s;
    return line;
}

s32 mp3_decodeCount1(void *buf, s32 *bitPos, s32 table, s32 line, s32 end, s16 **val, u8 **sign) {
    BitCursor c;
    const u8 *tree = (const u8 *)port_hostPtr((u32)gMp3HuffTreeRoots[table]);
    const u8 *lookup = gMp3HuffLookup;
    s16 *v = *val;
    u8 *s = *sign;

    c.bit = *bitPos;
    c.p = (const u8 *)buf + ((u32)c.bit >> 3);
    if ((s32)((u32)end - (u32)c.bit) > 0 && (s32)((u32)line - 0x240) < 0) {
        do {
            s32 y;
            u32 q = (u32)decodeHuffCode(&c, table, lookup, tree, &y);
            u32 a = (q >> 3) & 1, b = (q >> 2) & 1, d = (q >> 1) & 1, e = q & 1;
            u32 signs, k = 3;

            v[0] = (s16)a;
            v[1] = (s16)b;
            v[2] = (s16)d;
            v[3] = (s16)e;
            signs = getBitsReg(&c, 4);
            if (a != 0) {
                a &= signs >> k;
                k--;
            }
            s[0] = (u8)a;
            if (b != 0) {
                b &= signs >> k;
                k--;
            }
            s[1] = (u8)b;
            if (d != 0) {
                d &= signs >> k;
                k--;
            }
            s[2] = (u8)d;
            if (e != 0) {
                e &= signs >> k;
                k--;
            }
            s[3] = (u8)e;
            k++;
            /* give back the sign bits that no value used */
            if ((s32)(((u32)c.bit & 7) - k) < 0) {
                c.p--;
            }
            c.bit = (s32)((u32)c.bit - k);
            v += 4;
            s += 4;
            line = (s32)((u32)line + 4);
        } while ((s32)((u32)line - 0x240) < 0 && (s32)((u32)end - (u32)c.bit) > 0);
    }
    *bitPos = c.bit;
    *val = v;
    *sign = s;
    return line;
}
