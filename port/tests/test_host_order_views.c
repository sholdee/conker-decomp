/*
 * Game types that view a host-order word through halves or bytes (port/docs/adr/0013, "Data in host byte
 * order"). The port keeps these words in host order, so each named part must read the same bits of the word as
 * on the N64: hi is the word's top half, lo its low half, and the low byte of CmdArg is bits 0-7. A search of
 * the source gave these types.
 */
#include <stdio.h>
#include <ultra64.h>
#include "structs.h"
#include "effects.h"
#include "conker/script.h"

static int failures;

static void check(const char *what, long got, long want) {
    if (got != want) {
        printf("FAIL %s: 0x%lX, want 0x%lX\n", what, got, want);
        failures++;
    }
}

int main(void) {
    WorldObject obj;
    CmdArg arg;
    Sprite2DData sprite;

    /* prop_updatePush writes the push value as word >> 16 and reads it as half.hi */
    obj.moveData.word = 0x00020001;
    check("moveData.half.hi", obj.moveData.half.hi, 2);
    check("moveData.half.lo", obj.moveData.half.lo, 1);
    obj.moveData.word = (s32)0xFFFE8003;
    check("moveData.uhalf.hi", obj.moveData.uhalf.hi, 0xFFFE);
    check("moveData.uhalf.lo", obj.moveData.uhalf.lo, 0x8003);
    obj.moveData.half.hi = 3;
    check("moveData.word after half.hi = 3", (u32)obj.moveData.word, 0x00038003);

    /* the script interpreter writes argument words; handlers read h.lo and b.lo */
    arg.w = 0x12345678;
    check("CmdArg.h.hi", arg.h.hi, 0x1234);
    check("CmdArg.h.lo", arg.h.lo, 0x5678);
    check("CmdArg.b.b0", arg.b.b0, 0x12);
    check("CmdArg.b.b1", arg.b.b1, 0x34);
    check("CmdArg.b.b2", arg.b.b2, 0x56);
    check("CmdArg.b.lo", arg.b.lo, 0x78);

    /* sprite_spawnConverging packs x << 16 | y; sprite_updateLinearMove reads the halves */
    sprite.words[0] = (100 << 16) | (-20 & 0xFFFF);
    sprite.words[1] = 30;
    sprite.words[2] = (-5 << 16) | (7 & 0xFFFF);
    check("Sprite2DData.move.endX", sprite.move.endX, 100);
    check("Sprite2DData.move.endY", sprite.move.endY, -20);
    check("Sprite2DData.move.duration", sprite.move.duration, 30);
    check("Sprite2DData.move.startX", sprite.move.startX, -5);
    check("Sprite2DData.move.startY", sprite.move.startY, 7);

    if (failures == 0) {
        printf("host_order_views: all parts read the N64's bits\n");
    }
    return failures != 0;
}
