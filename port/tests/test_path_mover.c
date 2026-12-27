/*
 * effect_updatePathMover (game/Effects/DebrisSplash/debrissplash.c) reads its path from WorldObject.touch as six
 * halves: from x, y, z, then to x, y, z, in the order of the N64's bytes. The three touch words hold them as
 * a << 16 | b (a script can write them as words, OBJECT_CMD_SET_TOUCH_INT), and the port keeps the words in host
 * order (ADR 0013, "Data in host byte order"). The port edit reads each half from its word. Without it, a little-endian host swaps the halves of each
 * word and puts the object somewhere else.
 */
#include <stdio.h>
#include <string.h>
#include <ultra64.h>
#include "structs.h"
#include "conker/effect.h"

s32 gFrameTicks;

static int failures;

static void check(const char *what, long got, long want) {
    if (got != want) {
        printf("FAIL %s: %ld, want %ld\n", what, got, want);
        failures++;
    }
}

static s32 pack(s32 hi, s32 lo) {
    return (s32)(((u32)hi << 16) | ((u32)lo & 0xFFFF));
}

int main(void) {
    WorldObject obj;

    memset(&obj, 0, sizeof(obj));
    /* from (-300, 25, -1200), to (-450, 26, -1800): six distinct halves, four of them negative */
    obj.touch.i.a = pack(-300, 25);
    obj.touch.i.b = pack(-1200, -450);
    obj.touch.i.c = pack(26, -1800);
    gFrameTicks = 1;

    /* progress 0 and speed 0: the object stands at `from` */
    obj.moveData.word = 0;
    effect_updatePathMover(&obj);
    check("x at progress 0", obj.x, -300);
    check("y at progress 0", obj.y, 25);
    check("z at progress 0", obj.z, -1200);

    /* progress 1.0 (16384, 2.14 fixed point, in the low half of the word) and speed 0 (the high half): the object
       stands at `to` */
    obj.moveData.word = 16384;
    effect_updatePathMover(&obj);
    check("x at progress 1", obj.x, -450);
    check("y at progress 1", obj.y, 26);
    check("z at progress 1", obj.z, -1800);

    if (failures == 0) {
        printf("path_mover: the path halves read the N64's bits\n");
    }
    return failures != 0;
}
