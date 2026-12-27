/* sprite_spawnConverging never writes Sprite2DParams.cycleType, and sprite_drawSprite2D draws in two cycles when it is 2. The
   N64 reads 0 there at every call. A PC build reads what an earlier call left on the stack, which was 2 in the robot's red view at
   64 bits. So the test fills the stack with 2, calls the real routine, and looks at the four sprites. */
#include <stdio.h>
#include <string.h>
#include <ultra64.h>
#include "effects.h"
#include "conker/sprite.h"
#include "conker/texture.h"
#include "conker/view.h"

static Sprite2DParams gMade[4];
static int gCount;
static int gWrongOwner;

/* Stubs for the creator and the data that the routine reads. */
TextureDesc D_80091924;
s32 gLayoutViewWidths[6] = { 292, 292, 292, 292, 292, 292 };

Sprite2D *sprite_newSprite2D(Sprite2DParams *params, s32 owner) {
    if (gCount < 4) {
        gMade[gCount] = *params;
    }
    gCount++;
    gWrongOwner |= owner != 7;
    return NULL;
}

/* Leaves 2 in the stack memory that the next call uses. */
static __attribute__((noinline)) void fillStack(void) {
    volatile u8 bytes[4096];

    for (size_t i = 0; i < sizeof(bytes); i++) {
        bytes[i] = 2;
    }
}

static s32 pack(s32 x, s32 y) {
    return (s32)((u32)x << 16 | (y & 0xFFFF));
}

int main(void) {
    /* Target (100, 90): the view is 292 wide, so each sprite starts 192 away. */
    static const struct {
        f32 x, y;
        s16 frame;
        u8 flags;
    } expected[4] = { { 100, -102, 0, 0 }, { 100, 282, 0, 8 }, { -92, 90, 0x100, 4 }, { 292, 90, 0x100, 0 } };
    int failed = 0;

    fillStack();
    sprite_spawnConverging(100, 90, 15, 7);
    if (gCount != 4 || gWrongOwner) {
        fprintf(stderr, "%d sprites, wrong owner %d; expected 4, 0\n", gCount, gWrongOwner);
        return 1;
    }
    for (int i = 0; i < 4; i++) {
        const Sprite2DParams *made = &gMade[i];

        if (made->cycleType != 0) {
            fprintf(stderr, "sprite %d: cycle type %d, expected 0\n", i, made->cycleType);
            failed = 1;
        }
        /* The routine packs each point as x << 16 | y. */
        if (made->texture != &D_80091924 || made->x != expected[i].x || made->y != expected[i].y ||
            made->frame != expected[i].frame || made->flags != expected[i].flags || made->timer != 15 ||
            made->data.words[0] != pack(100, 90) || made->data.words[1] != 15 ||
            made->data.words[2] != pack((s32)expected[i].x, (s32)expected[i].y)) {
            fprintf(stderr, "sprite %d: (%g, %g) frame %d flags %d points %x %x, expected (%g, %g) frame %d flags %d\n", i, made->x,
                    made->y, made->frame, made->flags, (unsigned)made->data.words[0], (unsigned)made->data.words[2],
                    expected[i].x, expected[i].y, expected[i].frame, expected[i].flags);
            failed = 1;
        }
    }
    return failed;
}
