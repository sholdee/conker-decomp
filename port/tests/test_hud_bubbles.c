/*
 * The HUD air bubbles (game/Hud/PlayerOverlay/playeroverlay.c).
 *
 * hud_drawBubbles gives its local TexSprite (0x10 bytes) to sprite_loadDescFrame, which takes a SpriteParams (0x14
 * bytes on the N64) and writes `tex` at +0x10. sprite_drawScreen reads it back. On the N64 the word is the unused top
 * word of the frame. The port edit gives TexSprite room for `tex`.
 *
 * The test runs the game's playeroverlay.c, built with the game's flags (and the address sanitizer in Debug). Its
 * sprite_loadDescFrame and sprite_drawScreen do with the sprite what the game's do: write `tex`, then read it.
 * Without the edit, the address sanitizer stops the write (stack-buffer-overflow).
 *
 * hud_updateBubbles reads its local `spawn`, which its code writes only when the air counter is 90 or less or the
 * bubble duration is 0. On the N64 the read gets a stale stack word that was never 0 in the probed recording
 * (docs/questions.md, question 63). Without the port edit, GCC and Clang take `spawn` as 0, and no bubble spawns.
 */
#include <ultra64.h>
#include "structs.h"
#include "conker/collision.h"
#include "conker/game.h"
#include "conker/hud.h"
#include "conker/math.h"
#include "conker/sprite.h"
#include "conker/texture.h"
#include <stdio.h>
#include <string.h>

Actor movement_obj[26];
s32 gFrameTicks = 2;
TextureDesc D_800903D4;
TextureDesc gHudBubbleTexture;
static Texture sShared;
static unsigned sLoads, sDraws, sRandoms;

s32 texture_getAddress(s32 index, s32 *sizeOut, s32 lifetime, s32 countUse) {
    (void)index;
    (void)lifetime;
    (void)countUse;
    *sizeOut = 0;
    return 0;
}

Gfx *sprite_loadDescFrame(Gfx *gfx, TextureDesc *desc, s32 frame, SpriteParams *sprite, s32 tmem, s32 tile, s32 sfrac,
                          s32 cm, s32 assetArg) {
    (void)desc; (void)frame; (void)tmem; (void)tile; (void)sfrac; (void)cm; (void)assetArg;
    sprite->tex = &sShared;
    sLoads++;
    return gfx;
}

Gfx *sprite_drawScreen(Gfx *gfx, SpriteParams *sprite, f32 x, f32 y) {
    (void)x;
    (void)y;
    if (sprite->tex == &sShared) {
        sDraws++;
    }
    return gfx;
}

u32 math_random(void) {
    sRandoms++;
    return 0;
}

f32 math_sinBinAngle(u8 angle) {
    (void)angle;
    return 0.0f;
}

static int drawBubble(u8 state) {
    static Gfx gfx[16];

    memset(gHudBubbles, 0, sizeof(gHudBubbles));
    gHudBubbles[2].state = state;
    gHudBubbles[2].size = 0x400;
    sLoads = sDraws = 0;
    hud_drawBubbles(gfx);
    if (sLoads != 1 || sDraws != 1) {
        fprintf(stderr, "bubble state %u: %u loads, %u draws that read tex back, expected 1 and 1\n", state, sLoads,
                sDraws);
        return 0;
    }
    return 1;
}

/* Zeroes the stack below the caller, so that an unwritten local of the next call reads 0 in an unoptimized build.
   It is not instrumented, so that Clang's address sanitizer keeps the array on the real stack. */
static __attribute__((noinline, no_sanitize("address"))) void clearStack(void) {
    volatile u8 stack[4096];
    size_t i;

    for (i = 0; i < sizeof(stack); i++) {
        stack[i] = 0;
    }
}

static int updateBubbles(u16 air, u8 expectState, s16 expectTimer, unsigned expectRandoms) {
    memset(gHudBubbles, 0, sizeof(gHudBubbles));
    gHudBubbleCooldown = 0;
    movement_obj[0].inwater = 1;
    movement_obj[0].underwaterTime = air;
    sRandoms = 0;
    clearStack();
    hud_updateBubbles();
    if (gHudBubbles[0].state != expectState || gHudBubbles[0].timer != expectTimer || gHudBubbles[1].state != 0
        || sRandoms != expectRandoms) {
        fprintf(stderr, "air %u: bubble 0 state %u timer %d, bubble 1 state %u, %u random draws; "
                "expected %u, %d, 0, %u\n", air, gHudBubbles[0].state, gHudBubbles[0].timer, gHudBubbles[1].state, sRandoms, expectState,
                expectTimer, expectRandoms);
        return 0;
    }
    return 1;
}

int main(void) {
    /* Air 90: the code writes spawn = 0. Air 91: spawn is the unwritten local, and one bubble spawns with duration
       (6 - 91 / 240) * 9 = 54. Air 1440: the duration is 0, and the code writes spawn = 0. */
    if (!updateBubbles(90, 0, 0, 0) || !updateBubbles(91, 1, 54, 1) || !updateBubbles(1440, 0, 0, 0)) {
        return 1;
    }
    /* A rising bubble (states 1 and 2) and a popping one (state 3): both loops load and then draw. */
    if (!drawBubble(1) || !drawBubble(2) || !drawBubble(3)) {
        return 1;
    }
    puts("hud_bubbles: a bubble spawns at air 91, and tex reads back in both draw loops");
    return 0;
}
