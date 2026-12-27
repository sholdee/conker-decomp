/* Texture rectangles: sprites, particles and the shadow blobs. They draw in
   one cycle, except one two-cycle pair (hud_drawBubbles, below).

   Each accepted pair of othermode and combiner words is measured on the
   reference RDP. The first five came with the US attract comparison. The
   others are in the rectangle table (port/tests/rect_table.tsv). The mode
   fields that this file reads are decoded below, but only a listed pair
   draws: another pair stops as "sprite blend or combiner". */
#include "picture_sprite.h"
#include <string.h>

typedef struct {
    u32 modeHigh, modeLow, combineHigh, combineLow;
    int integerEdges; /* 1: measured only with whole-pixel edges */
} Pair;

static const Pair accepted[] = {
    {0x002cff, 0x005011c4, 0xffffff, 0xfffff3f9, 0}, /* black, alpha TEXEL0, coverage times alpha */
    {0x002caf, 0x005049dc, 0x129a25, 0xff37ffff, 0}, /* TEXEL0 * ENVIRONMENT, antialiased, primitive depth */
    {0x002caf, 0x00504344, 0x129a25, 0xff37ffff, 0}, /* the same, opaque depth with the coverage save */
    {0x002caf, 0x00504340, 0x129a25, 0xff37ffff, 0}, /* the same, no depth (Barn to Cog Land, the cases barnenv-*) */
    {0x002caf, 0x00504354, 0x343268, 0x5566ff7f, 0}, /* (PRIMITIVE - ENVIRONMENT) * TEXEL0_ALPHA + ENVIRONMENT */
    {0x002caf, 0x005041cc, 0x119623, 0xff2fffff, 0}, /* TEXEL0 * PRIMITIVE, wrap coverage */
    /* The rectangle table. */
    {0x002caf, 0x005049dc, 0xff97ff, 0xff2cfe7f, 0}, /* TEXEL0, alpha TEXEL0 * PRIMITIVE (Cog Land sparks) */
    {0x002caf, 0x00504244, 0x119623, 0xff2fffff, 1}, /* TEXEL0 * PRIMITIVE, full coverage, no depth test */
    {0x002c0f, 0x00504844, 0x30b261, 0xff67ffff, 1}, /* PRIMITIVE * TEXEL0, pattern dither, clamp coverage */
    {0x002caf, 0x00504354, 0xff9bff, 0xff34fe7f, 0}, /* TEXEL0, alpha TEXEL0 * ENVIRONMENT, coverage save */
    {0x002caf, 0x00504354, 0x30b261, 0x5566ff7f, 1}, /* (PRIMITIVE - ENVIRONMENT) * TEXEL0 + ENVIRONMENT */
    {0x002caf, 0x00504354, 0x129a25, 0xff37ffff, 0}, /* TEXEL0 * ENVIRONMENT, coverage save */
    {0x002caf, 0x0050435c, 0x129a25, 0xff37ffff, 0}, /* the same, antialiased */
    /* Text: PRIMITIVE, alpha PRIMITIVE * TEXEL0, with fractional edges (Windy task 16,318 and on, the cases
       textfrac-*). */
    {0x002c0f, 0x00504244, 0xffb3ff, 0xff65feff, 0},
    {0x002c3f, 0x00504844, 0xffb3ff, 0xff65feff, 1}, /* the same, no dither, clamp coverage */
    /* TEXEL0, point sampled, no dither, the blender passes IN: the copy of
       screen_blurImage from a LOADTILE strip (Windy, Barn Boys). */
    {0x000cff, 0x0f0a4000, 0xffffff, 0xfffcf279, 1},
    /* TEXEL0 * PRIMITIVE, point sampled, magic-square and pattern dither, the blender passes IN with clamp
       coverage, no depth test: the strip of Windy to Barn Boys task 48,155 and on, drawn back in red (the cases
       strip257-*). */
    {0x000c0f, 0x0f0a4004, 0x119623, 0xff2fffff, 1},
    /* The othermode of the sparks with the magic square and pattern dither:
       (PRIMITIVE - ENVIRONMENT) * TEXEL0 + ENVIRONMENT (the lens flare). */
    {0x002c0f, 0x005049dc, 0x30b261, 0x5566ff7f, 1},
    /* TEXEL0 * PRIMITIVE, translucent depth compare and update with the
       primitive depth, clamp coverage without antialiasing (Windy). */
    {0x002caf, 0x00504874, 0x119623, 0xff2fffff, 1},
    /* TEXEL0 * PRIMITIVE, alpha PRIMITIVE, point sampled, no dither, the
       alpha blend with the coverage save: screen_drawImage puts the blurred
       strip back (Windy). */
    {0x000cff, 0x00504340, 0x11fe23, 0xfffff7fb, 1},
    /* The lens flare of 002caf 00504354 / 30b261 5566ff7f with the TLUT
       bit: a CI4 texture with an RGBA16 palette (Barn to Cog Land). */
    {0x00acaf, 0x00504354, 0x30b261, 0x5566ff7f, 1},
    /* TEXEL0 for colour and alpha, the alpha blend with clamp coverage, noise
       dither, bilinear: an RGBA32 tile in Cog Land task 5,292. Measured with
       fractional edges too (decalsprite-f*). */
    {0x002caf, 0x00504840, 0xffffff, 0xfffcf279, 0},
    /* Two cycles: TEXEL0, alpha PRIMITIVE * TEXEL1, then COMBINED; the
       blender passes IN, then the alpha blend (Cog Land hud_drawBubbles). */
    {0x102c0f, 0x0c184244, 0xffb5ff, 0xfffcfe38, 1},
    /* The othermode of the lens flare 30b261 with alpha TEXEL0 * ENVIRONMENT:
       (PRIMITIVE - ENVIRONMENT) * TEXEL0 + ENVIRONMENT, an I8 tile with
       fractional edges (Barn to Cog Land task 10,874, the cases lerpenv-*). */
    {0x002caf, 0x00504354, 0x309a61, 0x5536ff7f, 0},
    /* The text combiner (PRIMITIVE, alpha PRIMITIVE * TEXEL0) with magic
       square and pattern dither and the coverage save: an I8 64 x 64 tile
       (Barn to Cog Land task 14,773, the cases savetext-*). */
    {0x002c0f, 0x00504344, 0xffb3ff, 0xff65feff, 1},
    /* TEXEL0, alpha PRIMITIVE * TEXEL0, no dither, clamp coverage: an RGBA32 tile at 256.0 with fractional
       edges (Windy task 14,361 and on, the cases alphatex-*). */
    {0x002c3f, 0x00504844, 0xffb3ff, 0xff64fe7f, 0},
    /* TEXEL0 * ENVIRONMENT, antialiased, wrap coverage, colour on coverage, no depth: an RGBA32 tile with
       fractional edges and flips (Cog Land task 17,933 and on, the cases envsprite-*). */
    {0x002caf, 0x005041c8, 0x129a25, 0xff37ffff, 0},
    /* (TEXEL0 - PRIMITIVE) * ENVIRONMENT + PRIMITIVE, alpha TEXEL0 * PRIMITIVE, in the othermode of envsave: an
       RGBA32 tile with fractional edges and negative steps (Windy task 24,356, the cases lerp32-*). */
    {0x002caf, 0x00504354, 0x129625, 0x332dfeff, 0},
    /* TEXEL0, alpha PRIMITIVE * TEXEL0, magic square and pattern dither, the coverage save, depth compare with the
       primitive depth: the RGBA32 tile at 256.0, whole-pixel edges (Windy task 29,577 and on, the cases
       savealpha-*). */
    {0x002c0f, 0x00504354, 0xffb3ff, 0xff64fe7f, 1},
    /* The same combiner in G_RM_AA_ZB_TEX_EDGE with the primitive depth: the coverage blend without FORCE_BL,
       antialiased opaque depth with image read, clamp coverage, coverage times alpha, alpha from coverage. The
       game's RGBA16 32 x 32 tile at 256.0, whole-pixel edges (Windy to Barn Boys task 8,010 and on, the cases
       texedge-*). */
    {0x002c0f, 0x0055307c, 0xffb3ff, 0xff64fe7f, 1},
    /* The combiner of envsave (TEXEL0, alpha TEXEL0 * ENVIRONMENT) with noise dither,
       antialiased with wrap coverage and colour on coverage, no depth: an IA16 64 x 32 tile with fractional edges
       (Windy to Barn Boys task 3,179 and on, the cases aatex16-*). */
    {0x002caf, 0x005041c8, 0xff9bff, 0xff34fe7f, 0},
    /* The same combiner in the coverage save with depth compare and the pixel depth source: the RGBA32 16 x 64
       tile with fractional edges (Windy to Barn Boys task 3,135 and on, the cases savetex32-*). The rectangle
       compares depth 0 (below). */
    {0x002caf, 0x00504350, 0xff9bff, 0xff34fe7f, 0},
    /* Three more pairs of the same tasks, in the othermode of noise dither, the alpha blend with full coverage
       and no depth. TEXEL0 for colour and alpha: the game's RGBA32 32 x 32 tile, 71.5 pixels wide with a
       half-pixel edge, flipped in T or cut at the top of the screen (the cases fulltex32-*). ENVIRONMENT for colour
       and alpha: flat bars and marks (fullenv-*). TEXEL0 * ENVIRONMENT for colour and alpha: I4 and I8 tiles in
       four flips, and wrap tiles with S or T started before the tile (envtex-*). */
    {0x002caf, 0x00504240, 0xffffff, 0xfffcf279, 0},
    {0x002caf, 0x00504240, 0xffffff, 0xfffefb7d, 0},
    {0x002caf, 0x00504240, 0x129a25, 0xff37ffff, 0},
    /* TEXEL0 and alpha TEXEL0 (the pair of fulltex32 and decalsprite) in the othermode of the lens sprites: noise
       dither, coverage save, depth compare with the primitive depth. The RGBA32 32 x 32 clamped tile with every edge
       fraction, the four flips and equal steps of 0.22 to 3.1 texels (hoverboard task 74,690 and on, the cases
       hbsave32-*). */
    {0x002caf, 0x00504354, 0xffffff, 0xfffcf279, 0},
    /* Two cycles: (PRIMITIVE - ENVIRONMENT) * TEXEL0 + ENVIRONMENT, alpha PRIMITIVE * TEXEL1, then COMBINED, with
       noise dither, full coverage and a translucent depth compare with the primitive depth: RGBA16 16 x 16 and I4
       16 x 16 from one LOADBLOCK, whole-pixel squares (Barn to Cog Land task 19,831 and on, the cases ripple-*). The
       cases measure whole-pixel edges only, so a fractional edge stops. */
    {0x102caf, 0x0c184a54, 0x30b5ff, 0x5ffefe38, 1},
    /* ENVIRONMENT, alpha TEXEL0 * ENVIRONMENT, in the othermode of the sparks with a translucent depth compare
       with the primitive depth: the IA16 16 x 16 clamp tile, squares with fractional edges in four flips (Windy to
       Barn Boys task 49,398 and on, the cases envalpha-*). */
    {0x002caf, 0x005049dc, 0xff9bff, 0xff36ff7f, 0},
    /* (PRIMITIVE - ENVIRONMENT) * TEXEL0_ALPHA + ENVIRONMENT, alpha PRIMITIVE * TEXEL0 (the combiner of the accepted
       00504354 pair above) in the othermode of the sparks: antialiased, wrap coverage, colour on coverage, a
       translucent depth compare with the primitive depth, noise dither. The IA8 32 x 32 clamp tile under squares of
       1.75 pixels and more with every edge fraction, the four flips from 0 or 31.0 (segment 12 task 1,452 and on,
       segment 11 task 132,314 and on, and segment 13 task 45,308 and on, the cases aalerp12-*). */
    {0x002caf, 0x005049dc, 0x343268, 0x5566ff7f, 0},
    /* TEXEL0, alpha ENVIRONMENT, in the coverage blend without FORCE_BL with alpha from coverage and no coverage
       times alpha, an opaque depth compare and update with the primitive depth, clamp coverage: the RGBA16 64 x 32
       tile flipped in S (Windy to Barn Boys task 60,735 and on, the cases cvgsel-*). */
    {0x002caf, 0x0055207c, 0xffffff, 0xfffcfa7d, 0},
    /* NOISE * PRIMITIVE, alpha PRIMITIVE, in the othermode of TEXEL0 * PRIMITIVE with wrap coverage above: the
       combiner's noise takes the three bits of the alpha dither draw of each pixel (Windy to Barn Boys task
       48,157 and on, the cases noisecomb-*). */
    {0x002caf, 0x005041cc, 0x71fee3, 0xfffff7fb, 1},
    /* Two cycles: TEXEL0 * TEXEL1 for colour and alpha, then COMBINED * PRIMITIVE, in the blender of the two-cycle
       pair above with the coverage bits of the noise pair: an I4 64 x 64 mask and a one-row I4 ramp (Windy to
       Barn Boys task 48,178 and on, the cases twocomb-*). */
    {0x102caf, 0x0c1841cc, 0x111403, 0xff0fffff, 0},
    /* ENVIRONMENT, alpha ENVIRONMENT * TEXEL0, magic-square RGB dither and no alpha dither, the alpha blend with full
       coverage and no depth: the I8 32 x 32 clamp tile, 32 x 32 pixels with whole-pixel edges, environment
       ff8020 with alpha 0x00 to 0x7f (Windy to Barn Boys task 76,944 and on, the cases envi8-*). */
    {0x002c3f, 0x00504244, 0xffd3ff, 0xffa6ff7f, 1},
    /* The pair of envsprite-* with Bayer RGB dither and pattern alpha dither: the RGBA32 16 x 16 clamp tile with
       fractional edges and flips, environment ffffff with alpha 0x0f to 0xa4 (hoverboard task 23,450 and 49 later
       tasks, the cases hoverbayer-*). */
    {0x002c4f, 0x005041c8, 0x129a25, 0xff37ffff, 0},
    /* TEXEL0 * ENVIRONMENT, magic-square RGB dither and no alpha dither, the alpha blend with full coverage, image
       read, the primitive depth source without a depth test: the IA8 32 x 32 clamp tile over 41 x 41 pixels with
       whole-pixel edges, environment ffffff80 (hoverboard tasks 65,210 to 69,549, the cases hovermagic-*). */
    {0x002c3f, 0x00504244, 0x129a25, 0xff37ffff, 1},
    /* ENVIRONMENT for colour and alpha, no texel, in the same othermode: squares of 2 x 2 pixels with fractional
       edges at all 16 phases, environment 2055ffff or ff3737ff (hoverboard tasks 65,211 to 69,028, the cases
       hoverspot-*). */
    {0x002c3f, 0x00504244, 0x62fec5, 0xfffffbfd, 0},
    /* ENVIRONMENT, alpha TEXEL0 * ENVIRONMENT (the combiner of envalpha-*) in the othermode of hbsave32-*: noise
       dither, coverage save, depth compare with the primitive depth. The I8 64 x 64 clamped tile under near squares
       of 3 to 13 pixels with every edge fraction, the four flips and equal steps of 4.9 to 20.2 texels (two differ
       by 1/1024). Surveyed in the prefix of segment 11 only, task 4,144 and on (the cases envsave8-*). */
    {0x002caf, 0x00504354, 0xff9bff, 0xff36ff7f, 0},
    /* White ((0 - 0) * 0 + 1, below), alpha TEXEL0 * ENVIRONMENT, in the othermode of decalsprite-* (noise dither,
       bilinear, the alpha blend with clamp coverage, no depth test): the RGBA32 16 x 16 and 32 x 32 clamped tiles
       under near squares of 2 to 6 pixels (407 of the 630 exactly square) with fractional edges, both flipped from
       15.0 or 31.0, environment 000000 with alpha 0x50 to 0xc8 (segment 11 task 130,465 and on, the cases
       white1d-*). */
    {0x002caf, 0x00504840, 0xff9bff, 0xff377fbf, 0},
    /* ENVIRONMENT for colour and alpha (the combiner of fullenv-*) in the same othermode: lines of 2 pixels and less
       from y 0 to 223.0, past the bottom scissor, some cut by the left scissor or wholly left of it, environment
       ffffff with alpha 0x28 to 0x6e (segment 11 task 130,465 and on, the cases envline-*). */
    {0x002caf, 0x00504840, 0xffffff, 0xfffefb7d, 0},
    /* TEXEL0, alpha TEXEL0 * ENVIRONMENT (the combiner of aatex16-*) in the same othermode: the end arena's row of
       eight 32 x 32 rectangles over the RGBA32 32 x 32 clamped tile, x at the four quarter-pixel phases, y whole, S
       and T 0 with steps of 0.99 texel, environment 000000 with alpha 0xff, 0x32, 0x4b, 0x7d or 0xc8 (segment 14 tasks
       23,624 to 23,767, the cases arenatex-*). */
    {0x002caf, 0x00504840, 0xff9bff, 0xff34fe7f, 0},
    /* TEXEL0 for colour and alpha (G_CC_DECALRGBA, set by the multiplayer HUD's private list) in the othermode of
       hud_loadIconSheet: a CI4 64 x 64 clamped tile with an RGBA16 palette (the TLUT bit), magic-square RGB dither
       and no alpha dither, the alpha blend with full coverage and image read, the primitive depth source without a
       depth test. Rectangles of 15 x 4 and 22 x 9 to 22 x 12 pixels with whole-pixel edges and steps of 1.0 (the first
       of two played multiplayer recordings, task 1,419 and on, the cases hudci-*). */
    {0x00ac3f, 0x00504244, 0xffffff, 0xfffcf279, 1},
    /* TEXEL0 * ENVIRONMENT for colour and alpha in the othermode of the row above without the TLUT and with point
       sampling: the RGBA32 32 x 32 clamped tile (masks 5, the game's load and tile words) under rectangles of 16 x 15,
       32 x 16 and 16 x 16 pixels with whole-pixel edges, S and T 0.0 or 16.0, steps of 1.0, environment ffffff with
       alpha 0x20 to 0xff (the first multiplayer recording, tasks 8,167 to 8,241, the cases hudpt-*). */
    {0x000c3f, 0x00504244, 0x12d225, 0xffa7ffff, 1},
    /* TEXEL0 * ENVIRONMENT, alpha TEXEL0, in the othermode of the row above: the same RGBA32 32 x 32 clamped tile under
       rectangles of 16 x 16 pixels with whole-pixel edges, S 16.0 and T 16.0 or 0.0, steps of 1.0, environment
       ffffffff (the second multiplayer recording, matches 1 and 2, tasks 3,820 to 11,676, the cases hudtex-*). */
    {0x000c3f, 0x00504244, 0x12fe25, 0xfffff3f9, 1},
    /* TEXEL0 * ENVIRONMENT for colour and alpha in the othermode of hovermagic-* (bilinear, magic-square RGB dither,
       no alpha dither, the alpha blend with FORCE_BL, full coverage, no depth test): the overlay of screen_drawOverlay,
       an IA8 64 x 64 wrapped tile (masks 6, the game's load and tile words) under the whole screen with whole-pixel
       edges, S from 0.0 to 63.75 in quarters with T 32.0 and steps of 1.0 (green, environment alpha 2 to 128), and
       the same S with T 0.0 and steps of 0.5 (red, half that alpha). Only over an IA tile: the HUD draws I8 and
       RGBA rectangles in the same pair on the HUD path of picture.c (tileFormats below; the second multiplayer
       recording, from picture task 15,540, the cases overlay-*). */
    {0x002c3f, 0x00504244, 0x12d225, 0xffa7ffff, 1},
    /* Five pairs of the split-screen HUD (the second multiplayer recording and a scripted two-player race), each with
       magic-square RGB dither, the primitive depth source without a depth test, clamped tiles and whole-pixel edges.
       TEXEL0 * ENVIRONMENT with alpha TEXEL0 (the combiner of hudtex-*) with the bilinear filter: the money signs of
       the Heist, 7 x 7 pixels over the RGBA32 tile of hudpt-* (the recording, tasks 22,143 to 28,075, hudmoney-*). */
    {0x002c3f, 0x00504244, 0x12fe25, 0xfffff3f9, 1},
    /* The same with the TLUT bit: an icon of 12 x 11 pixels over the CI4 tile of
       hudci-* (the recording, tasks 15,035 to 27,888, the cases hudmarker-*). */
    {0x00ac3f, 0x00504244, 0x12fe25, 0xfffff3f9, 1},
    /* TEXEL0 for colour and alpha over the RGBA32 tile: a small digit of the race HUD,
       5 x 7 pixels (the recording, tasks 41,238 to 44,175, the cases huddigit-*). */
    {0x002c3f, 0x00504244, 0xffffff, 0xfffcf279, 1},
    /* TEXEL0 * ENVIRONMENT for colour and alpha with the pattern alpha dither over the RGBA32 tile: the buttons of the
       race results, 32 x 32 pixels, environment alpha 0x03 to 0xff (the race, tasks 3,407 to 4,599, the cases
       hudbutton-*). */
    {0x002c0f, 0x00504244, 0x12d225, 0xffa7ffff, 1},
    /* TEXEL0, the blender passes IN with clamp coverage: the skull of a finished racer, 4 x 4 to 32 x 32 pixels over
       the whole RGBA32 32 x 32 tile (a clamp and mask 0), steps of 8.0 to 1.0
       texels (the recording, 113 tasks from 42,868, the cases hudskull-*). */
    {0x002c3f, 0x0f0a4004, 0xffffff, 0xfffcf279, 1},
};

/* The rows of accepted[] that are measured over one tile format only: a texture rectangle of the pair over a tile of
   another format stops as "sprite tile format", and picture.c keeps it on its own path. */
static const struct {
    u32 modeHigh, modeLow, combineHigh, combineLow;
    unsigned format; /* G_IM_FMT_* */
} tileFormats[] = {
    {0x002c3f, 0x00504244, 0x12d225, 0xffa7ffff, G_IM_FMT_IA}, /* the overlay (the cases overlay-*) */
};

/* The pairs of fill rectangles (G_FILLRECT outside the fill cycle), measured apart from the texture rectangles. */
static const Pair fillAccepted[] = {
    /* PRIMITIVE * PRIMITIVE_ALPHA, alpha 0, in one cycle with magic-square and pattern dither, the blender passes IN
       with clamp coverage, no depth: the star field of segment 11 (effect_drawStarField, task 128,753 and on), 1 x 1
       rectangles with whole-pixel edges, four primitive colours, primitive alpha 0 to 252 (the cases starfill-*). */
    {0x002c0f, 0x0f0a4004, 0x357e6a, 0xffffffff, 1},
    /* PRIMITIVE for colour and alpha, in one cycle with magic-square and pattern dither, the alpha blend with
       FORCE_BL, coverage save with image read, no depth: the screen flash of the windmill (flare_drawScreenFlash,
       level 6), the whole view with whole-pixel edges, primitive ffffff with alpha 0x0a to 0x1e (the cases
       flashfill-*). */
    {0x002c0f, 0x00504344, 0xffffff, 0xfffdf6fb, 1},
    /* PRIMITIVE for colour and alpha, in one cycle with magic-square RGB dither and no alpha dither, the blender passes
       IN with clamp coverage, no depth: the red bar of the tank war, 1 to 28 x 4 pixels with whole-pixel edges,
       primitive ff0000ff (the second multiplayer recording, tasks 14,118 to 14,616, the cases hudbar-*). */
    {0x002c3f, 0x0f0a4004, 0xffffff, 0xfffdf6fb, 1},
};

static int find(const Pair *pairs, unsigned count, const PortRaster *r) {
    for (unsigned i = 0; i < count; i++) {
        if (r->modeHigh == pairs[i].modeHigh && r->modeLow == pairs[i].modeLow &&
            r->combineHigh == pairs[i].combineHigh && r->combineLow == pairs[i].combineLow) return (int)i + 1;
    }
    return 0;
}

int port_spriteAccepts(const PortRaster *r) {
    return find(accepted, sizeof accepted / sizeof accepted[0], r);
}

int port_spriteTileAccepts(const PortRaster *r, const PortTexture *texture, unsigned tile) {
    if (!port_spriteAccepts(r)) return 0;
    for (unsigned i = 0; i < sizeof tileFormats / sizeof tileFormats[0]; i++) {
        if (r->modeHigh == tileFormats[i].modeHigh && r->modeLow == tileFormats[i].modeLow &&
            r->combineHigh == tileFormats[i].combineHigh && r->combineLow == tileFormats[i].combineLow)
            return texture->tiles[tile & 7].format == tileFormats[i].format;
    }
    return 1;
}

/* The selectors of one combiner cycle, as gbi.h encodes G_CCMUX and G_ACMUX. */
typedef struct {
    unsigned a, b, c, d;
} Term;

typedef struct {
    Term rgb, alpha;
} Cycle;

static Cycle cycle(u32 high, u32 low, int second) {
    Cycle c;
    if (second) {
        c.rgb = (Term){(high >> 5) & 15, (low >> 24) & 15, high & 31, (low >> 6) & 7};
        c.alpha = (Term){(low >> 21) & 7, (low >> 3) & 7, (low >> 18) & 7, low & 7};
    } else {
        c.rgb = (Term){(high >> 20) & 15, (low >> 28) & 15, (high >> 15) & 31, (low >> 15) & 7};
        c.alpha = (Term){(high >> 12) & 7, (low >> 12) & 7, (high >> 9) & 7, (low >> 9) & 7};
    }
    return c;
}

enum Slot { SLOT_A, SLOT_B, SLOT_C, SLOT_D };

/* The combiner's noise input of the current pixel (G_CCMUX_NOISE in the A slot of RGB): three random bits above
   six bits of 0x20, the form of parallel-rdp/shaders/noise.h line 41. The combiner reads A as nine bits around
   0x80 (parallel-rdp/shaders/combiner.h lines 28 to 31 and 40), so 0x1a0 and 0x1e0 are -96 and -32. The bits are
   the port's own measured rule (the cases noisecomb-* of rect_table.tsv): the reference's noise word moves two
   steps for each clocked pixel, as with noise dither alone, and the three bits are those of the alpha dither
   draw (port_rasterDither). */
static int combinerNoise;

/* The first cycle's output for a second cycle that reads COMBINED (two-cycle sprites, below): RGBA, one byte each.
   combinedValid is 1 while the second cycle is evaluated. */
static u32 combinedColor;
static int combinedValid;

static int expandA(int value) {
    value = (value - 0x80) & 0x1ff;
    return (value >= 0x100 ? value - 0x200 : value) + 0x80;
}

/* An operand of channel 0 to 2 (RGB) or 3 (alpha). -1 names a selector that
   this file does not read. */
static int operand(unsigned selector, enum Slot slot, unsigned channel, u32 texel, u32 texel1, const PortRaster *r) {
    unsigned shift = 24 - 8 * channel;
    if (selector == 0 && combinedValid && !(channel == 3 && slot == SLOT_C)) return (int)((combinedColor >> shift) & 255);
    if (channel < 3) {
        if (slot == SLOT_A && selector == 7) return expandA(combinerNoise);
        /* G_CCMUX_1 in the A slot is 1.0, 0x100 on the combiner's scale, so (1 - 0) * C gives C exactly: the form of
           parallel-rdp/shaders/combiner.h line 115, measured by the cases hoverspot-* (ENVIRONMENT as (1 - 0) *
           ENVIRONMENT + 0), in one cycle only. G_CCMUX_1 in the D slot is 0x100 too (combiner.h line 197; D is added
           after the shift, lines 44 to 46), but only the form (0 - 0) * 0 + 1 is measured (the cases white1d-*, in
           one cycle): white, where 0x100 and 0xff give the same pixel after the clamp. So readable() reads D = 1 only
           where (A - B) * C is zero by its selectors. 1.0 in the alpha slots, D = 1 beside another product, and 1.0
           in either cycle of a two-cycle mode, are not measured and still stop: the second cycle here, the first in
           readable() (checkOneReads of test_rect_table.c). */
        if ((slot == SLOT_A || slot == SLOT_D) && selector == 6 && !combinedValid) return 256;
        if ((slot <= SLOT_B && selector == 15) || (slot == SLOT_C && selector == 31) ||
            (slot == SLOT_D && selector == 7)) return 0;
        switch (selector) {
        case 1: return (int)((texel >> shift) & 255);
        case 2: return (int)((texel1 >> shift) & 255);
        case 3: return (int)((r->primitive >> shift) & 255);
        case 5: return (int)((r->environment >> shift) & 255);
        }
        if (slot != SLOT_C) return -1;
        switch (selector) {
        case 8: return (int)(texel & 255);
        case 9: return (int)(texel1 & 255);
        case 10: return (int)(r->primitive & 255);
        case 12: return (int)(r->environment & 255);
        }
        return -1;
    }
    switch (selector) {
    case 1: return (int)(texel & 255);
    case 2: return (int)(texel1 & 255);
    case 3: return (int)(r->primitive & 255);
    case 5: return (int)(r->environment & 255);
    case 7: return 0;
    }
    return -1;
}

/* TEXEL1 reads the next tile only in two-cycle mode: a one-cycle term that names it is not readable. */
static int term(const Term *t, unsigned channel, u32 texel, u32 texel1, const PortRaster *r) {
    int a = operand(t->a, SLOT_A, channel, texel, texel1, r), b = operand(t->b, SLOT_B, channel, texel, texel1, r);
    int c = operand(t->c, SLOT_C, channel, texel, texel1, r), d = operand(t->d, SLOT_D, channel, texel, texel1, r);
    int value = ((a - b) * c + 256 * d + 128) >> 8;
    return value < 0 ? 0 : value > 255 ? 255 : value;
}

static int readsTexel1(const Term *t, unsigned channel) {
    return t->a == 2 || t->b == 2 || t->c == 2 || t->d == 2 || (channel < 3 && t->c == 9);
}

static int readable(const Term *t, unsigned channel, int twoCycle) {
    static const u32 texel = 0, rgba = 0;
    PortRaster none = {.primitive = rgba, .environment = rgba};
    if (!twoCycle && readsTexel1(t, channel)) return 0;
    /* 1.0 in the RGB A or D slot is measured in one cycle only (operand() above). In the first cycle of two cycles,
       0x100 and 0xff can give other pixels, because term() clamps COMBINED before a general second cycle reads it,
       so the first cycle stops here. In the second cycle (combinedValid), operand() refuses selector 6 itself. */
    int firstOfTwo = twoCycle && !combinedValid;
    if (channel < 3 && t->a == 6 && firstOfTwo) return 0;
    if (channel < 3 && t->d == 6 && (firstOfTwo || !((t->a == 15 && t->b == 15) || t->c == 31))) return 0;
    return ((channel < 3 && t->a == 7) || operand(t->a, SLOT_A, channel, texel, texel, &none) >= 0) &&
           operand(t->b, SLOT_B, channel, texel, texel, &none) >= 0 &&
           operand(t->c, SLOT_C, channel, texel, texel, &none) >= 0 &&
           operand(t->d, SLOT_D, channel, texel, texel, &none) >= 0;
}

/* TEXEL0, TEXEL1 or their alphas in a term. */
static int readsTexel(const Term *t, unsigned channel) {
    if (t->a == 1 || t->a == 2 || t->b == 1 || t->b == 2 || t->c == 1 || t->c == 2 || t->d == 1 || t->d == 2)
        return 1;
    return channel < 3 && (t->c == 8 || t->c == 9);
}

/* TEXEL0, TEXEL1, their alphas or NOISE in a term. */
static int readsTexelOrNoise(const Term *t, unsigned channel) {
    return readsTexel(t, channel) || (channel < 3 && t->a == 7);
}

/* A second cycle that reads COMBINED, PRIMITIVE, ENVIRONMENT and the constants. TEXEL0, TEXEL1, their alphas and
   NOISE mean other inputs in the second cycle, and no measured second cycle reads them, so they stop. Alpha C
   selector 0 is the LOD fraction, which this file does not read. */
static int readableSecond(const Cycle *c) {
    if (readsTexelOrNoise(&c->rgb, 0) || readsTexelOrNoise(&c->alpha, 3)) return 0;
    combinedValid = 1;
    int readableBoth = readable(&c->rgb, 0, 1) && readable(&c->alpha, 3, 1);
    combinedValid = 0;
    return readableBoth;
}

/* The second cycle of a two-cycle mode that passes COMBINED for colour and alpha. */
static int passesCombined(const Cycle *c) {
    return c->rgb.a == 15 && c->rgb.b == 15 && c->rgb.c == 31 && c->rgb.d == 0 &&
           c->alpha.a == 7 && c->alpha.b == 7 && c->alpha.c == 7 && c->alpha.d == 0;
}

static const u8 magic[4][4] = {
    {0, 6, 1, 7}, {4, 2, 5, 3}, {3, 5, 2, 4}, {7, 1, 6, 0}
};

/* The Bayer cells of RGB dither 1 (G_CD_BAYER), by pixel row and column (y & 3, x & 3), fitted from the
   reference's pixels of the cases hoverbayer-* of rect_table.tsv: each cell's threshold is the one value of 0 to 7
   that gives every pixel of the cell that some value changes its reference colour.
   The same fit gives the pattern alpha dither under Bayer RGB dither these cells too, not
   the magic square. A hold-out gives the same cells: the 27 game-form cases alone, the other
   51 alone, and the 23 sweep, opaque and phase cases alone each allow one RGB value and one
   alpha value a cell. The values come from the reference pixels, and the cited source agrees:
   they equal the second matrix of parallel-rdp/shaders/dither.h (the array at lines 26 to 28),
   and the pattern follows the RGB matrix there too (lines 44 to 45 and 61 to 62). */
static const u8 bayer[4][4] = {
    {0, 4, 1, 5}, {4, 0, 5, 1}, {3, 7, 2, 6}, {7, 3, 6, 2}
};

static unsigned coverage(int x, int y, int x0, int y0, int x1, int y1) {
    unsigned count = 0;
    for (int iy = 0; iy < 4; iy++) {
        if (4*y+iy < y0 || 4*y+iy >= y1) continue;
        for (int ix = iy&1; ix < 4; ix += 2) count += 4*x+ix >= x0 && 4*x+ix < x1;
    }
    return count;
}

int port_spriteCombinerReadable(const PortRaster *r) {
    Cycle combiner = cycle(r->combineHigh, r->combineLow, 0), second = cycle(r->combineHigh, r->combineLow, 1);
    unsigned cycleType = (r->modeHigh >> 20) & 3;
    int twoCycle = cycleType == 1, general = twoCycle && !passesCombined(&second);
    return cycleType <= 1 &&
           !(twoCycle ? (general && !readableSecond(&second)) || (r->modeLow >> 16) != 0x0c18 :
                        memcmp(&combiner, &second, sizeof combiner) != 0) &&
           readable(&combiner.rgb, 0, twoCycle) && readable(&combiner.alpha, 3, twoCycle);
}

int port_spriteFillAccepts(const PortRaster *r) {
    return find(fillAccepted, sizeof fillAccepted / sizeof fillAccepted[0], r);
}

int port_spriteFillPair(unsigned index, PortRaster *r) {
    if (index >= sizeof fillAccepted / sizeof fillAccepted[0]) return 0;
    r->modeHigh = fillAccepted[index].modeHigh;
    r->modeLow = fillAccepted[index].modeLow;
    r->combineHigh = fillAccepted[index].combineHigh;
    r->combineLow = fillAccepted[index].combineLow;
    return 1;
}

#ifdef PORT_NEED_ONLY
/* need_only.h: the depth and the coverage of spriteDraw without the color. extraSteps: the noise steps after the pixels
   of a row, or -1 without noise. */
static void needSprite(PortRaster *r, unsigned z, int x0, int y0, int x1, int y1, int left, int top, int right,
                       int bottom, int extraSteps, int blendMemory) {
    unsigned destination=(r->modeLow>>8)&3, antialias=r->modeLow&8;
    int compareZ=(r->modeLow&16)!=0, updateZ=(r->modeLow&32)!=0;
    int opaque=(r->modeLow&0xc00)==0 && (r->modeLow&0x40);
    if (extraSteps>=0) port_rasterNoiseSkip(r->noise,(u64)(bottom-top)*(u64)(2*(right-left)+extraSteps));
    if (!updateZ && (destination==3 || (destination==0 && antialias))) {
        for (int y=top; y<bottom; y++) for (int x=left; x<right; x++) r->need[y*(int)r->stride+x] |= PORT_NEED_DRAWN;
        return;
    }
    for (int y=top; y<bottom; y++) {
        for (int x=left; x<right; x++) {
            unsigned samples=coverage(x,y,x0,y0,x1,y1);
            if (!samples || (!antialias && (4*x<x0 || 4*y<y0))) continue;
            unsigned index=y*r->stride+x;
            unsigned oldCvg=((r->color[index]&1)<<2)|(r->coverage[index]&3);
            unsigned newCvg=destination==1 ? (samples+oldCvg)&7 : destination==2 ? 7 : destination==0 && !antialias ?
                            (oldCvg+samples>7 ? 7 : oldCvg+samples) : oldCvg;
            u8 mark=PORT_NEED_DRAWN | (blendMemory || ((r->modeLow&0x80) && oldCvg+samples<8) ? 0 : PORT_NEED_COVERED);
            if (!updateZ && newCvg==oldCvg) {
                r->need[index] |= compareZ ? PORT_NEED_DRAWN : mark;
                continue;
            }
            unsigned packedZ=r->depth ? r->depth[index] : 0xfffc, oldZ=port_rasterExpandZ(packedZ);
            unsigned exponent=(packedZ&3)*4+(r->depthDelta ? r->depthDelta[index]&3 : 0);
            int partial=opaque && oldCvg+samples<8;
            if (compareZ && oldZ!=0x3ffff && (partial ? z>oldZ+port_rasterDepthTolerance(packedZ,exponent,0) : z>=oldZ))
                continue;
            r->need[index] |= mark;
            r->coverage[index]=newCvg&3;
            r->color[index]=(u16)((r->color[index]&~1u)|(newCvg>>2));
            if (updateZ) {
                r->depth[index]=(u16)port_rasterCompressZ((int)z);
                if (r->depthDelta) r->depthDelta[index]=0;
            }
        }
    }
}
#endif

/* A texture rectangle (fill 0), or a fill rectangle outside the fill cycle (fill 1). paraLLEl-RDP builds the
   fill rectangle with the triangle setup of the texture rectangle and no attributes: parallel-rdp/rdp_device.cpp,
   op_fill_rectangle (lines 713 to 733) against op_texture_rectangle (lines 735 to 777), and rdp_renderer.cpp lines
   712 to 714 (draw_flat_primitive draws with empty attributes). So it draws here with S, T and the steps at 0. The
   link is measured only on the listed fill pairs, in one cycle with a combiner that reads no texel (the cases
   starfill-* and flashfill-* of rect_table.tsv): a fill pair with two cycles, or that reads a texel, stops by name. */
static const char *spriteDraw(PortRaster *r, const PortTexture *texture, unsigned z,
                              u32 w0, u32 w1, u32 st, u32 step, int fill) {
    combinedValid = 0;
    int listed = fill ? port_spriteFillAccepts(r) : port_spriteAccepts(r);
    if (!listed) return "sprite blend or combiner";
    const Pair *row = (fill ? fillAccepted : accepted) + listed - 1;
    /* A row measured over one tile format only (the cases overlay-hud-*): another format stops. */
    if (!fill && !port_spriteTileAccepts(r, texture, (w1 >> 24) & 7)) return "sprite tile format";
    Cycle combiner = cycle(r->combineHigh, r->combineLow, 0), second = cycle(r->combineHigh, r->combineLow, 1);
    /* Two cycles (the cases bubble-* of rect_table.tsv): the second
       combiner cycle passes COMBINED and the first blender cycle passes IN,
       so the pixel is the one-cycle pixel of the first combiner cycle, with
       TEXEL1 from the next tile at the same S and T. */
    unsigned cycleType = (r->modeHigh >> 20) & 3;
    int twoCycle = cycleType == 1;
    /* A fill rectangle has no texel and is measured in one cycle only. These stops come before the empty and the
       fully clipped rectangle, so such a pair never passes without a stop (test_rect_table checks that no listed
       fill pair has two cycles or reads a texel). */
    if (fill && twoCycle) return "sprite fill two cycles";
    if (fill && (readsTexel(&combiner.rgb,0) || readsTexel(&combiner.alpha,3))) return "sprite fill texel";
    /* A second combiner cycle that does more than pass COMBINED (the cases twocomb-* of rect_table.tsv): the first
       cycle's output is COMBINED, here clamped to 0 to 255 as one cycle's output. Whether the reference clamps COMBINED is not measured: the measured first cycle, TEXEL0 * TEXEL1, stays within 0 to 255, and parallel-rdp/shaders/combiner.h returns the first cycle without a clamp (combiner_cycle0, line 247) and
       clamps only in the second cycle (line 260). */
    int general = twoCycle && !passesCombined(&second);
    const Cycle *out = general ? &second : &combiner;
    if (!port_spriteCombinerReadable(r)) return "sprite blend or combiner";
    /* RGB dither (G_MDSFT_RGBDITHER): magic square, Bayer, noise or none. Alpha dither (G_MDSFT_ALPHADITHER):
       pattern, noise or none. The pattern takes the cells of the RGB matrix: the magic square with magic-square RGB
       dither, the Bayer cells with Bayer RGB dither (the cases hoverbayer-*). The listed modes use noise for both,
       none for both, the magic square and the pattern, or Bayer and the pattern. The pattern with no RGB dither is
       not measured, so it stops by name; no listed pair has it. */
    unsigned rgbDither=(r->modeHigh>>6)&3, alphaDither=(r->modeHigh>>4)&3;
    /* A clocked pixel takes two generator draws (port_rasterDither) with noise in both paths: the measured sprite
       modes. The triangle path takes one draw with noise in one path only (raster.c); no listed
       sprite mode has that form, so it stops by name rather than take two draws. The check comes
       before the empty and the fully clipped rectangle, so such a mode never passes without a stop. */
    if ((rgbDither==2) != (alphaDither==2)) return "sprite dither noise in one path";
    if (rgbDither==3 && alphaDither==0) return "sprite pattern alpha dither without RGB dither";
    /* The combiner's noise: measured in one cycle with noise dither in both paths only. It takes no draw of its
       own (combinerNoise above). */
    int noiseInput=combiner.rgb.a==7;
    if (noiseInput && (twoCycle || rgbDither!=2)) return "sprite blend or combiner";
    int x0=(w1>>12)&4095, y0=w1&4095, x1=(w0>>12)&4095, y1=w0&4095;
    if (row->integerEdges && ((x0 | y0 | x1 | y1) & 3)) return "sprite edge fraction";
    /* A rectangle of no width still walks its rows: each row clocks the one pixel of its span (two noise draws
       with noise dither), with no coverage, so nothing is written. Measured in one cycle on one pair only
       (002caf 00504340 / 129a25 ff37ffff, the cases barnenv-w16-empty*), and applied to every one-cycle noisy
       pair. In two cycles each row also clocks the trailing pixel, four draws a row (measured on the twocomb and
       ripple pairs, barnenv-2c-*). In parallel-rdp/rdp_device.cpp (op_texture_rectangle, lines 735 to 777) the
       rectangle becomes a triangle setup with no test of its width, and parallel-rdp/shaders/span_setup.comp
       line 194 marks a line invalid only when its left edge is past its right edge. The clocking count is the
       port's measured rule. A left edge past the right edge with one pixel in its span, and a rectangle of no
       height, clock nothing (barnenv-w16-crossed*, -flat*). */
    if (x0>x1 || y0>=y1) return NULL;
    int left=x0/4, top=y0/4, right=x1/4+1, bottom=(y1+3)/4;
    if (left<(int)r->left) left=r->left;
    if (top<(int)r->top) top=r->top;
    if (right>(int)r->right) right=r->right;
    if (bottom>(int)r->bottom) bottom=r->bottom;
    if (left>=right || top>=bottom) return NULL;
    int compareZ=(r->modeLow&16)!=0, updateZ=(r->modeLow&32)!=0, noisy=rgbDither==2 || alphaDither==2;
    /* The pixel depth source (G_MDSFT_ZSRCSEL clear): a texture rectangle has no depth of its own, and the
       reference compares depth 0 (the cases savetex32-zlow*: memory depth 64 passes, memory depth 0 passes only
       in the window of a partly covered pixel, and the primitive depth does not matter). Its depth update is not
       measured. */
    if (!(r->modeLow&4)) {
        if (updateZ) return "sprite depth update with pixel source";
        z=0;
    }
    unsigned destination=(r->modeLow>>8)&3;
    /* The blender: the alpha blend (IN * A_IN + MEMORY * (1 - A), GBL_c1
       and GBL_c2 0x0050), which reads memory with FORCE_BL, or IN in both
       cycles (0x0f0a). The texture filter: the three-point filter or point
       sampling (G_MDSFT_TEXTFILT). */
    unsigned blender=r->modeLow>>16, filter=(r->modeHigh>>12)&3;
    if (twoCycle) blender=0x0050; /* IN, then the alpha blend: checked above */
    /* The coverage blend (IN, IN_A, MEMORY, MEMORY_A: GBL_c1 and GBL_c2 0x0055) only without FORCE_BL, with
       antialiasing, image read and clamp coverage, in the opaque depth mode (the cases texedge-*). */
    int coverageBlender=blender==0x0055;
    if (coverageBlender && ((r->modeLow&0x4000) || !(r->modeLow&8) || !(r->modeLow&0x40) || !(r->modeLow&16) ||
                            (r->modeLow&0xf00)))
        return "sprite blend or combiner";
    if ((blender!=0x0050 && blender!=0x0f0a && !coverageBlender) || (filter!=0 && filter!=2))
        return "sprite blend or combiner";
    int blendMemory=blender==0x0050 && (r->modeLow&0x4000);
    if (!r->color || !r->coverage || !r->stride || (unsigned)right>r->stride ||
        (unsigned)(bottom-1)*r->stride+right>r->capacity ||
        ((compareZ || updateZ) && !r->depth) || (noisy && !r->noise)) return "sprite surface";
    /* A one-cycle combiner that reads no texel needs no tile, as on a triangle (port_rasterReadsTexels): the tile
       view is not built and nothing is sampled, so a tile that the view does not accept draws too. The cases
       hbbar-* of rect_table.tsv measure the pairs of fullenv-*, hoverspot-* and noisecomb-* over a CI4 tile with
       the TLUT off (hoverboard tasks 68,155 to 68,806): the reference gives the same pixels and noise word as
       over the RGBA32 and I8 tiles of fullenv-*. Some cases envline-* draw over that tile too. A pair that reads a
       texel over that tile stays "color tile layout" (the cases hbbar-stop-*). */
    int texels=twoCycle || readsTexel(&combiner.rgb,0) || readsTexel(&combiner.alpha,3);
    PortRGBATile view;
    memset(&view,0,sizeof view);
    unsigned tile=(w1>>24)&7;
    const char *error=texels ? port_textureSpriteTile(texture,tile,(r->modeHigh>>14)&3,filter==0,&view) : NULL;
    if (error) return error;
    PortRGBATile view1;
    unsigned tile1=(tile+1)&7;
    if (twoCycle) {
        error=port_textureSpriteTile(texture,tile1,(r->modeHigh>>14)&3,filter==0,&view1);
        if (error) return error;
    }
#ifdef PORT_NEED_ONLY
    /* need_only.h. The full path below draws the modes whose coverage takes the alpha, and a tile with marked bytes,
       which can stop the software picture. */
    if (r->need && !(r->modeLow&0x1000) && !coverageBlender && !r->written && !r->development && !view.unknown &&
        !(twoCycle && view1.unknown)) {
        needSprite(r,z,x0,y0,x1,y1,left,top,right,bottom,noisy ? 2*((x1/4 >= (int)r->right) + twoCycle) : -1,
                   blendMemory);
        return NULL;
    }
    const int clipped=r->box && !noisy && !view.unknown && !(twoCycle && view1.unknown), whole[2]={left,right};
#endif
    int ds=(s16)(step>>16), dt=(s16)step;
    /* The generator word is unknown (raster.h): the pixels that used it are marked. */
    int guessed=noisy && r->unknownNoise && r->noise->unknown;
    for (int y=top; y<bottom; y++) {
#ifdef PORT_NEED_ONLY
        /* r->rows in their whole width, and the box. */
        if (clipped && !(r->rows && y>=r->rows[0] && y<r->rows[1])) {
            if (y<r->box[1] || y>=r->box[3]) continue;
            left=MAX(whole[0],r->box[0]);
            right=MIN(whole[1],r->box[2]);
        } else if (clipped) {
            left=whole[0];
            right=whole[1];
        }
#endif
        /* The texture unit starts T at the first integer scanline. */
        int t=(s16)st+(((y-y0/4)*dt)>>5);
        for (int x=left; x<right; x++) {
            int noiseAlpha=0, noiseRGB=511;
            if (noisy) port_rasterDither(r->noise,&noiseAlpha,&noiseRGB);
            combinerNoise=(noiseAlpha<<6)|0x20;
            int alphaOffset=alphaDither==2 ? noiseAlpha :
                            alphaDither==0 ? (rgbDither==1 ? bayer : magic)[y&3][x&3] : 0;
            int rgbThreshold=rgbDither==2 ? noiseRGB : rgbDither==0 ? magic[y&3][x&3]*0111 :
                             rgbDither==1 ? bayer[y&3][x&3]*0111 : 511;
            unsigned samples=coverage(x,y,x0,y0,x1,y1);
            if (!samples || (!(r->modeLow&8) && (4*x<x0 || 4*y<y0))) continue;
            unsigned index=y*r->stride+x;
            u16 old=r->color[index];
            unsigned oldCvg=((old&1)<<2)|(r->coverage[index]&3);
            unsigned packedZ=r->depth ? r->depth[index] : 0xfffc, oldZ=port_rasterExpandZ(packedZ);
            unsigned exponent=(packedZ&3)*4+(r->depthDelta ? r->depthDelta[index]&3 : 0);
            unsigned tolerance=port_rasterDepthTolerance(packedZ,exponent,0);
            int partial=(r->modeLow&0xc00)==0 && (r->modeLow&0x40) && oldCvg+samples<8;
            if (compareZ && !coverageBlender && oldZ!=0x3ffff && (partial ? z>oldZ+tolerance : z>=oldZ)) continue;
            int s=(s16)(st>>16)+(((4*x-x0)*ds)>>7);
            u32 texel=!texels ? 0 : filter ? port_textureRGBASample(&view,tile,s,t) : port_textureRGBAPoint(&view,s,t);
            u32 texel1=!twoCycle ? 0 : filter ? port_textureRGBASample(&view1,tile1,s,t) : port_textureRGBAPoint(&view1,s,t);
            /* A texel loaded from past the end of its surface is not known (picture_texture.c): the draw stops
               before the pixel that would use it. */
            if (view.unknownSamples || (twoCycle && view1.unknownSamples)) return PORT_TEXTURE_UNKNOWN;
            combinedValid=0;
            if (general) {
                combinedColor=0;
                for (unsigned c=0; c<4; c++)
                    combinedColor|=(u32)term(c<3 ? &combiner.rgb : &combiner.alpha,c,texel,texel1,r)<<(24-8*c);
                combinedValid=1;
            }
            int combinedAlpha=term(&out->alpha,3,texel,texel1,r), alpha=combinedAlpha+alphaOffset;
            if (alpha>255) alpha=255;
            if (r->modeLow&0x1000) {
                /* The coverage blender's modes take the combiner's alpha before the dither, and test depth with
                   the coverage that remains, as port_rasterTriangle (the cases texedge-*). */
                int maskAlpha=coverageBlender ? combinedAlpha : alpha;
                samples=(samples*(maskAlpha==255 ? 256 : (unsigned)maskAlpha)+4)>>8;
                /* The dithered alpha decided that nothing is stored: the old pixel stays where the reference
                   may store. */
                if (!samples && guessed && alphaDither==2) {
                    r->unknownNoise(r->changeContext,&r->color[index],2);
                    if (updateZ) r->unknownNoise(r->changeContext,&r->depth[index],2);
                }
                if (!samples) continue;
            }
            partial=(r->modeLow&0xc00)==0 && (r->modeLow&0x40) && oldCvg+samples<8;
            if (compareZ && coverageBlender && oldZ!=0x3ffff && (partial ? z>oldZ+tolerance : z>=oldZ)) continue;
            /* Coverage destination: clamp, wrap, full or save. Without
               antialiasing, the clamp adds the samples to memory coverage, up
               to 7: full coverage for a whole pixel. The pixels of fractional
               edges keep the sum (the cases decalsprite-f* of rect_table.tsv;
               with full coverage there, 17 of the 40 differ). */
            /* The coverage blend of a partly covered pixel whose depth is not in front, as port_rasterTriangle
               blends it: the weights are the samples and the memory coverage, each scaled by the dz exponents
               (the primitive's dz is 0). Clamp coverage keeps the sum when it blends, else the samples - 1. */
            int blend=coverageBlender && oldCvg+samples<8 && (!compareZ || z+tolerance>=oldZ);
            int deltaShift=-(int)exponent;
            if (deltaShift<-4) deltaShift=-4;
            unsigned newCvg=destination==1 ? (samples+oldCvg)&7 : destination==2 ? 7 :
                            coverageBlender ? (blend ? oldCvg+samples : samples-1) :
                            destination==0 && !(r->modeLow&8) ? (oldCvg+samples>7 ? 7 : oldCvg+samples) : oldCvg;
            u16 pixel=old&~1u;
            if (!(r->modeLow&0x80) || oldCvg+samples>=8) {
                pixel=0;
                for (unsigned c=0; c<3; c++) {
                    unsigned shift=11-5*c, value=(unsigned)term(&out->rgb,c,texel,texel1,r);
                    if (blendMemory && alpha<255) {
                        unsigned memory=((old>>shift)&31)<<3, weight=alpha>>3;
                        value=(value*weight+memory*(32-weight))>>5;
                    }
                    if (blend) {
                        unsigned memory=((old>>shift)&31)<<3, a=(samples*4)&~3u, b=((oldCvg*4)>>-deltaShift|3)+1;
                        value=(value*a+memory*b)/(a+b);
                    }
                    unsigned level=value>>3, threshold=(rgbThreshold>>(3*c))&7;
                    pixel|=(level+(level<31 && (value&7)>threshold))<<shift;
                }
            }
            r->coverage[index]=newCvg&3;
            pixel|=newCvg>>2;
            /* The memory that the stored value read keeps its stale mark. That is the old color, if
               the blend used it or the color was kept, and the old depth, if the depth test read it. */
            int readColor=((r->modeLow&0x80) && oldCvg+samples<8) || (blendMemory && alpha<255) || blend;
#ifdef PORT_NEED_ONLY
            if (r->need) r->need[index] |= PORT_NEED_DRAWN | (readColor || blendMemory ? 0 : PORT_NEED_COVERED);
#endif
            const void *colorRead=readColor ? &r->color[index] : NULL;
            const void *depthRead=compareZ || blend ? &r->depth[index] : NULL;
            if (r->carried && (colorRead || depthRead)) r->carried(&r->color[index],2,colorRead,depthRead);
            else if (r->written) r->written(&r->color[index],2);
            /* The dithered channels and the dithered alpha (its blend and coverage) used the word; a color kept on
               coverage, without an alpha from the word, did not. */
            if (guessed && ((!(r->modeLow&0x80) || oldCvg+samples>=8) || (alphaDither==2 && (r->modeLow&0x1000))))
                r->unknownNoise(r->changeContext,&r->color[index],2);
            if (pixel!=old) {
                if (r->changed) r->changed(r->changeContext,x,y,&r->color[index],old,pixel);
                r->color[index]=pixel;
            }
            /* Depth update writes the primitive depth with the dz bits 0
               (the cases zsprite-* of rect_table.tsv; picture.c sends only a
               primitive depth whose dz is 0). */
            if (updateZ) {
                u16 oldDepth=r->depth[index], newDepth=(u16)port_rasterCompressZ((int)z);
                if (r->carried && depthRead) r->carried(&r->depth[index],2,NULL,depthRead);
                else if (r->written) r->written(&r->depth[index],2);
                if (newDepth!=oldDepth && r->changed) r->changed(r->changeContext,x,y,&r->depth[index],oldDepth,newDepth);
                r->depth[index]=newDepth;
                if (r->depthDelta) r->depthDelta[index]=0;
            }
        }
        /* The exclusive right scissor rejects the store after the dither unit
           has clocked the endpoint. A clipped g0528 sprite spans 24 rows. Two
           cycles clock one more trailing pixel per row, as a two-cycle span of
           port_rasterTriangle, with the draws of a pixel (the cases ripple-*:
           the reference's noise word is 2 x (pixels + 1) steps on per row). */
        for (int clocks=noisy ? (x1/4 >= (int)r->right) + twoCycle : 0; clocks>0; clocks--) {
            int unusedAlpha, unusedRGB;
            port_rasterDither(r->noise,&unusedAlpha,&unusedRGB);
        }
    }
    return NULL;
}

const char *port_spriteRectangle(PortRaster *r, const PortTexture *texture, unsigned z,
                                 u32 w0, u32 w1, u32 st, u32 step) {
    return spriteDraw(r, texture, z, w0, w1, st, step, 0);
}

const char *port_spriteFillRectangle(PortRaster *r, const PortTexture *texture, unsigned z, u32 w0, u32 w1) {
    return spriteDraw(r, texture, z, w0, w1, 0, 0, 1);
}
