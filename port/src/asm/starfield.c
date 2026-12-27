/*
 * The C version of the hand-written effect_drawStarField (conker/src/game/Effects/StarField/starfield.s; ADR 0008).
 * The .s file holds this one routine, and the routine calls nothing. The equivalence tool (port/tools/equiv, spec
 * starfield.py) compares it with the original.
 */

#include <ultra64.h>
#include "structs.h"
#include "conker/effect.h"
#include "conker/env.h"
#include "conker/view.h"
#include "shared.h"
#include <stdint.h>

/* One star of gSkyData, as env_initStars (game/Env/Sky/sky.c) writes it: the high halves of three floats on a
   sphere of radius 256, a colour index and a brightness. The game's C writes the halves, so they are in host
   order. */
typedef struct {
    u16 x, y, z;
    u8 colourIndex;
    u8 brightness;
} StarFieldStar;

/* The routine always walks 8000 stars (0x1F40 * 8 bytes), the NUM_STARS of sky.c. */
#define STAR_COUNT 8000

/* A float from its high half: mtc1 of the halfword shifted left by 16. A union keeps the bits out of the x87
   stack, which would quiet a signaling NaN (hasm-equiv.md, finding 6). */
#define HALF_FLOAT(h) (((union { u32 w; f32 f; }){ .w = (u32)(h) << 16 }).f)

/* G_SETPRIMCOLOR with the colour's RGB and the alpha a: the original ORs the alpha, which mfc1 sign-extends to 64
   bits, into the 64-bit command. */
static u64 primColour(u64 colour, s32 a) {
    return colour | (u64)(s64)a;
}

static void put(Gfx *gfx, u64 command) {
    gfx->words.w0 = (u32)(command >> 32);
    gfx->words.w1 = (u32)command;
}

/*
 * effect_drawStarField: projects each star through viewMtx into the current view and draws each one in front and
 * on screen as four 1x1 fill rectangles, at the four pixels around its point. The brightness splits over the four
 * pixels by the point's fractions (a bilinear weight), and each rectangle has its own primitive colour. The
 * caller has set the fill pipeline and a combiner that takes the primitive colour and alpha.
 *
 * The original writes the commands through the uncached alias of gfx (gfx | 0x20000000) and clears the bit from the
 * pointer it returns. The port has no alias, so it writes and returns the same addresses without it.
 */
Gfx *effect_drawStarField(Gfx *gfx, MtxF viewMtx) {
    /* The colours of the colour indices 0, 1 and 2, and of any other index, under the G_SETPRIMCOLOR opcode. */
    static const u64 colours[4] = { 0xFA000000FFCDCD00ull, 0xFA000000CDD3FF00ull, 0xFA000000DAFBDC00ull,
                                    0xFA000000FFFFFF00ull };
    /* What the original adds to a 64-bit G_FILLRECT command (daddu) to move one pixel in x and one in y. */
    const u64 stepX = 0x0000400000004000ull, stepY = 0x0000000400000004ull;
    StarFieldStar *star = gSkyData;
    StarFieldStar *end = star + STAR_COUNT;
    RenderView *view = &gViews[gCurrentView];
    f32 scaleX = view->halfWidth, scaleY = view->halfHeight;
    f32 width = view->width, height = view->height;
    /* The original adds these once, before the loop, whether or not a star is drawn. */
    f32 centreX = view->left + scaleX;
    f32 centreY = view->top + scaleY;
    keepFloat(centreX);
    keepFloat(centreY);

    /* A G_NOOP, so that each star's eight commands start on a 16-byte boundary. Each star adds 64 bytes. So the
       same test after the loop, in the original, never writes. */
    if ((u32)(uintptr_t)gfx & 8) {
        put(gfx++, 0);
    }
    do {
        f32 x = HALF_FLOAT(star->x), y = HALF_FLOAT(star->y), z = HALF_FLOAT(star->z);
        f32 depth = viewMtx[0][3] * x + viewMtx[1][3] * y + viewMtx[2][3] * z;
        f32 inv, sx, sy, fracX, fracY, restX, restY, weight;
        s32 ix, iy;
        u32 lo, hi;
        u64 colour, rect;

        if (depth <= 203.0f) {
            continue;
        }
        sx = (viewMtx[0][0] * x + viewMtx[1][0] * y + viewMtx[2][0] * z) * scaleX;
        inv = 1.0f / depth;
        sx = sx * inv + centreX;
        /* The original makes the second test in the delay slot of the first branch, so it always makes both. The `|`
           asks for both too, and Clang makes both. GCC turns it into two branches, so a point below 0 makes only the
           first. The result is the same for every input. Only the flags of a NaN bound differ (hasm-equiv.md). */
        if ((sx < 0.0f) | (sx >= width)) {
            continue;
        }
        sy = (viewMtx[0][1] * x + viewMtx[1][1] * y + viewMtx[2][1] * z) * scaleY * inv;
        sy = centreY - sy;
        if ((sy < 0.0f) | (sy >= height)) {
            continue;
        }
        ix = truncws(sx);
        iy = truncws(sy);
        fracX = sx - (f32)ix;
        fracY = sy - (f32)iy;
        restX = 1.0f - fracX;
        restY = 1.0f - fracY;
        switch (star->colourIndex) {
        case 0: colour = colours[0]; break;
        case 1: colour = colours[1]; break;
        case 2: colour = colours[2]; break;
        default: colour = colours[3]; break;
        }

        /* G_FILLRECT (ix, iy) to (ix + 1, iy + 1). The original builds the low word with 32-bit adds, which sign-
           extend, and ORs it into the 64-bit command. */
        hi = 0xF6000000u + ((u32)(ix + 1) << 14) + ((u32)(iy + 1) << 2);
        lo = ((u32)ix << 14) + ((u32)iy << 2);
        rect = ((u64)hi << 32) | (u64)(s64)(s32)lo;

        weight = (f32)(s32)star->brightness * restY;
        put(gfx++, primColour(colour, cvtws(weight * restX)));
        put(gfx++, rect);
        put(gfx++, primColour(colour, cvtws(weight * fracX)));
        rect += stepX;
        put(gfx++, rect);
        weight = (f32)(s32)star->brightness * fracY;
        put(gfx++, primColour(colour, cvtws(weight * fracX)));
        rect += stepY;
        put(gfx++, rect);
        put(gfx++, primColour(colour, cvtws(weight * restX)));
        rect -= stepX;
        put(gfx++, rect);
    } while (++star != end);
    return gfx;
}
