/*
 * The C version of the hand-written colourfb_toGreyscale (conker/src/game/Effects/Greyscale/greyscale.s; ADR 0008).
 * The .s file holds this one routine and its two masks, and the routine calls nothing. The equivalence tool
 * (port/tools/equiv, spec greyscale.py) compares it with the original.
 */

#include <ultra64.h>
#include "conker/actor.h"
#include <stdint.h>

/* gGreyscaleGreenMask and gGreyscaleKeepMask of greyscale.s: the green bits (6 to 10) of each RGBA 5551 pixel of a
   64-bit word, and the green bits with the coverage bit (0). */
static const u64 greenMask = 0x07C007C007C007C0ull;
static const u64 keepMask = 0x07C107C107C107C1ull;

/* One 64-bit word: each pixel keeps its green and its coverage bit, and gets its green as red and as blue. */
static u64 grey(u64 pixels) {
    u64 green = pixels & greenMask;
    return (green >> 5) | ((pixels & keepMask) | (green << 5));
}

/*
 * colourfb_toGreyscale: makes each 16-bit pixel from start up to end grey, 16 bytes (two 64-bit words) at a time.
 * smokeemitter.c calls it with a framebuffer of 292 x 216 pixels (0x1ECC0 bytes).
 *
 * As the original:
 * - It is a do-while loop: it changes the first 16 bytes even if start is at or past end. Then it goes on while the
 *   next 16 bytes start below end, so the last step can pass end by up to 15 bytes.
 * - The test is slt, a signed compare of the two sign-extended addresses. The C compares them as signed 32-bit
 *   values. In the port, the game's RAM and the host data are at 0x80000000 and above (ADR 0012). Both addresses then
 *   have the same top bit, and a signed and an unsigned compare give the same order.
 * - The original also makes the uncached alias of start (start | 0xA0000000) in $t0 and adds 16 to it in each step,
 *   but it never uses it. The C leaves it out.
 *
 * The port keeps each pixel as a host 16-bit value at its N64 address (port/src/picture/picture.c). So a host 64-bit word
 * holds the same four pixels as the original's ld, in another order. Both masks are the same in each 16-bit lane,
 * and no shift moves a bit out of its lane (green goes from bits 6 to 10 to bits 1 to 5 and 11 to 15). So each
 * pixel gets the same value on either byte order.
 */
void colourfb_toGreyscale(void *start, void *end) {
    u64 *pixels = start;

    do {
        pixels[0] = grey(pixels[0]);
        pixels[1] = grey(pixels[1]);
        pixels += 2;
    } while ((s32)(u32)(uintptr_t)pixels < (s32)(u32)(uintptr_t)end);
}
