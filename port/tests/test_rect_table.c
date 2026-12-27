/* The synthetic table of texture rectangles (sprites), one-cycle and two-cycle.

   Each case sets the modes, the colour registers, a texture of the game's
   layout and the memory under one texture rectangle, then draws it. The
   scissor is the whole 32 x 16 image, unless the case sets its own
   (scissor(); the case line then holds scissor=).
   raster_table.py --reference draws each case on the reference RDP and
   writes the reference hash into rect_table.tsv. The case lines have the
   format of test_raster_table: each case loads its own texture memory
   (tmem=), and its rdp= words end with the rectangle command (0xe4).

   test_rect_table --emit              print the cases for raster_table.py
   test_rect_table FILE                draw each case natively and compare
   test_rect_table FILE --write        print FILE with the native status
   test_rect_table --dump NAME         print the native pixels of one case

   The status of a case is "exact", "pending" (port_spriteRectangle stops,
   with its error in the last column) or "differs". A change of the status
   or the error of any case fails the test. The native side builds the
   texture memory with port_textureLoad and draws with port_spriteRectangle,
   as picture.c does. */
#include "../src/picture/picture_sprite.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { WIDTH = 32, HEIGHT = 16, PIXELS = WIDTH*HEIGHT, MAX_CASES = 4096, MAX_WORDS = 64 };
enum { TEXEL_ADDRESS = 0x620000, TEXEL_BYTES = 32768 };
/* The first noise seeds of the cases hbcut-* (scissorCutCases) and envline-* (envLineCases). */
enum { HBCUT_SEED = 0x9100, ENVLINE_SEED = 0x9200 };

/* Mode words and combiners that several case groups share. Othermode, high word: one cycle, bilinear, magic-square RGB
   dither, with no alpha dither or with the pattern. Low word: the alpha blend with FORCE_BL and full coverage, or IN
   with clamp coverage. */
#define MAGIC_NONE 0x002c3f
#define MAGIC_PATTERN 0x002c0f
#define ALPHA_BLEND 0x00504244
#define PASS_IN 0x0f0a4004
/* The combiners, both words: TEXEL0 (G_CC_DECALRGBA), PRIMITIVE, TEXEL0 * ENVIRONMENT, and the last with alpha
   TEXEL0. */
#define DECAL 0xffffff, 0xfffcf279
#define PRIMITIVE 0xffffff, 0xfffdf6fb
#define TEXEL_ENV 0x12d225, 0xffa7ffff
#define TEXEL_ENV_ALPHA_TEXEL 0x12fe25, 0xfffff3f9

/* Texture layouts of the game's rectangles (rectform lines of the replay
   survey). Each loads one block of generated texels
   from TEXEL_ADDRESS with the load commands of gDPLoadTextureBlock, then
   sets the render tile 0 and its extent. */
static const struct {
    const char *name;
    uint32_t words[24];
    unsigned count; /* the number of words */
} layouts[] = {
    /* IA8 64 x 64, clamp, masks 6 and 6, extent 256.0 to 319.0: the shadow
       blob of 002c0f 00504844. */
    {"ia8", {0xfd700000, TEXEL_ADDRESS, 0xf5700000, 0x07000000, 0xf3000000, 0x077ff100,
             0xf5681000, 0x00098260, 0xf2400400, 0x004fc4fc}, 10},
    /* RGBA16 32 x 64, clamp, masks 5 and 6, extent 256.0: the sprites of
       002caf 00504244 in Windy. */
    {"rgba16", {0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x07000000, 0xf3000000, 0x077ff100,
                0xf5101000, 0x00098250, 0xf2400400, 0x0047c4fc}, 10},
    /* RGBA32 32 x 32, clamp, masks 5 and 5, extent 0: the sparks of
       002caf 005049dc / ff97ff ff2cfe7f in Cog Land. The load has no
       line step (dxt 0), as the game's and as port_textureLoad requires
       for RGBA32. */
    {"rgba32", {0xfd180000, TEXEL_ADDRESS, 0xf5180000, 0x07000000, 0xf3000000, 0x073ff000,
                0xf5181000, 0x00094250, 0xf2000000, 0x0007c07c}, 10},
    /* IA16 16 x 16, clamp, masks 4 and 4, extent 0: the attract particle of
       002caf 005049dc / 129a25 ff37ffff (a control). */
    {"ia16", {0xfd700000, TEXEL_ADDRESS, 0xf5700000, 0x07000000, 0xf3000000, 0x070ff200,
              0xf5700800, 0x00090240, 0xf2000000, 0x0003c03c}, 10},
    /* IA8 32 x 32, clamp, masks 5 and 5, extent 0: 002caf 00504354 / 343268 5566ff7f. */
    {"ia8w32", {0xfd700000, TEXEL_ADDRESS, 0xf5700000, 0x07000000, 0xf3000000, 0x071ff200,
                0xf5680800, 0x00094250, 0xf2000000, 0x0007c07c}, 10},
    /* The same at extent 256.0: 002caf 00504354 / 30b261 5566ff7f. */
    {"ia8w32o", {0xfd700000, TEXEL_ADDRESS, 0xf5700000, 0x07000000, 0xf3000000, 0x071ff200,
                 0xf5680800, 0x00094250, 0xf2400400, 0x0047c47c}, 10},
    /* I8 16 x 12 in tile 3, clamp, masks 0, line 16: the font of the text
       rectangles 002c0f 00504244 / ffb3ff ff65feff. */
    {"i8font", {0xfd900000, TEXEL_ADDRESS, 0xf5900000, 0x07000000, 0xf3000000, 0x0705f400,
                0xf5880400, 0x03080200, 0xf2000000, 0x0303c02c}, 10},
    /* RGBA16 128 x 16 from an image 292 texels wide, loaded with LOADTILE
       into tile 7, then tile 0 with mask 0, no clamp, extent 0 to 127.0
       and 15.0: the strip of screen_blurImage (Windy task 1,516). */
    {"lt292", {0xfd100123, TEXEL_ADDRESS, 0xf5104000, 0x07000000, 0xf4000000, 0x071fc03c,
               0xf5104000, 0x00000000, 0xf2000000, 0x001fc03c}, 10},
    /* The next strips of screen_blurImage: texels 128 to 255 and the last
       36 texels (256 to 291, line 72 bytes), with the tile's origin at the
       first loaded texel. The game's rows start at T 0, 16, 32 and on; these
       start at T 8 and 4, inside the generated texels. */
    {"lt292o", {0xfd100123, TEXEL_ADDRESS, 0xf5104000, 0x07000000, 0xf4200020, 0x073fc05c,
                0xf5104000, 0x00000000, 0xf2200020, 0x003fc05c}, 10},
    {"lt292e", {0xfd100123, TEXEL_ADDRESS, 0xf5101200, 0x07000000, 0xf4400010, 0x0748c04c,
                0xf5101200, 0x00000000, 0xf2400010, 0x0048c04c}, 10},
    /* The game's strips at T 16 (S 0) and T 32 (S 128, and the last 36
       texels at S 256), with the tile's origin at the first loaded texel. */
    {"lt292t16", {0xfd100123, TEXEL_ADDRESS, 0xf5104000, 0x07000000, 0xf4000040, 0x071fc07c,
                  0xf5104000, 0x00000000, 0xf2000040, 0x001fc07c}, 10},
    {"lt292t32o", {0xfd100123, TEXEL_ADDRESS, 0xf5104000, 0x07000000, 0xf4200080, 0x073fc0bc,
                   0xf5104000, 0x00000000, 0xf2200080, 0x003fc0bc}, 10},
    {"lt292t32e", {0xfd100123, TEXEL_ADDRESS, 0xf5101200, 0x07000000, 0xf4400080, 0x0748c0bc,
                   0xf5101200, 0x00000000, 0xf2400080, 0x0048c0bc}, 10},
    /* The strip of lt292, with the render tile at an origin that the game
       does not send: S 44, T 23 (whole texels), extent 171.0 and 38.0. */
    {"lt292any", {0xfd100123, TEXEL_ADDRESS, 0xf5104000, 0x07000000, 0xf4000000, 0x071fc03c,
                  0xf5104000, 0x00000000, 0xf20b005c, 0x002ac098}, 10},
    /* The same with a fractional origin: S 0, T 0.5, extent 127.0 and
       15.5. Not measured: it stays the stop "color tile layout". */
    {"lt292frac", {0xfd100123, TEXEL_ADDRESS, 0xf5104000, 0x07000000, 0xf4000000, 0x071fc03c,
                   0xf5104000, 0x00000000, 0xf2000002, 0x001fc03e}, 10},
    /* RGBA16 292 x 4 loaded with one LOADBLOCK (dxt 29), line 73 words,
       tile 0 with mask 0 and no clamp, extent 291.0 and 3.0: the strip of
       screen_drawImage (Windy task 7,288). */
    {"blk292", {0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x07000000, 0xf3000000, 0x0748f01d,
                0xf5109200, 0x00000000, 0xf2000000, 0x0048c00c}, 10},
    /* CI4 32 x 32 loaded as 16-bit with one LOADBLOCK, clamp, masks 5 and 5,
       extent 256.0 to 287.0, and 16 RGBA16 palette entries loaded with
       LOADTLUT through tile 6 at TMEM 0x800: the lens flare of Barn to Cog
       Land task 13,159 (00acaf 00504354 / 30b261 5566ff7f). The palette
       comes from the same generated texels as the indices. */
    {"ci4tlut", {0xfd500000, TEXEL_ADDRESS, 0xf5500000, 0x07000000, 0xf3000000, 0x070ff000,
                 0xf5400400, 0x00094250, 0xf2400400, 0x0047c47c, 0xfd100000, TEXEL_ADDRESS,
                 0xf5600100, 0x06000000, 0xf0000000, 0x0603c000}, 16},
    /* RGBA16 32 x 32 and I4 32 x 32 from one LOADBLOCK of 1,280 words: tile
       0 RGBA16 line 64 bytes, clamp, masks 5 and 5, extent 256.0 to 287.0;
       tile 1 I4 line 16 bytes at TMEM 2,048, clamp, masks 5 and 5, extent
       256.0 and 64.0 to 287.0. The bubbles of hud_drawBubbles (Cog Land
       task 1,152: 102c0f 0c184244 / ffb5ff fffcfe38). */
    {"bubble", {0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x07000000, 0xf3000000, 0x074ff000,
                0xf5101000, 0x00094250, 0xf2400400, 0x0047c47c, 0xf5800500, 0x01094250,
                0xf2400100, 0x0147c47c}, 14},
    /* I8 32 x 32 loaded as I16 with one LOADBLOCK without a line step (dxt 0),
       line 32 bytes, clamp, masks 5 and 5, extent 0: the sprite of Barn to Cog
       Land task 10,874 (002caf 00504354 / 309a61 5536ff7f). */
    {"i8w32", {0xfd900000, TEXEL_ADDRESS, 0xf5900000, 0x07000000, 0xf3000000, 0x071ff000,
               0xf5880800, 0x00094250, 0xf2000000, 0x0007c07c}, 10},
    /* I8 64 x 64 loaded as I16 with one LOADBLOCK of 4 KiB without a line
       step, line 64 bytes, clamp, masks 6 and 6, extent 256.0 to 319.0: the
       text of 002c0f 00504344 / ffb3ff ff65feff (Barn to Cog Land task
       14,773). */
    {"i8w64o", {0xfd900000, TEXEL_ADDRESS, 0xf5900000, 0x07000000, 0xf3000000, 0x077ff000,
                0xf5881000, 0x00098260, 0xf2400400, 0x004fc4fc}, 10},
    /* RGBA32 32 x 32 loaded with one LOADBLOCK without a line step, clamp, masks 5 and 5, extent 256.0 to
       287.0: the sprite of 002c3f 00504844 / ffb3ff ff64fe7f (Windy task 14,361). */
    {"rgba32o", {0xfd180000, TEXEL_ADDRESS, 0xf5180000, 0x07000000, 0xf3000000, 0x073ff000,
                 0xf5181000, 0x00094250, 0xf2400400, 0x0047c47c}, 10},
    /* The glyph of Windy task 16,318 (and 37 later Windy tasks): I8 16 x 12 loaded as I16 into tile 1 with one
       LOADBLOCK of 96 texels without a line step, then tile 3 reads it as I8 with line 16 bytes, clamp, mask
       0, extent 0 to 15.0 and 11.0 (the game's words). */
    {"i8glyph", {0xfd900000, TEXEL_ADDRESS, 0xf5900000, 0x01080200, 0xf3000000, 0x0105f000,
                 0xf5880400, 0x03080200, 0xf2000000, 0x0303c02c}, 10},
    /* RGBA16 32 x 32 from one LOADBLOCK of 1,024 texels without a line step, line 64 bytes, clamp, masks 5 and 5,
       extent 256.0 to 287.0: the texture-edge rectangles of 002c0f 0055307c / ffb3ff ff64fe7f (Windy to Barn Boys
       task 8,010 and on, the game's words). */
    {"rgba16w32o", {0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x07000000, 0xf3000000, 0x073ff000,
                    0xf5101000, 0x00094250, 0xf2400400, 0x0047c47c}, 10},
    /* RGBA32 16 x 64 from one LOADBLOCK of 1,024 texels without a line step, clamp, masks 4 and 6, extent 0 to
       15.0 and 63.0: the sprites of 002caf 00504350 / ff9bff ff34fe7f (Windy to Barn Boys task 3,135 and on, the
       game's words). */
    {"rgba32w16", {0xfd180000, TEXEL_ADDRESS, 0xf5180000, 0x07000000, 0xf3000000, 0x073ff000,
                   0xf5180800, 0x00098240, 0xf2000000, 0x0003c0fc}, 10},
    /* IA16 64 x 32 from one LOADBLOCK of 2,048 texels without a line step, clamp, masks 6 and 5, extent 0 to 63.0
       and 31.0: the sprites of 002caf 005041c8 / ff9bff ff34fe7f (Windy to Barn Boys task 3,179 and on). */
    {"ia16w64", {0xfd700000, TEXEL_ADDRESS, 0xf5700000, 0x07000000, 0xf3000000, 0x077ff000,
                 0xf5702000, 0x00094260, 0xf2000000, 0x000fc07c}, 10},
    /* The tiles of 002caf 00504240 / 129a25 ff37ffff and ffffff fffefb7d (Windy to Barn Boys task 3,135 and on),
       each loaded as I16 with one LOADBLOCK without a line step (the game's words). I4 16 x 16, line 8 bytes,
       clamp, masks 4 and 4, extent 15.0. */
    {"i4w16", {0xfd900000, TEXEL_ADDRESS, 0xf5900000, 0x07000000, 0xf3000000, 0x0703f000,
               0xf5800200, 0x00090240, 0xf2000000, 0x0003c03c}, 10},
    /* I8 16 x 16, line 16 bytes, clamp, masks 4 and 4, extent 15.0. */
    {"i8w16", {0xfd900000, TEXEL_ADDRESS, 0xf5900000, 0x07000000, 0xf3000000, 0x0707f000,
               0xf5880400, 0x00090240, 0xf2000000, 0x0003c03c}, 10},
    /* I8 16 x 8, line 16 bytes, wrap, masks 4 and 3, extent 15.0 and 7.0. */
    {"i8w16x8", {0xfd900000, TEXEL_ADDRESS, 0xf5900000, 0x07000000, 0xf3000000, 0x0703f000,
                 0xf5880400, 0x0000c040, 0xf2000000, 0x0003c01c}, 10},
    /* I8 8 x 16, line 8 bytes, wrap, masks 3 and 4, extent 7.0 and 15.0. */
    {"i8w8x16", {0xfd900000, TEXEL_ADDRESS, 0xf5900000, 0x07000000, 0xf3000000, 0x0703f000,
                 0xf5880200, 0x00010030, 0xf2000000, 0x0001c03c}, 10},
    /* RGBA16 16 x 16 and I4 16 x 16 from one LOADBLOCK of 320 texels without a line step: tile 0 RGBA16 line 32
       bytes, clamp, masks 4 and 4, extent 256.0 to 271.0; tile 1 I4 line 8 bytes at TMEM 512, clamp, masks 4 and 4,
       extent 256.0 and 64.0 to 271.0 (the game's words). The rectangles of 102caf 0c184a54 / 30b5ff 5ffefe38 in
       Barn to Cog Land task 19,831 and on. */
    {"ripple16", {0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x07000000, 0xf3000000, 0x0713f000,
                  0xf5100800, 0x00090240, 0xf2400400, 0x0043c43c, 0xf5800240, 0x01090240,
                  0xf2400100, 0x0143c43c}, 14},
    /* IA16 16 x 16 from one LOADBLOCK of 256 texels without a line step, line 32 bytes, clamp, masks 4 and 4,
       extent 15.0 (the game's words): 002caf 005049dc / ff9bff ff36ff7f in Windy to Barn Boys task 49,398 and on. */
    {"ia16w16", {0xfd700000, TEXEL_ADDRESS, 0xf5700000, 0x07000000, 0xf3000000, 0x070ff000,
                 0xf5700800, 0x00090240, 0xf2000000, 0x0003c03c}, 10},
    /* RGBA16 64 x 32 from one LOADBLOCK of 2,048 texels without a line step, line 128 bytes, clamp, masks 6 and 5,
       extent 63.0 and 31.0 (the game's words): 002caf 0055207c / ffffff fffcfa7d in Windy to Barn Boys task
       60,735 and on. */
    {"rgba16w64", {0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x07000000, 0xf3000000, 0x077ff000,
                   0xf5102000, 0x00094260, 0xf2000000, 0x000fc07c}, 10},
    /* The strip of Windy to Barn Boys task 48,155 (the game's words in its order): 256 x 8 texels of an
       RGBA16 image 292 wide, loaded with LOADTILE from S 2 into tile 7 (line 512 bytes, clamp), then tile 0 with
       line 512, a clamp and mask 0 on both axes and the extent 0.0 to 256.0 by 0.0 to 8.0. Its clamped rows of 257
       texels pass the line, and row 8 passes 4 KiB. */
    {"strip257", {0xfd100123, TEXEL_ADDRESS, 0xf5108000, 0x07080200, 0xf4008000, 0x0740401c,
                  0xf5108000, 0x00080200, 0xf2000000, 0x00400020}, 10},
    /* The column that follows the strips in the same task: after the first strip's load, 36 x 54 texels of the
       image from S 258 into tile 7 with line 72 bytes (texels 292 and 293 of each row are the next row's first
       two), then tile 0 with line 72, a clamp and mask 0 on both axes and the extent 0.0 to 36.0 by 0.0 to 54.0
       (the game's words in its order). Its clamped rows of 37 texels pass the line. */
    {"strip37", {0xfd100123, TEXEL_ADDRESS, 0xf5108000, 0x07080200, 0xf4008000, 0x0740401c,
                 0xf5101200, 0x07080200, 0xf4408000, 0x074940d4, 0xf5101200, 0x00080200, 0xf2000000, 0x000900d8}, 14},
    /* The same column loaded from S 257, 272 and 288, so that it runs 1, 16 and 32 texels past the image width. */
    {"strip37p1", {0xfd100123, TEXEL_ADDRESS, 0xf5108000, 0x07080200, 0xf4008000, 0x0740401c,
                   0xf5101200, 0x07080200, 0xf4404000, 0x074900d4, 0xf5101200, 0x00080200, 0xf2000000, 0x000900d8}, 14},
    {"strip37p16", {0xfd100123, TEXEL_ADDRESS, 0xf5108000, 0x07080200, 0xf4008000, 0x0740401c,
                    0xf5101200, 0x07080200, 0xf4440000, 0x074cc0d4, 0xf5101200, 0x00080200, 0xf2000000, 0x000900d8}, 14},
    {"strip37p32", {0xfd100123, TEXEL_ADDRESS, 0xf5108000, 0x07080200, 0xf4008000, 0x0740401c,
                    0xf5101200, 0x07080200, 0xf4480000, 0x0750c0d4, 0xf5101200, 0x00080200, 0xf2000000, 0x000900d8}, 14},
    /* The column load at the end of its surface, as the last column load of the game: an image 256 wide whose
       64 rows fill the 32 KiB of generated texels, loaded from S 222 to 257 and T 10 to 63, so that the last row
       reads 4 bytes past the end (texels 34 and 35 of row 53 of the tile). A strip load first fills texture
       memory, as the game's strips do. */
    {"strip37end", {0xfd1000ff, TEXEL_ADDRESS, 0xf5108000, 0x07080200, 0xf4000000, 0x073fc01c,
                    0xf5101200, 0x07080200, 0xf4378028, 0x074040fc, 0xf5101200, 0x00080200, 0xf2000000, 0x000900d8}, 14},
    /* The two-cycle pair of Windy to Barn Boys task 48,178: an I4 64 x 64 mask at TMEM 0 (tile 0, line 32 bytes,
       clamp and mask 6 in S and T, from 256.0 to 319.0) and a one-row I4 ramp at TMEM 2048 (tile 1, the same line,
       clamp, mask 6 in S and 1 in T, T 256.0), loaded as the game does with two LOADBLOCKs of a 16-bit I image.
       twocomb780 has the ramp's S from 195.0 to 258.0, twocomb1212 from 303.0 to 366.0 (later tasks). */
    {"twocomb780", {0xfd900000, TEXEL_ADDRESS, 0xf5900000, 0x07000000, 0xf3000000, 0x073ff000,
                    0xf5900100, 0x07000000, 0xf3000000, 0x0701f000, 0xf5800800, 0x00098260, 0xf2400400, 0x004fc4fc,
                    0xf5800900, 0x01084260, 0xf230c400, 0x01408400}, 18},
    {"twocomb1212", {0xfd900000, TEXEL_ADDRESS, 0xf5900000, 0x07000000, 0xf3000000, 0x073ff000,
                     0xf5900100, 0x07000000, 0xf3000000, 0x0701f000, 0xf5800800, 0x00098260, 0xf2400400, 0x004fc4fc,
                     0xf5800900, 0x01084260, 0xf24bc400, 0x015b8400}, 18},
    /* RGBA32 16 x 16 from one LOADBLOCK of 256 texels without a line step, line 4 words, clamp, masks 4 and 4,
       extent 0 to 15.0: the sprite of 002caf 00504340 / 129a25 ff37ffff (Barn to Cog Land task 83,588 and on). */
    {"rgba32w16x16", {0xfd180000, TEXEL_ADDRESS, 0xf5180000, 0x07000000, 0xf3000000, 0x070ff000,
                      0xf5180800, 0x00090240, 0xf2000000, 0x0003c03c}, 10},
    /* RGBA32 16 x 16 from one LOADBLOCK of 256 texels without a line step, line 4 words, clamp, masks 4 and 4: the
       shape of the sprite of 002c4f 005041c8 / 129a25 ff37ffff (hoverboard task 23,450 and on), with the table's
       own TMEM base (64 words) and extent (8.0 to 23.0). */
    {"hoverrgba32", {0xfd180000, TEXEL_ADDRESS, 0xf5180040, 0x07000000, 0xf3000000, 0x070ff000,
                     0xf5180840, 0x00090240, 0xf2020020, 0x0005c05c}, 10},
    /* IA8 32 x 32 loaded as IA16 with one LOADBLOCK, line 4 words, clamp, masks 5 and 5: the shape of the sprite of
       002c3f 00504244 / 129a25 ff37ffff (hoverboard task 65,210 and on), with the table's own TMEM base (64 words)
       and extent (8.0 to 39.0). */
    {"hoveria8", {0xfd700000, TEXEL_ADDRESS, 0xf5700040, 0x07000000, 0xf3000000, 0x071ff200,
                  0xf5680840, 0x00094250, 0xf2020020, 0x0009c09c}, 10},
    /* RGBA32 32 x 32 from one LOADBLOCK of 1,024 texels without a line step, line 8 words, clamp, masks 5 and 5: the
       shape of the sprite of 002caf 00504354 / ffffff fffcf279 (hoverboard task 74,690 and on). The load goes
       through tile 6 and the extent is the table's own (8.0 to 39.0), so S and T are 8.0 more than the game's. */
    {"hbrgba32", {0xfd180000, TEXEL_ADDRESS, 0xf5180000, 0x06000000, 0xf3000000, 0x063ff000,
                  0xf5181000, 0x00094250, 0xf2020020, 0x0009c09c}, 10},
    /* CI4 64 x 64 with the TLUT off, line 4 words, mask 6 and no clamp on both axes, from one LOADBLOCK of 1,024
       16-bit texels through tile 6: the shape of tile 0 under the bar of 002caf 00504240 / ffffff fffefb7d in
       hoverboard tasks 68,155 to 68,806, with the table's own TMEM base (64 words) and extent (384.5 to 447.5; the
       game's is 256.5 to 319.5). The tile view does not accept it. */
    {"hbci4", {0xfd100000, TEXEL_ADDRESS, 0xf5100040, 0x06000000, 0xf3000000, 0x063ff000,
               0xf5400840, 0x00018060, 0xf2602602, 0x006fe6fe}, 10},
    /* I8 64 x 64 loaded as I16 with one LOADBLOCK of 2,048 texels without a line step, line 64 bytes, clamp, masks 6
       and 6: the shape of the sprite of 002caf 00504354 / ff9bff ff36ff7f (segment 11 task 4,144 and on). The load
       goes through tile 6 and the extent is the table's own (8.0 to 71.0), so S and T are 8.0 more than the game's. */
    {"envi8w64", {0xfd900000, TEXEL_ADDRESS, 0xf5900000, 0x06000000, 0xf3000000, 0x067ff000,
                  0xf5881000, 0x00098260, 0xf2020020, 0x0011c11c}, 10},
    /* IA8 32 x 32 loaded as IA16 with one LOADBLOCK of 512 texels without a line step (dxt 0), line 4 words, clamp,
       masks 5 and 5: the shape of the sprite of 002caf 005049dc / 343268 5566ff7f (segment 12 task 1,452 and on). The
       load goes through tile 6 and the extent is the table's own (8.0 to 39.0), so S and T are 8.0 more than the
       game's. */
    {"aa12ia8", {0xfd700000, TEXEL_ADDRESS, 0xf5700000, 0x06000000, 0xf3000000, 0x061ff000,
                 0xf5680800, 0x00094250, 0xf2020020, 0x0009c09c}, 10},
    /* CI4 64 x 64 with 16 RGBA16 palette entries, line 4 words, clamp, masks 6 and 6: the shape of the icon sheet of
       hud_loadIconSheet (00ac3f 00504244 / ffffff fffcf279, the first of two played multiplayer recordings). The
       table's own values: the 1,024 16-bit texels of indices load through tile 6 (they fill the lower half of TMEM,
       as the game's), then the TLUT through tile 5, and the extent is 8.0 to 71.0 (the game's is 0.0 to 63.0), so S
       and T are 8.0 more than the game's. The palette comes from the same generated texels as the indices. */
    {"hudci4", {0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x06000000, 0xf3000000, 0x063ff000,
                0xfd100000, TEXEL_ADDRESS, 0xf5000100, 0x05000000, 0xf0000000, 0x0503c000,
                0xf5400800, 0x00098260, 0xf2020020, 0x0011c11c}, 16},
    /* The HUD strip of the first multiplayer recording (picture task 2,000 and on): the game loads 232 x 8
       texels of an RGBA16 image 292 wide with LOADTILE from (30, 1) into tile 7 (line 464 bytes, clamp),
       then sets tile 0 with line 464, a clamp and mask 0 on both axes and the extent 0.0 to 232.0 by 0.0
       to 8.0. Its clamped rows of 233 texels pass the line, and row 8 passes 4 KiB. Here a 4 KiB block
       load first fills texture memory (the game's earlier loads of the task fill it too), then tile 7 and
       tile 0 take the game's words, and the LOADTILE of 232 x 8 texels is the table's own, from (2, 0). */
    {"strip233", {0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x07000000, 0xf3000000, 0x077ff000,
                  0xfd100123, TEXEL_ADDRESS, 0xf5107400, 0x07080200, 0xf4008000, 0x073a401c,
                  0xf5107400, 0x00080200, 0xf2000000, 0x003a0020}, 16},
    /* The last band of the HUD strip (picture task 2,000 and on, the rectangle e44181ac 000781a4): after the 8-row
       bands, the game loads 232 x 2 texels from (30, 105) into tile 7 and sets tile 0 with the extent 0.0 to 232.0 by
       0.0 to 2.0. The clamped row 2 is a row of texture memory that this load does not write, so it keeps row 2 of
       the band before. Here a 4 KiB block load fills texture memory, a band of 232 x 8 texels from (2, 0) follows,
       then the band of 232 x 2 texels from (2, 8), each with the game's image and tile 7 words, and then tile 0
       takes the game's words. The loads' coordinates are the table's own. */
    {"strip233r2", {0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x07000000, 0xf3000000, 0x077ff000,
                    0xfd100123, TEXEL_ADDRESS, 0xf5107400, 0x07080200, 0xf4008000, 0x073a401c,
                    0xfd100123, TEXEL_ADDRESS, 0xf5107400, 0x07080200, 0xf4008020, 0x073a4024,
                    0xf5107400, 0x00080200, 0xf2000000, 0x003a0008}, 22},
    /* The faded rectangle of the first multiplayer recording (picture task 8,167 and on, the
       rectangle e43a820c 003681d0), the game's words in its order: RGBA32 32 x 32 from one
       LOADBLOCK of 1,024 texels without a line step into tile 7 (clamp, masks 5 and 5), then tile
       0 with line 8 words, a clamp and masks 5 and 5 on both axes and the extent 0.0 to 31.0. */
    {"hudpt", {0xfd180000, TEXEL_ADDRESS, 0xf5180000, 0x07094250, 0xf3000000, 0x073ff000,
               0xf5181000, 0x00094250, 0xf2000000, 0x0007c07c}, 10},
    /* The overlay of screen_drawOverlay (the second multiplayer recording, picture task 15,540 and
       on), the game's words in its order without its syncs (gDPLoadTextureBlockS): IA8 64 x 64
       from one LOADBLOCK of 2,048 16-bit texels without a line step into tile 7, then tile 0 with
       line 8 words, no clamp and no mirror, masks 6 on both axes and the extent 0.0 to 63.0. */
    {"overlay", {0xfd700000, TEXEL_ADDRESS, 0xf5700000, 0x07018060, 0xf3000000, 0x077ff000,
                 0xf5681000, 0x00018060, 0xf2000000, 0x000fc0fc}, 10},
    /* The skull of a finished racer (the second multiplayer recording, picture task
       42,868 and on): RGBA32 32 x 32, line 8 words, a clamp and mask 0 on both axes, the
       extent 0.0 to 31.0. The tile words are the game's. The load is that of hudpt. */
    {"skull", {0xfd180000, TEXEL_ADDRESS, 0xf5180000, 0x07080200, 0xf3000000, 0x073ff000,
               0xf5181000, 0x00080200, 0xf2000000, 0x0007c07c}, 10},
};
enum { IA8, RGBA16, RGBA32, IA16, IA8W32, IA8W32O, I8FONT, LT292, LT292O, LT292E, LT292T16, LT292T32O, LT292T32E,
       LT292ANY, LT292FRAC, BLK292, CI4TLUT, BUBBLE, I8W32, I8W64O, RGBA32O, I8GLYPH, RGBA16W32O, RGBA32W16, IA16W64,
       I4W16, I8W16, I8W16X8, I8W8X16, RIPPLE16, IA16W16, RGBA16W64, STRIP257, STRIP37, STRIP37P1, STRIP37P16, STRIP37P32, STRIP37END, TWOCOMB780, TWOCOMB1212, RGBA32W16X16, HOVERRGBA32, HOVERIA8, HBRGBA32, HBCI4,
       ENVI8W64, AA12IA8, HUDCI4, STRIP233, STRIP233R2, HUDPT, OVERLAY, SKULL };

static unsigned layoutWords(unsigned layout) {
    return layouts[layout].count;
}

typedef struct {
    char name[48];
    uint32_t modeHigh, modeLow, combineHigh, combineLow, primitive, environment, primitiveDepth;
    uint16_t color, depth;
    uint8_t coverage, delta;
    uint32_t seed;
    unsigned layout;
    uint32_t rect[4]; /* the RDP words of the rectangle: lower right, tile and upper left, S and T, steps */
    unsigned left, top, right, bottom; /* the scissor in whole pixels: 0, 0, WIDTH and HEIGHT unless set */
    /* A second rectangle after a pipe sync, as screen_drawOverlay draws two: its environment and its four RDP words.
       0 in second[1] for none, so the case line of every other case is the one from before the field. */
    uint32_t second[5];
} Case;

static Case cases[MAX_CASES];
static unsigned caseCount;

static Case *add(const char *name, uint32_t mh, uint32_t ml, uint32_t ch, uint32_t cl, unsigned layout) {
    if (caseCount == MAX_CASES) {
        fprintf(stderr, "too many cases\n");
        exit(2);
    }
    Case *k = &cases[caseCount++];
    memset(k, 0, sizeof *k);
    snprintf(k->name, sizeof k->name, "%s", name);
    k->modeHigh = mh;
    k->modeLow = ml;
    k->combineHigh = ch;
    k->combineLow = cl;
    k->layout = layout;
    k->primitive = 0xc8641eff;
    k->environment = 0x24b46a5f;
    k->primitiveDepth = 0x40000000;
    k->color = 0x4210 | 1;
    k->coverage = 3;
    k->depth = 0xfffc;
    k->seed = 3;
    k->right = WIDTH;
    k->bottom = HEIGHT;
    return k;
}

/* The scissor of a case in whole pixels. A case that sets no scissor draws with 0, 0, WIDTH and HEIGHT, and its line
   names no scissor, so its input hash is the one from before the field. */
static void scissor(Case *k, unsigned left, unsigned top, unsigned right, unsigned bottom) {
    k->left = left;
    k->top = top;
    k->right = right;
    k->bottom = bottom;
}

static int hasScissor(const Case *k) {
    return k->left || k->top || k->right != WIDTH || k->bottom != HEIGHT;
}

/* The rectangle from (x0, y0) to (x1, y1) in quarter pixels, with S and T
   in s10.5 and the steps in s5.10, as gSPTextureRectangle sends them. */
static void rect(Case *k, unsigned x0, unsigned y0, unsigned x1, unsigned y1, uint32_t s, uint32_t t,
                 uint32_t ds, uint32_t dt) {
    k->rect[0] = 0xe4000000 | (x1 << 12) | y1;
    k->rect[1] = (x0 << 12) | y0;
    k->rect[2] = ((s & 0xffff) << 16) | (t & 0xffff);
    k->rect[3] = ((ds & 0xffff) << 16) | (dt & 0xffff);
}

/* A fill rectangle (G_FILLRECT) from (x0, y0) to (x1, y1) in quarter pixels: two RDP words. */
static void fillRect(Case *k, unsigned x0, unsigned y0, unsigned x1, unsigned y1) {
    k->rect[0] = 0xf6000000 | (x1 << 12) | y1;
    k->rect[1] = (x0 << 12) | y0;
    k->rect[2] = k->rect[3] = 0;
}

static int isFill(const Case *k) {
    return (k->rect[0] >> 24) == 0xf6;
}

/* Packed depth words whose expanded depth is nearest to the value. */
static uint16_t packed(unsigned depth) {
    unsigned best = 0, bestDistance = ~0u;
    for (unsigned word = 0; word < 65536; word += 4) {
        unsigned value = port_rasterExpandZ(word);
        unsigned distance = value > depth ? value - depth : depth - value;
        if (distance < bestDistance) {
            best = word;
            bestDistance = distance;
        }
    }
    return (uint16_t)best;
}

/* Memory colours and coverage: the default, and empty, partly covered and
   bright memory. */
static const struct { uint16_t color; uint8_t coverage; const char *name; } memories[] = {
    {0x4211, 3, "m7"}, {0x4210, 0, "m0"}, {0xa52c, 1, "m1"}, {0xfffe, 3, "m3"}, {0x0843, 2, "m6"},
};

static void memory(Case *k, unsigned i) {
    k->color = memories[i].color;
    k->coverage = memories[i].coverage;
}

/* 002c0f 00504844 / 30b261 ff67ffff: the shadow blob of Windy and Cog Land.
   PRIMITIVE * TEXEL0 for colour and alpha, FORCE_BL alpha blend, clamp
   coverage without antialiasing, magic square and pattern dither, no depth.
   The game sends whole-pixel edges, primitive 0x00000040 and steps from
   0x0145 to 0x0713 along S and 0x0415 to 0x160d along T. */
static void shadowCases(void) {
    static const struct { unsigned x0, y0, x1, y1; uint32_t s, t, ds, dt; const char *name; } geometry[] = {
        {8, 4, 120, 60, 0x2009, 0x2014, 0x01c4, 0x0582, "a"},       /* the game's most common steps */
        {0, 0, 128, 64, 0x2003, 0x200c, 0x0713, 0x160d, "b"},       /* the largest steps, the whole area */
        {40, 8, 200, 56, 0x2000, 0x2023, 0x0145, 0x0415, "c"},      /* the smallest steps, past the right edge */
        {12, 20, 100, 96, 0x2060, 0x2300, 0x03cf, 0x1088, "d"},     /* past the bottom edge, T past the tile */
        {4, 4, 8, 8, 0x2009, 0x2029, 0x0400, 0x0400, "e"},          /* one pixel */
        {16, 8, 124, 52, 0x1f80, 0x1fd0, 0x0291, 0x085d, "f"},      /* S and T start before the tile */
    };
    static const uint32_t primitives[] = {0x00000040, 0x000000ff, 0x00000000, 0x6a3cd17f, 0xffffffc0};
    char name[48];
    for (unsigned g = 0; g < sizeof geometry / sizeof geometry[0]; g++)
        for (unsigned p = 0; p < sizeof primitives / sizeof primitives[0]; p++)
            for (unsigned m = 0; m < 2; m++) {
                snprintf(name, sizeof name, "shadow-%s-p%u-%s", geometry[g].name, p, memories[m ? 2 : 0].name);
                Case *k = add(name, MAGIC_PATTERN, 0x00504844, 0x30b261, 0xff67ffff, IA8);
                k->primitive = primitives[p];
                k->environment = 0;
                k->primitiveDepth = 0x79590000;
                memory(k, m ? 2 : 0);
                rect(k, geometry[g].x0, geometry[g].y0, geometry[g].x1, geometry[g].y1, geometry[g].s, geometry[g].t,
                     geometry[g].ds, geometry[g].dt);
            }
    for (unsigned m = 0; m < sizeof memories / sizeof memories[0]; m++) {
        snprintf(name, sizeof name, "shadow-mem-%s", memories[m].name);
        Case *k = add(name, MAGIC_PATTERN, 0x00504844, 0x30b261, 0xff67ffff, IA8);
        k->primitive = 0x00000040;
        k->environment = 0;
        memory(k, m);
        rect(k, 8, 4, 120, 60, 0x2009, 0x2014, 0x01c4, 0x0582);
    }
}

/* 002caf 00504244 / 119623 ff2fffff: the Windy sprites. TEXEL0 * PRIMITIVE,
   FORCE_BL alpha blend, full coverage, noise dither, no depth. The game
   sends whole-pixel edges, environment 0x000000ff, primitive alpha 0 to 255
   and steps near 0x0800. */
static void windySpriteCases(void) {
    static const struct { unsigned x0, y0, x1, y1; uint32_t s, t, ds, dt; const char *name; } geometry[] = {
        {8, 0, 68, 64, 0x2000, 0x200e, 0x0814, 0x0814, "a"},        /* 15 x 16 */
        {40, 4, 140, 60, 0x2015, 0x200c, 0x07cd, 0x07cd, "b"},      /* past the right edge */
        {0, 20, 96, 100, 0x2002, 0x2019, 0x080c, 0x080c, "c"},      /* past the bottom edge */
        {20, 8, 24, 12, 0x2007, 0x2018, 0x0800, 0x0800, "d"},       /* one pixel */
        {4, 4, 124, 60, 0x201c, 0x200b, 0x07f4, 0x07f4, "e"},       /* the whole area but one column */
    };
    static const uint32_t primitives[] = {0xffffffff, 0xffffffa5, 0xffffff59, 0xffffff00, 0xfffffff8};
    static const uint32_t seeds[] = {3, 0x1234567, 0x9abcdef0};
    char name[48];
    for (unsigned g = 0; g < sizeof geometry / sizeof geometry[0]; g++)
        for (unsigned p = 0; p < sizeof primitives / sizeof primitives[0]; p++)
            for (unsigned m = 0; m < 2; m++) {
                snprintf(name, sizeof name, "wsprite-%s-p%u-%s", geometry[g].name, p, memories[m ? 1 : 0].name);
                Case *k = add(name, 0x002caf, ALPHA_BLEND, 0x119623, 0xff2fffff, RGBA16);
                k->primitive = primitives[p];
                k->environment = 0x000000ff;
                k->primitiveDepth = 0x5f680000;
                k->seed = seeds[(g + p + m) % 3];
                memory(k, m ? 1 : 0);
                rect(k, geometry[g].x0, geometry[g].y0, geometry[g].x1, geometry[g].y1, geometry[g].s, geometry[g].t,
                     geometry[g].ds, geometry[g].dt);
            }
    for (unsigned m = 0; m < sizeof memories / sizeof memories[0]; m++) {
        snprintf(name, sizeof name, "wsprite-mem-%s", memories[m].name);
        Case *k = add(name, 0x002caf, ALPHA_BLEND, 0x119623, 0xff2fffff, RGBA16);
        k->primitive = 0xffffffa5;
        k->environment = 0x000000ff;
        k->seed = 0x55aa55aa;
        memory(k, m);
        rect(k, 8, 0, 68, 64, 0x2000, 0x200e, 0x0814, 0x0814);
    }
}

/* 002caf 005049dc / ff97ff ff2cfe7f: the Cog Land sparks. TEXEL0, alpha
   TEXEL0 * PRIMITIVE, the othermode of the accepted 129a25 particle:
   antialiased translucent primitive depth, wrap coverage, colour on
   coverage, noise dither. The game sends fractional edges, rectangles of
   1.75 to 4 pixels, steps of 9 to 18 texels per pixel, flipped from S or T
   0x03e0, and environment 0. */
static void sparkCases(void) {
    static const struct { uint32_t s, t, ds, dt; } steps[] = {
        {0, 0, 0x35a4, 0x377d}, {0, 0x03e0, 0x2428, 0xd773}, {0x03e0, 0, 0xd94e, 0x258f},
        {0x03e0, 0x03e0, 0xdc65, 0xdccc}, {0, 0, 0x4a06, 0x47cc}, {0, 0, 0x23d4, 0x2428},
    };
    static const uint32_t primitives[] = {0x00000085, 0x000000be, 0x00000064, 0x000000ff, 0x00000000};
    char name[48];
    unsigned n = 0;
    /* Each fraction of each edge, with sizes of 1.75 to 4 pixels. */
    for (unsigned f = 0; f < 16; f++)
        for (unsigned size = 0; size < 3; size++) {
            static const unsigned sizes[] = {7, 13, 16};
            unsigned x0 = 4 + 24 * (f & 3) + (f & 3), y0 = 4 + 16 * size + (f >> 2);
            unsigned x1 = x0 + sizes[size] + (f >> 2), y1 = y0 + sizes[size] + (f & 3);
            snprintf(name, sizeof name, "spark-f%u-s%u", f, size);
            Case *k = add(name, 0x002caf, 0x005049dc, 0xff97ff, 0xff2cfe7f, RGBA32);
            k->primitive = primitives[n % 4];
            k->environment = 0;
            k->primitiveDepth = 0x76870000;
            k->seed = 0x3000 + n;
            memory(k, n % 5);
            rect(k, x0, y0, x1, y1, steps[n % 6].s, steps[n % 6].t, steps[n % 6].ds, steps[n % 6].dt);
            n++;
        }
    /* Memory coverage 0 to 7 at the far plane, and the depth window: memory
       nearer, equal, a little farther and far, over full and partial memory. */
    for (unsigned cvg = 0; cvg < 8; cvg++) {
        snprintf(name, sizeof name, "spark-cvg%u", cvg);
        Case *k = add(name, 0x002caf, 0x005049dc, 0xff97ff, 0xff2cfe7f, RGBA32);
        k->primitive = 0x000000a2;
        k->environment = 0;
        k->primitiveDepth = 0x76870000;
        k->color = (uint16_t)(0x5a52 | (cvg >> 2));
        k->coverage = (uint8_t)(cvg & 3);
        k->seed = 0x77 + cvg;
        rect(k, 5, 6, 118, 58, 0, 0, 0x0b00, 0x0b00);
    }
    static const int offsets[] = {-4096, -8, 0, 8, 4096};
    for (unsigned o = 0; o < sizeof offsets / sizeof offsets[0]; o++)
        for (unsigned m = 0; m < 2; m++) {
            snprintf(name, sizeof name, "spark-z%d-%s", offsets[o], memories[m ? 2 : 0].name);
            Case *k = add(name, 0x002caf, 0x005049dc, 0xff97ff, 0xff2cfe7f, RGBA32);
            k->primitive = 0x000000be;
            k->environment = 0;
            k->primitiveDepth = 0x76870000;
            k->depth = packed((unsigned)((int)(((k->primitiveDepth >> 16) & 0x7fff) << 3) + offsets[o]));
            memory(k, m ? 2 : 0);
            k->seed = 0x4100 + o;
            rect(k, 9, 6, 107, 51, 0x03e0, 0, 0xdc65, 0x2428);
        }
    for (unsigned p = 0; p < sizeof primitives / sizeof primitives[0]; p++) {
        snprintf(name, sizeof name, "spark-p%u", p);
        Case *k = add(name, 0x002caf, 0x005049dc, 0xff97ff, 0xff2cfe7f, RGBA32);
        k->primitive = primitives[p];
        k->environment = 0;
        k->primitiveDepth = 0x76870000;
        k->seed = 0x5100 + p;
        rect(k, 2, 1, 126, 63, 0, 0, 0x0400, 0x0800);
    }
}

/* 002caf 00504874 / 119623 ff2fffff: the Windy sprites of windySpriteCases
   with translucent depth compare and update of the primitive depth, clamp
   coverage without antialiasing. The geometries of windySpriteCases with five
   primitive colours; the depth window (memory nearer, one step nearer,
   equal, one step farther, farther and far) over two memories; memory
   coverage 0 to 7; each memory; and primitive depths of other exponents. */
static void depthSpriteCases(void) {
    static const struct { unsigned x0, y0, x1, y1; uint32_t s, t, ds, dt; const char *name; } geometry[] = {
        {8, 0, 68, 64, 0x2000, 0x200e, 0x0814, 0x0814, "a"},
        {40, 4, 140, 60, 0x2015, 0x200c, 0x07cd, 0x07cd, "b"},
        {0, 20, 96, 100, 0x2002, 0x2019, 0x080c, 0x080c, "c"},
        {20, 8, 24, 12, 0x2007, 0x2018, 0x0800, 0x0800, "d"},
        {4, 4, 124, 60, 0x201c, 0x200b, 0x07f4, 0x07f4, "e"},
    };
    static const uint32_t primitives[] = {0xffffffff, 0xffffffa5, 0xffffff59, 0xffffff00, 0xfffffff8};
    static const int offsets[] = {-4096, -8, -1, 0, 1, 8, 4096};
    static const uint32_t depths[] = {0x00100000, 0x40000000, 0x7ff00000};
    char name[48];
    for (unsigned g = 0; g < sizeof geometry / sizeof geometry[0]; g++)
        for (unsigned p = 0; p < sizeof primitives / sizeof primitives[0]; p++) {
            snprintf(name, sizeof name, "zsprite-%s-p%u", geometry[g].name, p);
            Case *k = add(name, 0x002caf, 0x00504874, 0x119623, 0xff2fffff, RGBA16);
            k->primitive = primitives[p];
            k->environment = 0x000000ff;
            k->primitiveDepth = 0x5f680000;
            k->seed = 0x6100 + 5 * g + p;
            memory(k, (g + p) % 2);
            rect(k, geometry[g].x0, geometry[g].y0, geometry[g].x1, geometry[g].y1, geometry[g].s, geometry[g].t,
                 geometry[g].ds, geometry[g].dt);
        }
    for (unsigned o = 0; o <= sizeof offsets / sizeof offsets[0]; o++)
        for (unsigned m = 0; m < 2; m++) {
            int far = o == sizeof offsets / sizeof offsets[0];
            snprintf(name, sizeof name, "zsprite-%s%d-%s", far ? "far" : "z", far ? 0 : offsets[o],
                     memories[m ? 2 : 0].name);
            Case *k = add(name, 0x002caf, 0x00504874, 0x119623, 0xff2fffff, RGBA16);
            k->primitive = 0xffffffa5;
            k->environment = 0x000000ff;
            k->primitiveDepth = 0x5f680000;
            memory(k, m ? 2 : 0);
            k->depth = far ? 0xfffc : packed((unsigned)((int)(((k->primitiveDepth >> 16) & 0x7fff) << 3) + offsets[o]));
            k->delta = (uint8_t)(m ? 3 : 0);
            k->seed = 0x6200 + 2 * o + m;
            rect(k, 4, 4, 124, 60, 0x201c, 0x200b, 0x07f4, 0x07f4);
        }
    for (unsigned cvg = 0; cvg < 8; cvg++) {
        snprintf(name, sizeof name, "zsprite-cvg%u", cvg);
        Case *k = add(name, 0x002caf, 0x00504874, 0x119623, 0xff2fffff, RGBA16);
        k->primitive = 0xffffffa5;
        k->environment = 0x000000ff;
        k->primitiveDepth = 0x5f680000;
        k->color = (uint16_t)(0x5a52 | (cvg >> 2));
        k->coverage = (uint8_t)(cvg & 3);
        k->seed = 0x6300 + cvg;
        rect(k, 8, 0, 68, 64, 0x2000, 0x200e, 0x0814, 0x0814);
    }
    for (unsigned m = 0; m < sizeof memories / sizeof memories[0]; m++) {
        snprintf(name, sizeof name, "zsprite-mem-%s", memories[m].name);
        Case *k = add(name, 0x002caf, 0x00504874, 0x119623, 0xff2fffff, RGBA16);
        k->primitive = 0xffffff80;
        k->environment = 0x000000ff;
        k->primitiveDepth = 0x5f680000;
        k->seed = 0x6400 + m;
        memory(k, m);
        rect(k, 8, 0, 68, 64, 0x2000, 0x200e, 0x0814, 0x0814);
    }
    for (unsigned d = 0; d < sizeof depths / sizeof depths[0]; d++) {
        snprintf(name, sizeof name, "zsprite-prim%u", d);
        Case *k = add(name, 0x002caf, 0x00504874, 0x119623, 0xff2fffff, RGBA16);
        k->primitive = 0xffffffd0;
        k->environment = 0x000000ff;
        k->primitiveDepth = depths[d];
        k->seed = 0x6500 + d;
        rect(k, 4, 4, 124, 60, 0x201c, 0x200b, 0x07f4, 0x07f4);
    }
}

/* Controls: accepted modes from the attract comparison, drawn the same way. */
static void controlCases(void) {
    char name[48];
    for (unsigned i = 0; i < 4; i++) {
        snprintf(name, sizeof name, "control-particle-%u", i);
        Case *k = add(name, 0x002caf, 0x005049dc, 0x129a25, 0xff37ffff, IA16);
        k->primitive = 0;
        k->environment = i & 1 ? 0xffffff66 : 0xffffffff;
        k->primitiveDepth = 0x6b600000;
        k->seed = 0x6100 + i;
        memory(k, i);
        rect(k, 3 + i, 2 + 2 * i, 37 + 9 * i, 33 + 5 * i, i & 2 ? 0x01e0 : 0, 0, i & 2 ? 0xfd23 : 0x0263, 0x0263);
    }
}

/* Sprite modes whose othermode is accepted with another combiner. Each gets
   the game's tile, steps and colours: edge fractions (or whole pixels),
   flips, memory coverage 0 to 7 and the depth window of its othermode. */
static void sameOthermodeCases(void) {
    static const struct {
        uint32_t mh, ml, ch, cl, primitive, environment;
        unsigned layout;
        int whole; /* the game sends whole-pixel edges with S and T at 256.0 */
        const char *name;
    } modes[] = {
        {0x002caf, 0x00504354, 0xff9bff, 0xff34fe7f, 0, 0x000000c6, RGBA32, 0, "envsave"},
        {0x002caf, 0x00504354, 0x30b261, 0x5566ff7f, 0xffffffa4, 0xffffff00, IA8W32O, 1, "lerpsave"},
        {0x002caf, 0x00504354, 0x129a25, 0xff37ffff, 0, 0xffffff99, IA16, 0, "envsave2"},
        {0x002caf, 0x0050435c, 0x129a25, 0xff37ffff, 0, 0xffffffcc, IA16, 0, "aaenvsave"},
        /* The lens flare: the othermode of the sparks with the magic square
           and pattern dither */
        {MAGIC_PATTERN, 0x005049dc, 0x30b261, 0x5566ff7f, 0x866a3cbe, 0, IA8W32O, 1, "flare"},
        /* lerpsave with the TLUT bit and a CI4 texture (Barn to Cog Land) */
        {0x00acaf, 0x00504354, 0x30b261, 0x5566ff7f, 0xffffffff, 0, CI4TLUT, 1, "lerptlut"},
        /* (PRIMITIVE - ENVIRONMENT) * TEXEL0 + ENVIRONMENT with alpha TEXEL0 *
           ENVIRONMENT, an I8 tile, fractional edges and flips (Barn to Cog
           Land task 10,874: primitive d4aa0800, environment alpha 0xb2 to
           0xf9) */
        {0x002caf, 0x00504354, 0x309a61, 0x5536ff7f, 0xd4aa0800, 0x150400b2, I8W32, 0, "lerpenv"},
    };
    static const uint32_t flips[][4] = {
        {0, 0, 0x0b15, 0x0ae0}, {0x03e0, 0x03e0, 0xf40b, 0xea25}, {0, 0x03e0, 0x0f61, 0xf4b9}, {0x03e0, 0, 0xf1ba, 0x1369},
    };
    char name[48];
    for (unsigned i = 0; i < sizeof modes / sizeof modes[0]; i++) {
        unsigned n = 0;
        for (unsigned f = 0; f < (modes[i].whole ? 4u : 16u); f++) {
            unsigned fx = modes[i].whole ? 0 : f & 3, fy = modes[i].whole ? 0 : f >> 2;
            unsigned x0 = 4 + 8 * f + fx, y0 = 4 + 4 * (f & 3) + fy, x1 = x0 + (modes[i].whole ? 24 : 22) + 4 * (f & 1) + fy,
                     y1 = y0 + (modes[i].whole ? 28 : 25) + fx;
            snprintf(name, sizeof name, "%s-f%u", modes[i].name, f);
            Case *k = add(name, modes[i].mh, modes[i].ml, modes[i].ch, modes[i].cl, modes[i].layout);
            k->primitive = modes[i].primitive;
            k->environment = modes[i].environment;
            k->primitiveDepth = 0x77d40000;
            k->seed = 0x7000 + 16 * i + f;
            memory(k, f % 5);
            if (modes[i].whole) rect(k, x0, y0, x1, y1, 0x2000 + 5 * f, 0x2002 + 7 * f, 0x0bcf - 0x80 * f, 0x0bb3 - 0x90 * f);
            else rect(k, x0, y0, x1, y1, flips[n % 4][0], flips[n % 4][1], flips[n % 4][2], flips[n % 4][3]);
            n++;
        }
        for (unsigned cvg = 0; cvg < 8; cvg++) {
            snprintf(name, sizeof name, "%s-cvg%u", modes[i].name, cvg);
            Case *k = add(name, modes[i].mh, modes[i].ml, modes[i].ch, modes[i].cl, modes[i].layout);
            k->primitive = modes[i].primitive;
            k->environment = modes[i].environment;
            k->primitiveDepth = 0x77d40000;
            k->color = (uint16_t)(0x5a52 | (cvg >> 2));
            k->coverage = (uint8_t)(cvg & 3);
            k->seed = 0x7400 + 8 * i + cvg;
            unsigned edge = modes[i].whole ? 0 : 1;
            rect(k, 8 + edge, 4 + 2 * edge, 112 + edge, 56 + 3 * edge, modes[i].whole ? 0x2004 : 0, modes[i].whole ? 0x2008 : 0,
                 0x0600, 0x0700);
        }
        static const int offsets[] = {-4096, -8, 0, 8, 4096};
        for (unsigned o = 0; o < sizeof offsets / sizeof offsets[0]; o++)
            for (unsigned m = 0; m < 2; m++) {
                snprintf(name, sizeof name, "%s-z%d-%s", modes[i].name, offsets[o], memories[m ? 2 : 0].name);
                Case *k = add(name, modes[i].mh, modes[i].ml, modes[i].ch, modes[i].cl, modes[i].layout);
                k->primitive = modes[i].primitive;
                k->environment = modes[i].environment;
                k->primitiveDepth = 0x77d40000;
                k->depth = packed((unsigned)((int)(((k->primitiveDepth >> 16) & 0x7fff) << 3) + offsets[o]));
                memory(k, m ? 2 : 0);
                k->seed = 0x7800 + 16 * i + 2 * o + m;
                unsigned edge = modes[i].whole ? 0 : 2;
                if (modes[i].whole) rect(k, 8, 4, 104, 52, 0x2010, 0x2004, 0x0700, 0x0680);
                else rect(k, 9 + edge, 6, 107, 51 + edge, 0x03e0, 0, 0xf900, 0x0680);
            }
    }
}

/* Text in tile 3: PRIMITIVE, alpha PRIMITIVE * TEXEL0, as the font
   rectangles of picture.c, in two othermodes that picture.c does not
   accept: 002c0f 00504244 (magic square and pattern dither, full coverage)
   and 002c3f 00504844 (no dither, clamp coverage). The game sends whole-pixel
   edges, steps 0x0400 and T from 0 to 0x1c. */
static void textCases(void) {
    static const struct { uint32_t mh, ml; const char *name; } modes[] = {
        {MAGIC_PATTERN, ALPHA_BLEND, "text0f"}, {MAGIC_NONE, 0x00504844, "text3f"},
    };
    static const struct { unsigned x0, y0, x1, y1; uint32_t t; } geometry[] = {
        {8, 4, 48, 44, 0x000d}, {20, 8, 52, 52, 0x0009}, {60, 0, 108, 44, 0x001c}, {100, 16, 148, 60, 0x0003},
        {4, 20, 52, 64, 0},
    };
    static const uint32_t primitives[] = {0x00000000, 0xffffffff, 0x80ff40c0, 0x3060a040};
    char name[48];
    for (unsigned i = 0; i < sizeof modes / sizeof modes[0]; i++)
        for (unsigned g = 0; g < sizeof geometry / sizeof geometry[0]; g++)
            for (unsigned p = 0; p < sizeof primitives / sizeof primitives[0]; p++) {
                snprintf(name, sizeof name, "%s-g%u-p%u", modes[i].name, g, p);
                Case *k = add(name, modes[i].mh, modes[i].ml, 0xffb3ff, 0xff65feff, I8FONT);
                k->primitive = primitives[p];
                k->environment = 0;
                k->primitiveDepth = 0x79590000;
                memory(k, (g + p) % 5);
                rect(k, geometry[g].x0, geometry[g].y0, geometry[g].x1, geometry[g].y1, 0, geometry[g].t, 0x0400, 0x0400);
                k->rect[1] |= 3u << 24;
            }
}

/* The text of 002c0f 00504244 / ffb3ff ff65feff (PRIMITIVE, alpha PRIMITIVE * TEXEL0, magic
   square and pattern dither, full coverage without antialiasing, the alpha blend) with fractional edges, as
   Windy task 16,318 sends them: from (121.5, 34.0) to (130.5, 45.0), S 0, T 0x19, steps 1.0, the glyph of
   tile 3. The cases: the game's rectangle moved into the table's area, each fraction of each edge, four
   primitive colours over five memories, T from 0 to 0x1f, and memory coverage 0 to 7. */
static void textFractionCases(void) {
    static const uint32_t primitives[] = {0xffffffff, 0x00000000, 0x80ff40c0, 0x3060a040};
    const uint32_t mh = MAGIC_PATTERN, ml = ALPHA_BLEND, ch = 0xffb3ff, cl = 0xff65feff;
    char name[48];
    for (unsigned p = 0; p < sizeof primitives / sizeof primitives[0]; p++)
        for (unsigned m = 0; m < sizeof memories / sizeof memories[0]; m++) {
            snprintf(name, sizeof name, "textfrac-game-p%u-%s", p, memories[m].name);
            Case *k = add(name, mh, ml, ch, cl, I8GLYPH);
            k->primitive = primitives[p];
            k->environment = 0;
            k->primitiveDepth = 0x79590000;
            memory(k, m);
            rect(k, 4 * 5 + 2, 4 * 2, 4 * 14 + 2, 4 * 13, 0, 0x19, 0x0400, 0x0400);
            k->rect[1] |= 3u << 24;
        }
    for (unsigned f = 0; f < 16; f++) {
        unsigned x0 = 4 + 9 * (f & 3), y0 = 2 + 4 * (f >> 3) + (f >> 2);
        unsigned x1 = x0 + 4 * 10 + 3 - (f & 3), y1 = y0 + 4 * 11 + ((f >> 2) & 3) - (f >> 3);
        snprintf(name, sizeof name, "textfrac-f%u", f);
        Case *k = add(name, mh, ml, ch, cl, I8GLYPH);
        k->primitive = primitives[f % 4];
        k->environment = 0;
        k->primitiveDepth = 0x79590000;
        memory(k, f % 5);
        rect(k, x0, y0, x1, y1, 0, 0x19, 0x0400, 0x0400);
        k->rect[1] |= 3u << 24;
    }
    static const uint32_t ts[] = {0, 0x03, 0x09, 0x0d, 0x10, 0x1c, 0x1f};
    for (unsigned i = 0; i < sizeof ts / sizeof ts[0]; i++) {
        snprintf(name, sizeof name, "textfrac-t%u", ts[i]);
        Case *k = add(name, mh, ml, ch, cl, I8GLYPH);
        k->primitive = primitives[i % 3 == 2 ? 2 : 0];
        k->environment = 0;
        k->primitiveDepth = 0x79590000;
        memory(k, i % 5);
        rect(k, 4 * 3 + 2, 4 * 1 + 1, 4 * 20 + 2, 4 * 14 + 3, 0, ts[i], 0x0400, 0x0400);
        k->rect[1] |= 3u << 24;
    }
    for (unsigned cvg = 0; cvg < 8; cvg++) {
        snprintf(name, sizeof name, "textfrac-cvg%u", cvg);
        Case *k = add(name, mh, ml, ch, cl, I8GLYPH);
        k->primitive = 0xffffff80 + 0x10 * cvg;
        k->environment = 0;
        k->primitiveDepth = 0x79590000;
        k->color = (uint16_t)(0x5a52 | (cvg >> 2));
        k->coverage = (uint8_t)(cvg & 3);
        rect(k, 9 + (cvg & 3), 6 + (cvg >> 1), 50 + 3 * (cvg & 1), 50 + (cvg >> 1), 0, 0x19, 0x0400, 0x0400);
        k->rect[1] |= 3u << 24;
    }
}

/* 000cff 0f0a4000 / ffffff fffcf279: screen_blurImage copies a strip of
   the screen into the z-buffer image. TEXEL0, point sampled, no dither,
   the blender passes IN, clamp coverage without antialiasing, no depth.
   The game sends the whole 128 x 16 tile from S and T 0 with steps 0x0400
   and whole-pixel edges. The cases move S and T across the tile and past
   its extent, with fractions and other steps. */
static void blurCases(void) {
    static const struct { unsigned x0, y0, x1, y1; uint32_t s, t, ds, dt; const char *name; } geometry[] = {
        {0, 0, 128, 64, 0, 0, 0x0400, 0x0400, "a"},                 /* the game's form */
        {0, 0, 128, 64, 0x0400, 0, 0x0400, 0x0400, "b"},            /* from S 32 */
        {0, 0, 128, 64, 0x0c00, 0, 0x0400, 0x0400, "c"},            /* to S 127 */
        {0, 0, 128, 64, 0x0e00, 0, 0x0400, 0x0400, "d"},            /* past S 127 */
        {0, 0, 128, 64, 0x0200, 0x0100, 0x0400, 0x0400, "e"},       /* past T 15 */
        {0, 0, 128, 64, 0xff80, 0xffc0, 0x0400, 0x0400, "f"},       /* before S and T 0 */
        {0, 0, 128, 64, 0x0010, 0x0008, 0x0400, 0x0400, "g"},       /* S 0.5, T 0.25 */
        {0, 0, 128, 64, 0x0018, 0x0004, 0x0200, 0x0200, "h"},       /* half steps */
        {0, 0, 128, 64, 0x0007, 0x000b, 0x0600, 0x0500, "i"},       /* steps 1.5 and 1.25 */
        {16, 8, 80, 40, 0x0005, 0x0013, 0x0400, 0x0400, "j"},       /* inside the area */
        {0, 0, 128, 64, 0x0fe0, 0x01e0, 0xfc00, 0xfc00, "k"},       /* flipped from 127 and 15 */
        {8, 4, 136, 72, 0x0300, 0, 0x0400, 0x0400, "l"},            /* past the right and bottom edges */
    };
    char name[48];
    for (unsigned g = 0; g < sizeof geometry / sizeof geometry[0]; g++) {
        snprintf(name, sizeof name, "blur-%s", geometry[g].name);
        Case *k = add(name, 0x000cff, 0x0f0a4000, DECAL, LT292);
        k->primitive = 0xffffffc3;
        k->environment = 0x000000ff;
        memory(k, g % 5);
        rect(k, geometry[g].x0, geometry[g].y0, geometry[g].x1, geometry[g].y1, geometry[g].s, geometry[g].t,
             geometry[g].ds, geometry[g].dt);
    }
    /* The strips with an origin: S and T from the origin (the game's form),
       past the extent, before the origin, and with fractions. */
    static const struct { unsigned layout; uint32_t s, t; const char *name; } strips[] = {
        {LT292O, 0x1000, 0x0100, "o"}, {LT292E, 0x2000, 0x0080, "e"},
    };
    static const struct { int32_t s, t; uint32_t ds, dt; const char *name; } offsets[] = {
        {0, 0, 0x0400, 0x0400, "a"}, {0x0e00, 0x0100, 0x0400, 0x0400, "past"}, {-0x80, -0x40, 0x0400, 0x0400, "before"},
        {0x0011, 0x0009, 0x0500, 0x0300, "frac"},
    };
    for (unsigned i = 0; i < 2; i++)
        for (unsigned o = 0; o < sizeof offsets / sizeof offsets[0]; o++) {
            snprintf(name, sizeof name, "blur-%s-%s", strips[i].name, offsets[o].name);
            Case *k = add(name, 0x000cff, 0x0f0a4000, DECAL, strips[i].layout);
            k->primitive = 0xffffffc3;
            k->environment = 0x000000ff;
            memory(k, (i + o) % 5);
            rect(k, 0, 0, 128, 64, strips[i].s + (uint32_t)offsets[o].s, strips[i].t + (uint32_t)offsets[o].t,
                 offsets[o].ds, offsets[o].dt);
        }
    for (unsigned m = 0; m < sizeof memories / sizeof memories[0]; m++) {
        snprintf(name, sizeof name, "blur-mem-%s", memories[m].name);
        Case *k = add(name, 0x000cff, 0x0f0a4000, DECAL, LT292);
        memory(k, m);
        rect(k, 0, 0, 128, 64, 0x0200, 0x0020, 0x0400, 0x0400);
    }
}

/* 002c0f 005049dc / 30b261 5566ff7f: the lens flare of Barn to Cog Land and
   the Barn wooden box. The game sends IA8 32 x 32 at 256.0, whole-pixel
   edges, S and T near 256.0, steps 0x06a7, environment 0 and primitive
   0x866a3cbe. The cases vary the primitive colour and alpha. */
static void flareCases(void) {
    static const uint32_t primitives[] = {0x866a3cbe, 0x866a3c00, 0x866a3c40, 0xffffffff, 0x20c0e080};
    char name[48];
    for (unsigned p = 0; p < sizeof primitives / sizeof primitives[0]; p++)
        for (unsigned m = 0; m < 2; m++) {
            snprintf(name, sizeof name, "flare-p%u-%s", p, memories[m ? 2 : 0].name);
            Case *k = add(name, MAGIC_PATTERN, 0x005049dc, 0x30b261, 0x5566ff7f, IA8W32O);
            k->primitive = primitives[p];
            k->environment = 0;
            k->primitiveDepth = 0x7e6d0000;
            memory(k, m ? 2 : 0);
            rect(k, 12, 0, 84, 64, 0x2028, 0x2025, 0x06a7, 0x06a7);
        }
}

/* The blur strips at the game's later origins (T 16 and 32) and at an
   origin that the game does not send (S 44, T 23), each from the origin,
   past the extent, before the origin and with fractions, as blur-o-* and
   blur-e-*. Two stops: a fractional origin, and the same unmasked tile in
   a pair with the three-point filter (002caf 00504244 / 119623 ff2fffff),
   where the clamp is not measured. */
static void blurOriginCases(void) {
    static const struct { unsigned layout; uint32_t s, t; const char *name; } strips[] = {
        {LT292T16, 0x0000, 0x0200, "t16"}, {LT292T32O, 0x1000, 0x0400, "t32o"}, {LT292T32E, 0x2000, 0x0400, "t32e"},
        {LT292ANY, 0x0580, 0x02e0, "any"},
    };
    static const struct { int32_t s, t; uint32_t ds, dt; const char *name; } offsets[] = {
        {0, 0, 0x0400, 0x0400, "a"}, {0x0e00, 0x0100, 0x0400, 0x0400, "past"}, {-0x80, -0x40, 0x0400, 0x0400, "before"},
        {0x0011, 0x0009, 0x0500, 0x0300, "frac"},
    };
    char name[48];
    for (unsigned i = 0; i < sizeof strips / sizeof strips[0]; i++)
        for (unsigned o = 0; o < sizeof offsets / sizeof offsets[0]; o++) {
            snprintf(name, sizeof name, "blur-%s-%s", strips[i].name, offsets[o].name);
            Case *k = add(name, 0x000cff, 0x0f0a4000, DECAL, strips[i].layout);
            k->primitive = 0xffffffc3;
            k->environment = 0x000000ff;
            memory(k, (i + o) % 5);
            rect(k, 0, 0, 128, 64, strips[i].s + (uint32_t)offsets[o].s, strips[i].t + (uint32_t)offsets[o].t,
                 offsets[o].ds, offsets[o].dt);
        }
    Case *k = add("blur-stop-frac", 0x000cff, 0x0f0a4000, DECAL, LT292FRAC);
    k->primitive = 0xffffffc3;
    k->environment = 0x000000ff;
    rect(k, 0, 0, 128, 64, 0, 0, 0x0400, 0x0400);
    k = add("blur-stop-filter", 0x002caf, ALPHA_BLEND, 0x119623, 0xff2fffff, LT292);
    rect(k, 0, 0, 128, 64, 0, 0, 0x0400, 0x0400);
}

/* 000cff 00504340 / 11fe23 fffff7fb: screen_drawImage puts the blurred
   strip back (Windy task 7,288). TEXEL0 * PRIMITIVE, alpha PRIMITIVE, the
   alpha blend, coverage save, point sampled, no dither, no depth. The game
   sends the whole strip, 292 x 4 pixels from (0, 0), S and T 0, steps 1.0,
   primitive 0xffffffc8. The area is 32 pixels wide, so the cases start S
   at 0, 128 and 260, read T and S past the extent, and vary the primitive,
   the memory and its coverage. */
static void drawImageCases(void) {
    static const struct { uint32_t s, t; unsigned y1; const char *name; } geometry[] = {
        {0, 0, 16, "a"}, {0x1000, 0, 16, "s128"}, {0x2080, 0, 16, "s260"}, {0, 0, 64, "past-t"},
        {0x2080, 0x0020, 64, "past-st"},
    };
    static const uint32_t primitives[] = {0xffffffc8, 0xffffff00, 0xffffff80, 0xffffffff, 0x80c040c8};
    char name[48];
    for (unsigned g = 0; g < sizeof geometry / sizeof geometry[0]; g++)
        for (unsigned p = 0; p < sizeof primitives / sizeof primitives[0]; p++) {
            snprintf(name, sizeof name, "drawimage-%s-p%u", geometry[g].name, p);
            Case *k = add(name, 0x000cff, 0x00504340, 0x11fe23, 0xfffff7fb, BLK292);
            k->primitive = primitives[p];
            k->environment = 0;
            memory(k, (g + p) % 5);
            rect(k, 0, 0, 1168, geometry[g].y1, geometry[g].s, geometry[g].t, 0x0400, 0x0400);
        }
    for (unsigned cvg = 0; cvg < 8; cvg++) {
        snprintf(name, sizeof name, "drawimage-cvg%u", cvg);
        Case *k = add(name, 0x000cff, 0x00504340, 0x11fe23, 0xfffff7fb, BLK292);
        k->primitive = 0xffffffc8;
        k->environment = 0;
        k->color = (uint16_t)(0x5a52 | (cvg >> 2));
        k->coverage = (uint8_t)(cvg & 3);
        rect(k, 0, 0, 1168, 16, 0x0400, 0, 0x0400, 0x0400);
    }
}

/* 00acaf 00504354 / 30b261 5566ff7f in the game's form (Barn to Cog Land
   task 13,159): 23 x 23 pixels with whole-pixel edges, S 256.72, T 257.03,
   steps 0x0549, primitive 0xffffffff, environment 0, primitive depth
   0x724f0000. The cases vary the primitive colour and the memory. */
static void flareTlutCases(void) {
    static const uint32_t primitives[] = {0xffffffff, 0xffffff00, 0xffffff80, 0x866a3cbe, 0x20c0e040};
    char name[48];
    for (unsigned p = 0; p < sizeof primitives / sizeof primitives[0]; p++)
        for (unsigned m = 0; m < 2; m++) {
            snprintf(name, sizeof name, "flaretlut-p%u-%s", p, memories[m ? 2 : 0].name);
            Case *k = add(name, 0x00acaf, 0x00504354, 0x30b261, 0x5566ff7f, CI4TLUT);
            k->primitive = primitives[p];
            k->environment = 0;
            k->primitiveDepth = 0x724f0000;
            k->seed = 0x7c00 + 2 * p + m;
            memory(k, m ? 2 : 0);
            rect(k, 16, 0, 108, 92, 0x2017, 0x2021, 0x0549, 0x0549);
        }
}

/* 002caf 00504840 / ffffff fffcf279 (Cog Land task 5,292): TEXEL0 for
   colour and alpha, the alpha blend with memory (FORCE_BL, IN times IN
   alpha plus memory times one minus alpha), clamp coverage without
   antialiasing, noise dither, bilinear filter, no depth. The game draws the
   RGBA32 32 x 32 tile at 32 x 32 pixels with whole-pixel edges, S and T 0
   and steps 0x03f8, past the right edge of the scissor. The cases draw the
   top and the bottom half of the tile, past the right edge of the area,
   wholly outside it, and with steps 1.0 and 2.0, over each memory. */
static void decalSpriteCases(void) {
    static const struct { unsigned x0, y0, x1, y1; uint32_t s, t, ds, dt; const char *name; } geometry[] = {
        {0, 0, 128, 64, 0, 0, 0x03f8, 0x03f8, "a"},
        {0, 0, 128, 64, 0, 0x0200, 0x03f8, 0x03f8, "t16"},
        {40, 8, 200, 60, 0, 0, 0x03f8, 0x03f8, "past"},
        {136, 0, 264, 64, 0, 0, 0x03f8, 0x03f8, "out"},
        {4, 4, 124, 60, 0x0010, 0x0020, 0x0400, 0x0400, "step1"},
        {0, 0, 128, 64, 0x0000, 0x0000, 0x0800, 0x0800, "step2"},
    };
    char name[48];
    unsigned n = 0;
    for (unsigned g = 0; g < sizeof geometry / sizeof geometry[0]; g++)
        for (unsigned m = 0; m < sizeof memories / sizeof memories[0]; m++) {
            snprintf(name, sizeof name, "decalsprite-%s-%s", geometry[g].name, memories[m].name);
            Case *k = add(name, 0x002caf, 0x00504840, DECAL, RGBA32);
            k->primitive = 0;
            k->environment = 0;
            k->seed = 0x5290 + n++;
            memory(k, m);
            rect(k, geometry[g].x0, geometry[g].y0, geometry[g].x1, geometry[g].y1, geometry[g].s, geometry[g].t,
                 geometry[g].ds, geometry[g].dt);
        }
    for (unsigned cvg = 0; cvg < 8; cvg++) {
        snprintf(name, sizeof name, "decalsprite-cvg%u", cvg);
        Case *k = add(name, 0x002caf, 0x00504840, DECAL, RGBA32);
        k->primitive = 0;
        k->environment = 0;
        k->color = (uint16_t)(0x5a52 | (cvg >> 2));
        k->coverage = (uint8_t)(cvg & 3);
        k->seed = 0x52a0 + cvg;
        rect(k, 0, 0, 128, 64, 0, 0, 0x03f8, 0x03f8);
    }
    /* Fractional edges (Cog Land and Barn to Cog Land send them in other
       tasks): each fraction of each edge, 3 to 9 pixels wide, as spark-*. */
    for (unsigned f = 0; f < 16; f++)
        for (unsigned size = 0; size < 2; size++) {
            static const unsigned sizes[] = {13, 37};
            unsigned x0 = 4 + 28 * (f & 3) + (f & 3), y0 = 2 + 24 * size + (f >> 2);
            unsigned x1 = x0 + sizes[size] + (f >> 2), y1 = y0 + sizes[size] / 2 + (f & 3);
            snprintf(name, sizeof name, "decalsprite-f%u-s%u", f, size);
            Case *k = add(name, 0x002caf, 0x00504840, DECAL, RGBA32);
            k->primitive = 0;
            k->environment = 0;
            k->seed = 0x52b0 + 2 * f + size;
            memory(k, (f + size) % 5);
            rect(k, x0, y0, x1, y1, 0x0011 * f, 0x0007 * f, 0x03f8 + 0x40 * size, 0x03f8 - 0x30 * size);
        }
    /* Fractional edges over memory coverage 0 to 7. The
       clamp without antialiasing adds the samples to memory coverage. */
    for (unsigned cvg = 0; cvg < 8; cvg++) {
        snprintf(name, sizeof name, "decalsprite-fcvg%u", cvg);
        Case *k = add(name, 0x002caf, 0x00504840, DECAL, RGBA32);
        k->primitive = 0;
        k->environment = 0;
        k->color = (uint16_t)(0x5a52 | (cvg >> 2));
        k->coverage = (uint8_t)(cvg & 3);
        k->seed = 0x52d0 + cvg;
        rect(k, 9 + (cvg & 3), 6 + (cvg >> 1), 101 + 3 * (cvg & 1), 47 + (cvg >> 1), 0x0013 * cvg, 0x0005 * cvg, 0x03f8, 0x03f8);
    }
}

/* 002c0f 00504344 / ffb3ff ff65feff (Barn to Cog Land task 14,773): the
   text combiner (PRIMITIVE, alpha PRIMITIVE * TEXEL0) with magic square and
   pattern dither, the alpha blend, the coverage save and the primitive depth
   without a depth test. The game draws an I8 64 x 64 tile with whole-pixel
   edges, S and T near 256.0 and steps 2.0 and 4.0, primitive ffffff13. The
   cases vary the size, the start, the steps, the primitive and the memory,
   with memory coverage 0 to 7. */
static void saveTextCases(void) {
    static const struct { unsigned x0, y0, x1, y1; uint32_t s, t, ds, dt; } geometry[] = {
        {596, 156, 720, 280, 0x203d, 0x2001, 0x07f8, 0x07f8}, {576, 328, 636, 388, 0x2054, 0x2002, 0x0ff0, 0x0ff0},
        {8, 4, 120, 60, 0x201b, 0x2004, 0x07f8, 0x07f8},      {40, 8, 104, 56, 0x2000, 0x2000, 0x0400, 0x0400},
        {12, 16, 140, 64, 0x2100, 0x2080, 0x0200, 0x0300},
    };
    static const uint32_t primitives[] = {0xffffff13, 0xffffffff, 0x80ff40c0, 0x00000000};
    char name[48];
    for (unsigned g = 0; g < sizeof geometry / sizeof geometry[0]; g++)
        for (unsigned p = 0; p < sizeof primitives / sizeof primitives[0]; p++) {
            snprintf(name, sizeof name, "savetext-g%u-p%u", g, p);
            Case *k = add(name, MAGIC_PATTERN, 0x00504344, 0xffb3ff, 0xff65feff, I8W64O);
            k->primitive = primitives[p];
            k->environment = 0;
            k->primitiveDepth = 0x00488360;
            k->seed = 0x1477 + 4 * g + p;
            memory(k, (g + p) % 5);
            /* Moved into the table's 32 x 16 area (the edges modulo 32 and 16 pixels), at most 30 x 14 pixels. */
            unsigned x0 = geometry[g].x0 % 128, y0 = geometry[g].y0 % 64;
            unsigned x1 = x0 + (geometry[g].x1 - geometry[g].x0 > 120 ? 120 : geometry[g].x1 - geometry[g].x0);
            unsigned y1 = y0 + (geometry[g].y1 - geometry[g].y0 > 56 ? 56 : geometry[g].y1 - geometry[g].y0);
            rect(k, x0, y0, x1, y1, geometry[g].s, geometry[g].t, geometry[g].ds, geometry[g].dt);
        }
    for (unsigned cvg = 0; cvg < 8; cvg++) {
        snprintf(name, sizeof name, "savetext-cvg%u", cvg);
        Case *k = add(name, MAGIC_PATTERN, 0x00504344, 0xffb3ff, 0xff65feff, I8W64O);
        k->primitive = 0xffffff13 + 0x20 * cvg;
        k->environment = 0;
        k->primitiveDepth = 0x00488360;
        k->color = (uint16_t)(0x5a52 | (cvg >> 2));
        k->coverage = (uint8_t)(cvg & 3);
        k->seed = 0x14a0 + cvg;
        rect(k, 8, 4, 112, 56, 0x2010, 0x2008, 0x07f8, 0x07f8);
    }
}

/* 002c3f 00504844 / ffb3ff ff64fe7f (Windy task 14,361 and 1,705 later Windy tasks): TEXEL0, alpha
   PRIMITIVE * TEXEL0, no dither, the alpha blend, clamp coverage without antialiasing, the primitive depth
   without a depth test. The game draws an RGBA32 32 x 32 tile at 256.0 over 222 x 31 pixels from (12.75,
   18.0), S 257.0 and T 256.9, steps 1.0, primitive 0. The cases: the game's start fractions in the table's
   area, each fraction of each edge, the steps 0.5 and 2.0 and a flip, five primitive colours over five
   memories, and memory coverage 0 to 7 with fractional edges. */
static void alphaTexelCases(void) {
    static const uint32_t primitives[] = {0x00000000, 0xffffffff, 0x80ff40c0, 0x3060a040, 0xffffff13};
    char name[48];
    for (unsigned p = 0; p < sizeof primitives / sizeof primitives[0]; p++)
        for (unsigned m = 0; m < sizeof memories / sizeof memories[0]; m++) {
            snprintf(name, sizeof name, "alphatex-game-p%u-%s", p, memories[m].name);
            Case *k = add(name, MAGIC_NONE, 0x00504844, 0xffb3ff, 0xff64fe7f, RGBA32O);
            k->primitive = primitives[p];
            k->environment = 0;
            k->primitiveDepth = 0x00488360;
            k->seed = 0x1436 + 5 * p + m;
            memory(k, m);
            rect(k, 0x33, 8, 127, 60, 0x2020, 0x201d, 0x0400, 0x0400);
        }
    for (unsigned f = 0; f < 16; f++) {
        unsigned x0 = 4 + 24 * (f & 3) + (f & 3), y0 = 2 + 12 * (f >> 3) + (f >> 2);
        unsigned x1 = x0 + 21 + (f >> 2), y1 = y0 + 13 + (f & 3);
        snprintf(name, sizeof name, "alphatex-f%u", f);
        Case *k = add(name, MAGIC_NONE, 0x00504844, 0xffb3ff, 0xff64fe7f, RGBA32O);
        k->primitive = primitives[1 + f % 4];
        k->environment = 0;
        k->primitiveDepth = 0x00488360;
        k->seed = 0x1460 + f;
        memory(k, f % 5);
        rect(k, x0, y0, x1, y1, 0x2011 + 0x0010 * f, 0x2007 + 0x0008 * f, 0x0400, 0x0400);
    }
    static const struct { uint32_t s, t, ds, dt; const char *name; } steps[] = {
        {0x2000, 0x2000, 0x0200, 0x0200, "half"}, {0x2000, 0x2000, 0x0800, 0x0800, "double"},
        {0x23e0, 0x2000, 0xfc00, 0x0400, "flips"}, {0x2000, 0x23e0, 0x0400, 0xfc00, "flipt"},
        {0x1f00, 0x1f80, 0x0400, 0x0400, "before"},
    };
    for (unsigned i = 0; i < sizeof steps / sizeof steps[0]; i++) {
        snprintf(name, sizeof name, "alphatex-%s", steps[i].name);
        Case *k = add(name, MAGIC_NONE, 0x00504844, 0xffb3ff, 0xff64fe7f, RGBA32O);
        k->primitive = primitives[1];
        k->environment = 0;
        k->primitiveDepth = 0x00488360;
        k->seed = 0x1470 + i;
        memory(k, i % 5);
        rect(k, 6, 3, 117, 57, steps[i].s, steps[i].t, steps[i].ds, steps[i].dt);
    }
    for (unsigned cvg = 0; cvg < 8; cvg++) {
        snprintf(name, sizeof name, "alphatex-cvg%u", cvg);
        Case *k = add(name, MAGIC_NONE, 0x00504844, 0xffb3ff, 0xff64fe7f, RGBA32O);
        k->primitive = 0xffffff80 + 0x10 * cvg;
        k->environment = 0;
        k->primitiveDepth = 0x00488360;
        k->color = (uint16_t)(0x5a52 | (cvg >> 2));
        k->coverage = (uint8_t)(cvg & 3);
        k->seed = 0x1480 + cvg;
        rect(k, 9 + (cvg & 3), 6 + (cvg >> 1), 101 + 3 * (cvg & 1), 47 + (cvg >> 1), 0x2013 + 0x10 * cvg, 0x2005, 0x0400, 0x0400);
    }
}

/* 002caf 005041c8 / 129a25 ff37ffff (Cog Land task 17,933 and 127 later Cog Land tasks): TEXEL0 *
   ENVIRONMENT for colour and alpha, noise dither, antialiased, wrap coverage, colour on coverage, the
   alpha blend, no depth. The game draws the RGBA32 32 x 32 tile at extent 0 over 55 x 19 pixels from
   (3.0, 99.25), flipped: S and T 31.0 with steps -3.03 and -1.64, environment ffffff88. The cases: the
   game's form in the table's area, each fraction of each edge in two sizes, flips on each axis, five
   environment colours over five memories, and memory coverage 0 to 7. */
static void envSpriteCases(void) {
    static const uint32_t environments[] = {0xffffff88, 0xffffffff, 0xffffff00, 0x80ff40c0, 0x3060a040};
    char name[48];
    for (unsigned e = 0; e < sizeof environments / sizeof environments[0]; e++)
        for (unsigned m = 0; m < sizeof memories / sizeof memories[0]; m++) {
            snprintf(name, sizeof name, "envsprite-game-e%u-%s", e, memories[m].name);
            Case *k = add(name, 0x002caf, 0x005041c8, 0x129a25, 0xff37ffff, RGBA32);
            k->primitive = 0;
            k->environment = environments[e];
            k->seed = 0x1793 + 5 * e + m;
            memory(k, m);
            rect(k, 12, 13, 125, 50, 0x03e0, 0x03e0, 0xf3e2, 0xf975);
        }
    for (unsigned f = 0; f < 16; f++)
        for (unsigned size = 0; size < 2; size++) {
            static const unsigned sizes[] = {13, 37};
            unsigned x0 = 4 + 28 * (f & 3) + (f & 3), y0 = 2 + 24 * size + (f >> 2);
            unsigned x1 = x0 + sizes[size] + (f >> 2), y1 = y0 + sizes[size] / 2 + (f & 3);
            snprintf(name, sizeof name, "envsprite-f%u-s%u", f, size);
            Case *k = add(name, 0x002caf, 0x005041c8, 0x129a25, 0xff37ffff, RGBA32);
            k->primitive = 0;
            k->environment = environments[(f + size) % 5];
            k->seed = 0x17a0 + 2 * f + size;
            memory(k, (f + size) % 5);
            rect(k, x0, y0, x1, y1, 0x03e0 - 0x0011 * f, 0x0007 * f, size ? 0xf3e2 : 0x0800, size ? 0x0400 : 0xf975);
        }
    for (unsigned cvg = 0; cvg < 8; cvg++) {
        snprintf(name, sizeof name, "envsprite-cvg%u", cvg);
        Case *k = add(name, 0x002caf, 0x005041c8, 0x129a25, 0xff37ffff, RGBA32);
        k->primitive = 0;
        k->environment = 0xffffff88 + 0x10 * cvg;
        k->color = (uint16_t)(0x5a52 | (cvg >> 2));
        k->coverage = (uint8_t)(cvg & 3);
        k->seed = 0x17c0 + cvg;
        rect(k, 9 + (cvg & 3), 6 + (cvg >> 1), 101 + 3 * (cvg & 1), 47 + (cvg >> 1), 0x03e0, 0x03e0 - 0x13 * cvg, 0xf3e2, 0xf975);
    }
}

/* 102c0f 0c184244 / ffb5ff fffcfe38 (Cog Land task 1,152, hud_drawBubbles):
   two cycles. Cycle 0 gives TEXEL0 and alpha PRIMITIVE * TEXEL1, cycle 1
   passes COMBINED. The blender passes IN in cycle 0 and blends with memory
   by alpha in cycle 1 (FORCE_BL), full coverage, magic square and pattern
   dither, bilinear, no depth. The game draws 3 x 3 pixels with whole-pixel
   edges from S and T 258.34 with steps 6.83, primitive 0x000000ff, and
   flips some bubbles. The cases vary the size, the steps, the flips, the
   primitive alpha and the memory. */
static void bubbleCases(void) {
    static const struct { unsigned x0, y0, x1, y1; uint32_t s, t, ds, dt; const char *name; } geometry[] = {
        {0, 0, 12, 12, 0x204b, 0x204b, 0x1b4e, 0x1b4e, "game"},
        {4, 4, 124, 60, 0x2000, 0x2000, 0x0400, 0x0400, "step1"},
        {0, 0, 128, 64, 0x2011, 0x2025, 0x0200, 0x0200, "half"},
        {8, 0, 104, 64, 0x2007, 0x2003, 0x0800, 0x0855, "step2"},
        {0, 0, 128, 64, 0x23e0, 0x2000, 0xfc00, 0x0400, "flips"},
        {0, 0, 128, 64, 0x2000, 0x21f0, 0x0400, 0xfbd0, "flipt"},
        {40, 8, 200, 60, 0x2000, 0x2100, 0x0400, 0x0400, "past"},
    };
    static const uint32_t primitives[] = {0x000000ff, 0x00000080, 0x00000000, 0xc8641e40};
    char name[48];
    unsigned n = 0;
    for (unsigned g = 0; g < sizeof geometry / sizeof geometry[0]; g++)
        for (unsigned p = 0; p < sizeof primitives / sizeof primitives[0]; p++) {
            snprintf(name, sizeof name, "bubble-%s-p%u", geometry[g].name, p);
            Case *k = add(name, 0x102c0f, 0x0c184244, 0xffb5ff, 0xfffcfe38, BUBBLE);
            k->primitive = primitives[p];
            k->environment = 0;
            memory(k, n++ % 5);
            rect(k, geometry[g].x0, geometry[g].y0, geometry[g].x1, geometry[g].y1, geometry[g].s, geometry[g].t,
                 geometry[g].ds, geometry[g].dt);
        }
    for (unsigned cvg = 0; cvg < 8; cvg++) {
        snprintf(name, sizeof name, "bubble-cvg%u", cvg);
        Case *k = add(name, 0x102c0f, 0x0c184244, 0xffb5ff, 0xfffcfe38, BUBBLE);
        k->primitive = 0x000000ff;
        k->environment = 0;
        k->color = (uint16_t)(0x5a52 | (cvg >> 2));
        k->coverage = (uint8_t)(cvg & 3);
        rect(k, 4, 4, 124, 60, 0x2000, 0x2000, 0x0400, 0x0400);
    }
}

/* 002caf 00504354 / 129625 332dfeff, (TEXEL0 - PRIMITIVE) * ENVIRONMENT + PRIMITIVE and alpha
   TEXEL0 * PRIMITIVE, in the othermode of envsave (noise dither, the coverage save, depth compare with the
   primitive depth): Windy task 24,356, the game's RGBA32 32 x 32 clamped tile at 0, fractional edges, both steps
   negative from 31.0 (primitive 00000089, environment ffffff00). Environment and primitive colours over the five
   memories, sizes, flips and fractions, memory coverage 0 to 7 and the depth window. */
static void lerpRgba32Cases(void) {
    static const uint32_t primitives[] = {0x00000089, 0x406080ff, 0xff200010, 0x80808040, 0x00000000};
    static const uint32_t environments[] = {0xffffff00, 0x80c0ff00, 0x000000ff, 0x40204080, 0xffffffff};
    static const int offsets[] = {-4096, -8, 0, 8, 4096};
    const uint32_t mh = 0x002caf, ml = 0x00504354, ch = 0x129625, cl = 0x332dfeff;
    char name[48];
    for (unsigned e = 0; e < 5; e++)
        for (unsigned m = 0; m < sizeof memories / sizeof memories[0]; m++) {
            snprintf(name, sizeof name, "lerp32-game-e%u-%s", e, memories[m].name);
            Case *k = add(name, mh, ml, ch, cl, RGBA32);
            k->primitive = primitives[(e + m) % 5];
            k->environment = environments[e];
            k->primitiveDepth = 0x77d40000;
            k->seed = 0x2435 + 5 * e + m;
            memory(k, m);
            rect(k, 13, 9, 123, 59, 0x03e0, 0x03e0, 0xfcd9, 0xfcd9);
        }
    for (unsigned f = 0; f < 16; f++)
        for (unsigned size = 0; size < 2; size++) {
            static const unsigned sizes[] = {13, 37};
            unsigned x0 = 4 + 28 * (f & 3) + (f & 3), y0 = 2 + 24 * size + (f >> 2);
            unsigned x1 = x0 + sizes[size] + (f >> 2), y1 = y0 + sizes[size] / 2 + (f & 3);
            snprintf(name, sizeof name, "lerp32-f%u-s%u", f, size);
            Case *k = add(name, mh, ml, ch, cl, RGBA32);
            k->primitive = primitives[(f + size) % 5];
            k->environment = environments[(f + 2 * size) % 5];
            k->primitiveDepth = 0x77d40000;
            k->seed = 0x2460 + 2 * f + size;
            memory(k, (f + size) % 5);
            rect(k, x0, y0, x1, y1, 0x03e0 - 0x0011 * f, 0x0007 * f, size ? 0xfcd9 : 0x0800, size ? 0x0400 : 0xfcd9);
        }
    for (unsigned cvg = 0; cvg < 8; cvg++) {
        snprintf(name, sizeof name, "lerp32-cvg%u", cvg);
        Case *k = add(name, mh, ml, ch, cl, RGBA32);
        k->primitive = 0x00000089 + 0x10 * cvg;
        k->environment = 0xffffff00;
        k->primitiveDepth = 0x77d40000;
        k->color = (uint16_t)(0x5a52 | (cvg >> 2));
        k->coverage = (uint8_t)(cvg & 3);
        k->seed = 0x2480 + cvg;
        rect(k, 9 + (cvg & 3), 6 + (cvg >> 1), 101 + 3 * (cvg & 1), 47 + (cvg >> 1), 0x03e0, 0x03e0 - 0x13 * cvg, 0xfcd9, 0xfcd9);
    }
    for (unsigned o = 0; o < sizeof offsets / sizeof offsets[0]; o++)
        for (unsigned m = 0; m < 2; m++) {
            snprintf(name, sizeof name, "lerp32-z%d-%s", offsets[o], memories[m ? 2 : 0].name);
            Case *k = add(name, mh, ml, ch, cl, RGBA32);
            k->primitive = 0x00000089;
            k->environment = 0xffffff00;
            k->primitiveDepth = 0x77d40000;
            k->depth = packed((unsigned)((int)(((k->primitiveDepth >> 16) & 0x7fff) << 3) + offsets[o]));
            memory(k, m ? 2 : 0);
            k->seed = 0x2490 + 2 * o + m;
            rect(k, 11, 6, 107, 53, 0x03e0, 0x03e0, 0xfcd9, 0xfcd9);
        }
}

/* 002c0f 00504354 / ffb3ff ff64fe7f, TEXEL0 and alpha PRIMITIVE * TEXEL0 (the alphatex combiner)
   with magic square and pattern dither, the coverage save and depth compare with the primitive depth: Windy task
   29,577 (and 67 later rectangles), the RGBA32 32 x 32 clamped tile at 256.0, whole-pixel edges, S and T 257.66
   and 258.97 with steps of 3.35 texels (primitive ffffffff, primitive depth 7b2e0000). Primitive colours over the
   five memories, steps and starts, memory coverage 0 to 7 and the depth window. */
static void saveAlphaTexelCases(void) {
    static const uint32_t primitives[] = {0xffffffff, 0x00000000, 0x80ff40c0, 0x3060a040, 0xffffff13};
    static const struct { uint32_t s, t, ds, dt; } steps[] = {
        {0x2035, 0x205f, 0x0d63, 0x0d63}, {0x2000, 0x2000, 0x0400, 0x0400}, {0x2000, 0x2000, 0x0200, 0x0200},
        {0x23e0, 0x2000, 0xfc00, 0x0400}, {0x1f00, 0x1f80, 0x0d63, 0x0d63}, {0x2011, 0x23d0, 0x0a00, 0xf300},
        {0x2100, 0x2080, 0x1800, 0x1400}, {0x2003, 0x2005, 0x0123, 0x0321},
    };
    static const int offsets[] = {-4096, -8, 0, 8, 4096};
    const uint32_t mh = MAGIC_PATTERN, ml = 0x00504354, ch = 0xffb3ff, cl = 0xff64fe7f;
    char name[48];
    for (unsigned p = 0; p < sizeof primitives / sizeof primitives[0]; p++)
        for (unsigned m = 0; m < sizeof memories / sizeof memories[0]; m++) {
            snprintf(name, sizeof name, "savealpha-game-p%u-%s", p, memories[m].name);
            Case *k = add(name, mh, ml, ch, cl, RGBA32O);
            k->primitive = primitives[p];
            k->primitiveDepth = 0x7b2e0000;
            k->seed = 0x2957 + 5 * p + m;
            memory(k, m);
            rect(k, 4 * 3, 4 * 2, 4 * 29, 4 * 14, 0x2035, 0x205f, 0x0d63, 0x0d63);
        }
    for (unsigned i = 0; i < sizeof steps / sizeof steps[0]; i++)
        for (unsigned size = 0; size < 2; size++) {
            snprintf(name, sizeof name, "savealpha-g%u-s%u", i, size);
            Case *k = add(name, mh, ml, ch, cl, RGBA32O);
            k->primitive = primitives[(i + size) % 5 == 1 ? 0 : (i + size) % 5];
            k->primitiveDepth = 0x7b2e0000;
            k->seed = 0x2980 + 2 * i + size;
            memory(k, (i + 2 * size) % 5);
            if (size) rect(k, 4 * 1, 4 * 1, 4 * 31, 4 * 15, steps[i].s, steps[i].t, steps[i].ds, steps[i].dt);
            else rect(k, 4 * (5 + i), 4 * 3, 4 * (13 + i), 4 * 11, steps[i].s, steps[i].t, steps[i].ds, steps[i].dt);
        }
    for (unsigned cvg = 0; cvg < 8; cvg++) {
        snprintf(name, sizeof name, "savealpha-cvg%u", cvg);
        Case *k = add(name, mh, ml, ch, cl, RGBA32O);
        k->primitive = 0xffffff80 + 0x10 * cvg;
        k->primitiveDepth = 0x7b2e0000;
        k->color = (uint16_t)(0x5a52 | (cvg >> 2));
        k->coverage = (uint8_t)(cvg & 3);
        k->seed = 0x29a0 + cvg;
        rect(k, 4 * (1 + (cvg & 3)), 4 * (1 + (cvg >> 2)), 4 * (25 + (cvg & 1)), 4 * 14, 0x2013 + 0x10 * cvg, 0x2005, 0x0d63, 0x0d63);
    }
    for (unsigned o = 0; o < sizeof offsets / sizeof offsets[0]; o++)
        for (unsigned m = 0; m < 2; m++) {
            snprintf(name, sizeof name, "savealpha-z%d-%s", offsets[o], memories[m ? 2 : 0].name);
            Case *k = add(name, mh, ml, ch, cl, RGBA32O);
            k->primitive = 0xffffffff;
            k->primitiveDepth = 0x7b2e0000;
            k->depth = packed((unsigned)((int)(((k->primitiveDepth >> 16) & 0x7fff) << 3) + offsets[o]));
            memory(k, m ? 2 : 0);
            k->seed = 0x29b0 + 2 * o + m;
            rect(k, 4 * 2, 4 * 1, 4 * 27, 4 * 13, 0x2035, 0x205f, 0x0d63, 0x0d63);
        }
}

/* 002c0f 0055307c / ffb3ff ff64fe7f, G_RM_AA_ZB_TEX_EDGE with the primitive depth: TEXEL0, alpha
   TEXEL0 * PRIMITIVE, magic square and pattern dither, antialiased opaque depth compare and update, image read,
   clamp coverage, coverage times alpha and alpha from coverage, the coverage blend (IN, IN_A, MEMORY, MEMORY_A)
   without FORCE_BL. The game's RGBA16 32 x 32 tile at 256.0 and whole-pixel edges (Windy to Barn Boys task 8,156:
   primitive ffffffff, primitive depths 0x5000, 0x6c64 and 0x7eb1 with dz 0, S and T 0x2003 0x207c with steps
   0x0085, and 0x202d 0x2090 with steps 0x15de). */
static void textureEdgeCases(void) {
    static const uint32_t primitives[] = {0xffffffff, 0xffffff80, 0x80ff40c0, 0xffffff13, 0x3060a0e0};
    static const uint32_t depths[] = {0x50000000, 0x6c640000, 0x7eb10000};
    static const struct { uint32_t s, t, ds, dt; } steps[] = {
        {0x2003, 0x207c, 0x0085, 0x0085}, {0x202d, 0x2090, 0x15de, 0x15de}, {0x2000, 0x2000, 0x0400, 0x0400},
        {0x2011, 0x2005, 0x0123, 0x0321}, {0x2100, 0x2080, 0x0a00, 0x0600}, {0x23e0, 0x2000, 0xfc00, 0x0400},
        {0x1f00, 0x1f80, 0x0d63, 0x0d63}, {0x2007, 0x23d0, 0x0300, 0xf300},
    };
    static const int offsets[] = {-4096, -8, 0, 8, 4096};
    const uint32_t mh = MAGIC_PATTERN, ml = 0x0055307c, ch = 0xffb3ff, cl = 0xff64fe7f;
    char name[48];
    for (unsigned p = 0; p < sizeof primitives / sizeof primitives[0]; p++)
        for (unsigned m = 0; m < sizeof memories / sizeof memories[0]; m++) {
            snprintf(name, sizeof name, "texedge-game-p%u-%s", p, memories[m].name);
            Case *k = add(name, mh, ml, ch, cl, RGBA16W32O);
            k->primitive = primitives[p];
            k->primitiveDepth = depths[(p + m) % 3];
            k->seed = 0x2b00 + 5 * p + m;
            memory(k, m);
            rect(k, 4 * 3, 4 * 1, 4 * 29, 4 * 15, 0x202d, 0x2090, 0x15de, 0x15de);
        }
    for (unsigned i = 0; i < sizeof steps / sizeof steps[0]; i++)
        for (unsigned size = 0; size < 2; size++) {
            snprintf(name, sizeof name, "texedge-g%u-s%u", i, size);
            Case *k = add(name, mh, ml, ch, cl, RGBA16W32O);
            k->primitive = primitives[(i + size) % 5 == 4 ? 0 : (i + size) % 5];
            k->primitiveDepth = depths[i % 3];
            k->seed = 0x2b40 + 2 * i + size;
            memory(k, (i + 2 * size) % 5);
            if (size) rect(k, 4 * 1, 4 * 1, 4 * 31, 4 * 15, steps[i].s, steps[i].t, steps[i].ds, steps[i].dt);
            else rect(k, 4 * (5 + i), 4 * 3, 4 * (13 + i), 4 * 11, steps[i].s, steps[i].t, steps[i].ds, steps[i].dt);
        }
    for (unsigned cvg = 0; cvg < 8; cvg++)
        for (unsigned delta = 0; delta < 2; delta++) {
            snprintf(name, sizeof name, "texedge-cvg%u-d%u", cvg, delta);
            Case *k = add(name, mh, ml, ch, cl, RGBA16W32O);
            k->primitive = 0xffffff40 + 0x18 * cvg;
            k->primitiveDepth = depths[cvg % 3];
            k->color = (uint16_t)(0x5a52 | (cvg >> 2));
            k->coverage = (uint8_t)(cvg & 3);
            /* The memory depth at the primitive depth, its dz exponent 0 or 13 to 15. */
            k->depth = (uint16_t)(packed(((k->primitiveDepth >> 16) & 0x7fff) << 3) | (delta ? 3 : 0));
            k->delta = (uint8_t)(delta ? 1 + cvg % 3 : 0);
            k->seed = 0x2b60 + 2 * cvg + delta;
            rect(k, 4 * (1 + (cvg & 3)), 4 * (1 + (cvg >> 2)), 4 * (25 + (cvg & 1)), 4 * 14, 0x2013 + 0x10 * cvg, 0x2005,
                 0x0d63, 0x0d63);
        }
    for (unsigned o = 0; o < sizeof offsets / sizeof offsets[0]; o++)
        for (unsigned m = 0; m < 3; m++) {
            snprintf(name, sizeof name, "texedge-z%d-%s", offsets[o], memories[m].name);
            Case *k = add(name, mh, ml, ch, cl, RGBA16W32O);
            k->primitive = m == 2 ? 0xffffff90 : 0xffffffff;
            k->primitiveDepth = 0x50000000;
            k->depth = packed((unsigned)((int)(((k->primitiveDepth >> 16) & 0x7fff) << 3) + offsets[o]));
            memory(k, m);
            k->seed = 0x2b80 + 3 * o + m;
            rect(k, 4 * 2, 4 * 1, 4 * 27, 4 * 13, 0x2003, 0x207c, 0x0285, 0x0385);
        }
    /* Over the image the earlier cases drew: memory colours with partial coverage and dz. */
    static const uint16_t colors[] = {0x0001, 0x7bde, 0xf801, 0x07c0, 0x003f};
    for (unsigned c = 0; c < sizeof colors / sizeof colors[0]; c++) {
        snprintf(name, sizeof name, "texedge-mem%u", c);
        Case *k = add(name, mh, ml, ch, cl, RGBA16W32O);
        k->primitive = 0xffffffc0;
        k->primitiveDepth = depths[c % 3];
        k->color = colors[c];
        k->coverage = (uint8_t)(c & 3);
        k->depth = (uint16_t)(packed(((k->primitiveDepth >> 16) & 0x7fff) << 3) + 4 * c) & ~3u;
        k->delta = (uint8_t)(c & 3);
        k->seed = 0x2ba0 + c;
        rect(k, 4 * 1, 4 * 2, 4 * 30, 4 * 14, 0x2035, 0x205f, 0x0d63, 0x0d63);
    }
    /* The near depth boundary: memory depth words one and two steps of the mantissa either side of the primitive
       depth (the depth window above packs -8, 0 and 8 to one word), over partly covered memory, at two primitive
       depths; then the dz exponents 1 to 3 of memory at the same word and one step behind. */
    static const uint32_t nearDepths[] = {0x50000000, 0x7eb10000};
    for (unsigned d = 0; d < 2; d++) {
        unsigned word = packed(((nearDepths[d] >> 16) & 0x7fff) << 3);
        for (int step = -2; step <= 2; step++)
            for (unsigned m = 0; m < 2; m++) {
                snprintf(name, sizeof name, "texedge-w%u-%c%d-%s", d, step < 0 ? 'n' : 'p', step < 0 ? -step : step,
                         memories[m ? 4 : 2].name);
                Case *k = add(name, mh, ml, ch, cl, RGBA16W32O);
                k->primitive = 0xffffffc0;
                k->primitiveDepth = nearDepths[d];
                memory(k, m ? 4 : 2);
                k->depth = (uint16_t)(word + 4 * step);
                k->seed = 0x2bc0 + 10 * d + 2 * (unsigned)(step + 2) + m;
                rect(k, 4 * 2, 4 * 1, 4 * 28, 4 * 14, 0x2011, 0x2005, 0x0123, 0x0321);
            }
        for (unsigned step = 0; step < 2; step++)
            for (unsigned e = 1; e < 4; e++) {
                snprintf(name, sizeof name, "texedge-w%u-p%u-dz%u", d, step, e);
                Case *k = add(name, mh, ml, ch, cl, RGBA16W32O);
                k->primitive = 0xffffffc0;
                k->primitiveDepth = nearDepths[d];
                memory(k, 2);
                k->depth = (uint16_t)(word + 4 * step);
                k->delta = (uint8_t)e;
                k->seed = 0x2be0 + 6 * d + 3 * step + e;
                rect(k, 4 * 2, 4 * 1, 4 * 28, 4 * 14, 0x2011, 0x2005, 0x0123, 0x0321);
            }
    }
}

/* TEXEL0, alpha TEXEL0 * ENVIRONMENT (the combiner of envsave) with noise dither in two
   othermodes of Windy to Barn Boys. The coverage save with depth compare and the pixel depth source (task 3,135
   and 125 later tasks: the RGBA32 16 x 64 tile, environment alpha 0xbe, fractional edges, S 0 and T 49.3 with
   steps 0.68 and 1.47), and antialiasing, wrap coverage and colour on coverage without depth (task 3,179 and 12
   later tasks: the IA16 64 x 32 tile, steps 0.65 and 0.88). Each case has its own noise seed. The game's form
   over the five memories with five environment alphas, sixteen positions, sizes and steps, memory coverage 0 to 7,
   spans across the right scissor, and for the depth mode the depth window of three primitive depths. */
static void saveTexelCases(void) {
    static const struct { uint32_t ml; unsigned layout, depth; uint32_t s, t, ds, dt; const char *name; } modes[] = {
        {0x00504350, RGBA32W16, 1, 0x0000, 0x062a, 0x02bb, 0x05e3, "savetex32"},
        {0x005041c8, IA16W64, 0, 0x0000, 0x0000, 0x029b, 0x0387, "aatex16"},
    };
    static const uint32_t environments[] = {0x000000be, 0x00000000, 0xffffff40, 0x406080ff, 0x80808080};
    static const uint32_t depths[] = {0x00000000, 0x40000000, 0x7fff0000};
    static const int offsets[] = {-4096, -8, 0, 8, 4096};
    const uint32_t mh = 0x002caf, ch = 0xff9bff, cl = 0xff34fe7f;
    char name[48];
    for (unsigned i = 0; i < sizeof modes / sizeof modes[0]; i++) {
        const uint32_t ml = modes[i].ml, salt = 0x3e00 + 0x100 * i;
        const unsigned layout = modes[i].layout;
        for (unsigned e = 0; e < sizeof environments / sizeof environments[0]; e++)
            for (unsigned m = 0; m < sizeof memories / sizeof memories[0]; m++) {
                snprintf(name, sizeof name, "%s-game-e%u-%s", modes[i].name, e, memories[m].name);
                Case *k = add(name, mh, ml, ch, cl, layout);
                k->environment = environments[e];
                k->primitive = 0;
                k->seed = salt + 5 * e + m;
                memory(k, m);
                rect(k, 10 + e, 3 + m, 98 + 3 * e, 41 + 4 * m, modes[i].s, modes[i].t, modes[i].ds, modes[i].dt);
            }
        for (unsigned f = 0; f < 16; f++) {
            unsigned x0 = 4 + 28 * (f & 3) + (f & 3), y0 = 2 + 24 * (f >> 3) + ((f >> 2) & 1) * 3;
            unsigned x1 = x0 + 13 + 9 * (f >> 2), y1 = y0 + 9 + 2 * (f & 3);
            snprintf(name, sizeof name, "%s-f%u", modes[i].name, f);
            Case *k = add(name, mh, ml, ch, cl, layout);
            k->environment = environments[f % 5];
            k->seed = salt + 0x20 + f;
            memory(k, (f + 1) % 5);
            rect(k, x0, y0, x1, y1, modes[i].s + 0x0013 * f, modes[i].t + 0x0021 * f,
                 f & 1 ? 0xfd45 : modes[i].ds + 0x40 * f, f & 2 ? 0xfc1d : modes[i].dt + 0x20 * f);
        }
        for (unsigned cvg = 0; cvg < 8; cvg++) {
            snprintf(name, sizeof name, "%s-cvg%u", modes[i].name, cvg);
            Case *k = add(name, mh, ml, ch, cl, layout);
            k->environment = 0x000000be + 0x08 * cvg;
            k->color = (uint16_t)(0x5a52 | (cvg >> 2));
            k->coverage = (uint8_t)(cvg & 3);
            k->seed = salt + 0x40 + cvg;
            rect(k, 9 + (cvg & 3), 6 + (cvg >> 1), 101 + 3 * (cvg & 1), 47 + (cvg >> 1), modes[i].s, modes[i].t,
                 modes[i].ds, modes[i].dt);
        }
        for (unsigned c = 0; c < 4; c++) {
            snprintf(name, sizeof name, "%s-right%u", modes[i].name, c);
            Case *k = add(name, mh, ml, ch, cl, layout);
            k->environment = environments[c];
            k->seed = salt + 0x50 + c;
            memory(k, c);
            rect(k, 70 + 5 * c, 5 + 3 * c, 128 + 10 * c + (c & 1), 37 + 5 * c, modes[i].s, modes[i].t, modes[i].ds,
                 modes[i].dt);
        }
        for (unsigned d = 0; modes[i].depth && d < sizeof depths / sizeof depths[0]; d++)
            for (unsigned o = 0; o < sizeof offsets / sizeof offsets[0]; o++)
                for (unsigned m = 0; m < 2; m++) {
                    snprintf(name, sizeof name, "%s-z%u-%d-%s", modes[i].name, d, offsets[o], memories[m ? 2 : 0].name);
                    Case *k = add(name, mh, ml, ch, cl, layout);
                    k->environment = environments[(d + o) % 5];
                    k->primitiveDepth = depths[d];
                    int target = (int)(((depths[d] >> 16) & 0x7fff) << 3) + offsets[o];
                    k->depth = packed((unsigned)(target < 0 ? 0 : target > 0x3ffff ? 0x3ffff : target));
                    memory(k, m ? 2 : 0);
                    k->seed = salt + 0x60 + 10 * d + 2 * o + m;
                    rect(k, 11, 6, 107, 53, modes[i].s, modes[i].t, modes[i].ds, modes[i].dt);
                }
    }
}

/* The pixel depth source of savetex32 (002caf 00504350 / ff9bff ff34fe7f, Windy to Barn Boys task 3,135 and on):
   a texture rectangle has no depth of its own, and the reference compares depth 0. Memory
   depth 0, 64, 128, 1,024, 0x20000 and 0x3fff8, over full and partial memory coverage, with the primitive depth 0
   and far (it must not matter), then memory depth 0 with four dz exponents over partial coverage. */
static void savePixelDepthCases(void) {
    static const unsigned depths[] = {0, 64, 128, 1024, 0x20000, 0x3fff8};
    static const uint32_t primitiveDepths[] = {0x00000000, 0x7fff0000};
    const uint32_t mh = 0x002caf, ml = 0x00504350, ch = 0xff9bff, cl = 0xff34fe7f;
    char name[48];
    unsigned n = 0;
    for (unsigned d = 0; d < sizeof depths / sizeof depths[0]; d++)
        for (unsigned p = 0; p < 2; p++)
            for (unsigned m = 0; m < 2; m++) {
                snprintf(name, sizeof name, "savetex32-zlow%u-p%u-%s", d, p, memories[m ? 2 : 0].name);
                Case *k = add(name, mh, ml, ch, cl, RGBA32W16);
                k->environment = 0x000000be;
                k->primitive = 0;
                k->primitiveDepth = primitiveDepths[p];
                memory(k, m ? 2 : 0);
                k->depth = packed(depths[d]);
                k->seed = 0x3f00 + n++;
                rect(k, 11, 6, 107, 53, 0x0000, 0x062a, 0x02bb, 0x05e3);
            }
    for (unsigned e = 0; e < 4; e++) {
        snprintf(name, sizeof name, "savetex32-zlow-dz%u", e);
        Case *k = add(name, mh, ml, ch, cl, RGBA32W16);
        k->environment = 0x000000be;
        k->primitive = 0;
        k->primitiveDepth = 0x7fff0000;
        memory(k, 2);
        k->depth = (uint16_t)(e ^ 1);
        k->delta = (uint8_t)(3 - e);
        k->seed = 0x3f00 + n++;
        rect(k, 11, 6, 107, 53, 0x0000, 0x062a, 0x02bb, 0x05e3);
    }
}

/* The other forms of savetex32 in Windy to Barn Boys tasks 3,135 to 3,273: the four step pairs with their
   environment alphas, rectangles that the game cuts at the top of the screen (y0 0, T started further on, heights
   0, 2.5, 6.5, 9.5 and 19), among them the zero-height rectangle of tasks 3,153 and 3,192, and rectangles across
   the bottom scissor (tasks 3,166 and 3,167). The noise word after each is in the hash. */
static void saveTexelFormCases(void) {
    static const struct { uint32_t step, environment; } forms[] = {
        {0x02bb05e3, 0xbe}, {0x027c0d21, 0x9a}, {0x03650c14, 0xbf}, {0x04360625, 0x98},
    };
    static const struct { unsigned y1; uint32_t t; } tops[] = {
        {0, 0x08d3}, {10, 0x06e4}, {26, 0x0521}, {38, 0x062a}, {62, 0x0170},
    };
    const uint32_t mh = 0x002caf, ml = 0x00504350, ch = 0xff9bff, cl = 0xff34fe7f;
    char name[48];
    unsigned n = 0;
    for (unsigned f = 0; f < 4; f++)
        for (unsigned m = 0; m < 2; m++) {
            snprintf(name, sizeof name, "savetex32-step%u-%s", f, memories[m ? 2 : 0].name);
            Case *k = add(name, mh, ml, ch, cl, RGBA32W16);
            k->environment = forms[f].environment;
            k->primitive = 0;
            memory(k, m ? 2 : 0);
            k->seed = 0x3f40 + n++;
            rect(k, 6 + 3 * f, 5 + f, 80 + 9 * f, 57 + 2 * f, 0x0000, 0x0000, forms[f].step >> 16, forms[f].step & 0xffff);
        }
    for (unsigned h = 0; h < sizeof tops / sizeof tops[0]; h++)
        for (unsigned f = 0; f < 2; f++) {
            snprintf(name, sizeof name, "savetex32-top%u-%u", h, f);
            Case *k = add(name, mh, ml, ch, cl, RGBA32W16);
            k->environment = forms[f + 1].environment;
            k->primitive = 0;
            memory(k, (h + f) % 5);
            k->seed = 0x3f40 + n++;
            rect(k, 14 + 3 * f, 0, 100 + 5 * f, tops[h].y1, 0x0000, tops[h].t, forms[f + 1].step >> 16,
                 forms[f + 1].step & 0xffff);
        }
    for (unsigned b = 0; b < 4; b++) {
        snprintf(name, sizeof name, "savetex32-bottom%u", b);
        Case *k = add(name, mh, ml, ch, cl, RGBA32W16);
        k->environment = forms[b].environment;
        k->primitive = 0;
        memory(k, b);
        k->seed = 0x3f40 + n++;
        rect(k, 22 + b, 31 + 3 * b, 115 + b, 64 + 9 * b + (b & 1) * 2, 0x0000, 0x0000, forms[b].step >> 16,
             forms[b].step & 0xffff);
    }
}

/* TEXEL0 for colour and alpha with noise dither, the alpha blend and full coverage, no depth (002caf 00504240 /
   ffffff fffcf279): eight rectangles in each of Windy to Barn Boys tasks 3,135 to 3,273, after savetex32. The
   game's RGBA32 32 x 32 tile (the layout rgba32), primitive and environment 0, 71.5 pixels wide with a half-pixel
   edge. The bottom row starts at S 0 and T 31.0 with steps 0.445 and -0.992 (the texture flips in T). The top row
   starts at T 0 with step 0.992, or is cut at the top of the screen (T started up to 27.6 further on, heights 4.25
   to 32). The game's forms over the five memories, sixteen positions, sizes and steps, memory coverage 0 to 7,
   spans across the right scissor, and eight seeds. Each case has its own noise seed: the hash holds the
   generator's final word, so each exact case also has the step count. */
static void fullTexelCases(void) {
    const uint32_t mh = 0x002caf, ml = 0x00504240, ch = 0xffffff, cl = 0xfffcf279;
    static const uint32_t seeds[] = {3, 0, 0xffffffff, 0x12345678, 0x9e3779b9, 0xdeadbeef, 0x00010000, 0x5a5a5a5a};
    char name[48];
    unsigned n = 0;
    for (unsigned m = 0; m < sizeof memories / sizeof memories[0]; m++) {
        snprintf(name, sizeof name, "fulltex32-game-%s", memories[m].name);
        Case *k = add(name, mh, ml, ch, cl, RGBA32);
        k->primitive = 0;
        k->environment = 0;
        k->seed = 0x4100 + n++;
        memory(k, m);
        rect(k, 10 + m, 4 + 2 * m, 82 + 4 * m, 46 + 2 * m, 0x0000, 0x03e0, 0x01c8, 0xfc08);
    }
    for (unsigned f = 0; f < 16; f++) {
        unsigned x0 = 4 + 28 * (f & 3) + (f & 3), y0 = 2 + 24 * (f >> 3) + ((f >> 2) & 1) * 3;
        unsigned x1 = x0 + 13 + 9 * (f >> 2), y1 = y0 + 9 + 2 * (f & 3);
        snprintf(name, sizeof name, "fulltex32-f%u", f);
        Case *k = add(name, mh, ml, ch, cl, RGBA32);
        k->primitive = 0;
        k->environment = 0;
        k->seed = 0x4100 + n++;
        memory(k, (f + 1) % 5);
        rect(k, x0, y0, x1, y1, 0x0013 * f, 0x03e0 - 0x0021 * f, f & 1 ? 0xfd45 : 0x01c8 + 0x40 * f,
             f & 2 ? 0xfc08 + 0x20 * f : 0x0387 + 0x20 * f);
    }
    for (unsigned cvg = 0; cvg < 8; cvg++) {
        snprintf(name, sizeof name, "fulltex32-cvg%u", cvg);
        Case *k = add(name, mh, ml, ch, cl, RGBA32);
        k->primitive = 0;
        k->environment = 0;
        k->color = (uint16_t)(0x5a52 | (cvg >> 2));
        k->coverage = (uint8_t)(cvg & 3);
        k->seed = 0x4100 + n++;
        rect(k, 9 + (cvg & 3), 6 + (cvg >> 1), 101 + 3 * (cvg & 1), 47 + (cvg >> 1), 0x0000, 0x03e0, 0x01c8, 0xfc08);
    }
    for (unsigned c = 0; c < 4; c++) {
        snprintf(name, sizeof name, "fulltex32-right%u", c);
        Case *k = add(name, mh, ml, ch, cl, RGBA32);
        k->primitive = 0;
        k->environment = 0;
        k->seed = 0x4100 + n++;
        memory(k, c);
        rect(k, 70 + 5 * c, 5 + 3 * c, 128 + 10 * c + (c & 1), 37 + 5 * c, 0x0000, 0x03e0, 0x01c8, 0xfc08);
    }
    static const struct { unsigned y0, y1; uint32_t t; } ups[] = {
        {0, 46, 0x0000}, {1, 47, 0x0000}, {0, 17, 0x0372}, {0, 23, 0x031a}, {0, 35, 0x018f}, {3, 49, 0x0000},
        {0, 20, 0x0352}, {2, 51, 0x0000},
    };
    for (unsigned u = 0; u < sizeof ups / sizeof ups[0]; u++) {
        snprintf(name, sizeof name, "fulltex32-up%u", u);
        Case *k = add(name, mh, ml, ch, cl, RGBA32);
        k->primitive = 0;
        k->environment = 0;
        k->seed = 0x4100 + n++;
        memory(k, u % 5);
        rect(k, 12 + 2 * (u & 1) + 4 * (u >> 2), ups[u].y0, 98 + 2 * (u & 1) + 4 * (u >> 2), ups[u].y1, 0x0000,
             ups[u].t, 0x01c8, 0x03f8);
    }
    for (unsigned i = 0; i < sizeof seeds / sizeof seeds[0]; i++) {
        snprintf(name, sizeof name, "fulltex32-seed%u", i);
        Case *k = add(name, mh, ml, ch, cl, RGBA32);
        k->primitive = 0;
        k->environment = 0;
        k->seed = seeds[i];
        memory(k, i % 5);
        rect(k, 10, 4, 82, 46, 0x0000, 0x03e0, 0x01c8, 0xfc08);
    }
}

/* ENVIRONMENT for colour and alpha (002caf 00504240 / ffffff fffefb7d): flat rectangles in the same tasks, a 6 x 64
   bar over the RGBA32 tile (environment 0000b441, T step 3.97) and 2 x 2 to 2 x 23.25 marks over the I8 16 x 8
   wrap tile (environment alpha 0x5a to 0xf7, T steps 2.7 to 15.2). The combiner reads no texel: both tiles, five
   environment colours, five memories, the game's sizes and fractions, the right and bottom scissor, memory coverage
   0 to 7, each with its own seed. */
static void fullEnvironmentCases(void) {
    const uint32_t mh = 0x002caf, ml = 0x00504240, ch = 0xffffff, cl = 0xfffefb7d;
    static const uint32_t environments[] = {0x0000b441, 0x0000b45a, 0x48008089, 0xbd002ed4, 0xf40007f7};
    char name[48];
    unsigned n = 0;
    for (unsigned e = 0; e < 5; e++)
        for (unsigned t = 0; t < 2; t++) {
            snprintf(name, sizeof name, "fullenv-e%u-%s", e, t ? "i8" : "rgba32");
            Case *k = add(name, mh, ml, ch, cl, t ? I8W16X8 : RGBA32);
            k->primitive = 0;
            k->environment = environments[e];
            k->seed = 0x4300 + n++;
            memory(k, (e + t) % 5);
            if (t) rect(k, 32 + 8 * e, 4 + e, 40 + 8 * e, 12 + e + 2 * e * e, 0x0000, 0x0000, 0x0000, 0xc555);
            else rect(k, 40 + 4 * e, 0, 64 + 4 * e, 64, 0x0000, 0x0000, 0x0000, 0x0fe0);
        }
    static const struct { unsigned x0, y0, x1, y1; uint32_t dt; } marks[] = {
        {20, 1, 28, 94, 0x2b05}, {36, 2, 44, 11, 0x2c45}, {52, 0, 60, 3, 0xf0db}, {68, 1, 76, 30, 0x3ef2},
        {108, 9, 132, 31, 0x0fe0}, {88, 41, 96, 72, 0x55c2},
    };
    for (unsigned m = 0; m < sizeof marks / sizeof marks[0]; m++) {
        snprintf(name, sizeof name, "fullenv-mark%u", m);
        Case *k = add(name, mh, ml, ch, cl, m & 1 ? RGBA32 : I8W16X8);
        k->primitive = 0;
        k->environment = environments[1 + m % 4];
        k->seed = 0x4300 + n++;
        memory(k, m % 5);
        rect(k, marks[m].x0, marks[m].y0, marks[m].x1, marks[m].y1, 0x0000, 0x0000, 0x0000, marks[m].dt);
    }
    for (unsigned cvg = 0; cvg < 8; cvg++) {
        snprintf(name, sizeof name, "fullenv-cvg%u", cvg);
        Case *k = add(name, mh, ml, ch, cl, I8W16X8);
        k->primitive = 0;
        k->environment = environments[cvg % 5];
        k->color = (uint16_t)(0x5a52 | (cvg >> 2));
        k->coverage = (uint8_t)(cvg & 3);
        k->seed = 0x4300 + n++;
        rect(k, 8 + 4 * cvg, 2 + (cvg & 1), 16 + 4 * cvg + 8 * (cvg & 2), 50 + (cvg >> 1), 0x0000, 0x0000, 0x0000,
             0x2b05);
    }
}

/* TEXEL0 * ENVIRONMENT, alpha TEXEL0 * ENVIRONMENT, in the full-coverage othermode of fulltex32 (002caf 00504240 /
   129a25 ff37ffff): eleven rectangles in each of the same tasks over five I tiles. 12 x 12 over I8 16 x 16 (steps
   1.31) and 14 x 14 over I4 16 x 16 (steps 1.12), each in its four flips from 15.0; 24 x 24 over I8 32 x 32 (step
   1.32); 56 x 8.25 over the I8 16 x 8 wrap tile and 8.25 x 56 over the I8 8 x 16 wrap tile (steps 0.92 and 1.42), with
   T or S started up to 2.1 texels before the tile and a quarter-pixel edge. Environment 0032ffb4 and 0032ff82. The
   game's forms over five memories and five environment colours, edge fractions, memory coverage 0 to 7, the right
   and bottom scissor, each with its own seed. */
static void envTexelCases(void) {
    const uint32_t mh = 0x002caf, ml = 0x00504240, ch = 0x129a25, cl = 0xff37ffff;
    static const uint32_t environments[] = {0x0032ffb4, 0x0032ff82, 0xffffffff, 0x80c04020, 0x0032ff00};
    static const struct { unsigned layout, size; uint32_t step; } flips[] = {
        {I8W16, 48, 0x0539}, {I4W16, 56, 0x047d},
    };
    char name[48];
    unsigned n = 0;
    for (unsigned f = 0; f < 2; f++)
        for (unsigned q = 0; q < 4; q++)
            for (unsigned m = 0; m < 2; m++) {
                snprintf(name, sizeof name, "envtex-%s-q%u-%u", layouts[flips[f].layout].name, q, m);
                Case *k = add(name, mh, ml, ch, cl, flips[f].layout);
                k->primitive = 0;
                k->environment = environments[(q + m) % 2];
                k->seed = 0x4500 + n++;
                memory(k, (q + 2 * m + f) % 5);
                uint32_t step = flips[f].step, flip = (uint32_t)(-(int32_t)step) & 0xffff;
                unsigned x0 = 8 + 4 * q + 16 * m, y0 = 4 + 2 * q;
                rect(k, x0, y0, x0 + flips[f].size, y0 + flips[f].size, q & 1 ? 0x01e0 : 0, q & 2 ? 0x01e0 : 0,
                     q & 1 ? flip : step, q & 2 ? flip : step);
            }
    for (unsigned e = 0; e < 5; e++) {
        snprintf(name, sizeof name, "envtex-i8w32-e%u", e);
        Case *k = add(name, mh, ml, ch, cl, I8W32);
        k->primitive = 0;
        k->environment = environments[e];
        k->seed = 0x4500 + n++;
        memory(k, e);
        rect(k, 4 + 8 * e, 2 + e, 100 + 8 * e, 98 + e, 0x0000, 0x0000, 0x0547, 0x0547);
    }
    static const uint32_t ts[] = {0xfebe, 0xff06, 0xfdfd, 0xff63, 0xfe5f};
    static const uint32_t ss[] = {0xfb40, 0xfbef, 0xfa92, 0xfcc1, 0xfc33};
    for (unsigned i = 0; i < 5; i++) {
        snprintf(name, sizeof name, "envtex-wrap16x8-%u", i);
        Case *k = add(name, mh, ml, ch, cl, I8W16X8);
        k->primitive = 0;
        k->environment = environments[1 + (i == 4) * 2];
        k->seed = 0x4500 + n++;
        memory(k, i);
        rect(k, 4 + 2 * i, 1 + 4 * i + (i & 1) * 2, 228 + 2 * i, 34 + 4 * i, 0x0000, ts[i], 0x03b3, 0x05b0);
        snprintf(name, sizeof name, "envtex-wrap8x16-%u", i);
        k = add(name, mh, ml, ch, cl, I8W8X16);
        k->primitive = 0;
        k->environment = environments[1 + (i == 4) * 2];
        k->seed = 0x4500 + n++;
        memory(k, (i + 2) % 5);
        rect(k, 23 + 9 * i, 2 + i, 56 + 9 * i, 226 + i, ss[i], 0x0000, 0x05b0, 0x03b3);
    }
    for (unsigned cvg = 0; cvg < 8; cvg++) {
        snprintf(name, sizeof name, "envtex-cvg%u", cvg);
        Case *k = add(name, mh, ml, ch, cl, cvg & 1 ? I4W16 : I8W16);
        k->primitive = 0;
        k->environment = environments[cvg % 3];
        k->color = (uint16_t)(0x5a52 | (cvg >> 2));
        k->coverage = (uint8_t)(cvg & 3);
        k->seed = 0x4500 + n++;
        rect(k, 6 + 3 * (cvg & 3), 5 + (cvg >> 1), 54 + 3 * (cvg & 3), 53 + (cvg >> 1), 0x0000, 0x0000, 0x0539,
             0x0539);
    }
    for (unsigned b = 0; b < 4; b++) {
        snprintf(name, sizeof name, "envtex-edge%u", b);
        Case *k = add(name, mh, ml, ch, cl, b & 1 ? I4W16 : I8W16);
        k->primitive = 0;
        k->environment = environments[b];
        k->seed = 0x4500 + n++;
        memory(k, b);
        rect(k, 90 + 3 * b + (b & 1), 20 + 5 * b, 146 + 3 * b, 76 + 5 * b + (b >> 1), 0x0000, 0x0000, 0x047d,
             0x047d);
    }
}

/* Two cycles: (PRIMITIVE - ENVIRONMENT) * TEXEL0 + ENVIRONMENT, alpha PRIMITIVE * TEXEL1, then COMBINED; IN, then
   the alpha blend with FORCE_BL; noise dither; full coverage; a translucent depth compare with the primitive depth,
   no update (102caf 0c184a54 / 30b5ff 5ffefe38). Barn to Cog Land tasks 19,831 to 19,875: 1,617 square rectangles
   5 to 21 pixels wide with whole-pixel edges, the ripple16 tiles from 256.0 to 258.2, equal S and T steps of 0.71
   to 2.66 texels, primitive ffffff with alpha 4 to 255, environment 0, primitive depth near 0x71c8 with dz 0. The
   game's form over five memories and five primitive alphas, sizes and steps, the depth window around the primitive
   depth over full and partial memory, memory dz, memory coverage 0 to 7, the right and bottom scissor, seeds. */
static void rippleCases(void) {
    const uint32_t mh = 0x102caf, ml = 0x0c184a54, ch = 0x30b5ff, cl = 0x5ffefe38;
    static const uint32_t alphas[] = {0x04, 0x40, 0x80, 0xc0, 0xff};
    static const struct { unsigned size; uint32_t s, t, step; } forms[] = {
        {5, 0x2003, 0x200b, 0x0aa0}, {9, 0x2016, 0x200d, 0x0541}, {12, 0x2000, 0x2000, 0x0400}, {14, 0x2018, 0x2013, 0x0341},
        {16, 0x2045, 0x2003, 0x030d}, {21, 0x200b, 0x2045, 0x02d9},
    };
    static const int offsets[] = {-4096, -64, -8, 0, 8, 64, 4096};
    char name[48];
    unsigned n = 0;
    for (unsigned a = 0; a < 5; a++)
        for (unsigned m = 0; m < 5; m++) {
            snprintf(name, sizeof name, "ripple-game-a%u-%s", a, memories[m].name);
            Case *k = add(name, mh, ml, ch, cl, RIPPLE16);
            k->primitive = 0xffffff00 | alphas[a];
            k->environment = 0;
            k->primitiveDepth = 0x71c80000;
            k->seed = 0x5000 + n++;
            memory(k, m);
            rect(k, 4 * (1 + a + m), 4 * ((a + m) & 1), 4 * (13 + a + m), 4 * (12 + ((a + m) & 1)), 0x2003, 0x200b,
                 0x0323, 0x0323);
        }
    for (unsigned f = 0; f < sizeof forms / sizeof forms[0]; f++) {
        snprintf(name, sizeof name, "ripple-size%u", forms[f].size);
        Case *k = add(name, mh, ml, ch, cl, RIPPLE16);
        k->primitive = 0xffffff00 | (0x14 + 0x2c * f);
        k->environment = 0;
        k->primitiveDepth = 0x71c80000;
        k->seed = 0x5000 + n++;
        memory(k, f % 5);
        rect(k, 4 * (2 + f), 4 * (f & 1), 4 * (2 + f + forms[f].size), 4 * ((f & 1) + forms[f].size), forms[f].s,
             forms[f].t, forms[f].step, forms[f].step);
    }
    for (unsigned o = 0; o < sizeof offsets / sizeof offsets[0]; o++)
        for (unsigned m = 0; m < 2; m++) {
            snprintf(name, sizeof name, "ripple-z%d-%s", offsets[o], memories[m ? 2 : 0].name);
            Case *k = add(name, mh, ml, ch, cl, RIPPLE16);
            k->primitive = 0xffffff80;
            k->environment = 0;
            k->primitiveDepth = 0x71c80000;
            k->depth = packed((unsigned)((int)(((k->primitiveDepth >> 16) & 0x7fff) << 3) + offsets[o]));
            k->seed = 0x5000 + n++;
            memory(k, m ? 2 : 0);
            rect(k, 8, 4, 64, 60, 0x2000, 0x2000, 0x0341, 0x0341);
        }
    for (unsigned d = 0; d < 4; d++) {
        snprintf(name, sizeof name, "ripple-dz%u", d);
        Case *k = add(name, mh, ml, ch, cl, RIPPLE16);
        k->primitive = 0xffffffc0;
        k->environment = 0;
        k->primitiveDepth = 0x71c80000;
        k->depth = packed((unsigned)((int)(((k->primitiveDepth >> 16) & 0x7fff) << 3) + (d & 1 ? 8 : -8)));
        k->delta = (uint8_t)(d < 2 ? 3 : 1);
        k->seed = 0x5000 + n++;
        memory(k, 2);
        rect(k, 12, 0, 76, 64, 0x2000, 0x2000, 0x0300, 0x0300);
    }
    for (unsigned cvg = 0; cvg < 8; cvg++) {
        snprintf(name, sizeof name, "ripple-cvg%u", cvg);
        Case *k = add(name, mh, ml, ch, cl, RIPPLE16);
        k->primitive = 0xffffff40 + 0x18 * cvg;
        k->environment = 0;
        k->primitiveDepth = 0x71c80000;
        k->color = (uint16_t)(0x5a52 | (cvg >> 2));
        k->coverage = (uint8_t)(cvg & 3);
        k->seed = 0x5000 + n++;
        rect(k, 4 * (1 + cvg), 4 * (cvg & 1), 4 * (15 + cvg), 4 * (14 + (cvg & 1)), 0x2010, 0x2008, 0x0300, 0x0300);
    }
    for (unsigned e = 0; e < 4; e++) {
        snprintf(name, sizeof name, "ripple-edge%u", e);
        Case *k = add(name, mh, ml, ch, cl, RIPPLE16);
        k->primitive = 0xffffff00 | alphas[e + 1];
        k->environment = 0;
        k->primitiveDepth = 0x71c80000;
        k->seed = 0x5000 + n++;
        memory(k, e);
        if (e & 1) rect(k, 4 * (12 + e), 4 * (2 + e), 4 * (33 + e), 4 * (17 + e), 0x2000, 0x2000, 0x030d, 0x030d);
        else rect(k, 4 * (22 + e), 4 * (1 + e), 4 * (36 + e), 4 * (15 + e), 0x2003, 0x2003, 0x0400, 0x0400);
    }
    static const uint32_t seeds[] = {0, 0xffffffff, 0x9e3779b9, 0x00010000};
    for (unsigned i = 0; i < 4; i++) {
        snprintf(name, sizeof name, "ripple-seed%u", i);
        Case *k = add(name, mh, ml, ch, cl, RIPPLE16);
        k->primitive = 0xffffff00 | alphas[i];
        k->environment = 0;
        k->primitiveDepth = 0x71c80000;
        k->seed = seeds[i];
        memory(k, i);
        rect(k, 20, 0, 68, 48, 0x2003, 0x200b, 0x0323, 0x0323);
    }
}

/* ENVIRONMENT, alpha TEXEL0 * ENVIRONMENT, in the othermode of the accepted sparks (antialiased, wrap coverage,
   colour on coverage, a translucent depth compare with the primitive depth, noise dither): 002caf 005049dc /
   ff9bff ff36ff7f, Windy to Barn Boys tasks 49,398 to 60,786 (155 rectangles). The IA16 16 x 16 tile, squares of
   4.75 to 24.75 pixels with every edge fraction, the four flips from 15.0, steps of 0.28 to 6.55 texels,
   primitive 0, environment ffffff with alpha 0, 0x3f, 0x7e, 0xbd and 0xff, a primitive depth near 0x7d3d. The
   game's forms over five memories and five environment colours, sixteen fraction forms, the four flips, the
   depth window over full and partial memory, memory coverage 0 to 7, the four scissor edges, seeds. */
static void envAlphaCases(void) {
    const uint32_t mh = 0x002caf, ml = 0x005049dc, ch = 0xff9bff, cl = 0xff36ff7f;
    static const uint32_t environments[] = {0xffffffff, 0xffffff7e, 0xffffff00, 0xffffffbd, 0xffffff3f};
    static const int offsets[] = {-4096, -8, 0, 8, 4096};
    char name[48];
    unsigned n = 0;
    for (unsigned e = 0; e < 5; e++)
        for (unsigned m = 0; m < 5; m++) {
            snprintf(name, sizeof name, "envalpha-game-e%u-%s", e, memories[m].name);
            Case *k = add(name, mh, ml, ch, cl, IA16W16);
            k->primitive = 0;
            k->environment = environments[e];
            k->primitiveDepth = 0x7d3d0000;
            k->seed = 0x5200 + n++;
            memory(k, m);
            unsigned q = (e + m) & 3;
            rect(k, 9 + 4 * e, 1 + 2 * m, 66 + 4 * e, 58 + 2 * m, q & 1 ? 0x01e0 : 0, q & 2 ? 0x01e0 : 0,
                 q & 1 ? 0xfefa : 0x0106, q & 2 ? 0xfefa : 0x0106);
        }
    for (unsigned f = 0; f < 16; f++) {
        static const uint32_t steps[] = {0x0120, 0x02a0, 0x0510, 0x1a36};
        unsigned x0 = 4 + 28 * (f & 3) + (f & 3), y0 = 2 + 8 * (f >> 3) + ((f >> 2) & 1) * 3;
        unsigned size = 19 + 13 * (f >> 2) + (f & 1);
        uint32_t step = steps[f >> 2];
        snprintf(name, sizeof name, "envalpha-f%u", f);
        Case *k = add(name, mh, ml, ch, cl, IA16W16);
        k->primitive = 0;
        k->environment = environments[f % 5];
        k->primitiveDepth = 0x7d3d0000;
        k->seed = 0x5200 + n++;
        memory(k, (f + 1) % 5);
        rect(k, x0, y0, x0 + size, y0 + size + (f & 2), f & 1 ? 0x01e0 : 0, f & 2 ? 0x01e0 : 0,
             f & 1 ? (uint32_t)(0x10000 - step) : step, f & 2 ? (uint32_t)(0x10000 - step) : step);
    }
    for (unsigned o = 0; o < sizeof offsets / sizeof offsets[0]; o++)
        for (unsigned m = 0; m < 2; m++) {
            snprintf(name, sizeof name, "envalpha-z%d-%s", offsets[o], memories[m ? 2 : 0].name);
            Case *k = add(name, mh, ml, ch, cl, IA16W16);
            k->primitive = 0;
            k->environment = 0xffffff7e;
            k->primitiveDepth = 0x7d3d0000;
            k->depth = packed((unsigned)((int)(((k->primitiveDepth >> 16) & 0x7fff) << 3) + offsets[o]));
            k->seed = 0x5200 + n++;
            memory(k, m ? 2 : 0);
            rect(k, 10, 5, 75, 58, 0x0000, 0x0000, 0x0106, 0x0106);
        }
    for (unsigned cvg = 0; cvg < 8; cvg++) {
        snprintf(name, sizeof name, "envalpha-cvg%u", cvg);
        Case *k = add(name, mh, ml, ch, cl, IA16W16);
        k->primitive = 0;
        k->environment = environments[cvg % 5];
        k->primitiveDepth = 0x7d3d0000;
        k->color = (uint16_t)(0x5a52 | (cvg >> 2));
        k->coverage = (uint8_t)(cvg & 3);
        k->seed = 0x5200 + n++;
        rect(k, 9 + (cvg & 3), 6 + (cvg >> 1), 70 + 3 * (cvg & 1), 57 + (cvg >> 1), 0x01e0, 0x0000, 0xfefa, 0x0106);
    }
    static const unsigned edges[4][4] = {{0, 9, 41, 50}, {1, 0, 39, 37}, {98, 13, 143, 58}, {21, 30, 63, 79}};
    for (unsigned e = 0; e < 4; e++) {
        snprintf(name, sizeof name, "envalpha-edge%u", e);
        Case *k = add(name, mh, ml, ch, cl, IA16W16);
        k->primitive = 0;
        k->environment = environments[e];
        k->primitiveDepth = 0x7d3d0000;
        k->seed = 0x5200 + n++;
        memory(k, e);
        rect(k, edges[e][0], edges[e][1], edges[e][2], edges[e][3], e & 1 ? 0x01e0 : 0, 0x00c6, e & 1 ? 0xfdd0 : 0x0230,
             0x0230);
    }
}

/* TEXEL0, alpha ENVIRONMENT, in the coverage blend without FORCE_BL with alpha-coverage select (no coverage times
   alpha): antialiased, clamp coverage, an opaque depth compare and update with the primitive depth, noise dither
   (002caf 0055207c / ffffff fffcfa7d). Windy to Barn Boys tasks 60,735 to 60,786: one rectangle in each, 47.75 x 24
   from (174.5, 145.0) over the RGBA16 64 x 32 tile, S 63.0 with step -1.35 (a flip in S), T 0 with step 1.34,
   primitive 0, environment ffffff81, primitive depth 0x7606 with dz 0. The game's form over five memories and five
   environment alphas, edge fractions, the depth window over full and partial memory, memory coverage 0 to 7, the
   right and bottom scissor, seeds. */
static void coverageSelectCases(void) {
    const uint32_t mh = 0x002caf, ml = 0x0055207c, ch = 0xffffff, cl = 0xfffcfa7d;
    static const uint32_t environments[] = {0xffffff81, 0xffffffff, 0xffffff00, 0xffffff40, 0xffffffc0};
    static const int offsets[] = {-4096, -8, 0, 8, 4096};
    char name[48];
    unsigned n = 0;
    for (unsigned e = 0; e < 5; e++)
        for (unsigned m = 0; m < 5; m++) {
            snprintf(name, sizeof name, "cvgsel-game-e%u-%s", e, memories[m].name);
            Case *k = add(name, mh, ml, ch, cl, RGBA16W64);
            k->primitive = 0;
            k->environment = environments[e];
            k->primitiveDepth = 0x76060000;
            k->seed = 0x5400 + n++;
            memory(k, m);
            rect(k, 6 + e, 4 * (e & 1), 102 + e, 4 * (e & 1) + 52, 0x07e0, 0x0000, 0xfaa2, 0x055e);
        }
    for (unsigned f = 0; f < 16; f++) {
        snprintf(name, sizeof name, "cvgsel-f%u", f);
        Case *k = add(name, mh, ml, ch, cl, RGBA16W64);
        k->primitive = 0;
        k->environment = environments[f % 5];
        k->primitiveDepth = 0x76060000;
        k->seed = 0x5400 + n++;
        memory(k, (f + 2) % 5);
        unsigned x0 = 4 + 28 * (f & 3) + (f & 3), y0 = 2 + 24 * (f >> 3) + ((f >> 2) & 1) * 3;
        rect(k, x0, y0, x0 + 21 + 7 * (f >> 2) + (f & 3), y0 + 17 + (f >> 1), 0x07e0, 0x0000, 0xfaa2, 0x055e);
    }
    for (unsigned o = 0; o < sizeof offsets / sizeof offsets[0]; o++)
        for (unsigned m = 0; m < 2; m++) {
            snprintf(name, sizeof name, "cvgsel-z%d-%s", offsets[o], memories[m ? 2 : 0].name);
            Case *k = add(name, mh, ml, ch, cl, RGBA16W64);
            k->primitive = 0;
            k->environment = 0xffffff81;
            k->primitiveDepth = 0x76060000;
            k->depth = packed((unsigned)((int)(((k->primitiveDepth >> 16) & 0x7fff) << 3) + offsets[o]));
            k->seed = 0x5400 + n++;
            memory(k, m ? 2 : 0);
            rect(k, 10, 5, 98, 58, 0x07e0, 0x0000, 0xfaa2, 0x055e);
        }
    for (unsigned cvg = 0; cvg < 8; cvg++) {
        snprintf(name, sizeof name, "cvgsel-cvg%u", cvg);
        Case *k = add(name, mh, ml, ch, cl, RGBA16W64);
        k->primitive = 0;
        k->environment = environments[cvg % 5];
        k->primitiveDepth = 0x76060000;
        k->color = (uint16_t)(0x5a52 | (cvg >> 2));
        k->coverage = (uint8_t)(cvg & 3);
        k->seed = 0x5400 + n++;
        rect(k, 9 + (cvg & 3), 6 + (cvg >> 1), 101 + 3 * (cvg & 1), 47 + (cvg >> 1), 0x07e0, 0x0000, 0xfaa2, 0x055e);
    }
    for (unsigned e = 0; e < 4; e++) {
        snprintf(name, sizeof name, "cvgsel-edge%u", e);
        Case *k = add(name, mh, ml, ch, cl, RGBA16W64);
        k->primitive = 0;
        k->environment = environments[e];
        k->primitiveDepth = 0x76060000;
        k->seed = 0x5400 + n++;
        memory(k, e);
        if (e & 1) rect(k, 30 + e, 20 + 2 * e, 92 + e, 80 + e, 0x07e0, 0x0000, 0xfaa2, 0x055e);
        else rect(k, 70 + 2 * e, 6 + e, 150 + e, 42 + e, 0x07e0, 0x0000, 0xfaa2, 0x055e);
    }
}

/* The texture range of both pairs that the cases above do not reach: the game's cvgsel rectangle runs S from 63.0
   to below 0 and T from 0 to 31; the clipped envalpha forms start S or T below 0 on the clamp tile. Starts shifted so
   that one surface-sized rectangle crosses the tile's left, right, top or bottom, with the game's steps. */
static void rangeCases(void) {
    static const struct { const char *name; uint32_t s, t, ds, dt; } cvgsel[] = {
        {"cvgsel-range-s31", 0x03e0, 0x0000, 0xfaa2, 0x055e}, {"cvgsel-range-s23", 0x02e0, 0x0100, 0xfaa2, 0x055e},
        {"cvgsel-range-t15", 0x07e0, 0x01e0, 0xfaa2, 0x055e}, {"cvgsel-range-s31t15", 0x03e0, 0x01e0, 0xfaa2, 0x055e},
        {"cvgsel-range-s8t22", 0x0100, 0x02c0, 0xfaa2, 0x055e}, {"cvgsel-range-s47t8", 0x05e0, 0x0100, 0xfaa2, 0x055e},
    };
    static const struct { const char *name; uint32_t s, t, ds, dt; } envalpha[] = {
        {"envalpha-range-t-neg", 0x0000, 0xfff5, 0x0230, 0x0230}, {"envalpha-range-s-neg", 0xffe0, 0x0000, 0x0230, 0x0230},
        {"envalpha-range-st-neg", 0xffc0, 0xffe0, 0x0510, 0x0510}, {"envalpha-range-s-flip", 0x0100, 0x0000, 0xe5ca, 0x0230},
        {"envalpha-range-t-flip", 0x0000, 0x0100, 0x0230, 0xe5ca}, {"envalpha-range-high", 0x01c4, 0x01e0, 0x0510, 0x0510},
    };
    unsigned n = 0;
    for (unsigned i = 0; i < 6; i++) {
        Case *k = add(cvgsel[i].name, 0x002caf, 0x0055207c, 0xffffff, 0xfffcfa7d, RGBA16W64);
        k->primitive = 0;
        k->environment = 0xffffff81;
        k->primitiveDepth = 0x76060000;
        k->seed = 0x5600 + n++;
        memory(k, i % 5);
        rect(k, 6 + (i & 1), 2 * (i & 2), 102 + (i & 1), 52 + 2 * (i & 2), cvgsel[i].s, cvgsel[i].t, cvgsel[i].ds,
             cvgsel[i].dt);
    }
    for (unsigned i = 0; i < 6; i++) {
        Case *k = add(envalpha[i].name, 0x002caf, 0x005049dc, 0xff9bff, 0xff36ff7f, IA16W16);
        k->primitive = 0;
        k->environment = i & 1 ? 0xffffff7e : 0xffffffff;
        k->primitiveDepth = 0x7d3d0000;
        k->seed = 0x5600 + n++;
        memory(k, (i + 2) % 5);
        rect(k, 5 + (i & 3), 1 + (i >> 1), 90 + (i & 3), 58 + (i >> 1), envalpha[i].s, envalpha[i].t, envalpha[i].ds,
             envalpha[i].dt);
    }
}

/* Segment 12 (from task 1,452), segment 11 (from task 132,314) and segment 13 (from task 45,308):
   002caf 005049dc / 343268 5566ff7f, (PRIMITIVE - ENVIRONMENT) * TEXEL0_ALPHA + ENVIRONMENT for colour
   and PRIMITIVE * TEXEL0 for alpha, in the othermode of the sparks (antialiased, wrap coverage, colour
   on coverage, a translucent depth compare with the primitive depth, noise dither). The game's form:
   the IA8 32 x 32 clamp tile (masks 5, extent 0 to 31.0, loaded without a line step: the shape of aa12ia8,
   whose S and T are 8.0 more), primitive 443c27 with environment 0f110500 or ff8e13 with 2f000000,
   environment alpha 0, primitive depth exponents 0 to 7 with dz 0, squares of 1.75 pixels and more with every
   edge fraction, S and T from 0 or 31.0 in the four flips. The cases: game rectangles of each colour in each
   flip, each edge fraction in two sizes, memory coverage 0 to 7, the depth window at each exponent, memory
   dz, the game's primitive alphas, the extreme and unequal steps, the scissor and the starts inside or
   outside the tile, whole edges, the whole area, four noise seeds, and the edge forms, alphas and step that
   segment 13 adds. Every case sets its own registers and seed where it is made (seeds 0x3800 and on). */
static Case *aaLerp12(const char *name, unsigned colour, uint32_t alpha, unsigned pz, uint32_t seed) {
    Case *k = add(name, 0x002caf, 0x005049dc, 0x343268, 0x5566ff7f, AA12IA8);
    k->primitive = (colour ? 0xff8e1300u : 0x443c2700u) | alpha;
    k->environment = colour ? 0x2f000000 : 0x0f110500;
    k->primitiveDepth = (pz >> 3) << 16;
    k->seed = seed;
    return k;
}

/* The rectangle of rect() with the game's S and T moved by the 8.0 of the aa12ia8 extent. */
static void aaRect(Case *k, unsigned x0, unsigned y0, unsigned x1, unsigned y1, uint32_t s, uint32_t t, uint32_t ds,
                   uint32_t dt) {
    rect(k, x0, y0, x1, y1, (s + 0x0100) & 0xffff, (t + 0x0100) & 0xffff, ds, dt);
}

static void aaLerp12Cases(void) {
    /* Game rectangles, named by their segment 12 task (19,847 to 21,177 for ff8e13, 27,958 to 27,968 for 443c27):
       the quarter-pixel fractions of x0 and y0, the size in quarter pixels, S, T, the steps, the primitive alpha and
       depth. */
    static const struct { const char *task; unsigned colour, fx, fy, w, h; uint32_t s, t, ds, dt, alpha; unsigned pz; } games[] = {
        {"t20621", 1, 2, 2, 30, 30, 0x0000, 0x0000, 0x111c, 0x111c, 0xe0, 0x3fb00},
        {"t20918", 1, 2, 1, 29, 29, 0x0000, 0x03e0, 0x11ac, 0xee54, 0xdf, 0x3fa58},
        {"t20679", 1, 3, 0, 29, 29, 0x03e0, 0x0000, 0xee57, 0x11a9, 0xe9, 0x3f930},
        {"t21177", 1, 3, 1, 27, 27, 0x03e0, 0x03e0, 0xed2c, 0xed2c, 0xd7, 0x3fbc0},
        {"t19847", 1, 0, 1, 40, 41, 0x0000, 0x0000, 0x0c99, 0x0c99, 0xd1, 0x3f760},
        {"t19876", 1, 0, 1, 42, 42, 0x0000, 0x03e0, 0x0c28, 0xf3d8, 0xea, 0x3f6c0},
        {"t20681", 1, 1, 3, 32, 33, 0x03e0, 0x0000, 0xf05d, 0x0fa3, 0xc5, 0x3f938},
        {"t20697", 1, 3, 2, 43, 43, 0x03e0, 0x03e0, 0xf404, 0xf404, 0xcb, 0x3f9f0},
        {"t27968", 0, 2, 1, 9, 9, 0x0000, 0x0000, 0x3598, 0x3598, 0xb0, 0x3f2f0},
        {"t27959", 0, 3, 1, 11, 11, 0x0000, 0x03e0, 0x2ecc, 0xd134, 0x94, 0x3f240},
        {"t27962", 0, 2, 0, 10, 9, 0x03e0, 0x0000, 0xcb68, 0x3498, 0xcb, 0x3f3a8},
        {"t27963", 0, 0, 0, 11, 11, 0x03e0, 0x03e0, 0xd242, 0xd242, 0x6e, 0x3f3b0},
        {"t27960a", 0, 3, 2, 13, 13, 0x0000, 0x0000, 0x27a2, 0x27a2, 0x7a, 0x3f2b0},
        {"t27960b", 0, 3, 3, 15, 14, 0x03e0, 0x0000, 0xdc9e, 0x2362, 0xc0, 0x3f2a8},
        {"t27960c", 0, 3, 0, 12, 12, 0x0000, 0x03e0, 0x2c9a, 0xd366, 0x94, 0x3f280},
        {"t27958", 0, 2, 0, 18, 18, 0x03e0, 0x03e0, 0xe357, 0xe357, 0xc2, 0x3efd8},
    };
    char name[48];
    unsigned n = 0;
    for (unsigned g = 0; g < sizeof games / sizeof games[0]; g++) {
        snprintf(name, sizeof name, "aalerp12-%s-%s", games[g].task, memories[g % 5].name);
        Case *k = aaLerp12(name, games[g].colour, games[g].alpha, games[g].pz, 0x3800 + n++);
        memory(k, g % 5);
        unsigned x0 = 4 * (1 + 2 * (g % 8)) + games[g].fx, y0 = 4 * (g % 3) + games[g].fy;
        aaRect(k, x0, y0, x0 + games[g].w, y0 + games[g].h, games[g].s, games[g].t, games[g].ds, games[g].dt);
    }
    /* The 16 pairs of x0 and y0 fractions, in a small and a large square, in the four flips, with the steps of
       the game's squares of 3 pixels (11.08 texels, task 27,971) and 5.5 pixels (5.91 texels, task 27,972). */
    for (unsigned f = 0; f < 16; f++)
        for (unsigned size = 0; size < 2; size++) {
            static const unsigned sizes[] = {9, 21};
            static const uint32_t steps[] = {0x2c51, 0x17a0};
            unsigned flip = (f + size) & 3, x0 = 4 + 30 * (f & 3) + (f & 3), y0 = 4 + 28 * size + (f >> 2);
            uint32_t step = steps[size];
            snprintf(name, sizeof name, "aalerp12-f%u-s%u", f, size);
            Case *k = aaLerp12(name, f & 1, (f & 1) ? 0xb3 : 0x9f, 0x3f3a8, 0x3800 + n++);
            memory(k, (f + size) % 5);
            aaRect(k, x0, y0, x0 + sizes[size] + (f >> 2), y0 + sizes[size] + (f & 3), flip & 1 ? 0x03e0 : 0,
                 flip & 2 ? 0x03e0 : 0, flip & 1 ? (uint32_t)(0x10000 - step) : step,
                 flip & 2 ? (uint32_t)(0x10000 - step) : step);
        }
    /* Memory coverage 0 to 7 under a rectangle with fractional edges. */
    for (unsigned cvg = 0; cvg < 8; cvg++) {
        snprintf(name, sizeof name, "aalerp12-cvg%u", cvg);
        Case *k = aaLerp12(name, cvg & 1, (cvg & 1) ? 0xc2 : 0x97, 0x3e9e0, 0x3800 + n++);
        k->color = (uint16_t)(0x5a52 | (cvg >> 2));
        k->coverage = (uint8_t)(cvg & 3);
        aaRect(k, 9 + (cvg & 3), 6 + (cvg >> 1), 107 + (cvg & 1), 51 + (cvg >> 1), 0x03e0, 0, 0xfaf0, 0x0510);
    }
    /* The depth test at each exponent, at a game depth on the memory grid: memory one grid step nearer, at the same
       depth and one step farther, over partly covered memory (m1); at the same depth and one step farther over fully
       covered memory (m7). The translucent depth mode has no window for partly covered pixels (picture_sprite.c
       tests the window only in the opaque mode), so only the farther memory draws. */
    static const unsigned depths[8] = {0x17640, 0x2a540, 0x34f30, 0x3ac28, 0x3d758, 0x3e9e0, 0x3f3a8, 0x3fa58};
    for (unsigned e = 0; e < 8; e++) {
        int q = e < 6 ? 64 >> e : 1;
        /* y1 gives each rectangle an edge fraction form of the game. */
        const struct { int offset; unsigned m, y1; const char *name; } window[] = {
            {-q, 2, 51, "nearer-m1"}, {0, 2, 52, "eq-m1"}, {q, 2, 51, "farther-m1"}, {0, 0, 53, "eq-m7"},
            {q, 0, 51, "farther-m7"},
        };
        for (unsigned w = 0; w < 5; w++) {
            snprintf(name, sizeof name, "aalerp12-z%u-%s", e, window[w].name);
            Case *k = aaLerp12(name, (e + w) & 1, 0xbf, depths[e], 0x3800 + n++);
            memory(k, window[w].m);
            k->depth = packed((unsigned)((int)depths[e] + window[w].offset));
            aaRect(k, 9 + (w & 1), 6 + w, 107, window[w].y1, 0x03e0, 0, 0xfaf0, 0x0510);
        }
    }
    /* Memory dz over partly covered memory at exponent 6: dz 1, 4 and 8, with memory nearer by 8 << dz (the width of
       the window of the opaque mode) and by one step more. A null check: memory dz opens no window in this mode. */
    static const unsigned dzs[] = {1, 4, 8};
    for (unsigned d = 0; d < 3; d++)
        for (unsigned past = 0; past < 2; past++) {
            snprintf(name, sizeof name, "aalerp12-dz%u-%s", dzs[d], past ? "far" : "tol");
            Case *k = aaLerp12(name, d & 1, 0xbf, 0x3f3a8, 0x3800 + n++);
            memory(k, 2);
            unsigned tolerance = 8u << dzs[d];
            k->depth = (uint16_t)(packed(0x3f3a8 - tolerance - past) | (dzs[d] >> 2));
            k->delta = (uint8_t)(dzs[d] & 3);
            aaRect(k, 10, 7, 106, 50, 0x0000, 0x03e0, 0x0510, 0xfaf0);
        }
    /* The game's primitive alphas of each colour, from the lowest to the highest. */
    static const uint8_t alphas[2][6] = {{0x00, 0x27, 0x5f, 0x63, 0xa0, 0xd9}, {0x00, 0x04, 0x3b, 0x86, 0xc2, 0xea}};
    for (unsigned c = 0; c < 2; c++)
        for (unsigned a = 0; a < 6; a++) {
            snprintf(name, sizeof name, "aalerp12-c%u-alpha%02x", c, alphas[c][a]);
            Case *k = aaLerp12(name, c, alphas[c][a], 0x3f760, 0x3800 + n++);
            memory(k, a % 5);
            unsigned x0 = 3 + 7 * a + c, y0 = 2 + 3 * a;
            aaRect(k, x0, y0, x0 + 73, y0 + 42, c ? 0x03e0 : 0, a & 1 ? 0x03e0 : 0, c ? 0xf934 : 0x06cc,
                 a & 1 ? 0xf934 : 0x06cc);
        }
    /* The game's steps: the smallest (0.063 texels in task 23,378, and 0.081 in task 24,991), the largest of
       segment 12 (18.86 over 1.75 pixels in task 39,658), the most unequal pair (-7.560 and 7.746 in task 51,640)
       and steps that differ by 1/1024 (in tasks 27,959 and 27,966). */
    static const struct { const char *name; unsigned colour, x0, y0, x1, y1; uint32_t s, t, ds, dt, alpha; unsigned pz; } steps[] = {
        {"aalerp12-step-smallest", 1, 0, 1, 128, 64, 0x0013, 0x03e0, 0x0041, 0xffbf, 0x00, 0x38d80},
        {"aalerp12-step-small", 1, 1, 0, 128, 64, 0x0000, 0x01fb, 0x0053, 0x0053, 0x00, 0x38300},
        {"aalerp12-step-large", 0, 21, 15, 28, 22, 0x0000, 0x0000, 0x4b6d, 0x4b6d, 0x7e, 0x3e3a0},
        {"aalerp12-step-unequal", 0, 33, 21, 50, 38, 0x03e0, 0x0000, 0xe1c3, 0x1efc, 0xb7, 0x3cb48},
        {"aalerp12-step-plus1", 0, 49, 5, 62, 18, 0x03e0, 0x03e0, 0xda4b, 0xda4c, 0x63, 0x3f3d8},
        {"aalerp12-step-minus1", 0, 69, 8, 90, 29, 0x0000, 0x0000, 0x1820, 0x1821, 0xc0, 0x3ec98},
    };
    for (unsigned i = 0; i < sizeof steps / sizeof steps[0]; i++) {
        Case *k = aaLerp12(steps[i].name, steps[i].colour, steps[i].alpha, steps[i].pz, 0x3800 + n++);
        memory(k, (i + 1) % 5);
        aaRect(k, steps[i].x0, steps[i].y0, steps[i].x1, steps[i].y1, steps[i].s, steps[i].t, steps[i].ds, steps[i].dt);
        if (i == 0) scissor(k, 2, 0, WIDTH, HEIGHT); /* task 23,378 starts left of the game's scissor */
    }
    /* The scissor and the starts: cut at the right (task 21,795) and at the bottom (the start and steps of task
       20,697, narrower), wholly right of the area (task 27,960's form), no height at y 0 with T before the tile (task 22,308) and past it (task 23,548), T from
       inside the tile at y 0 (task 21,752: the game's top cut) and S from inside the tile at x 0 (task 20,653). */
    static const struct { const char *name; unsigned colour, x0, y0, x1, y1; uint32_t s, t, ds, dt, alpha; unsigned pz; } edges[] = {
        {"aalerp12-clip-right", 1, 107, 0, 173, 53, 0x0000, 0x0318, 0x07b8, 0xf848, 0xb3, 0x3f668},
        {"aalerp12-clip-bottom", 1, 6, 33, 126, 306, 0x0000, 0x03e0, 0x01df, 0xfe21, 0x00, 0x3e240},
        {"aalerp12-outside-right", 0, 128, 9, 141, 22, 0x0000, 0x0000, 0x27a2, 0x27a2, 0x7a, 0x3f2b0},
        {"aalerp12-flat-tbefore", 1, 5, 0, 90, 0, 0x03e0, 0xffef, 0xf9eb, 0xf9eb, 0x17, 0x3f738},
        {"aalerp12-flat-tpast", 1, 4, 0, 94, 0, 0x03e0, 0x03f7, 0xfa4d, 0x05b3, 0x63, 0x3f790},
        {"aalerp12-tcut", 1, 38, 0, 67, 3, 0x03e0, 0x0070, 0xee66, 0xee66, 0xd1, 0x3fa48},
        {"aalerp12-scut", 1, 0, 1, 14, 63, 0x03c2, 0x0000, 0x0228, 0x0228, 0x63, 0x3f888},
    };
    for (unsigned i = 0; i < sizeof edges / sizeof edges[0]; i++) {
        Case *k = aaLerp12(edges[i].name, edges[i].colour, edges[i].alpha, edges[i].pz, 0x3800 + n++);
        memory(k, (i + 2) % 5);
        aaRect(k, edges[i].x0, edges[i].y0, edges[i].x1, edges[i].y1, edges[i].s, edges[i].t, edges[i].ds, edges[i].dt);
        if (i == 6) scissor(k, 2, 0, WIDTH, HEIGHT); /* task 20,653 starts left of the game's scissor */
    }
    /* All four edges whole (tasks 19,879 and 20,626, 12 x 12 and 11 x 11 pixels here), and the whole area with the
       game's whole-area step 0.84 (task 20,943) in two flips. */
    static const struct { const char *name; unsigned colour, x0, y0, x1, y1; uint32_t s, t, ds, dt, alpha; unsigned pz; } wholes[] = {
        {"aalerp12-whole0", 1, 20, 8, 68, 56, 0x0000, 0x03e0, 0x0aa0, 0xf560, 0xc2, 0x3f6c0},
        {"aalerp12-whole1", 1, 64, 4, 108, 48, 0x0000, 0x0000, 0x0b83, 0x0b83, 0x95, 0x3fb08},
        {"aalerp12-area0", 0, 0, 0, 128, 64, 0x0000, 0x0000, 0x035d, 0x035d, 0xa7, 0x3e9e0},
        {"aalerp12-area1", 1, 0, 0, 128, 64, 0x03e0, 0x03e0, 0xfca3, 0xfca3, 0x4f, 0x3fbc8},
    };
    for (unsigned i = 0; i < sizeof wholes / sizeof wholes[0]; i++) {
        Case *k = aaLerp12(wholes[i].name, wholes[i].colour, wholes[i].alpha, wholes[i].pz, 0x3800 + n++);
        memory(k, (i + 3) % 5);
        aaRect(k, wholes[i].x0, wholes[i].y0, wholes[i].x1, wholes[i].y1, wholes[i].s, wholes[i].t, wholes[i].ds,
             wholes[i].dt);
    }
    static const uint32_t seeds[] = {0x00000000, 0x12345678, 0x9e3779b9, 0xfffffffe};
    for (unsigned i = 0; i < sizeof seeds / sizeof seeds[0]; i++) {
        snprintf(name, sizeof name, "aalerp12-seed%u", i);
        Case *k = aaLerp12(name, i & 1, 0xbf, 0x3f3a8, seeds[i]);
        memory(k, i);
        /* The steps of a game square of 8.25 pixels (3.875 texels, task 39,669). */
        aaRect(k, 13 + 20 * i, 5, 45 + 20 * i, 37, i & 1 ? 0x03e0 : 0, i & 2 ? 0x03e0 : 0, i & 1 ? 0xf080 : 0x0f80,
             i & 2 ? 0xf080 : 0x0f80);
    }
    /* The game's left scissor 2: rectangles that start left of it at each quarter pixel from 0 to 1.75 (tasks
       20,694, 28,750, 27,962, 28,223, 27,965, 28,755, 27,976 and 32,505), wholly left of it (tasks 32,330 and 25,528,
       whose S starts below 0), of no height at y 0 (task 39,642), and cut at the left and the bottom (task 23,364,
       and task 132,361 of segment 11). Each keeps the game's x and the fraction of its y. */
    static const struct { const char *name; unsigned colour, x0, y0, x1, y1; uint32_t s, t, ds, dt, alpha; unsigned pz; } lefts[] = {
        {"aalerp12-left-x0", 1, 0, 7, 43, 56, 0x006a, 0x03e0, 0x0a82, 0xf57e, 0xce, 0x3f998},
        {"aalerp12-left-x1", 0, 1, 0, 23, 12, 0x0000, 0x023e, 0x1743, 0xe8bd, 0x74, 0x3eae8},
        {"aalerp12-left-x2", 0, 2, 8, 19, 24, 0x0000, 0x0000, 0x1ec1, 0x1ec1, 0x87, 0x3ee70},
        {"aalerp12-left-x3", 0, 3, 0, 28, 15, 0x0000, 0x0175, 0x14ad, 0x14ad, 0xb4, 0x3e4b8},
        {"aalerp12-left-x4", 0, 4, 10, 23, 28, 0x0000, 0x0000, 0x1b51, 0x1b51, 0xa7, 0x3f088},
        {"aalerp12-left-x5", 0, 5, 6, 53, 55, 0x0000, 0x0000, 0x0a7f, 0x0a7f, 0x9f, 0x3e828},
        {"aalerp12-left-x6", 0, 6, 7, 56, 56, 0x0000, 0x0000, 0x0a66, 0x0a66, 0x0f, 0x3d700},
        {"aalerp12-left-x7", 0, 7, 5, 33, 31, 0x03e0, 0x0000, 0xec5b, 0x13a5, 0x70, 0x3f4a0},
        {"aalerp12-left-outside", 0, 0, 5, 8, 28, 0x0161, 0x0000, 0xe92c, 0x16d4, 0x4f, 0x3f0b8},
        {"aalerp12-left-outside-tall", 1, 0, 0, 8, 404, 0xfff4, 0x00e1, 0xff04, 0x00fc, 0x4a, 0x3e5c0},
        {"aalerp12-left-flat", 0, 0, 0, 13, 0, 0x02fd, 0x001b, 0xe39a, 0xe39a, 0x64, 0x3c7c8},
        {"aalerp12-left-bottom", 1, 0, 1, 271, 564, 0x01d1, 0x0000, 0xff18, 0x00e8, 0x00, 0x3c678},
        {"aalerp12-left-bottom11", 1, 1, 1, 202, 202, 0x03e0, 0x0000, 0xfd74, 0x028c, 0x36, 0x3f630},
    };
    for (unsigned i = 0; i < sizeof lefts / sizeof lefts[0]; i++) {
        Case *k = aaLerp12(lefts[i].name, lefts[i].colour, lefts[i].alpha, lefts[i].pz, 0x3800 + n++);
        memory(k, i % 5);
        aaRect(k, lefts[i].x0, lefts[i].y0, lefts[i].x1, lefts[i].y1, lefts[i].s, lefts[i].t, lefts[i].ds, lefts[i].dt);
        scissor(k, 2, 0, WIDTH, HEIGHT);
    }
    /* Segment 13: the four edge fraction forms that segments 11 and 12 do not draw (tasks 65,487,
       57,051, 63,343 and 66,271), the primitive alphas 0x50 and 0xe7 of ff8e13 (tasks 66,805 and 58,524) and the
       largest step (18.867 over 1.75 pixels, task 52,511). Each keeps the fractions of its game rectangle. Tasks
       57,051, 63,343, 66,271 and 66,805 are smaller here, with the same form, start and steps. */
    static const struct { const char *name; unsigned colour, x0, y0, x1, y1; uint32_t s, t, ds, dt, alpha; unsigned pz; } seg13[] = {
        {"aalerp12-s13-t65487", 1, 6, 2, 59, 53, 0x0000, 0x0000, 0x09c1, 0x09e5, 0xcb, 0x3f568},
        {"aalerp12-s13-t57051", 0, 14, 1, 71, 56, 0x03e0, 0x03e0, 0xf881, 0xf865, 0x37, 0x3abe0},
        {"aalerp12-s13-t63343", 1, 21, 5, 77, 59, 0x03e0, 0x03e0, 0xfc3c, 0xfc2d, 0x59, 0x3e6b0},
        {"aalerp12-s13-t66271", 1, 29, 2, 88, 59, 0x0000, 0x0000, 0x049e, 0x04af, 0x81, 0x3eed0},
        {"aalerp12-s13-t66805", 1, 37, 2, 96, 61, 0x0000, 0x0000, 0x073a, 0x073a, 0x50, 0x3fa50},
        {"aalerp12-s13-t58524", 1, 47, 3, 79, 35, 0x03e0, 0x0000, 0xeff2, 0x100e, 0xe7, 0x3fac0},
        {"aalerp12-s13-t52511", 0, 57, 7, 64, 13, 0x03e0, 0x0000, 0xb488, 0x4b78, 0xa4, 0x3e4d8},
    };
    for (unsigned i = 0; i < sizeof seg13 / sizeof seg13[0]; i++) {
        Case *k = aaLerp12(seg13[i].name, seg13[i].colour, seg13[i].alpha, seg13[i].pz, 0x3800 + n++);
        memory(k, i % 5);
        aaRect(k, seg13[i].x0, seg13[i].y0, seg13[i].x1, seg13[i].y1, seg13[i].s, seg13[i].t, seg13[i].ds, seg13[i].dt);
    }
}

/* 000c0f 0f0a4004 / 119623 ff2fffff: TEXEL0 * PRIMITIVE, point sampled, magic-square and pattern dither, the blender
   passes IN with clamp coverage, the primitive depth source and no depth test (Windy to Barn Boys tasks 48,155 to
   48,349, 194 rectangles). The game draws the strip once, 256 x 8 pixels from (2, 0), S and T 0, steps 1.0, with a
   red primitive (90 to ff, alpha ff). The cases read S across 256 (a clamped texel past the line) on even and odd
   rows and T across 8 (a clamped row past 4 KiB), at another dither phase, over five memories and five of the
   game's primitives. Whole-pixel edges only. */
static void stripCases(void) {
    static const struct { unsigned x0, y0, x1, y1; uint32_t s, t; const char *name; } geometry[] = {
        {8, 0, 136, 32, 0x0000, 0x0000, "game"},   /* the game's form, cut by the area */
        {8, 0, 136, 32, 0x0c80, 0x0000, "s100"},   /* S 100 */
        {8, 0, 136, 32, 0x1cc0, 0x0000, "s230"},   /* S 230 to 261: S 256 on rows 0 to 7 */
        {8, 0, 136, 64, 0x1f40, 0x0000, "s250"},   /* S 250 to 281 and T 0 to 15: S 256 and T 8 */
        {8, 0, 136, 64, 0x0200, 0x0080, "t4"},     /* T 4 to 19: row 8 past 4 KiB */
        {12, 4, 140, 36, 0x0000, 0x0000, "phase"}, /* from (3, 1): another dither phase */
        {8, 0, 136, 64, 0x1e00, 0x0020, "s240t1"}, /* S 240 to 271 from the odd row 1 */
    };
    static const uint32_t primitives[] = {0xfb0000ff, 0x900000ff, 0xff0000ff, 0xc40000ff, 0xe30000ff};
    char name[48];
    for (unsigned g = 0; g < sizeof geometry / sizeof geometry[0]; g++)
        for (unsigned p = 0; p < sizeof primitives / sizeof primitives[0]; p++) {
            snprintf(name, sizeof name, "strip257-%s-p%u", geometry[g].name, p);
            Case *k = add(name, 0x000c0f, PASS_IN, 0x119623, 0xff2fffff, STRIP257);
            k->primitive = primitives[p];
            k->environment = 0;
            memory(k, (g + p) % 5);
            rect(k, geometry[g].x0, geometry[g].y0, geometry[g].x1, geometry[g].y1, geometry[g].s, geometry[g].t,
                 0x0400, 0x0400);
        }
    /* The column: 36 x 54 pixels from (258, 0) in the game, S and T 0, steps 1.0. Here S across 34 and 35 (the
       texels loaded from the next image row) and 36 (a clamped texel past the line), T across 53 and 54, the
       game's start, and another dither phase. */
    static const struct { unsigned x0, y0, x1, y1; uint32_t s, t; const char *name; } column[] = {
        {8, 0, 136, 64, 0x0000, 0x0000, "game"},  /* the game's start, cut by the area */
        {0, 0, 128, 64, 0x0080, 0x0000, "s4"},    /* S 4 to 35 */
        {0, 0, 128, 64, 0x00a0, 0x0400, "s5t32"}, /* S 5 to 36, T 32 to 47 */
        {0, 0, 128, 64, 0x0040, 0x0500, "t40"},   /* T 40 to 55: rows 53 and 54 */
        {12, 4, 140, 68, 0x0060, 0x0520, "phase"}, /* from (3, 1), S 3 to 34, T 41 to 56 */
    };
    for (unsigned g = 0; g < sizeof column / sizeof column[0]; g++)
        for (unsigned p = 0; p < sizeof primitives / sizeof primitives[0]; p++) {
            snprintf(name, sizeof name, "strip37-%s-p%u", column[g].name, p);
            Case *k = add(name, 0x000c0f, PASS_IN, 0x119623, 0xff2fffff, STRIP37);
            k->primitive = primitives[p];
            k->environment = 0;
            memory(k, (g + p + 2) % 5);
            rect(k, column[g].x0, column[g].y0, column[g].x1, column[g].y1, column[g].s, column[g].t, 0x0400, 0x0400);
        }
    /* The column loaded 1, 16 and 32 texels past the image width: S 0 to 31, S 4 to 35 and T 40 to 55, each with two
       of the game's primitives. */
    static const struct { unsigned layout; const char *name; } past[] = {
        {STRIP37P1, "p1"}, {STRIP37P16, "p16"}, {STRIP37P32, "p32"},
    };
    for (unsigned l = 0; l < sizeof past / sizeof past[0]; l++)
        for (unsigned g = 1; g < 4; g++)
            for (unsigned p = 0; p < 2; p++) {
                snprintf(name, sizeof name, "strip37%s-%s-p%u", past[l].name, column[g].name, p);
                Case *k = add(name, 0x000c0f, PASS_IN, 0x119623, 0xff2fffff, past[l].layout);
                k->primitive = primitives[p];
                k->environment = 0;
                memory(k, (l + g + p) % 5);
                rect(k, column[g].x0, column[g].y0, column[g].x1, column[g].y1, column[g].s, column[g].t, 0x0400,
                     0x0400);
            }
}

/* The texels loaded from past the end of the surface are marked unknown (picture_texture.c). As the game's
   strips, each rectangle runs past the right scissor of the 32-pixel surface. From S 0, the scissor clips the
   pixels that would read the marked columns 34 and 35 (exact). The controls start S 4 later (S 4), so that row 53
   of the pixels 30 and 31 reads them inside the scissor: the draw stops by name (strip37end-read-*, which stay
   pending). T 40 to 55 and 38 to 53 cross row 53. */
static void stripEndCases(void) {
    static const struct { unsigned x0, y0, x1, y1; uint32_t s, t; const char *name; } geometry[] = {
        {0, 0, 152, 64, 0x0000, 0x0500, "clip-t40"},   /* x 0 to 37, S 0 to 37, T 40 to 55 */
        {0, 0, 152, 64, 0x0000, 0x04c0, "clip-t38"},   /* T 38 to 53 */
        {8, 4, 160, 68, 0x0000, 0x0500, "clip-phase"}, /* from (2, 1): x 2 to 39, S 0 to 37 */
        {0, 0, 152, 64, 0x0080, 0x0500, "read-t40"},   /* S 4 to 41: x 30 and 31 read S 34 and 35 */
        {0, 0, 152, 64, 0x0080, 0x04c0, "read-t38"},
    };
    static const uint32_t primitives[] = {0xfb0000ff, 0x900000ff};
    char name[48];
    for (unsigned g = 0; g < sizeof geometry / sizeof geometry[0]; g++)
        for (unsigned p = 0; p < 2; p++) {
            snprintf(name, sizeof name, "strip37end-%s-p%u", geometry[g].name, p);
            Case *k = add(name, 0x000c0f, PASS_IN, 0x119623, 0xff2fffff, STRIP37END);
            k->primitive = primitives[p];
            k->environment = 0;
            memory(k, (g + p) % 5);
            rect(k, geometry[g].x0, geometry[g].y0, geometry[g].x1, geometry[g].y1, geometry[g].s, geometry[g].t,
                 0x0400, 0x0400);
        }
}

/* 002caf 005041cc / 71fee3 fffff7fb: NOISE * PRIMITIVE, alpha PRIMITIVE, FORCE_BL alpha blend, wrap coverage,
   antialiasing with image read and clear on coverage, noise dither, no depth (Windy to Barn Boys task 48,157: a
   9 x 1 rectangle with whole-pixel edges). The combiner reads no texel. The step counts of the noise word after
   each case decide how many generator draws a pixel takes and in which order. */
static void noiseCombinerCases(void) {
    static const struct { unsigned x0, y0, x1, y1; const char *name; } geometry[] = {
        {16, 20, 52, 24, "game"},   /* 9 x 1, as the game's */
        {8, 32, 44, 40, "rows2"},   /* 9 x 2 */
        {0, 0, 128, 64, "all"},     /* the whole area */
        {40, 4, 140, 60, "right"},  /* past the right edge */
        {0, 20, 96, 100, "bottom"}, /* past the bottom edge */
        {20, 8, 24, 12, "one"},     /* one pixel */
    };
    static const uint32_t primitives[] = {0xffffffff, 0xff8040c0, 0x40c0ff80, 0x80808000, 0x203040ff};
    static const uint32_t seeds[] = {3, 0x1234567, 0x9abcdef0, 0x55aa55aa};
    char name[48];
    unsigned n = 0;
    for (unsigned g = 0; g < sizeof geometry / sizeof geometry[0]; g++)
        for (unsigned p = 0; p < sizeof primitives / sizeof primitives[0]; p++, n++) {
            snprintf(name, sizeof name, "noisecomb-%s-p%u", geometry[g].name, p);
            Case *k = add(name, 0x002caf, 0x005041cc, 0x71fee3, 0xfffff7fb, RGBA16);
            k->primitive = primitives[p];
            k->environment = 0;
            k->seed = seeds[n % 4];
            memory(k, n % 5);
            rect(k, geometry[g].x0, geometry[g].y0, geometry[g].x1, geometry[g].y1, 0, 0, 0x0400, 0x0400);
        }
    for (unsigned m = 0; m < sizeof memories / sizeof memories[0]; m++) {
        snprintf(name, sizeof name, "noisecomb-mem-%s", memories[m].name);
        Case *k = add(name, 0x002caf, 0x005041cc, 0x71fee3, 0xfffff7fb, RGBA16);
        k->primitive = 0xc06020a0;
        k->environment = 0;
        k->seed = seeds[m % 4];
        memory(k, m);
        rect(k, 0, 0, 128, 64, 0, 0, 0x0400, 0x0400);
    }
}

/* 102caf 0c1841cc / 111403 ff0fffff: two cycles, TEXEL0 * TEXEL1 for colour and alpha, then COMBINED * PRIMITIVE,
   the first blender cycle passes IN and the second blends with FORCE_BL, wrap coverage with antialiasing, image
   read and clear on coverage, three-point filter, noise dither (Windy to Barn Boys task 48,178: a rectangle from
   x 1.75 to 101.0 and y 138.0 to 202.0, primitive ff0000ff). The game's S, T and steps are not known, so the
   cases sweep them: the game's left edge and whole-pixel edges, starts across the mask and the ramp and before
   the tile, steps 1.0, 0.5 and 0.65, past the right and the bottom edge, both ramp origins. */
static void twoCycleCombinedCases(void) {
    static const struct { unsigned x0, y0, x1, y1; uint32_t s, t, ds, dt; const char *name; } geometry[] = {
        {7, 0, 404, 64, 0x2000, 0x2000, 0x0400, 0x0400, "game"},     /* x from 1.75, past the right edge */
        {8, 4, 120, 60, 0x2000, 0x2500, 0x0400, 0x0400, "t40"},      /* T 296: row 40 of the mask */
        {0, 0, 128, 64, 0x2500, 0x2000, 0x0400, 0x0400, "s40"},      /* S 296 */
        {4, 8, 124, 100, 0x2000, 0x2000, 0x0200, 0x0200, "half"},    /* steps 0.5, past the bottom edge */
        {6, 2, 126, 62, 0x2010, 0x2018, 0x029b, 0x0400, "frac"},     /* half-texel starts, S step 0.65 */
        {0, 0, 128, 64, 0x1f80, 0x1fa0, 0x0400, 0x0400, "before"},   /* S and T before the tile (clamp) */
        {20, 8, 24, 12, 0x2120, 0x2200, 0x0400, 0x0400, "one"},      /* one pixel */
    };
    static const uint32_t primitives[] = {0xff0000ff, 0x80c040a0, 0xffffff40};
    static const uint32_t seeds[] = {3, 0x1234567, 0x9abcdef0, 0x55aa55aa};
    char name[48];
    unsigned n = 0;
    for (unsigned l = 0; l < 2; l++)
        for (unsigned g = 0; g < sizeof geometry / sizeof geometry[0]; g++)
            for (unsigned p = 0; p < sizeof primitives / sizeof primitives[0]; p++, n++) {
                snprintf(name, sizeof name, "twocomb-%s-%s-p%u", l ? "r1212" : "r780", geometry[g].name, p);
                Case *k = add(name, 0x102caf, 0x0c1841cc, 0x111403, 0xff0fffff, l ? TWOCOMB1212 : TWOCOMB780);
                k->primitive = primitives[p];
                k->environment = 0;
                k->seed = seeds[n % 4];
                memory(k, n % 5);
                rect(k, geometry[g].x0, geometry[g].y0, geometry[g].x1, geometry[g].y1, geometry[g].s, geometry[g].t,
                     geometry[g].ds, geometry[g].dt);
            }
}

/* 002c3f 00504244 / ffd3ff ffa6ff7f: ENVIRONMENT, alpha ENVIRONMENT * TEXEL0, three-point filter, magic-square RGB
   dither and no alpha dither, FORCE_BL alpha blend, full coverage, no depth (Windy to Barn Boys task 76,944 and
   on: one 32 x 32 rectangle from (18, 60) with whole-pixel edges over the i8w32 tile, environment ff8020 with
   alpha 0x00 to 0x7f). The game's S, T and steps were not printed, so the cases sweep them. */
static void envI8Cases(void) {
    static const struct { unsigned x0, y0, x1, y1; uint32_t s, t, ds, dt; const char *name; } geometry[] = {
        {0, 0, 128, 64, 0x0000, 0x0000, 0x0400, 0x0400, "game"},    /* from S 0 and T 0, step 1.0 */
        {8, 4, 136, 68, 0x0000, 0x0000, 0x0400, 0x0400, "right"},   /* from (2, 1), past the right edge */
        {0, 0, 128, 100, 0x0000, 0x0200, 0x0400, 0x0400, "bottom"}, /* from T 16, past the bottom edge and the tile */
        {0, 0, 128, 64, 0xff80, 0xffc0, 0x0400, 0x0400, "before"},  /* S -4 and T -2: before the tile (clamp) */
        {0, 0, 128, 64, 0x0010, 0x0008, 0x0200, 0x0200, "half"},    /* half-texel starts, steps 0.5 */
        {0, 0, 128, 64, 0x0000, 0x0000, 0x0800, 0x0800, "double"},  /* steps 2.0, past the extent */
        {20, 8, 24, 12, 0x0140, 0x0100, 0x0400, 0x0400, "one"},     /* one pixel */
    };
    static const uint32_t environments[] = {0xff802000, 0xff802005, 0xff80203a, 0xff80207f, 0x40c0ffff};
    char name[48];
    unsigned n = 0;
    for (unsigned g = 0; g < sizeof geometry / sizeof geometry[0]; g++)
        for (unsigned e = 0; e < sizeof environments / sizeof environments[0]; e++, n++) {
            snprintf(name, sizeof name, "envi8-%s-e%u", geometry[g].name, e);
            Case *k = add(name, MAGIC_NONE, ALPHA_BLEND, 0xffd3ff, 0xffa6ff7f, I8W32);
            k->primitive = n % 3 ? 0x00000000 : 0x00000043;
            k->environment = environments[e];
            memory(k, n % 5);
            rect(k, geometry[g].x0, geometry[g].y0, geometry[g].x1, geometry[g].y1, geometry[g].s, geometry[g].t,
                 geometry[g].ds, geometry[g].dt);
        }
}

/* 002caf 00504340 / 129a25 ff37ffff (Barn to Cog Land tasks 83,588 to 83,598): TEXEL0 * ENVIRONMENT for colour and
   alpha, the three-point filter, noise dither, FORCE_BL alpha blend, coverage save, image read, no depth. The game
   draws two sprites with fractional edges. One is the RGBA32 16 x 16 tile over 15 x 15 pixels with steps 1.049, from
   S 0.0 at (20.5, 164.75) and (51.5, 172.5), and from S 41.97, 105.69 and 169.41 (past the clamped tile) over a
   rectangle of no width at x 0. The other is the RGBA32 32 x 32 tile over about 6 x 6 pixels, four times a task:
   from S and T 31.0 with steps -5.523 and -5.034, from S 0.0 and T 31.0 with steps 5.109 and -5.109, and from 0.0
   with steps 4.610. Environment ffffff with alpha 0xa1 to 0xff, primitive 0. The cases: each form at the game's
   size and fractions in the table's area, the 32 x 32 forms also over a larger area, the game's environments and a
   coloured one, five memories, own noise seeds. */
static void barnEnvCases(void) {
    static const uint32_t environments[] = {0xffffffff, 0xfffffff4, 0xffffffe7, 0xffffffa1, 0xffffffe1, 0x80ff40c0};
    static const struct { unsigned x0, y0, x1, y1; uint32_t s, t, ds, dt; const char *name; } small[] = {
        {18, 3, 78, 63, 0x0000, 0x0000, 0x0432, 0x0432, "s0"},        /* 15 x 15 from (4.5, 0.75), as task 83,594 */
        {14, 2, 74, 62, 0x0000, 0x0000, 0x0432, 0x0432, "s0b"},       /* from (3.5, 0.5), as task 83,595 */
        {42, 1, 102, 61, 0x053f, 0x0000, 0x0432, 0x0432, "s42"},      /* from S 41.97: the clamped edge texel */
        {66, 2, 126, 62, 0x0d36, 0x0000, 0x0432, 0x0432, "s106"},     /* from S 105.69 */
        {1, 3, 61, 63, 0x152d, 0x0000, 0x0432, 0x0432, "s169"},       /* from S 169.41 */
        {0, 2, 0, 62, 0x152d, 0x0000, 0x0432, 0x0432, "empty"},       /* the game's rectangle of no width */
        {37, 5, 37, 47, 0x0000, 0x0000, 0x0432, 0x0432, "emptyfrac"}, /* no width at x 9.25, y 1.25 to 11.75 */
        {64, 0, 64, 64, 0x0000, 0x0000, 0x0432, 0x0432, "emptymid"},  /* no width at x 16.0, every row */
        {43, 6, 40, 50, 0x0000, 0x0000, 0x0432, 0x0432, "crossed"},   /* the left edge 0.75 past the right edge */
        {38, 6, 37, 50, 0x0000, 0x0000, 0x0432, 0x0432, "crossedq"},  /* the left edge 0.25 past the right edge */
        {10, 30, 70, 30, 0x0000, 0x0000, 0x0432, 0x0432, "flat"},     /* no height at y 7.5 */
    };
    static const struct { unsigned x0, y0, x1, y1; uint32_t s, t, ds, dt; const char *name; } flips[] = {
        {5, 10, 27, 32, 0x03e0, 0x03e0, 0xe9e8, 0xe9e8, "st31m5523"}, /* 5.5 x 5.5 from (1.25, 2.5) */
        {36, 5, 60, 29, 0x0000, 0x03e0, 0x1470, 0xeb90, "s0t31"},     /* 6 x 6 from (9.0, 1.25) */
        {71, 11, 97, 38, 0x0000, 0x0000, 0x1271, 0x1271, "st0"},      /* 6.5 x 6.75 from (17.75, 2.75) */
        {100, 32, 124, 57, 0x03e0, 0x03e0, 0xebdd, 0xebdd, "st31m5034"}, /* 6 x 6.25 from (25.0, 8.0) */
    };
    char name[48];
    unsigned n = 0;
    for (unsigned g = 0; g < sizeof small / sizeof small[0]; g++)
        for (unsigned m = 0; m < sizeof memories / sizeof memories[0]; m++, n++) {
            snprintf(name, sizeof name, "barnenv-w16-%s-%s", small[g].name, memories[m].name);
            Case *k = add(name, 0x002caf, 0x00504340, 0x129a25, 0xff37ffff, RGBA32W16X16);
            k->primitive = 0;
            k->environment = environments[(g + m) % 6];
            k->seed = 0x8358 + 7 * n;
            memory(k, m);
            rect(k, small[g].x0, small[g].y0, small[g].x1, small[g].y1, small[g].s, small[g].t, small[g].ds, small[g].dt);
        }
    for (unsigned g = 0; g < sizeof flips / sizeof flips[0]; g++)
        for (unsigned m = 0; m < sizeof memories / sizeof memories[0]; m++, n++) {
            snprintf(name, sizeof name, "barnenv-w32-%s-%s", flips[g].name, memories[m].name);
            Case *k = add(name, 0x002caf, 0x00504340, 0x129a25, 0xff37ffff, RGBA32);
            k->primitive = 0;
            k->environment = environments[(g + m + 1) % 6];
            k->seed = 0x8358 + 7 * n;
            memory(k, m);
            rect(k, flips[g].x0, flips[g].y0, flips[g].x1, flips[g].y1, flips[g].s, flips[g].t, flips[g].ds, flips[g].dt);
        }
    /* The flipped forms over the whole area: 28 x 15 pixels, steps a fifth of the game's. */
    for (unsigned g = 0; g < sizeof flips / sizeof flips[0]; g++, n++) {
        snprintf(name, sizeof name, "barnenv-w32-%s-large", flips[g].name);
        Case *k = add(name, 0x002caf, 0x00504340, 0x129a25, 0xff37ffff, RGBA32);
        k->primitive = 0;
        k->environment = environments[g + 1];
        k->seed = 0x8358 + 7 * n;
        memory(k, g);
        uint32_t ds = (uint32_t)(uint16_t)((int16_t)flips[g].ds / 5), dt = (uint32_t)(uint16_t)((int16_t)flips[g].dt / 5);
        rect(k, 2 + g, 2, 114 + g, 62, flips[g].s, flips[g].t, ds, dt);
    }
    /* Two-cycle noisy rectangles of no width, in the forms of twocomb-* (102caf 0c1841cc / 111403 ff0fffff) and
       ripple-* (102caf 0c184a54 / 30b5ff 5ffefe38): a two-cycle noisy rectangle also clocks a trailing pixel per row. */
    for (unsigned f = 0; f < 4; f++, n++) {
        static const unsigned xs[] = {0, 37, 0, 36}; /* the ripple row is measured with whole-pixel edges only */
        snprintf(name, sizeof name, "barnenv-2c-%s-x%u", f < 2 ? "twocomb" : "ripple", xs[f]);
        Case *k = f < 2 ? add(name, 0x102caf, 0x0c1841cc, 0x111403, 0xff0fffff, TWOCOMB780)
                        : add(name, 0x102caf, 0x0c184a54, 0x30b5ff, 0x5ffefe38, RIPPLE16);
        k->primitive = f < 2 ? 0xff0000ff : 0xffffff80;
        k->environment = 0;
        if (f >= 2) k->primitiveDepth = 0x71c80000;
        k->seed = 0x8358 + 7 * n;
        memory(k, f);
        rect(k, xs[f], f < 2 ? 2 + f : 4 * f - 4, xs[f], f < 2 ? 50 + f : 4 * f + 44, f < 2 ? 0x2000 : 0x2003, f < 2 ? 0x2000 : 0x200b,
             f < 2 ? 0x0400 : 0x0323, f < 2 ? 0x0400 : 0x0323);
    }
}

/* 002c4f 005041c8 / 129a25 ff37ffff (hoverboard task 23,450 and 49 later tasks): the pair of envsprite-* (TEXEL0 *
   ENVIRONMENT for colour and alpha, antialiased, wrap coverage, colour on coverage, the alpha blend, no depth) with
   Bayer RGB dither and pattern alpha dither in place of noise. The game draws the RGBA32 16 x 16 clamp tile in
   three forms, with fractional edges, environment ffffff and alphas 0x0f to 0xa4: 13.25 x 11.5 pixels from S and T
   0 with steps 1.19 and 1.34, 20.25 x 9.25 from S 15.0 and T 5.53 with steps -0.78 and -0.67, and 5 x 4.5 from S
   and T 15.0 with steps -3.10 and -3.34. The table's layout hoverrgba32 has its extent at 8.0, so S and T are 8.0
   more. The cases: the three forms with the game's alphas, two runs of eight alphas over the whole area (0x80 to
   0x87, where the alpha dither moves the blend weight from 16 to 17, and 0xf8 to 0xff, where it moves the alpha to
   255 and the blend off), opaque colours over the whole area and at each pixel phase, each fraction of each edge,
   the flips, and memory coverage 0 to 7. */
static void hoverBayerCases(void) {
    static const struct { unsigned x0, y0, x1, y1; uint32_t s, t, ds, dt; const char *name; } forms[] = {
        {6, 3, 59, 49, 0x0100, 0x0100, 0x04c6, 0x055a, "a"},  /* 13.25 x 11.5 from (1.5, 0.75), as task 23,450 */
        {4, 8, 85, 45, 0x02e0, 0x01b1, 0xfce2, 0xfd56, "b"},  /* 20.25 x 9.25 from (1.0, 2.0) */
        {90, 20, 110, 38, 0x02e0, 0x02e0, 0xf39d, 0xf2a4, "c"}, /* 5 x 4.5 from (22.5, 5.0) */
    };
    static const uint8_t alphas[] = {0x8f, 0x9c, 0xa4, 0x78, 0x4b, 0x1e, 0x69, 0x3c, 0x0f};
    char name[48];
    unsigned n = 0;
    for (unsigned g = 0; g < sizeof forms / sizeof forms[0]; g++)
        for (unsigned a = 0; a < sizeof alphas; a++, n++) {
            snprintf(name, sizeof name, "hoverbayer-%s-a%02x", forms[g].name, alphas[a]);
            Case *k = add(name, 0x002c4f, 0x005041c8, 0x129a25, 0xff37ffff, HOVERRGBA32);
            k->primitive = 0;
            k->environment = 0xffffff00 | alphas[a];
            k->seed = 0x2345 + 3 * n;
            memory(k, (g + a) % 5);
            rect(k, forms[g].x0, forms[g].y0, forms[g].x1, forms[g].y1, forms[g].s, forms[g].t, forms[g].ds, forms[g].dt);
        }
    for (unsigned a = 0; a < 16; a++, n++) {
        unsigned alpha = a < 8 ? 0x80 + a : 0xf0 + a;
        snprintf(name, sizeof name, "hoverbayer-sweep-a%02x", alpha);
        Case *k = add(name, 0x002c4f, 0x005041c8, 0x129a25, 0xff37ffff, HOVERRGBA32);
        k->primitive = 0;
        k->environment = (a < 8 ? 0x3060a000 : 0xffffff00) | alpha;
        k->seed = 0x2345 + 3 * n;
        memory(k, a < 8 ? 3 : 2);
        rect(k, 0, 0, 128, 64, 0x0100 + 0x0003 * a, 0x0100 + 0x0005 * a, 0x0233, 0x0466);
    }
    static const uint32_t opaque[] = {0xffffffff, 0x80ff40ff, 0xa0a0a0ff, 0x404040ff};
    for (unsigned c = 0; c < 4; c++, n++) {
        snprintf(name, sizeof name, "hoverbayer-opaque-%u", c);
        Case *k = add(name, 0x002c4f, 0x005041c8, 0x129a25, 0xff37ffff, HOVERRGBA32);
        k->primitive = 0;
        k->environment = opaque[c];
        k->seed = 0x2345 + 3 * n;
        memory(k, c);
        rect(k, 0, 0, 128, 64, 0x0100 + 0x0011 * c, 0x0100 + 0x0007 * c, 0x0200 + 0x0051 * c, 0x0400 - 0x0073 * c);
    }
    for (unsigned p = 1; p < 4; p++, n++) {
        snprintf(name, sizeof name, "hoverbayer-phase-%u", p);
        Case *k = add(name, 0x002c4f, 0x005041c8, 0x129a25, 0xff37ffff, HOVERRGBA32);
        k->primitive = 0;
        k->environment = 0xc0e0ffb0 + 0x11 * p;
        k->seed = 0x2345 + 3 * n;
        memory(k, p + 1);
        rect(k, 4 * p + p, 4 * p + 3 - p, 100 + 4 * p, 40 + 4 * p, 0x0100, 0x0100, 0x02aa, 0x0355);
    }
    for (unsigned f = 0; f < 16; f++, n++) {
        unsigned x0 = 4 + 30 * (f & 3) + (f & 3), y0 = 2 + 4 * (f >> 2) + (f >> 2);
        unsigned x1 = x0 + 21 + 8 * (f >> 3) + (f >> 2), y1 = y0 + 30 + (f & 3);
        snprintf(name, sizeof name, "hoverbayer-f%u", f);
        Case *k = add(name, 0x002c4f, 0x005041c8, 0x129a25, 0xff37ffff, HOVERRGBA32);
        k->primitive = 0;
        k->environment = 0xffffff00 | alphas[f % 9];
        k->seed = 0x2345 + 3 * n;
        memory(k, f % 5);
        rect(k, x0, y0, x1, y1, 0x0100 + 0x0010 * f, 0x02e0 - 0x0009 * f, f & 1 ? 0xfce2 : 0x04c6, f & 2 ? 0xfd56 : 0x055a);
    }
    static const struct { uint32_t s, t, ds, dt; const char *name; } flips[] = {
        {0x02e0, 0x0100, 0xfa00, 0x0400, "s"}, {0x0100, 0x02e0, 0x0600, 0xfc00, "t"},
        {0x02e0, 0x02e0, 0xfe00, 0xfc00, "st"}, {0x02ff, 0x02e8, 0xf39d, 0xf2a4, "stfast"},
    };
    for (unsigned f = 0; f < 4; f++, n++) {
        snprintf(name, sizeof name, "hoverbayer-flip-%s", flips[f].name);
        Case *k = add(name, 0x002c4f, 0x005041c8, 0x129a25, 0xff37ffff, HOVERRGBA32);
        k->primitive = 0;
        k->environment = 0xffffff00 | alphas[2 * f];
        k->seed = 0x2345 + 3 * n;
        memory(k, f + 1);
        rect(k, 2 + 3 * f, 1 + f, 118 + f, 61 - f, flips[f].s, flips[f].t, flips[f].ds, flips[f].dt);
    }
    for (unsigned cvg = 0; cvg < 8; cvg++, n++) {
        snprintf(name, sizeof name, "hoverbayer-cvg%u", cvg);
        Case *k = add(name, 0x002c4f, 0x005041c8, 0x129a25, 0xff37ffff, HOVERRGBA32);
        k->primitive = 0;
        k->environment = 0xffffff8f + 0x0d * (cvg & 3);
        k->color = (uint16_t)(0x5a52 | (cvg >> 2));
        k->coverage = (uint8_t)(cvg & 3);
        k->seed = 0x2345 + 3 * n;
        rect(k, 6 + (cvg & 3), 3 + (cvg >> 1), 99 + 3 * (cvg & 1), 49 + (cvg >> 1), 0x0100, 0x0100, 0x04c6, 0x055a);
    }
}

/* 002c3f 00504244 / 129a25 ff37ffff (hoverboard tasks 65,210 to 69,549, 4,072 tasks): TEXEL0 * ENVIRONMENT for
   colour and alpha, magic-square RGB dither and no alpha dither, the alpha blend with FORCE_BL, full coverage, image
   read, the primitive depth source without a depth test or update, no antialiasing. The game draws the IA8 32 x 32
   clamp tile over 41 x 41 pixels with whole-pixel edges from (125.0, 7.0), S and T 0 with steps 0.776, environment
   ffffff80. The table's layout hoveria8 has its extent at 8.0, so S and T are 8.0 more. The cases: the game's step
   over four bands of T and five memories, environment alphas around 0x80 and a coloured environment, the three
   other pixel phases, other steps, memory coverage 0 to 7, a nearer memory depth, and two fractional edges, which
   the game does not send (they stop as "sprite edge fraction"). */
static void hoverMagicCases(void) {
    static const uint32_t starts[] = {0x0100, 0x0220, 0x0340, 0x0460};
    char name[48];
    unsigned n = 0;
    for (unsigned b = 0; b < 4; b++)
        for (unsigned m = 0; m < sizeof memories / sizeof memories[0]; m++, n++) {
            snprintf(name, sizeof name, "hovermagic-t%u-%s", b, memories[m].name);
            Case *k = add(name, MAGIC_NONE, ALPHA_BLEND, 0x129a25, 0xff37ffff, HOVERIA8);
            k->primitive = 0;
            k->environment = 0xffffff80;
            k->seed = 0x6521 + 3 * n;
            memory(k, m);
            rect(k, 0, 0, 128, 64, 0x0100 + 0x0008 * m, starts[b], 0x031a, 0x031a);
        }
    static const uint32_t environments[] = {0xffffff00, 0xffffff40, 0xffffff7f, 0xffffff81, 0xffffffc0, 0xfffffff8,
                                            0xffffffff, 0xffffff08, 0x80ff4080, 0x3060a0c0};
    for (unsigned e = 0; e < sizeof environments / sizeof environments[0]; e++, n++) {
        snprintf(name, sizeof name, "hovermagic-env%u", e);
        Case *k = add(name, MAGIC_NONE, ALPHA_BLEND, 0x129a25, 0xff37ffff, HOVERIA8);
        k->primitive = 0;
        k->environment = environments[e];
        k->seed = 0x6521 + 3 * n;
        memory(k, e % 5);
        rect(k, 0, 0, 128, 64, 0x0100 + 0x0011 * e, 0x0100 + 0x0023 * e, 0x031a, 0x031a);
    }
    for (unsigned p = 1; p < 4; p++, n++) {
        snprintf(name, sizeof name, "hovermagic-phase%u", p);
        Case *k = add(name, MAGIC_NONE, ALPHA_BLEND, 0x129a25, 0xff37ffff, HOVERIA8);
        k->primitive = 0;
        k->environment = 0xffffff80;
        k->seed = 0x6521 + 3 * n;
        memory(k, p);
        rect(k, 4 * p, 4 * (3 - p), 4 * (p + 26), 4 * (15 - p), 0x0100, 0x0100, 0x031a, 0x031a);
    }
    static const uint32_t steps[] = {0x0400, 0x0200};
    for (unsigned d = 0; d < 2; d++, n++) {
        snprintf(name, sizeof name, "hovermagic-step%04x", steps[d]);
        Case *k = add(name, MAGIC_NONE, ALPHA_BLEND, 0x129a25, 0xff37ffff, HOVERIA8);
        k->primitive = 0;
        k->environment = 0xffffff80;
        k->seed = 0x6521 + 3 * n;
        memory(k, d + 2);
        rect(k, 0, 0, 128, 64, 0x0100, 0x0100 + 0x0100 * d, steps[d], steps[d]);
    }
    for (unsigned cvg = 0; cvg < 8; cvg++, n++) {
        snprintf(name, sizeof name, "hovermagic-cvg%u", cvg);
        Case *k = add(name, MAGIC_NONE, ALPHA_BLEND, 0x129a25, 0xff37ffff, HOVERIA8);
        k->primitive = 0;
        k->environment = 0xffffff80;
        k->color = (uint16_t)(0x5a52 | (cvg >> 2));
        k->coverage = (uint8_t)(cvg & 3);
        k->seed = 0x6521 + 3 * n;
        rect(k, 4 + 4 * (cvg & 3), 4 * (cvg >> 2), 100 + 4 * (cvg & 3), 40 + 4 * (cvg >> 2), 0x0100, 0x0100, 0x031a, 0x031a);
    }
    for (unsigned z = 0; z < 2; z++, n++) {
        snprintf(name, sizeof name, "hovermagic-depth%u", z);
        Case *k = add(name, MAGIC_NONE, ALPHA_BLEND, 0x129a25, 0xff37ffff, HOVERIA8);
        k->primitive = 0;
        k->environment = 0xffffff80;
        k->primitiveDepth = z ? 0x7fff0000 : 0x00390000;
        k->depth = packed(z ? 0x100 : 0x3f000);
        k->seed = 0x6521 + 3 * n;
        memory(k, 2 + z);
        rect(k, 0, 0, 128, 64, 0x0100, 0x0100, 0x031a, 0x031a);
    }
    for (unsigned f = 0; f < 2; f++, n++) {
        snprintf(name, sizeof name, "hovermagic-frac%u", f);
        Case *k = add(name, MAGIC_NONE, ALPHA_BLEND, 0x129a25, 0xff37ffff, HOVERIA8);
        k->primitive = 0;
        k->environment = 0xffffff80;
        k->seed = 0x6521 + 3 * n;
        memory(k, f);
        rect(k, 5 + f, 2 + f, 110 + f, 50 + 3 * f, 0x0100, 0x0100, 0x031a, 0x031a);
    }
}

/* 002c3f 00504244 / 62fec5 fffffbfd (hoverboard tasks 65,211 to 69,028, 3,626 tasks): ENVIRONMENT for colour and
   alpha, no texel, in the othermode of hovermagic-* (magic-square RGB dither, no alpha dither, the alpha blend with
   FORCE_BL, full coverage, image read, no depth test, no antialiasing). The game draws squares of 2 x 2 pixels with
   the same fraction on both edges of each axis, at all 16 phases, from S and T 0 with steps 1.0, environment
   2055ffff or ff3737ff, over the IA8 tile of hovermagic-*. The cases: the 16 phases with each of the two
   environments over five memories, translucent and coloured environments, three other sizes, two colours over the
   whole area, memory coverage 0 to 7. */
static void hoverSpotCases(void) {
    static const uint32_t environments[] = {0x2055ffff, 0xff3737ff};
    char name[48];
    unsigned n = 0;
    for (unsigned e = 0; e < 2; e++)
        for (unsigned f = 0; f < 16; f++, n++) {
            unsigned i = 16 * e + f, x0 = 4 * (1 + 5 * (i % 6)) + (f & 3), y0 = 4 * (1 + 4 * ((i / 6) % 3)) + (f >> 2);
            snprintf(name, sizeof name, "hoverspot-e%u-x%uy%u", e, f & 3, f >> 2);
            Case *k = add(name, MAGIC_NONE, ALPHA_BLEND, 0x62fec5, 0xfffffbfd, HOVERIA8);
            k->primitive = 0;
            k->environment = environments[e];
            k->seed = 0x6522 + 3 * n;
            memory(k, i % 5);
            rect(k, x0, y0, x0 + 8, y0 + 8, 0x0100, 0x0100, 0x0400, 0x0400);
        }
    static const uint32_t others[] = {0x2055ff80, 0xff373740, 0x80c040ff, 0x0a0b0cff};
    for (unsigned e = 0; e < 4; e++, n++) {
        snprintf(name, sizeof name, "hoverspot-env%u", e);
        Case *k = add(name, MAGIC_NONE, ALPHA_BLEND, 0x62fec5, 0xfffffbfd, HOVERIA8);
        k->primitive = 0;
        k->environment = others[e];
        k->seed = 0x6522 + 3 * n;
        memory(k, e + 1);
        rect(k, 5 + 30 * e, 6 + e, 13 + 30 * e, 14 + e, 0x0100, 0x0100, 0x0400, 0x0400);
    }
    static const struct { unsigned x0, y0, x1, y1; const char *name; } sizes[] = {
        {9, 10, 13, 14, "1x1"}, {42, 7, 54, 19, "3x3"}, {71, 25, 95, 41, "6x4"},
    };
    for (unsigned g = 0; g < 3; g++, n++) {
        snprintf(name, sizeof name, "hoverspot-%s", sizes[g].name);
        Case *k = add(name, MAGIC_NONE, ALPHA_BLEND, 0x62fec5, 0xfffffbfd, HOVERIA8);
        k->primitive = 0;
        k->environment = environments[g & 1];
        k->seed = 0x6522 + 3 * n;
        memory(k, g + 2);
        rect(k, sizes[g].x0, sizes[g].y0, sizes[g].x1, sizes[g].y1, 0x0100, 0x0100, 0x0400, 0x0400);
    }
    for (unsigned cvg = 0; cvg < 8; cvg++, n++) {
        snprintf(name, sizeof name, "hoverspot-cvg%u", cvg);
        Case *k = add(name, MAGIC_NONE, ALPHA_BLEND, 0x62fec5, 0xfffffbfd, HOVERIA8);
        k->primitive = 0;
        k->environment = environments[cvg & 1];
        k->color = (uint16_t)(0x5a52 | (cvg >> 2));
        k->coverage = (uint8_t)(cvg & 3);
        k->seed = 0x6522 + 3 * n;
        unsigned x0 = 4 + 15 * cvg + (cvg & 3), y0 = 20 + (cvg >> 1);
        rect(k, x0, y0, x0 + 8, y0 + 8, 0x0100, 0x0100, 0x0400, 0x0400);
    }
    /* Colour channels from 0x81 to 0xfe over the whole area: there 1.0 as 0xff in place of 0x100 gives one less. */
    static const uint32_t ones[] = {0x8991c9ff, 0xa1b9d1ff};
    for (unsigned e = 0; e < 2; e++, n++) {
        snprintf(name, sizeof name, "hoverspot-one%u", e);
        Case *k = add(name, MAGIC_NONE, ALPHA_BLEND, 0x62fec5, 0xfffffbfd, HOVERIA8);
        k->primitive = 0;
        k->environment = ones[e];
        k->seed = 0x6522 + 3 * n;
        memory(k, 3 * e);
        rect(k, 0, 0, 128, 64, 0x0100, 0x0100, 0x0400, 0x0400);
    }
}

/* Hoverboard segment 10: 002caf 00504354 / ffffff fffcf279, TEXEL0 and alpha TEXEL0 in
   the othermode of the lens sprites (noise dither, the alpha blend, coverage save, depth compare with the primitive
   depth, no update). 501 rectangles in 150 tasks from 74,690 to 74,840: primitive and environment 0, the
   RGBA32 32 x 32 clamped tile at 0 (here hbrgba32 at 8.0), every edge fraction, squares of 8 to 140
   pixels with equal steps of 0.229 to 3.274 texels (0.130 to 0.624 in the cut rectangles), from S and T 0
   or 31.0 in the four flips, cut at the left of the screen and past the right scissor, primitive depths
   0x346e0 to 0x3f800 with dz 0. The cases: the game's steps in four flips over five memories, the cut
   starts, each edge fraction in two sizes, memory coverage 0 to 7, the depth window over empty and partly
   covered memory, the right and bottom scissor, a small and a large step, and four noise seeds. */
static void hoverSaveCases(void) {
    const uint32_t mh = 0x002caf, ml = 0x00504354, ch = 0xffffff, cl = 0xfffcf279;
    const uint32_t depth = 0x7e830000; /* the game's most common primitive depth, 0x3f418 */
    static const struct { uint32_t s, t, ds, dt; const char *name; } flips[] = {
        {0x0100, 0x0100, 0x0975, 0x0975, "pp"}, {0x0100, 0x04e0, 0x057b, 0xfa85, "pn"},
        {0x04e0, 0x0100, 0xf68b, 0x0975, "np"}, {0x04e0, 0x04e0, 0xf876, 0xf876, "nn"},
    };
    static const int offsets[] = {-4096, -8, 0, 8, 4096};
    static const uint32_t seeds[] = {0x00000000, 0x12345678, 0x9e3779b9, 0xfffffffe};
    char name[48];
    unsigned n = 0;
    for (unsigned f = 0; f < 4; f++)
        for (unsigned m = 0; m < sizeof memories / sizeof memories[0]; m++) {
            snprintf(name, sizeof name, "hbsave32-game-%s-%s", flips[f].name, memories[m].name);
            Case *k = add(name, mh, ml, ch, cl, HBRGBA32);
            k->primitive = k->environment = 0;
            k->primitiveDepth = depth;
            k->seed = 0x7469 + n++;
            memory(k, m);
            rect(k, 9 + 2 * f, 2 + m, 66 + 3 * f + (m & 1), 59 - m, flips[f].s, flips[f].t, flips[f].ds,
                 flips[f].dt);
        }
    /* Cut at the left of the screen: S starts inside the tile (S 5.44, and S 29.47 with T 0.06). */
    Case *cut = add("hbsave32-cut0", mh, ml, ch, cl, HBRGBA32);
    cut->seed = 0x74e0;
    rect(cut, 0, 6, 120, 63, 0x01ae, 0x0100, 0x00e5, 0x00e5);
    cut = add("hbsave32-cut1", mh, ml, ch, cl, HBRGBA32);
    cut->seed = 0x74e1;
    rect(cut, 0, 1, 37, 38, 0x04af, 0x0102, 0x0c57, 0x0c57);
    for (unsigned f = 0; f < 16; f++)
        for (unsigned size = 0; size < 2; size++) {
            static const unsigned sizes[] = {13, 37};
            unsigned x0 = 4 + 28 * (f & 3) + (f & 3), y0 = 2 + 24 * size + (f >> 2);
            unsigned x1 = x0 + sizes[size] + (f >> 2), y1 = y0 + sizes[size] / 2 + (f & 3);
            snprintf(name, sizeof name, "hbsave32-f%u-s%u", f, size);
            Case *k = add(name, mh, ml, ch, cl, HBRGBA32);
            k->seed = 0x7480 + 2 * f + size;
            memory(k, (f + size) % 5);
            rect(k, x0, y0, x1, y1, f & 1 ? 0x04e0 : 0x0100, f & 2 ? 0x04e0 : 0x0100,
                 f & 1 ? (size ? 0xf68b : 0xf3a9) : (size ? 0x0975 : 0x0c57),
                 f & 2 ? (size ? 0xf68b : 0xf3a9) : (size ? 0x0975 : 0x0c57));
        }
    for (unsigned cvg = 0; cvg < 8; cvg++) {
        snprintf(name, sizeof name, "hbsave32-cvg%u", cvg);
        Case *k = add(name, mh, ml, ch, cl, HBRGBA32);
        k->color = (uint16_t)(0x5a52 | (cvg >> 2));
        k->coverage = (uint8_t)(cvg & 3);
        k->seed = 0x74a0 + cvg;
        rect(k, 9 + (cvg & 3), 6 + (cvg >> 1), 101 + 3 * (cvg & 1), 47 + (cvg >> 1), 0x0100, 0x0100, 0x0502, 0x0502);
    }
    for (unsigned o = 0; o < sizeof offsets / sizeof offsets[0]; o++)
        for (unsigned m = 0; m < 2; m++) {
            snprintf(name, sizeof name, "hbsave32-z%d-%s", offsets[o], memories[m ? 2 : 0].name);
            Case *k = add(name, mh, ml, ch, cl, HBRGBA32);
            k->depth = packed((unsigned)((int)(((depth >> 16) & 0x7fff) << 3) + offsets[o]));
            memory(k, m ? 2 : 0);
            k->seed = 0x74b0 + 2 * o + m;
            rect(k, 11, 6, 107, 53, 0x04e0, 0x04e0, 0xf876, 0xf876);
        }
    /* The right and the bottom scissor: past the right edge, past the bottom edge, past both, and wholly past the
       right edge (the game sends rectangles to x 404 with the scissor at 290). */
    static const struct { unsigned x0, y0, x1, y1; } clips[] = {
        {86, 9, 171, 51}, {21, 30, 78, 93}, {97, 41, 199, 97}, {141, 5, 205, 47},
    };
    for (unsigned c = 0; c < sizeof clips / sizeof clips[0]; c++) {
        snprintf(name, sizeof name, "hbsave32-clip%u", c);
        Case *k = add(name, mh, ml, ch, cl, HBRGBA32);
        k->seed = 0x74c0 + c;
        memory(k, c % 5);
        rect(k, clips[c].x0, clips[c].y0, clips[c].x1, clips[c].y1, 0x0100, 0x0100, 0x0502, 0x0502);
    }
    /* A small step over the whole area, 0x00e5 (0.224 texels, the step of a cut rectangle in task 74,690; the
       smallest step of an uncut rectangle is 0.229), and a large step that keeps a pixel (0x0c57, 3.085). */
    cut = add("hbsave32-step0", mh, ml, ch, cl, HBRGBA32);
    cut->seed = 0x74e2;
    rect(cut, 1, 2, 127, 63, 0x0100, 0x0100, 0x00e5, 0x00e5);
    cut = add("hbsave32-step1", mh, ml, ch, cl, HBRGBA32);
    cut->seed = 0x74e3;
    rect(cut, 3, 1, 41, 39, 0x04e0, 0x0100, 0xf3a9, 0x0c57);
    for (unsigned i = 0; i < sizeof seeds / sizeof seeds[0]; i++) {
        snprintf(name, sizeof name, "hbsave32-seed%u", i);
        Case *k = add(name, mh, ml, ch, cl, HBRGBA32);
        k->seed = seeds[i];
        memory(k, i % 5);
        rect(k, 10, 4, 82, 46, 0x0100, 0x0100, 0x0975, 0x0975);
    }
    for (unsigned i = 0; i < caseCount; i++) {
        Case *k = &cases[i];
        if (strncmp(k->name, "hbsave32-", 9)) continue;
        k->primitive = k->environment = 0;
        k->primitiveDepth = depth;
    }
}

/* Hoverboard segment 10: the bar of 002caf 00504240 / ffffff fffefb7d (fullenv-*,
   ENVIRONMENT for colour and alpha, noise dither, the alpha blend, full coverage) in tasks 68,155 to 68,806 is drawn
   over a CI4 tile with the TLUT off, which the tile view does not accept: 6 x 64 pixels from (180,
   76) with whole-pixel edges, S and T 0, S step 0.32, environment 0000b441. The combiner reads no
   texel. The cases draw over hbci4 (the shape of the game's tile): the game's bar with five
   environments over five memories, edge fractions, memory coverage 0 to 7, the right and bottom
   scissor and four noise seeds; the other two listed one-cycle pairs that read no texel, hoverspot-*
   (ENVIRONMENT, magic-square dither) and noisecomb-* (NOISE * PRIMITIVE), in eight cases each; and
   four pairs that read the texel (two in alpha only), which stay "color tile layout". */
static void hoverBarCases(void) {
    const uint32_t mh = 0x002caf, ml = 0x00504240, ch = 0xffffff, cl = 0xfffefb7d;
    static const uint32_t environments[] = {0x0000b441, 0x0000b45a, 0x48008089, 0xbd002ed4, 0xf40007f7};
    static const uint32_t seeds[] = {0x00000000, 0x12345678, 0x9e3779b9, 0xfffffffe};
    char name[48];
    unsigned n = 0;
    for (unsigned e = 0; e < 5; e++)
        for (unsigned m = 0; m < sizeof memories / sizeof memories[0]; m++) {
            snprintf(name, sizeof name, "hbbar-e%u-%s", e, memories[m].name);
            Case *k = add(name, mh, ml, ch, cl, HBCI4);
            k->primitive = 0;
            k->environment = environments[e];
            k->seed = 0x6815 + n++;
            memory(k, m);
            rect(k, 40 + 12 * m, 0, 64 + 12 * m, 64, 0x0000, 0x0000, 0x0147, 0x0000);
        }
    static const struct { unsigned x0, y0, x1, y1; } fractions[] = {
        {41, 2, 66, 63}, {42, 1, 67, 62}, {43, 3, 65, 61}, {17, 5, 39, 50},
    };
    for (unsigned f = 0; f < sizeof fractions / sizeof fractions[0]; f++) {
        snprintf(name, sizeof name, "hbbar-f%u", f);
        Case *k = add(name, mh, ml, ch, cl, HBCI4);
        k->primitive = 0;
        k->environment = environments[f];
        k->seed = 0x6815 + n++;
        memory(k, f + 1);
        rect(k, fractions[f].x0, fractions[f].y0, fractions[f].x1, fractions[f].y1, 0x0000, 0x0000, 0x0147, 0x0000);
    }
    for (unsigned cvg = 0; cvg < 8; cvg++) {
        snprintf(name, sizeof name, "hbbar-cvg%u", cvg);
        Case *k = add(name, mh, ml, ch, cl, HBCI4);
        k->primitive = 0;
        k->environment = environments[cvg % 5];
        k->color = (uint16_t)(0x5a52 | (cvg >> 2));
        k->coverage = (uint8_t)(cvg & 3);
        k->seed = 0x6815 + n++;
        rect(k, 8 + 12 * cvg, 2 + (cvg & 1), 32 + 12 * cvg, 50 + (cvg >> 1), 0x0000, 0x0000, 0x0147, 0x0000);
    }
    static const struct { unsigned x0, y0, x1, y1; } clips[] = {{104, 0, 160, 64}, {20, 30, 44, 100}};
    for (unsigned c = 0; c < 2; c++) {
        snprintf(name, sizeof name, "hbbar-clip%u", c);
        Case *k = add(name, mh, ml, ch, cl, HBCI4);
        k->primitive = 0;
        k->environment = environments[c];
        k->seed = 0x6815 + n++;
        memory(k, c + 2);
        rect(k, clips[c].x0, clips[c].y0, clips[c].x1, clips[c].y1, 0x0000, 0x0000, 0x0147, 0x0000);
    }
    for (unsigned i = 0; i < sizeof seeds / sizeof seeds[0]; i++) {
        snprintf(name, sizeof name, "hbbar-seed%u", i);
        Case *k = add(name, mh, ml, ch, cl, HBCI4);
        k->primitive = 0;
        k->environment = 0x0000b441;
        k->seed = seeds[i];
        memory(k, i % 5);
        rect(k, 4, 0, 124, 64, 0x0000, 0x0000, 0x0147, 0x0000);
    }
    /* The pair of hoverspot-*: 2 x 2 squares at four phases, two environments, and two other sizes. */
    static const uint32_t spots[] = {0x2055ffff, 0xff3737ff};
    for (unsigned i = 0; i < 8; i++) {
        unsigned f = (i * 5) & 15, x0 = 4 + 15 * i + (f & 3), y0 = 6 + 3 * (i & 3) + (f >> 2);
        unsigned size = i < 6 ? 8 : 4 * (i - 3);
        snprintf(name, sizeof name, "hbbar-spot%u", i);
        Case *k = add(name, MAGIC_NONE, ALPHA_BLEND, 0x62fec5, 0xfffffbfd, HBCI4);
        k->primitive = 0;
        k->environment = spots[i & 1];
        k->seed = 0x6815 + n++;
        memory(k, i % 5);
        rect(k, x0, y0, x0 + size, y0 + size, 0x0000, 0x0000, 0x0400, 0x0400);
    }
    /* The pair of noisecomb-*: the game's 9 x 1, 9 x 2, the whole area and past the right edge, with four seeds. */
    static const struct { unsigned x0, y0, x1, y1; } noises[] = {
        {16, 20, 52, 24}, {8, 32, 44, 40}, {0, 0, 128, 64}, {40, 4, 140, 60},
    };
    static const uint32_t primitives[] = {0xffffffff, 0xff8040c0, 0x40c0ff80, 0x203040ff};
    for (unsigned i = 0; i < 8; i++) {
        snprintf(name, sizeof name, "hbbar-noise%u", i);
        Case *k = add(name, 0x002caf, 0x005041cc, 0x71fee3, 0xfffff7fb, HBCI4);
        k->primitive = primitives[i & 3];
        k->environment = 0;
        k->seed = seeds[(i + i / 4) & 3];
        memory(k, i % 5);
        rect(k, noises[i & 3].x0, noises[i & 3].y0, noises[i & 3].x1, noises[i & 3].y1, 0, 0, 0x0400, 0x0400);
    }
    /* Pairs that read the texel over the same tile still stop by name: TEXEL0 (fulltex32-*) and TEXEL0 *
       ENVIRONMENT (envtex-*), in the bar's othermode. */
    static const uint32_t readers[2][2] = {{DECAL}, {0x129a25, 0xff37ffff}};
    for (unsigned r = 0; r < 2; r++) {
        snprintf(name, sizeof name, "hbbar-stop-%s", r ? "envtex" : "tex");
        Case *k = add(name, mh, ml, readers[r][0], readers[r][1], HBCI4);
        k->primitive = 0;
        k->environment = 0x0032ffb4;
        k->seed = 0x6815 + n++;
        rect(k, 40, 0, 64, 64, 0x0000, 0x0000, 0x0147, 0x0000);
    }
    /* Listed pairs that read the texel in alpha only: black with alpha TEXEL0 (coverage times alpha), and the text
       (PRIMITIVE, alpha PRIMITIVE * TEXEL0). The texel test reads the alpha combiner too, so they stop by name over
       the same tile. */
    static const struct { uint32_t mh, ml, ch, cl; const char *name; } alphaReaders[] = {
        {0x002cff, 0x005011c4, 0xffffff, 0xfffff3f9, "alpha"},
        {MAGIC_PATTERN, ALPHA_BLEND, 0xffb3ff, 0xff65feff, "text"},
    };
    for (unsigned r = 0; r < 2; r++) {
        snprintf(name, sizeof name, "hbbar-stop-%s", alphaReaders[r].name);
        Case *k = add(name, alphaReaders[r].mh, alphaReaders[r].ml, alphaReaders[r].ch, alphaReaders[r].cl, HBCI4);
        k->primitive = r ? 0x80ff40c0 : 0;
        k->environment = 0x0032ffb4;
        k->seed = 0x6815 + n++;
        rect(k, 40, 0, 64, 64, 0x0000, 0x0000, 0x0147, 0x0000);
    }
}

/* The start of segment 11: 002caf 00504354 / ff9bff ff36ff7f, ENVIRONMENT, alpha TEXEL0 *
   ENVIRONMENT (the combiner of envalpha-*) in the othermode of hbsave32-* (noise dither, the alpha blend, coverage
   save, depth compare with the primitive depth, no update). One rectangle in each of 399 tasks from 4,144 to 7,927:
   primitive 0, environment ff0000ff, the I8 64 x 64 clamped tile at 0 (here envi8w64 at 8.0),
   near squares of 3 to 13 pixels (273 of 399 exactly square) with 143 edge-fraction forms (8
   with all edges whole), S and T from 0 or 63.0 in the four flips with equal steps of 4.9 to
   20.2 texels (two rectangles have steps that differ by 1/1024), primitive depths 0x3cde0 to
   0x3f320 (exponents 4 to 6) with dz 0, and no rectangle cut by the scissor. These facts come
   from the first 21,900 of the 135,545 STATE records of segment 11 only. The cases: the game's
   form of each flip over five memories, each edge fraction in two sizes, all edges whole, memory
   coverage 0 to 7, the depth window at each of the three exponents, five other environments, the
   smallest and the largest step, the right and the bottom scissor, and four noise seeds. */
static void envSaveI8Cases(void) {
    const uint32_t mh = 0x002caf, ml = 0x00504354, ch = 0xff9bff, cl = 0xff36ff7f;
    /* The game's most common primitive depth of each exponent: 0x3dd20, 0x3ea40 and 0x3f120. */
    static const uint32_t depths[] = {0x7ba40000, 0x7d480000, 0x7e240000};
    /* The middle rectangle of each flip in the game: its size, and the fractions of x0 and y0 in quarter pixels. The
       cases keep the size and the fraction of x0. y0 moves by half a pixel for each memory. */
    static const struct { uint32_t s, t, ds, dt; unsigned w, h, fx, fy; const char *name; } flips[] = {
        {0x0100, 0x0100, 0x19ae, 0x19ae, 39, 39, 1, 3, "pp"}, {0x0100, 0x08e0, 0x17fd, 0xe803, 43, 42, 2, 2, "pn"},
        {0x08e0, 0x0100, 0xe219, 0x1de7, 35, 34, 0, 1, "np"}, {0x08e0, 0x08e0, 0xe7d7, 0xe7d7, 42, 43, 2, 3, "nn"},
    };
    static const int offsets[] = {-4096, -8, 0, 8, 4096};
    static const uint32_t environments[] = {0xff000080, 0xff000000, 0x30c0ff40, 0xffffffff, 0x00ff00c0};
    static const uint32_t seeds[] = {0x00000000, 0x12345678, 0x9e3779b9, 0xfffffffe};
    char name[48];
    unsigned n = 0, first = caseCount;
    for (unsigned f = 0; f < 4; f++)
        for (unsigned m = 0; m < sizeof memories / sizeof memories[0]; m++) {
            snprintf(name, sizeof name, "envsave8-game-%s-%s", flips[f].name, memories[m].name);
            Case *k = add(name, mh, ml, ch, cl, ENVI8W64);
            k->seed = 0x4144 + n++;
            memory(k, m);
            unsigned x0 = 8 + 12 * f + 4 * m + flips[f].fx, y0 = 4 + 2 * m + flips[f].fy;
            rect(k, x0, y0, x0 + flips[f].w, y0 + flips[f].h, flips[f].s, flips[f].t, flips[f].ds, flips[f].dt);
        }
    /* Each fraction of x0 and y0 with each fraction of x1 and y1, in a small and a large square of the game. */
    for (unsigned f = 0; f < 16; f++)
        for (unsigned size = 0; size < 2; size++) {
            static const unsigned sizes[] = {13, 44};
            static const uint32_t steps[] = {0x4cf1, 0x175a};
            unsigned q = (f + size) & 3;
            unsigned x0 = 4 + 16 * (f & 3) + (f & 3), y0 = 4 + 2 * size + (f >> 2);
            snprintf(name, sizeof name, "envsave8-f%u-s%u", f, size);
            Case *k = add(name, mh, ml, ch, cl, ENVI8W64);
            k->seed = 0x4160 + 2 * f + size;
            memory(k, (f + size) % 5);
            rect(k, x0, y0, x0 + sizes[size] + (f >> 2), y0 + sizes[size] + (f & 3), q & 1 ? 0x08e0 : 0x0100,
                 q & 2 ? 0x08e0 : 0x0100, q & 1 ? 0x10000 - steps[size] : steps[size],
                 q & 2 ? 0x10000 - steps[size] : steps[size]);
        }
    Case *k = add("envsave8-whole", mh, ml, ch, cl, ENVI8W64);
    k->seed = 0x4180;
    memory(k, 2);
    rect(k, 8, 8, 48, 48, 0x0100, 0x08e0, 0x1998, 0xe668);
    for (unsigned cvg = 0; cvg < 8; cvg++) {
        snprintf(name, sizeof name, "envsave8-cvg%u", cvg);
        k = add(name, mh, ml, ch, cl, ENVI8W64);
        k->color = (uint16_t)(0x5a52 | (cvg >> 2));
        k->coverage = (uint8_t)(cvg & 3);
        k->seed = 0x4190 + cvg;
        rect(k, 9 + 8 * (cvg & 3), 6 + (cvg >> 1), 48 + 8 * (cvg & 3), 45 + (cvg >> 1), 0x0100, 0x0100, 0x19ae, 0x19ae);
    }
    /* The depth window over full (m7) and partly covered (m1) memory: five offsets at exponent 4, three at 5 and 6. */
    for (unsigned e = 0; e < 3; e++)
        for (unsigned o = e ? 1 : 0; o < (e ? 4u : 5u); o++)
            for (unsigned m = 0; m < 2; m++) {
                snprintf(name, sizeof name, "envsave8-e%u-z%d-%s", 4 + e, offsets[o], memories[m ? 2 : 0].name);
                k = add(name, mh, ml, ch, cl, ENVI8W64);
                k->depth = packed((unsigned)((int)(((depths[e] >> 16) & 0x7fff) << 3) + offsets[o]));
                k->primitiveDepth = depths[e];
                memory(k, m ? 2 : 0);
                k->seed = 0x41a0 + n++;
                rect(k, 11, 6, 53, 49, 0x08e0, 0x08e0, 0xe7d7, 0xe7d7);
            }
    for (unsigned e = 0; e < sizeof environments / sizeof environments[0]; e++) {
        snprintf(name, sizeof name, "envsave8-env%u", e);
        k = add(name, mh, ml, ch, cl, ENVI8W64);
        k->environment = environments[e];
        k->seed = 0x41e0 + e;
        memory(k, (e + 2) % 5);
        rect(k, 10 + 9 * e, 3 + e, 53 + 9 * e, 45 + e, 0x0100, 0x08e0, 0x17fd, 0xe803);
    }
    /* The smallest step (4.91 texels over 13 pixels) and the largest (20.15 over 3.25 pixels), both flipped. */
    k = add("envsave8-step0", mh, ml, ch, cl, ENVI8W64);
    k->seed = 0x41d0;
    rect(k, 5, 3, 57, 55, 0x08e0, 0x08e0, 0xec5d, 0xec5d);
    k = add("envsave8-step1", mh, ml, ch, cl, ENVI8W64);
    k->seed = 0x41d1;
    memory(k, 2);
    rect(k, 67, 9, 80, 22, 0x08e0, 0x08e0, 0xaf64, 0xaf64);
    /* The right and the bottom scissor of the 32 x 16 surface. */
    static const struct { unsigned x0, y0, x1, y1; } clips[] = {{101, 5, 145, 49}, {29, 37, 73, 81}};
    for (unsigned c = 0; c < 2; c++) {
        snprintf(name, sizeof name, "envsave8-clip%u", c);
        k = add(name, mh, ml, ch, cl, ENVI8W64);
        k->seed = 0x41d8 + c;
        memory(k, c ? 4 : 3);
        rect(k, clips[c].x0, clips[c].y0, clips[c].x1, clips[c].y1, 0x0100, 0x0100, 0x175a, 0x175a);
    }
    for (unsigned i = 0; i < sizeof seeds / sizeof seeds[0]; i++) {
        snprintf(name, sizeof name, "envsave8-seed%u", i);
        k = add(name, mh, ml, ch, cl, ENVI8W64);
        k->seed = seeds[i];
        memory(k, i);
        rect(k, 13, 5, 52, 44, 0x0100, 0x0100, 0x19ae, 0x19ae);
    }
    /* The game's registers, except the environment cases and the depth window, which set their own. */
    for (unsigned i = first; i < caseCount; i++) {
        k = &cases[i];
        k->primitive = 0;
        if (strncmp(k->name, "envsave8-env", 12)) k->environment = 0xff0000ff;
        if (strncmp(k->name, "envsave8-e", 10) || !strncmp(k->name, "envsave8-env", 12)) k->primitiveDepth = depths[0];
    }
}

/* The first fill-rectangle pair (G_FILLRECT, 0xf6, outside the fill cycle): the star field of segment 11
   (effect_drawStarField). PRIMITIVE * PRIMITIVE_ALPHA, alpha 0, one cycle, magic-square and
   pattern dither, the blender passes IN with clamp coverage, no depth. The game draws 1 x 1
   rectangles with whole-pixel edges in four primitive colours with alpha 0 to 252. The combiner
   reads no texel, so the layout only fills TMEM: strip257, which holds no run of game words. */
static void starFillCases(void) {
    static const uint32_t colours[] = {0xffffff00, 0xffcdcd00, 0xdafbdc00, 0xcdd3ff00};
    static const uint8_t phaseAlphas[] = {0x5d, 0x2b, 0x13, 0x8a, 0x47, 0xc6, 0x0b, 0x71,
                                          0x36, 0x9e, 0x22, 0xe3, 0x05, 0x64, 0xb9, 0xfc};
    static const uint8_t alphas[] = {0x00, 0x01, 0x02, 0x03, 0x07, 0x08, 0x1f, 0x20,
                                     0x3f, 0x40, 0x7f, 0x80, 0xbf, 0xf7, 0xfc, 0xff};
    static const uint8_t colourAlphas[] = {0x09, 0x30, 0x66, 0xb4, 0xf7};
    char name[48];
    unsigned n = 0;
#define STARFILL(nm) add(nm, MAGIC_PATTERN, PASS_IN, 0x357e6a, 0xffffffff, STRIP257)
    /* The game's form: one pixel at each of the 16 dither phases. */
    for (unsigned f = 0; f < 16; f++, n++) {
        unsigned x = 4 + 9 * (f & 3), y = (f >> 2) + 4 * (f & 1);
        snprintf(name, sizeof name, "starfill-phase-x%uy%u", x & 3, y & 3);
        Case *k = STARFILL(name);
        k->primitive = colours[f & 3] | phaseAlphas[f];
        k->seed = 0x5f00 + n;
        memory(k, f % 5);
        fillRect(k, 4 * x, 4 * y, 4 * x + 4, 4 * y + 4);
    }
    /* 8 x 4 pixels, every phase, at alphas across the range. */
    for (unsigned a = 0; a < 16; a++, n++) {
        snprintf(name, sizeof name, "starfill-alpha-%02x", alphas[a]);
        Case *k = STARFILL(name);
        k->primitive = colours[0] | alphas[a];
        k->seed = 0x5f00 + n;
        memory(k, a % 5);
        unsigned x = 3 + 9 * (a % 3), y = 2 + 5 * (a % 2);
        fillRect(k, 4 * x, 4 * y, 4 * x + 32, 4 * y + 16);
    }
    /* The four game colours. */
    for (unsigned c = 0; c < 4; c++)
        for (unsigned a = 0; a < 5; a++, n++) {
            snprintf(name, sizeof name, "starfill-colour%u-%02x", c, colourAlphas[a]);
            Case *k = STARFILL(name);
            k->primitive = colours[c] | colourAlphas[a];
            k->seed = 0x5f00 + n;
            memory(k, (c + a) % 5);
            unsigned x = 1 + 5 * a, y = 2 + 3 * c;
            fillRect(k, 4 * x, 4 * y, 4 * x + 32, 4 * y + 16);
        }
    /* Memory coverage 0 to 7 under a 2 x 2 rectangle, and the five memories under 4 x 4. */
    for (unsigned cvg = 0; cvg < 8; cvg++, n++) {
        snprintf(name, sizeof name, "starfill-cvg%u", cvg);
        Case *k = STARFILL(name);
        k->primitive = colours[cvg & 3] | 0x9e;
        k->color = (uint16_t)(0x5a52 | (cvg >> 2));
        k->coverage = (uint8_t)(cvg & 3);
        k->seed = 0x5f00 + n;
        unsigned x = 3 + 3 * cvg, y = 5 + (cvg & 1);
        fillRect(k, 4 * x, 4 * y, 4 * x + 8, 4 * y + 8);
    }
    for (unsigned m = 0; m < 5; m++, n++) {
        snprintf(name, sizeof name, "starfill-%s", memories[m].name);
        Case *k = STARFILL(name);
        k->primitive = colours[m & 3] | 0x47;
        k->seed = 0x5f00 + n;
        memory(k, m);
        unsigned x = 2 + 6 * m, y = 3 + m;
        fillRect(k, 4 * x, 4 * y, 4 * x + 16, 4 * y + 16);
    }
    /* The right and bottom scissor (32 x 16 in the harness), and a rectangle wholly past the right edge. */
    static const struct { unsigned x0, y0, x1, y1; const char *name; } edges[] = {
        {31, 6, 33, 7, "right"}, {9, 15, 10, 17, "bottom"}, {31, 15, 33, 17, "corner"}, {32, 4, 33, 5, "outside"},
    };
    for (unsigned e = 0; e < 4; e++, n++) {
        snprintf(name, sizeof name, "starfill-%s", edges[e].name);
        Case *k = STARFILL(name);
        k->primitive = colours[e] | 0xb4;
        k->seed = 0x5f00 + n;
        memory(k, e + 1);
        fillRect(k, 4 * edges[e].x0, 4 * edges[e].y0, 4 * edges[e].x1, 4 * edges[e].y1);
    }
    /* The whole area, a memory depth of 0 (no depth test), and a fractional edge, which the game does not send and
       which stops as "sprite edge fraction". */
    Case *k = STARFILL("starfill-whole");
    k->primitive = colours[1] | 0x5d;
    k->seed = 0x5f00 + n++;
    memory(k, 2);
    fillRect(k, 0, 0, 4 * WIDTH, 4 * HEIGHT);
    k = STARFILL("starfill-depth0");
    k->primitive = colours[2] | 0x8a;
    k->depth = 0;
    k->seed = 0x5f00 + n++;
    memory(k, 3);
    fillRect(k, 4 * 7, 4 * 9, 4 * 9, 4 * 11);
    k = STARFILL("starfill-stop-frac");
    k->primitive = colours[3] | 0x5d;
    k->seed = 0x5f00 + n++;
    memory(k, 4);
    fillRect(k, 4 * 7 + 1, 4 * 3, 4 * 9, 4 * 5);
#undef STARFILL
}

/* Segment 11 (from task 130,465): 002caf 00504840 / ff9bff ff377fbf, white for colour ((0 - 0) * 0 + 1,
   G_CCMUX_1 in the RGB D slot) and TEXEL0 * ENVIRONMENT for alpha, in the othermode of decalsprite-* (noise dither,
   bilinear, the alpha blend with FORCE_BL, clamp coverage without antialiasing, image read, no depth test). 630
   rectangles in 593 tasks from 130,465 to 131,396: primitive 0, environment 000000 with alpha 0x50 to
   0xc8, primitive depth 0x3b208 with dz 0, two RGBA32 clamped tiles (16 x 16, masks 4, the shape of
   hoverrgba32, here at 8.0; and 32 x 32, masks 5, the shape of hbrgba32, here at 8.0), near squares of
   2 to 6 pixels (407 exactly square, 223 with sides 0.25 pixel apart) with fractional edges (14 with
   all edges whole), S and T from 15.0 or 31.0 with negative steps of 2.57 to 7.09 or 5.19 to 13.92
   texels (4 rectangles have S and T steps that differ by 1/1024 texel), and no rectangle cut by the
   scissor. The cases: five game rectangles of each tile over five memories, each edge fraction in two
   sizes, memory coverage 0 to 7, fourteen environment alphas, an environment colour, the smallest and
   the largest step and the game's unequal pair, the right and the bottom scissor, the whole area over
   each tile, and four noise seeds. Every case sets its own registers and seed where it is made. */
static Case *white1d(const char *name, unsigned layout, uint32_t seed) {
    Case *k = add(name, 0x002caf, 0x00504840, 0xff9bff, 0xff377fbf, layout);
    k->primitive = 0;
    k->environment = 0x00000084;
    k->primitiveDepth = 0x76410000; /* 0x3b208, dz 0 */
    k->seed = seed;
    return k;
}

static void white1dCases(void) {
    /* The game's rectangles at five widths for each tile: the quarter-pixel fractions of x0 and y0, the size in
       quarter pixels and the steps (tasks 130,496, 130,782, 131,142, 130,689, 131,330; 131,007, 131,306, 131,206,
       130,941, 130,789). S and T start at 23.0 or 39.0 (the game's 15.0 or 31.0 on the layouts at 8.0). */
    static const struct { unsigned fx, fy, w, h; uint32_t step; uint8_t alpha; } games[2][5] = {
        {{1, 10, 8, 9, 0xe4fc, 0x56}, {8, 0, 12, 12, 0xeca6, 0x5d}, {1, 12, 16, 16, 0xf090, 0x6c},
         {3, 8, 20, 20, 0xf3d8, 0x6a}, {5, 7, 24, 24, 0xf5b2, 0x82}},
        {{6, 14, 8, 8, 0xc853, 0x84}, {7, 3, 11, 10, 0xd3ec, 0x81}, {8, 11, 15, 15, 0xdfc7, 0x5c},
         {14, 3, 20, 19, 0xe763, 0x70}, {3, 1, 24, 24, 0xeb41, 0x95}},
    };
    static const unsigned tileLayouts[2] = {HOVERRGBA32, HBRGBA32};
    static const uint32_t starts[2] = {0x02e0, 0x04e0};
    static const char *const tileNames[2] = {"t16", "t32"};
    char name[48];
    unsigned n = 0;
    for (unsigned t = 0; t < 2; t++)
        for (unsigned g = 0; g < 5; g++) {
            snprintf(name, sizeof name, "white1d-game-%s-%s", tileNames[t], memories[g].name);
            Case *k = white1d(name, tileLayouts[t], 0x1d00 + n++);
            k->environment = games[t][g].alpha;
            memory(k, g);
            unsigned x0 = games[t][g].fx + 16 * (1 + g), y0 = games[t][g].fy + 16 * t;
            rect(k, x0, y0, x0 + games[t][g].w, y0 + games[t][g].h, starts[t], starts[t], games[t][g].step,
                 games[t][g].step);
        }
    /* Each fraction of x0 and y0 with each fraction of x1 and y1, in a small and a large square of each tile. */
    for (unsigned f = 0; f < 16; f++)
        for (unsigned size = 0; size < 2; size++) {
            static const unsigned sizes[] = {9, 21};
            static const uint32_t steps[2][2] = {{0xe3c0, 0xf3e0}, {0xc780, 0xe7c0}};
            unsigned t = (f + size) & 1, x0 = 4 + 30 * (f & 3) + (f & 3), y0 = 4 + 28 * size + (f >> 2);
            snprintf(name, sizeof name, "white1d-f%u-s%u", f, size);
            Case *k = white1d(name, tileLayouts[t], 0x1d00 + n++);
            memory(k, (f + size) % 5);
            rect(k, x0, y0, x0 + sizes[size] + (f >> 2), y0 + sizes[size] + (f & 3), starts[t], starts[t],
                 steps[t][size], steps[t][size]);
        }
    for (unsigned cvg = 0; cvg < 8; cvg++) {
        snprintf(name, sizeof name, "white1d-cvg%u", cvg);
        Case *k = white1d(name, tileLayouts[cvg & 1], 0x1d00 + n++);
        k->color = (uint16_t)(0x5a52 | (cvg >> 2));
        k->coverage = (uint8_t)(cvg & 3);
        unsigned x0 = 5 + 14 * cvg, y0 = 6 + (cvg >> 1);
        rect(k, x0, y0, x0 + 22, y0 + 23, starts[cvg & 1], starts[cvg & 1], cvg & 1 ? 0xeb41 : 0xf5b2,
             cvg & 1 ? 0xeb41 : 0xf5b2);
    }
    /* Environment alphas: ten in the game's range 0x50 to 0xc8, and 0x00, 0x01, 0x40 and 0xff outside it. */
    static const uint8_t alphas[] = {0x50, 0x5f, 0x6d, 0x84, 0x95, 0xa4, 0xb7, 0xbf, 0xc5, 0xc8, 0x00, 0x01, 0x40, 0xff};
    for (unsigned a = 0; a < sizeof alphas / sizeof alphas[0]; a++) {
        snprintf(name, sizeof name, "white1d-alpha%02x", alphas[a]);
        Case *k = white1d(name, tileLayouts[a & 1], 0x1d00 + n++);
        k->environment = alphas[a];
        memory(k, a % 5);
        unsigned x0 = 2 + 9 * (a % 12) + (a & 3), y0 = 3 + 3 * (a % 4) + 30 * (a / 12);
        rect(k, x0, y0, x0 + 23, y0 + 22, starts[a & 1], starts[a & 1], a & 1 ? 0xeb41 : 0xf5b2,
             a & 1 ? 0xeb41 : 0xf5b2);
    }
    /* The combiner reads no environment colour: a coloured environment. */
    Case *k = white1d("white1d-envrgb", HBRGBA32, 0x1d00 + n++);
    k->environment = 0xff4080a4;
    memory(k, 4);
    rect(k, 41, 9, 62, 30, starts[1], starts[1], 0xe763, 0xe763);
    /* The smallest step (2.57 texels over 6 pixels), the largest (13.92 over 2 pixels), and the game's unequal pair
       (task 131,211: steps of -4.480 and -4.481 texels over 3.5 x 3.25 pixels, with its edge fractions 1, 1, 3 and 2),
       over a memory that is not white, so that the alpha and the blend show. The port draws the same pixels with
       two equal steps here, so the case does not show the 1/1024 difference. */
    k = white1d("white1d-step0", HOVERRGBA32, 0x1d00 + n++);
    memory(k, 1);
    rect(k, 17, 6, 41, 30, starts[0], starts[0], 0xf5b4, 0xf5b4);
    k = white1d("white1d-step1", HBRGBA32, 0x1d00 + n++);
    memory(k, 2);
    rect(k, 70, 21, 78, 29, starts[1], starts[1], 0xc853, 0xc853);
    k = white1d("white1d-unequal", HOVERRGBA32, 0x1d00 + n++);
    memory(k, 2);
    rect(k, 93, 33, 107, 46, starts[0], starts[0], 0xee14, 0xee13);
    /* The right and the bottom scissor of the 32 x 16 surface. */
    static const struct { unsigned x0, y0, x1, y1; } clips[] = {{113, 13, 137, 37}, {37, 49, 61, 73}};
    for (unsigned c = 0; c < 2; c++) {
        snprintf(name, sizeof name, "white1d-clip%u", c);
        k = white1d(name, tileLayouts[c], 0x1d00 + n++);
        memory(k, c ? 4 : 3);
        rect(k, clips[c].x0, clips[c].y0, clips[c].x1, clips[c].y1, starts[c], starts[c], c ? 0xeb41 : 0xf5b2,
             c ? 0xeb41 : 0xf5b2);
    }
    /* The whole area over each tile, flipped from the last texel, so that most texels are read. */
    for (unsigned t = 0; t < 2; t++) {
        snprintf(name, sizeof name, "white1d-whole-%s", tileNames[t]);
        k = white1d(name, tileLayouts[t], 0x1d00 + n++);
        memory(k, 2 + t);
        rect(k, 0, 0, 128, 64, starts[t], starts[t], t ? 0xfc00 : 0xfe00, t ? 0xf800 : 0xfc00);
    }
    static const uint32_t seeds[] = {0x00000000, 0x12345678, 0x9e3779b9, 0xfffffffe};
    for (unsigned i = 0; i < sizeof seeds / sizeof seeds[0]; i++) {
        snprintf(name, sizeof name, "white1d-seed%u", i);
        k = white1d(name, tileLayouts[i & 1], seeds[i]);
        memory(k, i);
        rect(k, 13 + 20 * i, 5, 37 + 20 * i, 29, starts[i & 1], starts[i & 1], i & 1 ? 0xeb41 : 0xf5b2,
             i & 1 ? 0xeb41 : 0xf5b2);
    }
}

/* The left and the top scissor. Before the scissor field every case drew with scissor left 0
   and top 0, so no case cut a rectangle at the left or the top. 26 of the 501 lens sprites of hoverboard segment 10
   start left of the game's scissor at x 2 (the pair of hbsave32-*, 002caf 00504354 / ffffff fffcf279: noise dither, the
   alpha blend, the coverage save, the depth compare with the primitive depth). The port clips such a rectangle and
   clocks the noise from the first pixel inside the scissor. The cases: the two cut rectangles of hbsave32-cut* under
   the game's left scissor 2; starts at each quarter pixel from 1.0 to 2.25 against left scissor 2 and against top
   scissor 2; both cuts at once; a left scissor of 5 (another dither phase); rectangles wholly left of or above the
   scissor, ending at it or before it, and one of no width; and two noise seeds. Each case sets its registers, scissor
   and seed where it is made. */
static Case *hbcut(const char *name, uint32_t seed) {
    Case *k = add(name, 0x002caf, 0x00504354, DECAL, HBRGBA32);
    k->primitive = k->environment = 0;
    k->primitiveDepth = 0x7e830000; /* the most common primitive depth of hbsave32-*, 0x3f418 */
    k->seed = seed;
    return k;
}

static void scissorCutCases(void) {
    char name[48];
    unsigned n = 0;
    /* The game's cut rectangles (hbsave32-cut0 and -cut1) under the game's scissor left 2. */
    Case *k = hbcut("hbcut-game0", HBCUT_SEED + n++);
    scissor(k, 2, 0, WIDTH, HEIGHT);
    rect(k, 0, 6, 120, 63, 0x01ae, 0x0100, 0x00e5, 0x00e5);
    k = hbcut("hbcut-game1", HBCUT_SEED + n++);
    scissor(k, 2, 0, WIDTH, HEIGHT);
    rect(k, 0, 1, 37, 38, 0x04af, 0x0102, 0x0c57, 0x0c57);
    /* The start at each quarter pixel from 1.0 to 2.25 (4 to 9 in quarters) against the left scissor 2 and against
       the top scissor 2, over two memories. */
    for (unsigned q = 4; q <= 9; q++)
        for (unsigned side = 0; side < 2; side++) {
            snprintf(name, sizeof name, "hbcut-%s-q%u", side ? "top" : "left", q);
            k = hbcut(name, HBCUT_SEED + n++);
            memory(k, (q + side) % 5);
            if (side) {
                scissor(k, 0, 2, WIDTH, HEIGHT);
                rect(k, 6 + 4 * (q & 3), q, 70 + 4 * (q & 3), q + 38, 0x0100, 0x0100, 0x0975, 0x0975);
            } else {
                scissor(k, 2, 0, WIDTH, HEIGHT);
                rect(k, q, 3 + (q & 3), q + 60, 45 + (q & 3), 0x04e0, 0x0100, 0xf68b, 0x0975);
            }
        }
    /* Both cuts at once, and the left scissor 5 (the dither phase 1 at the first pixel). */
    k = hbcut("hbcut-both", HBCUT_SEED + n++);
    memory(k, 2);
    scissor(k, 2, 2, WIDTH, HEIGHT);
    rect(k, 5, 6, 77, 50, 0x0100, 0x04e0, 0x0975, 0xf68b);
    for (unsigned i = 0; i < 2; i++) {
        snprintf(name, sizeof name, "hbcut-left5-%u", i);
        k = hbcut(name, HBCUT_SEED + n++);
        memory(k, 3 + i);
        scissor(k, 5, 0, WIDTH, HEIGHT);
        rect(k, 9 + 6 * i, 2 + i, 81 + 6 * i, 52 + i, 0x0100, 0x0100, 0x0502, 0x0502);
    }
    /* Wholly left of the scissor 2: ending at it (x1 2.0) and before it (x1 1.5), and of no width at 1.0. Wholly above
       the scissor 2: ending at it (y1 2.0) and before it (y1 1.5). */
    static const struct { unsigned left, top, x0, y0, x1, y1; const char *name; } outside[] = {
        {2, 0, 0, 4, 8, 40, "left-at"}, {2, 0, 1, 5, 6, 41, "left-before"}, {2, 0, 4, 6, 4, 42, "left-empty"},
        {0, 2, 12, 0, 60, 8, "top-at"}, {0, 2, 13, 0, 61, 6, "top-before"},
    };
    for (unsigned i = 0; i < sizeof outside / sizeof outside[0]; i++) {
        snprintf(name, sizeof name, "hbcut-out-%s", outside[i].name);
        k = hbcut(name, HBCUT_SEED + n++);
        memory(k, i % 5);
        scissor(k, outside[i].left, outside[i].top, WIDTH, HEIGHT);
        rect(k, outside[i].x0, outside[i].y0, outside[i].x1, outside[i].y1, 0x0100, 0x0100, 0x0502, 0x0502);
    }
    static const uint32_t seeds[] = {0x00000000, 0x9e3779b9};
    for (unsigned i = 0; i < sizeof seeds / sizeof seeds[0]; i++) {
        snprintf(name, sizeof name, "hbcut-seed%u", i);
        k = hbcut(name, seeds[i]);
        memory(k, 1 + i);
        scissor(k, 2, 2, WIDTH, HEIGHT);
        rect(k, 3 + 2 * i, 3, 75 + 2 * i, 51, 0x04e0, 0x04e0, 0xf876, 0xf876);
    }
}

/* Segment 11: 002caf 00504840 / ffffff fffefb7d, ENVIRONMENT for colour and alpha (the combiner of fullenv-*) in the
   othermode of decalsprite-* and white1d-* (noise dither, the FORCE_BL alpha blend with image read, clamp coverage
   without antialiasing, no depth test). 737 rectangles in 697 tasks from 130,465 to 131,387:
   primitive 0, environment ffffff with 29 alphas from 0x28 to 0x6e, primitive depth 0x3b208 with
   dz 0, lines from y 0 to 223.0 past the bottom scissor 216, 2.0 pixels wide (726) at the four
   quarter-pixel phases of x, of no width at x 0 (10) and from x 0 to 0.75 (1), the scissor (2, 0,
   290, 216): two lines cut by the left scissor (x0 0.5 and 0.75) and 11 wholly left of it. The
   combiner reads no texel (five tile shapes in the game). The cases: the game's line at each x
   phase over five memories, each game alpha, the cuts and the lines wholly left of the scissor,
   lines of no width and of 0.75 pixel inside the scissor (not the game's), memory coverage 0 to
   7, and four noise seeds. Each case sets its registers, scissor and seed where it is made. */
static Case *envline(const char *name, unsigned layout, uint8_t alpha, uint32_t seed) {
    Case *k = add(name, 0x002caf, 0x00504840, 0xffffff, 0xfffefb7d, layout);
    k->primitive = 0;
    k->environment = 0xffffff00u | alpha;
    k->primitiveDepth = 0x76410000; /* 0x3b208, dz 0 */
    k->seed = seed;
    scissor(k, 2, 0, WIDTH, HEIGHT); /* the game's left and top scissor */
    return k;
}

/* The game's line: from y 0 to 223.0, past the bottom scissor, with S and T 0 and the S step 0.89 (0x038e). */
static void envlineRect(Case *k, unsigned x0, unsigned x1) {
    rect(k, x0, 0, x1, 892, 0x0000, 0x0000, 0x038e, 0x0000);
}

static void envLineCases(void) {
    /* The game's environment alphas, 29 values from 0x28 to 0x6e. */
    static const uint8_t alphas[] = {0x28, 0x2b, 0x2d, 0x31, 0x33, 0x38, 0x3d, 0x40, 0x43, 0x44, 0x47, 0x49, 0x4a, 0x4d,
                                     0x4e, 0x4f, 0x50, 0x54, 0x56, 0x58, 0x5a, 0x5d, 0x62, 0x63, 0x64, 0x67, 0x69, 0x6b,
                                     0x6e};
    /* The combiner reads no texel. The tiles: the game's RGBA32 16 x 16 and 32 x 32 shapes (hoverrgba32 and hbrgba32),
       an IA8 tile (hoveria8; the game's is 64 x 64) and a CI4 tile with the TLUT off, which the tile view does not
       accept (hbci4). */
    static const unsigned tiles[] = {HOVERRGBA32, HBRGBA32, HOVERIA8, HBCI4};
    /* The memories other than white m3: under the environment ffffff, white memory shows no alpha and no blend. */
    static const unsigned colored[] = {0, 1, 2, 4};
    char name[48];
    unsigned n = 0;
    /* The game's 2-pixel line at each quarter-pixel phase of x0, over the five memories. The alphas start at the second
       (0x2b), so no case has the alpha, the x phase and the memory of an envline-alpha* case. */
    for (unsigned f = 0; f < 4; f++)
        for (unsigned m = 0; m < sizeof memories / sizeof memories[0]; m++) {
            snprintf(name, sizeof name, "envline-f%u-%s", f, memories[m].name);
            Case *k = envline(name, tiles[(f + m) % 4], alphas[(5 * f + m + 1) % 29], ENVLINE_SEED + n++);
            memory(k, m);
            unsigned x0 = 8 + 4 * (5 * f + m) % 88 + f;
            envlineRect(k, x0, x0 + 8);
        }
    /* Each game alpha, at the four dither phases of the first pixel. */
    for (unsigned a = 0; a < sizeof alphas / sizeof alphas[0]; a++) {
        snprintf(name, sizeof name, "envline-alpha%02x", alphas[a]);
        Case *k = envline(name, tiles[a % 4], alphas[a], ENVLINE_SEED + n++);
        memory(k, colored[a % 4]);
        unsigned x0 = 8 + 4 * (a % 26) + (a & 3);
        envlineRect(k, x0, x0 + 8);
    }
    /* The game's lines cut by the left scissor (x0 0.5 and 0.75); starts at 0.25, 1.0 and 1.75 (not the game's); and a
       line from 2.0, at the scissor and not cut. */
    static const unsigned cuts[] = {2, 3, 1, 4, 7, 8};
    for (unsigned c = 0; c < sizeof cuts / sizeof cuts[0]; c++) {
        snprintf(name, sizeof name, "envline-cut%u", cuts[c]);
        Case *k = envline(name, tiles[c % 4], alphas[(7 * c) % 29], ENVLINE_SEED + n++);
        memory(k, colored[(c + 1) % 4]);
        envlineRect(k, cuts[c], cuts[c] + 8);
    }
    /* Wholly left of the scissor: the game's lines of no width at 0 and its line from 0 to 0.75. Not the game's: a
       line of no width at 1.75, and a line from 0 to 2.0, which ends at the scissor. */
    static const struct { unsigned x0, x1; const char *name; } outside[] = {
        {0, 0, "empty0"}, {0, 0, "empty0b"}, {0, 3, "w3"}, {7, 7, "empty7"}, {0, 8, "at"},
    };
    for (unsigned i = 0; i < sizeof outside / sizeof outside[0]; i++) {
        snprintf(name, sizeof name, "envline-out-%s", outside[i].name);
        Case *k = envline(name, tiles[i % 4], alphas[(3 * i + 2) % 29], ENVLINE_SEED + n++);
        memory(k, colored[i % 4]);
        envlineRect(k, outside[i].x0, outside[i].x1);
    }
    /* Not in the game: lines of no width and of 0.75 pixel inside the scissor, at each quarter-pixel phase. */
    for (unsigned f = 0; f < 4; f++) {
        snprintf(name, sizeof name, "envline-in-empty%u", f);
        Case *k = envline(name, tiles[f], alphas[(11 * f + 4) % 29], ENVLINE_SEED + n++);
        memory(k, colored[(f + 2) % 4]);
        envlineRect(k, 40 + 16 * f + f, 40 + 16 * f + f);
    }
    for (unsigned f = 0; f < 4; f++) {
        snprintf(name, sizeof name, "envline-in-w3-%u", f);
        Case *k = envline(name, tiles[(f + 1) % 4], alphas[(13 * f + 6) % 29], ENVLINE_SEED + n++);
        memory(k, colored[(f + 3) % 4]);
        envlineRect(k, 44 + 16 * f + f, 47 + 16 * f + f);
    }
    for (unsigned cvg = 0; cvg < 8; cvg++) {
        snprintf(name, sizeof name, "envline-cvg%u", cvg);
        Case *k = envline(name, tiles[cvg % 4], alphas[(4 * cvg + 1) % 29], ENVLINE_SEED + n++);
        k->color = (uint16_t)(0x5a52 | (cvg >> 2));
        k->coverage = (uint8_t)(cvg & 3);
        unsigned x0 = 12 + 13 * cvg + (cvg & 3);
        envlineRect(k, x0, x0 + 8);
    }
    static const uint32_t seeds[] = {0x00000000, 0x12345678, 0x9e3779b9, 0xfffffffe};
    for (unsigned i = 0; i < sizeof seeds / sizeof seeds[0]; i++) {
        snprintf(name, sizeof name, "envline-seed%u", i);
        Case *k = envline(name, tiles[i % 4], alphas[(9 * i + 3) % 29], seeds[i]);
        memory(k, colored[i % 4]);
        envlineRect(k, 20 + 21 * i + i, 28 + 21 * i + i);
    }
}

/* Segment 14: 002caf 00504840 / ff9bff ff34fe7f, TEXEL0 with alpha TEXEL0 * ENVIRONMENT (the combiner of
   aatex16-*, savetex32-* and envalpha-*) in the othermode of decalsprite-* and white1d-* (noise dither,
   bilinear, the FORCE_BL alpha blend with image read, clamp coverage without antialiasing, no depth test). 1,152
   rectangles, 8 in each of the 144 end-arena tasks from 23,624 to 23,767, after their triangles in the
   modes of arenaTlutMode (test_raster_table.c): the same row of eight 32 x 32 rectangles from y 154.0 to 186.0, x0
   from 238.25 down to 65.0 in steps of 24.75 (the four quarter-pixel phases of x, each over the last 7.25 pixels
   of the one before), S and T 0 with both steps 0x03f8 (0.99 texel), primitive 0, environment 000000ff (1,120) or
   the alphas 0x32, 0x4b, 0x7d and 0xc8 (8 each), and the game's RGBA32 32 x 32 clamped tile with masks 5 from one
   LOADBLOCK (three textures a task, the shape of hbrgba32, here at 8.0). No scissor cuts them. The surface is 32 x
   16, so the cases draw the game's rectangle cut by the right and bottom scissor at each phase over five memories,
   and its right and bottom part (S and T started 8 and 20 pixels in) at each phase; then the environment alphas,
   memory coverage 0 to 7, each fraction of x0 with each fraction of x1, the three fractions of y (not the game's),
   an environment colour and a primitive (not read), the whole tile in two halves, S and T started before and past
   the tile, and four noise seeds. Every case sets its own registers and seed where it is made. */
static Case *arenatex(const char *name, uint8_t alpha, uint32_t seed) {
    Case *k = add(name, 0x002caf, 0x00504840, 0xff9bff, 0xff34fe7f, HBRGBA32);
    k->primitive = 0;
    k->environment = alpha;
    k->seed = seed;
    return k;
}

static void arenatexCases(void) {
    enum { START = 0x0100, STEP = 0x03f8 }; /* the game's S and T 0 on the layout at 8.0, and its step */
    char name[48];
    unsigned n = 0;
    for (unsigned f = 0; f < 4; f++)
        for (unsigned m = 0; m < 5; m++) {
            snprintf(name, sizeof name, "arenatex-game-p%u-%s", f, memories[m].name);
            Case *k = arenatex(name, 0xff, 0xb800 + n++);
            memory(k, m);
            unsigned x0 = 4 + 8 * f + f, y0 = 4 * (m & 1);
            rect(k, x0, y0, x0 + 128, y0 + 128, START, START, STEP, STEP);
        }
    /* The right and the bottom part: S from 8 pixels in (8 * 0x03f8 / 32 = 0xfe) and T from 20 pixels in (0x027b),
       so that the game's right and bottom edges are inside the surface. */
    for (unsigned f = 0; f < 4; f++)
        for (unsigned m = 0; m < 2; m++) {
            snprintf(name, sizeof name, "arenatex-end-p%u-%s", f, memories[2 * m].name);
            Case *k = arenatex(name, 0xff, 0xb800 + n++);
            memory(k, 2 * m);
            unsigned x0 = 4 + 8 * f + f, y0 = 8 + 4 * m;
            rect(k, x0, y0, x0 + 96, y0 + 48, START + 0xfe, START + 0x27b, STEP, STEP);
        }
    /* The game's alphas, and 0x00, 0x01 and 0x80 outside them. */
    static const uint8_t alphas[] = {0x32, 0x4b, 0x7d, 0xc8, 0x00, 0x01, 0x80};
    for (unsigned a = 0; a < sizeof alphas / sizeof alphas[0]; a++) {
        snprintf(name, sizeof name, "arenatex-alpha%02x", alphas[a]);
        Case *k = arenatex(name, alphas[a], 0xb800 + n++);
        memory(k, a % 5);
        unsigned x0 = 4 + 12 * (a & 3) + (a & 3), y0 = 4 * (a & 1);
        rect(k, x0, y0, x0 + 128, y0 + 128, START, START, STEP, STEP);
    }
    for (unsigned cvg = 0; cvg < 8; cvg++) {
        snprintf(name, sizeof name, "arenatex-cvg%u", cvg);
        Case *k = arenatex(name, cvg & 1 ? 0xc8 : 0xff, 0xb800 + n++);
        k->color = (uint16_t)(0x5a52 | (cvg >> 2));
        k->coverage = (uint8_t)(cvg & 3);
        unsigned x0 = 5 + 9 * (cvg & 3) + (cvg & 3), y0 = 4 * (cvg >> 2);
        rect(k, x0, y0, x0 + 128, y0 + 128, START, START, STEP, STEP);
    }
    /* Each fraction of x0 with each fraction of x1 (the game's are equal), in rectangles 20 pixels wide. */
    for (unsigned f = 0; f < 16; f++) {
        snprintf(name, sizeof name, "arenatex-f%u", f);
        Case *k = arenatex(name, f & 1 ? 0x7d : 0xff, 0xb800 + n++);
        memory(k, f % 5);
        unsigned x0 = 4 + 8 * (f & 3) + (f & 3), y0 = 4 * (f & 1);
        rect(k, x0, y0, x0 + 80 - (f & 3) + (f >> 2), y0 + 48, START, START, STEP, STEP);
    }
    for (unsigned f = 1; f < 4; f++) {
        snprintf(name, sizeof name, "arenatex-y%u", f);
        Case *k = arenatex(name, 0xff, 0xb800 + n++);
        memory(k, f);
        rect(k, 9, 4 + f, 89, 48 + 2 * f + 1, START, START, STEP, STEP);
    }
    /* The combiner reads neither the environment colour nor the primitive. */
    Case *k = arenatex("arenatex-envrgb", 0xc8, 0xb800 + n++);
    k->environment = 0xff4080c8;
    memory(k, 4);
    rect(k, 6, 4, 134, 132, START, START, STEP, STEP);
    k = arenatex("arenatex-prim", 0xff, 0xb800 + n++);
    k->primitive = 0x6a3cd17f;
    memory(k, 2);
    rect(k, 7, 0, 135, 128, START, START, STEP, STEP);
    /* The whole tile in two halves: 32 texels across, T from 0 and from 16 pixels in (0x01fc). */
    for (unsigned t = 0; t < 2; t++) {
        snprintf(name, sizeof name, "arenatex-whole-t%u", t);
        k = arenatex(name, 0xff, 0xb800 + n++);
        memory(k, 2 + t);
        rect(k, 0, 0, 128, 64, START, START + 0x1fc * t, STEP, STEP);
    }
    /* S and T started before the tile (6.0 on the layout, 2.0 before its extent) and past it (T 40.0). */
    k = arenatex("arenatex-before", 0xff, 0xb800 + n++);
    memory(k, 1);
    rect(k, 5, 2, 133, 130, START - 0x40, START - 0x40, STEP, STEP);
    k = arenatex("arenatex-past", 0xff, 0xb800 + n++);
    memory(k, 3);
    rect(k, 6, 1, 134, 129, START + 0x3c0, START + 0x400, STEP, STEP);
    static const uint32_t seeds[] = {0x00000000, 0x12345678, 0x9e3779b9, 0xfffffffe};
    for (unsigned i = 0; i < sizeof seeds / sizeof seeds[0]; i++) {
        snprintf(name, sizeof name, "arenatex-seed%u", i);
        k = arenatex(name, 0xff, seeds[i]);
        memory(k, i);
        rect(k, 4 + 9 * i + i, 4, 132 + 9 * i + i, 132, START, START, STEP, STEP);
    }
}

/* 00ac3f 00504244 / ffffff fffcf279: the icons and bars of the multiplayer HUD (hud_drawMultiplayerHud after
   hud_loadIconSheet, the first multiplayer recording, tasks 1,419 to 3,210 of the trap-off survey, 1,691 rectangles).
   TEXEL0 for colour and alpha over the CI4 64 x 64 clamped tile with an RGBA16 palette, one cycle, magic-square RGB
   dither and no alpha dither, the alpha blend with FORCE_BL, full coverage with image read, the primitive depth
   source without a depth test. The game draws whole-pixel rectangles with steps of 1.0: 15 x 4 at S 49.0 and T 5.0
   (1,410), 22 x 12 at 25.0, 39.0 (166), 22 x 11 at 25.0, 4.0 (103) and 22 x 9 at 0.0, 16.0 (12), upper-left dither
   phases (0, 2), (2, 2) and (2, 3), under the scissor 2, 0, 290, 216, which cuts none. The combiner reads neither the
   primitive nor the environment (prim 000000ff, 00000000, e2b26000 or ddd3cd00; environment 137 values). */
static Case *hudci(const char *name, uint32_t seed) {
    Case *k = add(name, 0x00ac3f, ALPHA_BLEND, DECAL, HUDCI4);
    k->primitive = 0x000000ff;
    k->environment = 0;
    k->primitiveDepth = 0x0002fb40;
    k->seed = seed;
    return k;
}

static void hudciCases(void) {
    enum { STEP = 0x0400 }; /* 1.0 */
    /* The game's four forms, with S and T 8.0 more (the layout's extent). */
    static const struct { unsigned w, h; uint32_t s, t; } forms[] = {
        {15, 4, 0x0720, 0x01a0}, {22, 12, 0x0420, 0x05e0}, {22, 11, 0x0420, 0x0180}, {22, 9, 0x0100, 0x0300},
    };
    char name[48];
    unsigned n = 0;
    for (unsigned f = 0; f < 4; f++)
        for (unsigned m = 0; m < 5; m++) {
            snprintf(name, sizeof name, "hudci-game-f%u-%s", f, memories[m].name);
            Case *k = hudci(name, 0xc100 + n++);
            memory(k, m);
            unsigned x0 = 2 + (m & 1) * 2 + f % 2, y0 = (f & 2) ? 2 : 3 - (m & 1);
            rect(k, 4 * x0, 4 * y0, 4 * (x0 + forms[f].w), 4 * (y0 + forms[f].h), forms[f].s, forms[f].t, STEP, STEP);
        }
    /* The bar form at each of the 16 dither phases of its upper-left pixel. */
    for (unsigned p = 0; p < 16; p++) {
        snprintf(name, sizeof name, "hudci-phase%u", p);
        Case *k = hudci(name, 0xc100 + n++);
        memory(k, p % 5);
        unsigned x0 = 4 + (p & 3), y0 = 4 + (p >> 2);
        rect(k, 4 * x0, 4 * y0, 4 * (x0 + 15), 4 * (y0 + 4), forms[0].s, forms[0].t, STEP, STEP);
    }
    for (unsigned cvg = 0; cvg < 8; cvg++) {
        snprintf(name, sizeof name, "hudci-cvg%u", cvg);
        Case *k = hudci(name, 0xc100 + n++);
        k->color = (uint16_t)(0x5a52 | (cvg >> 2));
        k->coverage = (uint8_t)(cvg & 3);
        rect(k, 8, 8, 8 + 4 * 22, 8 + 4 * 12, forms[1].s, forms[1].t, STEP, STEP);
    }
    /* The whole tile in eight parts of 32 x 16 texels, so that every texel and palette entry is drawn. */
    for (unsigned part = 0; part < 8; part++) {
        snprintf(name, sizeof name, "hudci-whole-%u", part);
        Case *k = hudci(name, 0xc100 + n++);
        memory(k, part % 5);
        rect(k, 0, 0, 4 * WIDTH, 4 * HEIGHT, 0x0100 + (part & 1) * 0x0400, 0x0100 + (part >> 1) * 0x0200, STEP, STEP);
    }
    /* S and T from before the tile (6.0, the clamp) and past its end (S 66.0 and T 64.0, the clamp at 71.0). */
    Case *k = hudci("hudci-before", 0xc100 + n++);
    memory(k, 2);
    rect(k, 4, 4, 4 + 4 * 22, 4 + 4 * 12, 0x00c0, 0x00c0, STEP, STEP);
    k = hudci("hudci-past", 0xc100 + n++);
    memory(k, 3);
    rect(k, 4, 0, 4 + 4 * 22, 4 * 12, 0x0840, 0x0800, STEP, STEP);
    /* The combiner reads neither the primitive nor the environment: the game's other values and two of the table's. */
    static const struct { uint32_t primitive, environment; } registers[] = {
        {0x00000000, 0x390f00f1}, {0xe2b26000, 0x57555a15}, {0xddd3cd00, 0x000000ff}, {0x6a3cd17f, 0xff4080c8},
    };
    for (unsigned r = 0; r < sizeof registers / sizeof registers[0]; r++) {
        snprintf(name, sizeof name, "hudci-reg%u", r);
        k = hudci(name, 0xc100 + n++);
        k->primitive = registers[r].primitive;
        k->environment = registers[r].environment;
        memory(k, r);
        rect(k, 4 + 4 * r, 4, 4 + 4 * (r + 22), 4 + 4 * 11, forms[2].s, forms[2].t, STEP, STEP);
    }
    /* The right and the bottom scissor cut the rectangle. */
    k = hudci("hudci-clip-right", 0xc100 + n++);
    memory(k, 4);
    scissor(k, 0, 0, 20, HEIGHT);
    rect(k, 8, 4, 8 + 4 * 22, 4 + 4 * 12, forms[1].s, forms[1].t, STEP, STEP);
    k = hudci("hudci-clip-bottom", 0xc100 + n++);
    memory(k, 1);
    scissor(k, 0, 0, WIDTH, 10);
    rect(k, 8, 4, 8 + 4 * 22, 4 + 4 * 12, forms[1].s, forms[1].t, STEP, STEP);
    /* Noise seeds (the mode has no noise dither, so they change nothing). */
    static const uint32_t seeds[] = {0x00000000, 0x9e3779b9};
    for (unsigned i = 0; i < 2; i++) {
        snprintf(name, sizeof name, "hudci-seed%u", i);
        k = hudci(name, seeds[i]);
        memory(k, i + 2);
        rect(k, 12, 8, 12 + 4 * 15, 8 + 4 * 4, forms[0].s, forms[0].t, STEP, STEP);
    }
    /* Fractional edges, which the game does not send: the row is measured with whole-pixel edges only, so these stop
       as "sprite edge fraction". */
    k = hudci("hudci-frac-x", 0xc100 + n++);
    rect(k, 9, 8, 9 + 4 * 15, 8 + 4 * 4, forms[0].s, forms[0].t, STEP, STEP);
    k = hudci("hudci-frac-y", 0xc100 + n++);
    rect(k, 8, 10, 8 + 4 * 15, 10 + 4 * 4, forms[0].s, forms[0].t, STEP, STEP);
}

/* The second fill-rectangle pair: the screen flash of the windmill (flare_drawScreenFlash, level 6, tasks 36,928 to
   36,932 of a session with RT64). 002c0f 00504344 / ffffff fffdf6fb: PRIMITIVE for colour
   and alpha, one cycle, magic-square and pattern dither, the alpha blend with FORCE_BL, coverage save with image
   read, the primitive depth source without a depth test. The flash sets the cycle type, the render mode, the texture
   perspective and the LOD by parts, and keeps the other fields of flare_setupRenderState. The game draws the whole
   view, 2, 0 to 290, 216, with whole-pixel edges under the same scissor, primitive ffffff with alpha 0x0a, 0x14 and
   0x1e. The combiner reads no texel, so the layout only fills TMEM: strip257, as the cases starfill-*. */
static void flashFillCases(void) {
    static const uint8_t gameAlphas[] = {0x0a, 0x14, 0x1e};
    static const uint8_t phaseAlphas[] = {0x0a, 0x14, 0x1e, 0x03, 0x47, 0xc6, 0x0b, 0x71,
                                          0x36, 0x9e, 0x22, 0xe3, 0x05, 0x64, 0xb9, 0xfc};
    static const uint8_t alphas[] = {0x00, 0x01, 0x02, 0x03, 0x07, 0x08, 0x0f, 0x10,
                                     0x1f, 0x20, 0x3f, 0x7f, 0x80, 0xbf, 0xf7, 0xff};
    static const uint32_t colours[] = {0x00000000, 0xff000000, 0x13579b00, 0x8040c000};
    /* The memories other than m3: white over white memory changes nothing. */
    static const unsigned grey[] = {0, 1, 2, 4};
    char name[48];
    unsigned n = 0;
#define FLASHFILL(nm) add(nm, MAGIC_PATTERN, 0x00504344, PRIMITIVE, STRIP257)
    /* The game's form: the whole area inside a scissor 2 pixels in from the left and the right, the right edge on the
       scissor, at the three game alphas over the five memories. */
    for (unsigned a = 0; a < 3; a++)
        for (unsigned m = 0; m < 5; m++, n++) {
            snprintf(name, sizeof name, "flashfill-game-%02x-%s", gameAlphas[a], memories[m].name);
            Case *k = FLASHFILL(name);
            k->primitive = 0xffffff00 | gameAlphas[a];
            k->seed = 0xc100 + n;
            memory(k, m);
            scissor(k, 2, 0, WIDTH - 2, HEIGHT);
            fillRect(k, 4 * 2, 0, 4 * (WIDTH - 2), 4 * HEIGHT);
        }
    /* One pixel at each of the 16 dither phases. */
    for (unsigned f = 0; f < 16; f++, n++) {
        unsigned x = 4 + 9 * (f & 3), y = (f >> 2) + 4 * (f & 1);
        snprintf(name, sizeof name, "flashfill-phase-x%uy%u", x & 3, y & 3);
        Case *k = FLASHFILL(name);
        k->primitive = 0xffffff00 | phaseAlphas[f];
        k->seed = 0xc100 + n;
        memory(k, grey[f % 4]);
        fillRect(k, 4 * x, 4 * y, 4 * x + 4, 4 * y + 4);
    }
    /* 8 x 4 pixels, every phase, at alphas across the range. */
    for (unsigned a = 0; a < 16; a++, n++) {
        snprintf(name, sizeof name, "flashfill-alpha-%02x", alphas[a]);
        Case *k = FLASHFILL(name);
        k->primitive = 0xffffff00 | alphas[a];
        k->seed = 0xc100 + n;
        memory(k, grey[a % 4]);
        unsigned x = 3 + 9 * (a % 3), y = 2 + 5 * (a % 2);
        fillRect(k, 4 * x, 4 * y, 4 * x + 32, 4 * y + 16);
    }
    /* Primitive colours that the game does not send, for the channels. */
    for (unsigned c = 0; c < 4; c++)
        for (unsigned a = 0; a < 3; a++, n++) {
            snprintf(name, sizeof name, "flashfill-colour%u-%02x", c, gameAlphas[a] * 4);
            Case *k = FLASHFILL(name);
            k->primitive = colours[c] | (uint32_t)(gameAlphas[a] * 4);
            k->seed = 0xc100 + n;
            memory(k, (c + a) % 5);
            unsigned x = 1 + 9 * a, y = 1 + 3 * c;
            fillRect(k, 4 * x, 4 * y, 4 * x + 32, 4 * y + 12);
        }
    /* Memory coverage 0 to 7 under a 2 x 2 rectangle. */
    for (unsigned cvg = 0; cvg < 8; cvg++, n++) {
        snprintf(name, sizeof name, "flashfill-cvg%u", cvg);
        Case *k = FLASHFILL(name);
        k->primitive = 0xffffff00 | gameAlphas[cvg % 3];
        k->color = (uint16_t)(0x5a52 | (cvg >> 2));
        k->coverage = (uint8_t)(cvg & 3);
        k->seed = 0xc100 + n;
        unsigned x = 3 + 3 * cvg, y = 5 + (cvg & 1);
        fillRect(k, 4 * x, 4 * y, 4 * x + 8, 4 * y + 8);
    }
    /* The right and bottom scissor (32 x 16 in the harness), and a rectangle wholly past the right edge. */
    static const struct { unsigned x0, y0, x1, y1; const char *name; } edges[] = {
        {31, 6, 33, 7, "right"}, {9, 15, 10, 17, "bottom"}, {31, 15, 33, 17, "corner"}, {32, 4, 33, 5, "outside"},
    };
    for (unsigned e = 0; e < 4; e++, n++) {
        snprintf(name, sizeof name, "flashfill-%s", edges[e].name);
        Case *k = FLASHFILL(name);
        k->primitive = 0xffffff00 | gameAlphas[e % 3];
        k->seed = 0xc100 + n;
        memory(k, grey[(e + 1) % 4]);
        fillRect(k, 4 * edges[e].x0, 4 * edges[e].y0, 4 * edges[e].x1, 4 * edges[e].y1);
    }
    /* A memory depth of 0 (no depth test), and a fractional edge, which the game does not send and which stops as
       "sprite edge fraction". */
    Case *k = FLASHFILL("flashfill-depth0");
    k->primitive = 0xffffff14;
    k->depth = 0;
    k->seed = 0xc100 + n++;
    memory(k, 2);
    fillRect(k, 4 * 7, 4 * 9, 4 * 9, 4 * 11);
    k = FLASHFILL("flashfill-stop-frac");
    k->primitive = 0xffffff1e;
    k->seed = 0xc100 + n++;
    memory(k, 4);
    fillRect(k, 4 * 7 + 1, 4 * 3, 4 * 9, 4 * 5);
#undef FLASHFILL
}

/* 000c0f 0f0a4004 / 119623 ff2fffff, the strip mode of stripCases, on the HUD strip of the first multiplayer recording
   (picture tasks 2,000 to 2,005 and on stop at "color tile bounds"): the game draws 232 x 8 pixels from (30, 1), S and
   T 0, steps 1.0, with the primitive 90ff00ff. The cases read S across 232 (a clamped texel past the line) on even
   and odd rows and T across 8 (a clamped row past 4 KiB), at another dither phase, over five memories and five
   primitives. Whole-pixel edges only. */
static void strip233Cases(void) {
    static const struct { unsigned x0, y0, x1, y1; uint32_t s, t; const char *name; } geometry[] = {
        {8, 0, 136, 32, 0x0000, 0x0000, "game"},   /* the game's start, cut by the area */
        {8, 0, 136, 32, 0x0c80, 0x0000, "s100"},   /* S 100 */
        {8, 0, 136, 32, 0x1a40, 0x0000, "s210"},   /* S 210 to 241: S 232 on rows 0 to 7 */
        {8, 0, 136, 64, 0x1b80, 0x0000, "s220"},   /* S 220 to 251 and T 0 to 15: S 232 and T 8 */
        {8, 0, 136, 64, 0x0200, 0x0080, "t4"},     /* T 4 to 19: row 8 past 4 KiB */
        {12, 4, 140, 36, 0x0000, 0x0000, "phase"}, /* from (3, 1): another dither phase */
        {8, 0, 136, 64, 0x1a40, 0x0020, "s210t1"}, /* S 210 to 241 from the odd row 1 */
    };
    static const uint32_t primitives[] = {0x90ff00ff, 0x60ff00ff, 0xffff00ff, 0x90ff0080, 0x30c000ff};
    char name[48];
    for (unsigned g = 0; g < sizeof geometry / sizeof geometry[0]; g++)
        for (unsigned p = 0; p < sizeof primitives / sizeof primitives[0]; p++) {
            snprintf(name, sizeof name, "strip233-%s-p%u", geometry[g].name, p);
            Case *k = add(name, 0x000c0f, PASS_IN, 0x119623, 0xff2fffff, STRIP233);
            k->primitive = primitives[p];
            k->environment = 0;
            memory(k, (g + p + 1) % 5);
            rect(k, geometry[g].x0, geometry[g].y0, geometry[g].x1, geometry[g].y1, geometry[g].s, geometry[g].t,
                 0x0400, 0x0400);
        }
}

/* The strip mode on the last band of the HUD strip (the rectangle e44181ac 000781a4): the game draws 232 x 2 pixels
   from (30, 105), S and T 0, steps 1.0, with the primitive 90ff00ff. The cases read S across 232 (a clamped texel past
   the line) on rows 0 and 1, T from 0 to 15 (the clamped row 2, left by the 8-row band), from the odd row 1, and at
   another dither phase, over five memories and five primitives. Whole-pixel edges only. */
static void strip233r2Cases(void) {
    static const struct { unsigned x0, y0, x1, y1; uint32_t s, t; const char *name; } geometry[] = {
        {8, 0, 136, 8, 0x0000, 0x0000, "game"},     /* the game's form: 2 rows, cut by the area */
        {8, 0, 136, 8, 0x1a40, 0x0000, "s210"},     /* S 210 to 241: S 232 on rows 0 and 1 */
        {8, 0, 136, 64, 0x0c80, 0x0000, "t16"},     /* T 0 to 15: rows 2 and on read the clamped row 2 */
        {8, 0, 136, 64, 0x1b80, 0x0000, "s220t16"}, /* S 220 to 251 and T 0 to 15: S 232 on row 2 */
        {8, 0, 136, 32, 0x1a40, 0x0020, "s210t1"},  /* S 210 to 241 from the odd row 1 */
        {12, 4, 140, 12, 0x0000, 0x0000, "phase"},  /* from (3, 1): another dither phase */
    };
    static const uint32_t primitives[] = {0x90ff00ff, 0x60ff00ff, 0xffff00ff, 0x90ff0080, 0x30c000ff};
    char name[48];
    for (unsigned g = 0; g < sizeof geometry / sizeof geometry[0]; g++)
        for (unsigned p = 0; p < sizeof primitives / sizeof primitives[0]; p++) {
            snprintf(name, sizeof name, "strip233r2-%s-p%u", geometry[g].name, p);
            Case *k = add(name, 0x000c0f, PASS_IN, 0x119623, 0xff2fffff, STRIP233R2);
            k->primitive = primitives[p];
            k->environment = 0;
            memory(k, (g + p + 2) % 5);
            rect(k, geometry[g].x0, geometry[g].y0, geometry[g].x1, geometry[g].y1, geometry[g].s, geometry[g].t,
                 0x0400, 0x0400);
        }
}

/* 000c3f 00504244 / 12d225 ffa7ffff: the faded rectangles of the first multiplayer recording (tasks 8,167 to 8,241
   of the trap-on replay, the stop "texture rectangle state" before this row). TEXEL0 * ENVIRONMENT for colour and
   alpha over the RGBA32 32 x 32 clamped tile, one cycle, point sampling, magic-square RGB dither and no alpha
   dither, the alpha blend with FORCE_BL, full coverage with image read, the primitive depth source without a depth
   test. Each task draws four rectangles from y 116 with whole-pixel edges and steps of 1.0: 16 x 15 from x 218 at
   S 0.0, T 16.0, 32 x 16 from x 177 at S 0.0, T 16.0, 16 x 16 from x 158 at S 0.0, T 0.0, and 16 x 16 from x 129
   at S 16.0, T 0.0 (dither phases (2, 0) and (1, 0)), under the scissor 2, 0, 290, 216, which cuts none. The
   environment is ffffff with alpha 0x20, 0x40 and on by 0x20 to 0xe0 in the first seven tasks and 0xff in the
   other 68. The primitive (000000ff, 0000ff20 to 0000ffff) is not read. The primitive depth is 0003f800. */
static Case *hudpt(const char *name, uint32_t seed, uint32_t environment) {
    Case *k = add(name, 0x000c3f, ALPHA_BLEND, TEXEL_ENV, HUDPT);
    k->primitive = 0x0000ffff;
    k->environment = environment;
    k->primitiveDepth = 0x0003f800;
    k->seed = seed;
    return k;
}

static void hudptCases(void) {
    enum { STEP = 0x0400, SEED = 0xc300 }; /* 1.0 */
    static const uint8_t alphas[] = {0x20, 0x40, 0x60, 0x80, 0xa0, 0xc0, 0xe0, 0xff};
    /* The game's four forms. The second is 32 pixels wide, as the area, so it starts at x 0 (phase (0, 0)). */
    static const struct { unsigned x0, w, h; uint32_t s, t; } forms[] = {
        {2, 16, 15, 0x0000, 0x0200}, {0, 32, 16, 0x0000, 0x0200}, {2, 16, 16, 0x0000, 0x0000}, {1, 16, 16, 0x0200, 0x0000},
    };
    char name[48];
    unsigned n = 0;
    /* The game's forms over the alphas of the fade, and at alpha 0xff over five memories. */
    for (unsigned f = 0; f < 4; f++) {
        for (unsigned a = 0; a < sizeof alphas; a++) {
            snprintf(name, sizeof name, "hudpt-game-r%u-a%02x", f, alphas[a]);
            Case *k = hudpt(name, SEED + n++, 0xffffff00u | alphas[a]);
            memory(k, (a + f) % 5);
            rect(k, 4 * forms[f].x0, 0, 4 * (forms[f].x0 + forms[f].w), 4 * forms[f].h, forms[f].s, forms[f].t, STEP,
                 STEP);
        }
        for (unsigned m = 0; m < 5; m++) {
            snprintf(name, sizeof name, "hudpt-game-r%u-%s", f, memories[m].name);
            Case *k = hudpt(name, SEED + n++, 0xffffffff);
            memory(k, m);
            rect(k, 4 * forms[f].x0, 0, 4 * (forms[f].x0 + forms[f].w), 4 * forms[f].h, forms[f].s, forms[f].t, STEP,
                 STEP);
        }
    }
    /* The second form at its own phase (1, 0): the area cuts its last column. */
    Case *k = hudpt("hudpt-game-r1-x1", SEED + n++, 0xffffffff);
    memory(k, 2);
    rect(k, 4, 0, 4 * 33, 4 * 16, 0x0000, 0x0200, STEP, STEP);
    /* The game's S and T at each of the 16 dither phases of the upper-left pixel, 16 x 12 pixels. */
    for (unsigned p = 0; p < 16; p++) {
        snprintf(name, sizeof name, "hudpt-phase%u", p);
        Case *k = hudpt(name, SEED + n++, 0xffffff00u | alphas[p % 8]);
        memory(k, p % 5);
        unsigned x0 = 4 + (p & 3), y0 = p >> 2;
        rect(k, 4 * x0, 4 * y0, 4 * (x0 + 16), 4 * (y0 + 12), 0x0000, 0x0200, STEP, STEP);
    }
    /* The whole tile in two parts of 32 x 16 texels, each at two alphas. */
    for (unsigned part = 0; part < 4; part++) {
        snprintf(name, sizeof name, "hudpt-whole-%u", part);
        Case *k = hudpt(name, SEED + n++, part < 2 ? 0xffffffff : 0xffffff60);
        memory(k, (part + 1) % 5);
        rect(k, 0, 0, 4 * WIDTH, 4 * HEIGHT, 0x0000, (part & 1) * 0x0200, STEP, STEP);
    }
    /* S and T from before the tile (-4.0) and past its end (S 20.0 and T 24.0, the clamp at 31.0). */
    k = hudpt("hudpt-before", SEED + n++, 0xffffffa0);
    memory(k, 2);
    rect(k, 4, 0, 4 + 4 * 16, 4 * 15, 0xff80, 0xff80, STEP, STEP);
    k = hudpt("hudpt-past", SEED + n++, 0xffffffc0);
    memory(k, 3);
    rect(k, 4, 0, 4 + 4 * 16, 4 * 15, 0x0280, 0x0300, STEP, STEP);
    /* Other environment colours and alphas (the combiner multiplies the texel by them): the end values 0 and 1, and
       the table's own. */
    static const uint32_t environments[] = {
        0xffffff00, 0xffffff01, 0xfffffffe, 0x000000ff, 0x80c0ff40, 0x3f7f1fff, 0xff0000c8, 0x01020380,
    };
    for (unsigned e = 0; e < sizeof environments / sizeof environments[0]; e++) {
        snprintf(name, sizeof name, "hudpt-env%u", e);
        k = hudpt(name, SEED + n++, environments[e]);
        memory(k, e % 5);
        rect(k, 4 * (2 + e % 4), 0, 4 * (18 + e % 4), 4 * 15, 0x0000, 0x0200, STEP, STEP);
    }
    /* The combiner does not read the primitive: two of the game's other values and three of the table's. */
    static const uint32_t primitives[] = {0x000000ff, 0x0000ff80, 0x00000000, 0xffffffff, 0x6a3cd17f};
    for (unsigned r = 0; r < sizeof primitives / sizeof primitives[0]; r++) {
        snprintf(name, sizeof name, "hudpt-prim%u", r);
        k = hudpt(name, SEED + n++, 0xffffff80);
        k->primitive = primitives[r];
        memory(k, r);
        rect(k, 4 * 2, 0, 4 * 18, 4 * 15, 0x0000, 0x0200, STEP, STEP);
    }
    for (unsigned cvg = 0; cvg < 8; cvg++) {
        snprintf(name, sizeof name, "hudpt-cvg%u", cvg);
        k = hudpt(name, SEED + n++, 0xffffff00u | alphas[cvg]);
        k->color = (uint16_t)(0x5a52 | (cvg >> 2));
        k->coverage = (uint8_t)(cvg & 3);
        rect(k, 4 * 2, 0, 4 * 18, 4 * 15, 0x0000, 0x0200, STEP, STEP);
    }
    /* The right and the bottom scissor cut the rectangle. */
    k = hudpt("hudpt-clip-right", SEED + n++, 0xffffff40);
    memory(k, 4);
    scissor(k, 0, 0, 12, HEIGHT);
    rect(k, 4 * 2, 0, 4 * 18, 4 * 15, 0x0000, 0x0200, STEP, STEP);
    k = hudpt("hudpt-clip-bottom", SEED + n++, 0xffffffe0);
    memory(k, 1);
    scissor(k, 0, 0, WIDTH, 9);
    rect(k, 4 * 2, 0, 4 * 18, 4 * 15, 0x0000, 0x0200, STEP, STEP);
    /* Noise seeds (the mode has no noise dither, so they change nothing). */
    static const uint32_t seeds[] = {0x00000000, 0x9e3779b9};
    for (unsigned i = 0; i < 2; i++) {
        snprintf(name, sizeof name, "hudpt-seed%u", i);
        k = hudpt(name, seeds[i], 0xffffff20);
        memory(k, i + 2);
        rect(k, 4 * 2, 0, 4 * 18, 4 * 15, 0x0000, 0x0200, STEP, STEP);
    }
    /* Fractional S and T and other steps, which the game does not send. With whole S and T and steps of 1.0 point
       sampling and the bilinear filter give the same pixels, so these cases measure the point sampling. */
    static const struct { uint32_t s, t, ds, dt; const char *name; } samples[] = {
        {0x0010, 0x0210, 0x0400, 0x0400, "st-half"}, /* S 0.5 and T 16.5 */
        {0x0007, 0x0213, 0x03f0, 0x0410, "st-frac"}, /* S 0.22 and T 16.59, steps 0.98 and 1.02 */
        {0x0000, 0x0200, 0x0200, 0x0200, "step-half"},
        {0x0000, 0x0000, 0x0333, 0x04cd, "step-odd"}, /* steps 0.8 and 1.2 */
        {0x0000, 0x0000, 0x0800, 0x0800, "step-two"},
        {0x0018, 0x0108, 0x0155, 0x0155, "step-third"}, /* S 0.75 and T 8.25, steps of a third */
    };
    for (unsigned i = 0; i < sizeof samples / sizeof samples[0]; i++) {
        snprintf(name, sizeof name, "hudpt-%s", samples[i].name);
        k = hudpt(name, SEED + n++, 0xffffff00u | alphas[(i * 3) % 8]);
        memory(k, i % 5);
        rect(k, 4 * 2, 0, 4 * 18, 4 * 15, samples[i].s, samples[i].t, samples[i].ds, samples[i].dt);
    }
    /* Fractional edges, which the game does not send: the row is measured with whole-pixel edges only, so these stop
       as "sprite edge fraction". */
    k = hudpt("hudpt-frac-x", SEED + n++, 0xffffff80);
    rect(k, 9, 0, 9 + 4 * 16, 4 * 15, 0x0000, 0x0200, STEP, STEP);
    k = hudpt("hudpt-frac-y", SEED + n++, 0xffffff80);
    rect(k, 8, 2, 8 + 4 * 16, 2 + 4 * 13, 0x0000, 0x0200, STEP, STEP);
}

/* TEXEL0 * ENVIRONMENT with alpha TEXEL0 in the othermode of hudpt: the rectangles of the second multiplayer recording
   (matches 1 and 2 on Main War: 5,690 picture tasks from 3,820 to 11,676 of the trap-on replay stop
   at "texture rectangle state" before this row). One cycle, point sampling, magic-square RGB dither and no alpha
   dither, the alpha blend with FORCE_BL, full coverage with image read, the primitive depth source without a depth
   test, over the RGBA32 32 x 32 clamped tile of hudpt (the same game words). The game draws 16 x 16 rectangles with
   whole-pixel edges and steps of 1.0: from (66, 98) at S 16.0, T 16.0 (5,451 tasks; dither phase (2, 2)) and from
   (66, 196) at S 16.0 and T 16.0 (174 tasks) or T 0.0 (65 tasks; phase (2, 0)), under the scissor 2, 0, 290, 216,
   which cuts none. The environment is white with alpha 0xff in every task. The primitive is not read. The cases of
   hudptCases with this combiner, the game's three forms in place of hudpt's four. */
static Case *hudtex(const char *name, uint32_t seed, uint32_t environment) {
    Case *k = add(name, 0x000c3f, ALPHA_BLEND, TEXEL_ENV_ALPHA_TEXEL, HUDPT);
    k->primitive = 0x000000ff;
    k->environment = environment;
    k->primitiveDepth = 0x0002fb40;
    k->seed = seed;
    return k;
}

static void hudtexCases(void) {
    enum { STEP = 0x0400, HALF = 0x0200, SEED = 0xc500 }; /* 1.0, and S or T 16.0 */
    const uint32_t white = 0xffffffffu;
    static const uint8_t alphas[] = {0x20, 0x40, 0x60, 0x80, 0xa0, 0xc0, 0xe0, 0xff};
    /* The game's three forms. The first starts at y 2 (phase (2, 2)), so the area cuts its last 2 rows. */
    static const struct { unsigned x0, y0; uint32_t s, t; } forms[] = {
        {2, 2, HALF, HALF}, {2, 0, HALF, HALF}, {2, 0, HALF, 0x0000},
    };
    char name[48];
    unsigned n = 0;
    /* The game's forms at the game's environment over five memories, and over the alphas of hudpt. */
    for (unsigned f = 0; f < 3; f++) {
        for (unsigned m = 0; m < 5; m++) {
            snprintf(name, sizeof name, "hudtex-game-r%u-%s", f, memories[m].name);
            Case *k = hudtex(name, SEED + n++, white);
            memory(k, m);
            rect(k, 4 * forms[f].x0, 4 * forms[f].y0, 4 * (forms[f].x0 + 16), 4 * (forms[f].y0 + 16), forms[f].s,
                 forms[f].t, STEP, STEP);
        }
        for (unsigned a = 0; a < sizeof alphas; a++) {
            snprintf(name, sizeof name, "hudtex-game-r%u-a%02x", f, alphas[a]);
            Case *k = hudtex(name, SEED + n++, 0xffffff00u | alphas[a]);
            memory(k, (a + f) % 5);
            rect(k, 4 * forms[f].x0, 4 * forms[f].y0, 4 * (forms[f].x0 + 16), 4 * (forms[f].y0 + 16), forms[f].s,
                 forms[f].t, STEP, STEP);
        }
    }
    /* The game's S and T at each of the 16 dither phases of the upper-left pixel, 16 x 12 pixels. */
    for (unsigned p = 0; p < 16; p++) {
        snprintf(name, sizeof name, "hudtex-phase%u", p);
        Case *k = hudtex(name, SEED + n++, white);
        memory(k, p % 5);
        unsigned x0 = 4 + (p & 3), y0 = p >> 2;
        rect(k, 4 * x0, 4 * y0, 4 * (x0 + 16), 4 * (y0 + 12), HALF, (p & 1) * HALF, STEP, STEP);
    }
    /* The whole tile in two parts of 32 x 16 texels, each at two environments. */
    for (unsigned part = 0; part < 4; part++) {
        snprintf(name, sizeof name, "hudtex-whole-%u", part);
        Case *k = hudtex(name, SEED + n++, part < 2 ? white : 0xffffff60);
        memory(k, (part + 1) % 5);
        rect(k, 0, 0, 4 * WIDTH, 4 * HEIGHT, 0x0000, (part & 1) * HALF, STEP, STEP);
    }
    /* S and T from before the tile (-4.0) and past its end (S 20.0 and T 24.0 from 16.0, the clamp at 31.0). */
    Case *k = hudtex("hudtex-before", SEED + n++, white);
    memory(k, 2);
    rect(k, 4, 0, 4 + 4 * 16, 4 * 15, 0xff80, 0xff80, STEP, STEP);
    k = hudtex("hudtex-past", SEED + n++, white);
    memory(k, 3);
    rect(k, 4, 0, 4 + 4 * 16, 4 * 15, 0x0280, 0x0300, STEP, STEP);
    /* Other environment colours and alphas (the combiner multiplies the texel's colour by the environment colour; the
       alpha is the texel's): the end values 0 and 1, and the table's own. */
    static const uint32_t environments[] = {
        0xffffff00, 0xffffff01, 0xfffffffe, 0x000000ff, 0x80c0ff40, 0x3f7f1fff, 0xff0000c8, 0x01020380,
    };
    for (unsigned e = 0; e < sizeof environments / sizeof environments[0]; e++) {
        snprintf(name, sizeof name, "hudtex-env%u", e);
        k = hudtex(name, SEED + n++, environments[e]);
        memory(k, e % 5);
        rect(k, 4 * (2 + e % 4), 0, 4 * (18 + e % 4), 4 * 15, HALF, HALF, STEP, STEP);
    }
    /* The combiner does not read the primitive: two of the game's other values and three of the table's. */
    static const uint32_t primitives[] = {0x00000000, 0xe2b26000, 0x000000eb, 0xffffffff, 0x6a3cd17f};
    for (unsigned r = 0; r < sizeof primitives / sizeof primitives[0]; r++) {
        snprintf(name, sizeof name, "hudtex-prim%u", r);
        k = hudtex(name, SEED + n++, white);
        k->primitive = primitives[r];
        memory(k, r);
        rect(k, 4 * 2, 0, 4 * 18, 4 * 15, HALF, 0x0000, STEP, STEP);
    }
    for (unsigned cvg = 0; cvg < 8; cvg++) {
        snprintf(name, sizeof name, "hudtex-cvg%u", cvg);
        k = hudtex(name, SEED + n++, white);
        k->color = (uint16_t)(0x5a52 | (cvg >> 2));
        k->coverage = (uint8_t)(cvg & 3);
        rect(k, 4 * 2, 0, 4 * 18, 4 * 15, HALF, HALF, STEP, STEP);
    }
    /* The right and the bottom scissor cut the rectangle. */
    k = hudtex("hudtex-clip-right", SEED + n++, white);
    memory(k, 4);
    scissor(k, 0, 0, 12, HEIGHT);
    rect(k, 4 * 2, 0, 4 * 18, 4 * 15, HALF, HALF, STEP, STEP);
    k = hudtex("hudtex-clip-bottom", SEED + n++, white);
    memory(k, 1);
    scissor(k, 0, 0, WIDTH, 9);
    rect(k, 4 * 2, 0, 4 * 18, 4 * 15, HALF, HALF, STEP, STEP);
    /* Noise seeds (the mode has no noise dither, so they change nothing). */
    static const uint32_t seeds[] = {0x00000000, 0x9e3779b9};
    for (unsigned i = 0; i < 2; i++) {
        snprintf(name, sizeof name, "hudtex-seed%u", i);
        k = hudtex(name, seeds[i], white);
        memory(k, i + 2);
        rect(k, 4 * 2, 0, 4 * 18, 4 * 15, HALF, HALF, STEP, STEP);
    }
    /* Fractional S and T and other steps, which the game does not send: they measure the point sampling. */
    static const struct { uint32_t s, t, ds, dt; const char *name; } samples[] = {
        {0x0210, 0x0210, STEP, STEP, "st-half"}, /* S and T 16.5 */
        {0x0207, 0x0013, 0x03f0, 0x0410, "st-frac"}, /* S 16.22 and T 0.59, steps 0.98 and 1.02 */
        {0x0000, HALF, HALF, HALF, "step-half"},
        {0x0000, 0x0000, 0x0333, 0x04cd, "step-odd"}, /* steps 0.8 and 1.2 */
        {0x0000, 0x0000, 0x0800, 0x0800, "step-two"},
    };
    for (unsigned i = 0; i < sizeof samples / sizeof samples[0]; i++) {
        snprintf(name, sizeof name, "hudtex-%s", samples[i].name);
        k = hudtex(name, SEED + n++, white);
        memory(k, i % 5);
        rect(k, 4 * 2, 0, 4 * 18, 4 * 15, samples[i].s, samples[i].t, samples[i].ds, samples[i].dt);
    }
    /* Fractional edges, which the game does not send: the row is measured with whole-pixel edges only, so these stop
       as "sprite edge fraction". */
    k = hudtex("hudtex-frac-x", SEED + n++, white);
    rect(k, 9, 0, 9 + 4 * 16, 4 * 15, HALF, HALF, STEP, STEP);
    k = hudtex("hudtex-frac-y", SEED + n++, white);
    rect(k, 8, 2, 8 + 4 * 16, 2 + 4 * 13, HALF, HALF, STEP, STEP);
}

/* TEXEL0 * ENVIRONMENT for colour and alpha in the othermode of hovermagic-* (one cycle, bilinear, magic-square RGB
   dither and no alpha dither, the alpha blend with FORCE_BL, full coverage with image read, the primitive depth source
   without a depth test): the overlay of screen_drawOverlay (the second multiplayer recording: from picture task 15,540,
   271 tasks stop at "I8 tile layout" before this row). Each frame that the overlay is on, the game draws two
   rectangles over the whole screen (0, 0 to 320, 240) with the IA8 64 x 64 wrapped tile of the layout overlay, S
   scroll / 4 texels (scroll 0 to 255): a green one (environment 0, 255, 0 with the alpha 2 to 128) at T 32.0 with
   steps of 1.0, then after a pipe sync a red one (255, 0, 0 with half that alpha) at T 0.0 with steps of 0.5. The
   scissor cuts them; here the 32 x 16 image cuts them. The HUD draws I8 and RGBA rectangles in the same pair, which
   stay on the HUD path of picture.c (the cases overlay-hud-*). */
static Case *overlay(const char *name, uint32_t seed, int red, unsigned alpha) {
    Case *k = add(name, MAGIC_NONE, ALPHA_BLEND, TEXEL_ENV, OVERLAY);
    k->environment = (red ? 0xff000000u : 0x00ff0000u) | alpha;
    k->seed = seed;
    return k;
}

/* The game's rectangle of the overlay at a scroll, green (red 0) or red. */
static void overlayRect(Case *k, int red, unsigned scroll) {
    enum { SCREEN_WIDTH = 320, SCREEN_HEIGHT = 240 };
    uint32_t step = red ? 1 << 9 : 1 << 10;
    rect(k, 0, 0, 4 * SCREEN_WIDTH, 4 * SCREEN_HEIGHT, scroll << 3, red ? 0 : 32 << 5, step, step);
}

/* The red rectangle after the green one in the same case, as the game draws them. */
static void overlaySecond(Case *k, unsigned alpha, unsigned scroll) {
    uint32_t first[4];
    memcpy(first, k->rect, sizeof first);
    overlayRect(k, 1, scroll);
    k->second[0] = 0xff000000u | (alpha >> 1);
    memcpy(k->second + 1, k->rect, sizeof first);
    memcpy(k->rect, first, sizeof first);
}

static void overlayCases(void) {
    enum { SEED = 0xc700 };
    char name[48];
    unsigned n = 0;
    const char *colours[2] = {"g", "r"};
    /* The game's two rectangles at the overlay's full alpha (128, and 64 for the red one) over five memories. */
    for (int red = 0; red < 2; red++) {
        for (unsigned m = 0; m < 5; m++) {
            snprintf(name, sizeof name, "overlay-game-%s-%s", colours[red], memories[m].name);
            Case *k = overlay(name, SEED + n++, red, red ? 64 : 128);
            memory(k, m);
            overlayRect(k, red, 37 + 50 * m);
        }
    }
    /* The game's alphas: the fade in (2 a frame), the fade out (4 a frame) and the cap at 128, halved for the red
       rectangle. */
    static const uint8_t alphas[] = {2, 6, 16, 58, 100, 124, 126};
    for (int red = 0; red < 2; red++) {
        for (unsigned a = 0; a < sizeof alphas; a++) {
            snprintf(name, sizeof name, "overlay-alpha-%s%u", colours[red], alphas[a] >> red);
            Case *k = overlay(name, SEED + n++, red, alphas[a] >> red);
            memory(k, (a + 2 * red) % 5);
            overlayRect(k, red, 11 + 29 * a);
        }
    }
    /* The scroll: the quarter phases of S at 0, and S that crosses the 64-texel wrap inside the image (S past 32.0 at
       steps of 1.0, past 48.0 at steps of 0.5), up to 63.75. */
    static const uint8_t scrolls[2][8] = {{0, 1, 2, 3, 130, 201, 230, 255}, {0, 1, 2, 3, 199, 230, 253, 255}};
    for (int red = 0; red < 2; red++) {
        for (unsigned i = 0; i < 8; i++) {
            snprintf(name, sizeof name, "overlay-scroll-%s%u", colours[red], scrolls[red][i]);
            Case *k = overlay(name, SEED + n++, red, red ? 64 : 128);
            memory(k, i % 5);
            overlayRect(k, red, scrolls[red][i]);
        }
    }
    /* T across the wrap, which the game does not send: from T 56.0 and 60.5 at steps of 1.0, and 60.0 and 62.5 at
       steps of 0.5, so that the wrap falls inside the image. */
    for (unsigned i = 0; i < 4; i++) {
        int red = i >= 2;
        snprintf(name, sizeof name, "overlay-wrapt-%s%u", colours[red], i & 1);
        Case *k = overlay(name, SEED + n++, red, red ? 64 : 128);
        memory(k, (i + 1) % 5);
        overlayRect(k, red, 77 + 40 * i);
        uint32_t t = red ? (i & 1 ? 125 << 4 : 60 << 5) : (i & 1 ? 121 << 4 : 56 << 5);
        k->rect[2] = (k->rect[2] & 0xffff0000u) | t;
    }
    /* Both rectangles in one case, the red one over the green one, at four scrolls, four memories and two alphas. */
    static const struct { uint8_t scroll, alpha, memory; } pairs[] = {{0, 128, 0}, {37, 128, 2}, {130, 6, 3}, {255, 60, 4}};
    for (unsigned i = 0; i < 4; i++) {
        snprintf(name, sizeof name, "overlay-pair%u", i);
        Case *k = overlay(name, SEED + n++, 0, pairs[i].alpha);
        memory(k, pairs[i].memory);
        overlayRect(k, 0, pairs[i].scroll);
        overlaySecond(k, pairs[i].alpha, pairs[i].scroll);
    }
    /* Environment alphas and colours that the game does not send: alpha 0 and 255 (the combiner gives at most 254
       from texel alpha 15, so the memory is still read), white and grey. */
    static const struct { int red; uint32_t environment; } environments[] = {
        {0, 0x00ff0000u}, {0, 0x00ff00ffu}, {1, 0xff000000u}, {1, 0xff0000ffu}, {0, 0xffffff80u}, {1, 0x80808040u},
    };
    for (unsigned e = 0; e < sizeof environments / sizeof environments[0]; e++) {
        snprintf(name, sizeof name, "overlay-env%u", e);
        Case *k = overlay(name, SEED + n++, environments[e].red, 0);
        k->environment = environments[e].environment;
        memory(k, e % 5);
        overlayRect(k, environments[e].red, 13 + 41 * e);
    }
    for (unsigned cvg = 0; cvg < 8; cvg++) {
        int red = cvg & 1;
        snprintf(name, sizeof name, "overlay-cvg%u", cvg);
        Case *k = overlay(name, SEED + n++, red, red ? 64 : 128);
        k->color = (uint16_t)(0x5a52 | (cvg >> 2));
        k->coverage = (uint8_t)(cvg & 3);
        overlayRect(k, red, 19 + 31 * cvg);
    }
    /* The scissor cuts the left (the two-pixel left edge of the game's screens), top, right and bottom. */
    static const struct { unsigned left, top, right, bottom; const char *name; } clips[] = {
        {2, 0, WIDTH, HEIGHT, "left"}, {0, 3, WIDTH, HEIGHT, "top"}, {0, 0, 21, HEIGHT, "right"},
        {0, 0, WIDTH, 9, "bottom"},
    };
    for (unsigned c = 0; c < 4; c++) {
        int red = c & 1;
        snprintf(name, sizeof name, "overlay-clip-%s", clips[c].name);
        Case *k = overlay(name, SEED + n++, red, red ? 64 : 128);
        memory(k, (c + 3) % 5);
        scissor(k, clips[c].left, clips[c].top, clips[c].right, clips[c].bottom);
        overlayRect(k, red, 200 + 13 * c);
    }
    /* Noise seeds (the mode has no noise dither, so they change nothing). */
    static const uint32_t seeds[] = {0x00000000, 0x9e3779b9};
    for (unsigned i = 0; i < 2; i++) {
        snprintf(name, sizeof name, "overlay-seed%u", i);
        Case *k = overlay(name, seeds[i], (int)i, i ? 64 : 128);
        memory(k, i + 1);
        overlayRect(k, (int)i, 90);
    }
    /* Fractional T and other steps, which the game does not send: they measure the bilinear filter. */
    Case *k = overlay("overlay-st-frac", SEED + n++, 0, 128);
    memory(k, 1);
    rect(k, 0, 0, 4 * WIDTH, 4 * HEIGHT, 9 << 3 | 5, 7 << 5 | 19, 1 << 10 | 37, (1 << 10) - 21);
    k = overlay("overlay-step-odd", SEED + n++, 1, 64);
    memory(k, 3);
    rect(k, 0, 0, 4 * WIDTH, 4 * HEIGHT, 50 << 5, 3 << 5, 3 << 8, 5 << 8);
    /* Fractional edges, which the game does not send: the row is measured with whole-pixel edges only, so these stop
       as "sprite edge fraction". */
    k = overlay("overlay-frac-x", SEED + n++, 0, 128);
    rect(k, 5, 0, 4 * WIDTH, 4 * HEIGHT, 9 << 3, 32 << 5, 1 << 10, 1 << 10);
    k = overlay("overlay-frac-y", SEED + n++, 1, 64);
    rect(k, 0, 2, 4 * WIDTH, 4 * HEIGHT, 9 << 3, 0, 1 << 9, 1 << 9);
    /* The pair over the HUD's tiles, the RGBA32 32 x 32 clamped tile of hudpt and an I8 64 x 64 clamped tile (masks
       6): the row is measured over the IA tile only, so these stop as "sprite tile format"; picture.c draws them on
       its HUD path. */
    k = overlay("overlay-hud-rgba32", SEED + n++, 0, 128);
    k->layout = HUDPT;
    overlayRect(k, 0, 0);
    k = overlay("overlay-hud-i8", SEED + n++, 0, 128);
    k->layout = I8W64O;
    overlayRect(k, 0, 0);
}

/* The rectangles of the split-screen HUD at which the picture tasks of the second multiplayer recording and
   of the scripted two-player race stop at "texture rectangle state". One cycle, bilinear, magic-square RGB
   dither, whole-pixel edges, the primitive depth source without a depth test. Each row has the same groups
   of cases: the game's forms, the dither phases, the registers, the memory coverage, the whole tile, S and
   T outside the tile, the scissor, fractional S, T and steps, and the fractional edges that stop. */
typedef struct {
    const char *name;
    uint32_t modeHigh, modeLow, combineHigh, combineLow;
    unsigned layout;
    unsigned x0, y0, w, h;               /* the game's rectangle in pixels, at its dither phase */
    unsigned forms;
    struct { uint8_t s, t; } start[4];   /* the game's S and T in texels, plus the layout's origin */
    unsigned origin, texels;             /* the first texel of the layout's tile, and its width and height */
    uint32_t environment, primitive;     /* the game's most frequent values */
} HudRow;

static const HudRow hudRows[] = {
    /* The money signs of the Heist: 7 x 7 pixels (the recording, 5,927 tasks from 22,143 to 28,075). */
    {"hudmoney", MAGIC_NONE, ALPHA_BLEND, TEXEL_ENV_ALPHA_TEXEL, HUDPT, 2, 2, 7, 7, 1, {{14, 16}}, 0, 32,
     0x40404040, 255},
    /* An icon of the icon sheet: 12 x 11 pixels (the recording, 3,208 tasks from 15,035 to 27,888). */
    {"hudmarker", 0x00ac3f, ALPHA_BLEND, TEXEL_ENV_ALPHA_TEXEL, HUDCI4, 2, 3, 12, 11, 2, {{58, 34}, {58, 46}}, 8, 64,
     0xffffffff, 255},
    /* The small digit of the race HUD: 5 x 7 pixels (the recording, 2,651 tasks from 41,238 to 44,175; the race, 1,206 tasks). */
    {"huddigit", MAGIC_NONE, ALPHA_BLEND, DECAL, HUDPT, 3, 3, 5, 7, 4, {{21, 0}, {15, 0}, {8, 0}, {1, 0}}, 0, 32,
     0xffffff80, 0},
    /* The buttons of the race results: 32 x 32 pixels, in halves here (the recording, 114 tasks; the race, 1,193 tasks). */
    {"hudbutton", MAGIC_PATTERN, ALPHA_BLEND, TEXEL_ENV, HUDPT, 3, 0, 32, 16, 2, {{0, 0}, {0, 16}}, 0, 32,
     0xffffffff, 0xffffffff},
    /* The skull of a finished racer: 4 x 4 to 32 x 32 pixels, the whole tile (the recording, 113 tasks; the race, 57 tasks). */
    {"hudskull", MAGIC_NONE, PASS_IN, DECAL, SKULL, 2, 2, 30, 14, 2, {{0, 0}, {0, 16}}, 0, 32, 0x00ff00ff, 255},
};

static Case *hudCase(const HudRow *r, unsigned *n, const char *group, unsigned index) {
    char name[48];
    snprintf(name, sizeof name, "%s-%s%u", r->name, group, index);
    Case *k = add(name, r->modeHigh, r->modeLow, r->combineHigh, r->combineLow, r->layout);
    k->primitive = r->primitive;
    k->environment = r->environment;
    k->seed = 0xc700 + (*n)++;
    memory(k, *n % 5);
    return k;
}

/* A rectangle of w x h pixels from (x, y), S and T in texels, steps of 1.0. */
static void hudRect(Case *k, unsigned x, unsigned y, unsigned w, unsigned h, int s, int t) {
    rect(k, 4 * x, 4 * y, 4 * (x + w), 4 * (y + h), (uint32_t)(32 * s), (uint32_t)(32 * t), 0x0400, 0x0400);
}

static void hudRowCases(void) {
    static const uint8_t alphas[] = {0, 1, 3, 8, 20, 32, 64, 77, 92, 128, 140, 164, 200, 224, 254, 255};
    static const uint32_t colours[] = {0xffff00ff, 0x00ff00ff, 0xff0000ff, 0x40404040, 0x3f7f1fff, 0x01020380, 0};
    unsigned n = 0;
    for (const HudRow *r = hudRows; r < hudRows + sizeof hudRows / sizeof hudRows[0]; r++) {
        const unsigned s0 = r->start[0].s, t0 = r->start[0].t, x0 = r->x0;
        const unsigned w = r->w < 24 ? r->w : 24, h = r->h < 11 ? r->h : 11; /* a part that fits at each phase */
        for (unsigned i = 0; i < 5 * r->forms; i++) {
            Case *k = hudCase(r, &n, "game", i);
            memory(k, i % 5);
            hudRect(k, x0, r->y0, r->w, r->h, r->start[i / 5].s, r->start[i / 5].t);
        }
        for (unsigned p = 0; p < 16; p++) hudRect(hudCase(r, &n, "phase", p), 4 + (p & 3), 1 + (p >> 2), w, h, s0, t0);
        /* The alpha and the colour of the environment, then the same values in the primitive, which no row reads. */
        for (unsigned i = 0; i < 2 * sizeof alphas; i++) {
            Case *k = hudCase(r, &n, "alpha", i);
            k->environment = (i & 16 ? 0x80c0ff00 : 0xffffff00) | alphas[i & 15];
            hudRect(k, x0, r->y0, w, h, s0, t0);
        }
        for (unsigned i = 0; i < 14; i++) {
            Case *k = hudCase(r, &n, "colour", i);
            *(i < 7 ? &k->environment : &k->primitive) = colours[i % 7];
            hudRect(k, x0, r->y0, w, h, s0, t0);
        }
        for (unsigned i = 0; i < 8; i++) {
            Case *k = hudCase(r, &n, "cvg", i);
            k->color = (uint16_t)(0x5a52 | (i >> 2));
            k->coverage = (uint8_t)(i & 3);
            hudRect(k, x0, r->y0, w, h, s0, t0);
        }
        /* The whole tile in parts of 32 x 16 texels. */
        for (unsigned i = 0; i < r->texels * r->texels / 512; i++) {
            const unsigned across = r->texels / 32;
            hudRect(hudCase(r, &n, "whole", i), 0, 0, WIDTH, HEIGHT, (int)(r->origin + 32 * (i % across)),
                    (int)(r->origin + 16 * (i / across)));
        }
        /* From 4 texels before the tile and to 4 past its end: the clamp. */
        hudRect(hudCase(r, &n, "before", 0), 1, 0, 16, 15, (int)r->origin - 4, (int)r->origin - 4);
        const int last = (int)(r->origin + r->texels) - 12;
        hudRect(hudCase(r, &n, "past", 0), 1, 0, 16, 15, last, last);
        /* The scissor on each side, and a memory depth of 0 (no depth test). */
        for (unsigned i = 0; i < 4; i++) {
            Case *k = hudCase(r, &n, "clip", i);
            scissor(k, i == 0 ? 5 : 0, i == 1 ? 4 : 0, i == 2 ? 6 : WIDTH, i == 3 ? 7 : HEIGHT);
            hudRect(k, x0, r->y0, w, h, s0, t0);
        }
        Case *k = hudCase(r, &n, "depth", 0);
        k->depth = 0;
        hudRect(k, x0, r->y0, w, h, s0, t0);
        /* S, T and steps between texels: the filter. The game's own steps of the skull are in skullCases. */
        static const struct { uint8_t s, t; uint16_t ds, dt; } samples[] = {
            {16, 16, 0x0400, 0x0400}, {7, 19, 0x03f0, 0x0410}, {0, 0, 0x0200, 0x0200}, {5, 0, 0x0333, 0x04cd},
            {0, 9, 0x0800, 0x0800}, {31, 1, 0xfc00, 0x0400},
        };
        for (unsigned i = 0; i < 6; i++)
            rect(hudCase(r, &n, "sample", i), 4 * x0, 0, 4 * (x0 + 16), 4 * 15, 32 * s0 + samples[i].s,
                 32 * t0 + samples[i].t, samples[i].ds, samples[i].dt);
        /* The game sends whole-pixel edges only, so these stop as "sprite edge fraction". */
        rect(hudCase(r, &n, "frac", 0), 9, 8, 9 + 4 * w, 8 + 4 * h, 32 * s0, 32 * t0, 0x0400, 0x0400);
        rect(hudCase(r, &n, "frac", 1), 8, 9, 8 + 4 * w, 9 + 4 * h, 32 * s0, 32 * t0, 0x0400, 0x0400);
    }
}

/* The skull at each of the game's sizes: 4 to 32 pixels in steps of 2, S and T 0, steps of 32 / size texels (s5.10,
   rounded down). A size over 16 comes in two halves: the second starts at the texel row of pixel 16. */
static void skullCases(void) {
    const HudRow *r = &hudRows[4];
    unsigned n = 512;
    for (unsigned size = 4; size <= 32; size += 2)
        for (unsigned part = 0; part < (size > HEIGHT ? 2u : 1u); part++) {
            unsigned step = 32768 / size, rows = size > HEIGHT ? (part ? size - HEIGHT : HEIGHT) : size;
            Case *k = hudCase(r, &n, part ? "low" : "size", size);
            unsigned x = size < 30 ? size / 2 % 4 : 0, y = rows < 13 ? size / 2 % 4 : 0;
            rect(k, 4 * x, 4 * y, 4 * (x + size), 4 * (y + rows), 0, part * (step >> 1), step, step);
        }
}

/* The red bar of the tank war (the second multiplayer recording, 499 tasks from 14,118 to 14,616 stop at "fill state"):
   a fill rectangle of PRIMITIVE in one cycle, the blender passes IN with clamp coverage, magic-square RGB dither and no
   alpha dither, no depth. The game draws red bars of 1 to 28 x 4 pixels with whole-pixel edges from dither row 3. */
static Case *hudBar(unsigned *n, const char *group, unsigned index, uint32_t primitive) {
    char name[48];
    snprintf(name, sizeof name, "hudbar-%s%u", group, index);
    Case *k = add(name, MAGIC_NONE, PASS_IN, PRIMITIVE, STRIP257);
    k->primitive = primitive;
    k->environment = 0;
    k->seed = 0xc700 + (*n)++;
    memory(k, *n % 5);
    return k;
}

static void hudBarCases(void) {
    static const uint32_t colours[] = {0xff000000, 0xff000080, 0xffffffff, 0x000000ff, 0x13579bff, 0x8040c0ff,
                                       0x0502f9ff, 0x3e7dbbff, 0xf7f8f9ff, 0x01020304};
    const uint32_t red = 0xff0000ff;
    unsigned n = 1024;
    for (unsigned i = 0; i < 19; i++) {
        unsigned x = i % 4, y = 3 + 4 * (i & 1);
        fillRect(hudBar(&n, "width", 9 + i, red), 4 * x, 4 * y, 4 * (x + 9 + i), 4 * (y + 4));
    }
    for (unsigned i = 0; i < 5; i++) {
        Case *k = hudBar(&n, "memory", i, red);
        memory(k, i);
        fillRect(k, 4 * 2, 4 * 3, 4 * 20, 4 * 7);
    }
    /* Colours over all 16 dither phases. The blender does not read the alpha. */
    for (unsigned i = 0; i < 10; i++)
        fillRect(hudBar(&n, "colour", i, colours[i]), 4 * (i % 4), 4 * (i % 3), 4 * (i % 4 + 9), 4 * (i % 3 + 7));
    for (unsigned i = 0; i < 8; i++) {
        Case *k = hudBar(&n, "cvg", i, 0x9a5b3cff);
        k->color = (uint16_t)(0x5a52 | (i >> 2));
        k->coverage = (uint8_t)(i & 3);
        fillRect(k, 4 * (3 + i), 4 * 5, 4 * (7 + i), 4 * 9);
    }
    for (unsigned i = 0; i < 4; i++) {
        Case *k = hudBar(&n, "clip", i, red);
        scissor(k, i == 0 ? 5 : 0, i == 1 ? 4 : 0, i == 2 ? 6 : WIDTH, i == 3 ? 7 : HEIGHT);
        fillRect(k, 4 * 2, 4 * 3, 4 * 20, 4 * 9);
    }
    Case *k = hudBar(&n, "depth", 0, red);
    k->depth = 0;
    fillRect(k, 4 * 2, 4 * 3, 4 * 20, 4 * 7);
    fillRect(hudBar(&n, "frac", 0, red), 9, 12, 40, 28); /* stops as "sprite edge fraction" */
    /* The game's other widths, after the cases above so that those keep their seeds and memories. */
    for (unsigned width = 1; width <= 28; width++)
        if (width < 9 || width > 27) {
            unsigned x = width % 4, y = 3 + 4 * (width & 1);
            fillRect(hudBar(&n, "width", width, red), 4 * x, 4 * y, 4 * (x + width), 4 * (y + 4));
        }
}

static void build(void) {
    shadowCases();
    windySpriteCases();
    sparkCases();
    controlCases();
    sameOthermodeCases();
    textCases();
    blurCases();
    flareCases();
    blurOriginCases();
    depthSpriteCases();
    drawImageCases();
    flareTlutCases();
    decalSpriteCases();
    bubbleCases();
    saveTextCases();
    alphaTexelCases();
    envSpriteCases();
    textFractionCases();
    lerpRgba32Cases();
    saveAlphaTexelCases();
    textureEdgeCases();
    saveTexelCases();
    savePixelDepthCases();
    saveTexelFormCases();
    fullTexelCases();
    fullEnvironmentCases();
    envTexelCases();
    rippleCases();
    envAlphaCases();
    coverageSelectCases();
    rangeCases();
    aaLerp12Cases();
    stripCases();
    stripEndCases();
    noiseCombinerCases();
    twoCycleCombinedCases();
    envI8Cases();
    barnEnvCases();
    hoverBayerCases();
    hoverMagicCases();
    hoverSpotCases();
    hoverSaveCases();
    hoverBarCases();
    envSaveI8Cases();
    starFillCases();
    white1dCases();
    scissorCutCases();
    envLineCases();
    arenatexCases();
    flashFillCases();
    hudciCases();
    strip233Cases();
    strip233r2Cases();
    hudptCases();
    hudtexCases();
    overlayCases();
    hudRowCases();
    skullCases();
    hudBarCases();
}

/* The generated texels: a linear congruential sequence, as layout_texels of raster_table.py. */
static const uint8_t *texels(void) {
    static uint8_t data[TEXEL_BYTES];
    uint32_t x = 1;
    for (unsigned i = 0; i < TEXEL_BYTES; i++) {
        x = x * 1103515245u + 12345u;
        data[i] = (uint8_t)(x >> 16);
    }
    return data;
}

static unsigned rdp(const Case *k, uint32_t *w) {
    unsigned n = 0;
    w[n++] = 0xef000000 | k->modeHigh;
    w[n++] = k->modeLow;
    w[n++] = 0xfc000000 | k->combineHigh;
    w[n++] = k->combineLow;
    w[n++] = 0xfa000000;
    w[n++] = k->primitive;
    w[n++] = 0xfb000000;
    w[n++] = k->environment;
    w[n++] = 0xee000000;
    w[n++] = k->primitiveDepth;
    for (unsigned i = 0; i < (isFill(k) ? 2u : 4u); i++) w[n++] = k->rect[i];
    if (k->second[1]) {
        w[n++] = 0xe7000000;
        w[n++] = 0;
        w[n++] = 0xfb000000;
        for (unsigned i = 0; i < 5; i++) w[n++] = k->second[i];
    }
    return n;
}

static const char *loadTexture(const Case *k, PortTexture *texture) {
    memset(texture, 0, sizeof *texture);
    const uint32_t *words = layouts[k->layout].words;
    for (unsigned i = 0; i < layoutWords(k->layout); i += 2) {
        uint32_t w0 = words[i], w1 = words[i + 1];
        const char *error = NULL;
        switch (w0 >> 24) {
        case 0xfd: port_textureImage(texture, w0, w1); break;
        case 0xf5: port_textureTile(texture, w0, w1); break;
        case 0xf2: port_textureSize(texture, w0, w1); break;
        case 0xf0: case 0xf3: case 0xf4: error = port_textureLoad(texture, w0, w1, texels(), TEXEL_BYTES, PORT_TEXTURE_RAW); break;
        default: error = "layout command";
        }
        if (error) return error;
    }
    return NULL;
}

static uint64_t fnv(uint64_t h, uint32_t value, unsigned bytes) {
    for (unsigned i = 0; i < bytes; i++) {
        h ^= (value >> (8 * (bytes - 1 - i))) & 255;
        h *= 0x100000001b3u;
    }
    return h;
}

static uint16_t color[PIXELS], depth[PIXELS];
static uint8_t coverage[PIXELS], delta[PIXELS];
static uint8_t marks[PIXELS], *drawNeed; /* PortRaster.need: marks or NULL */
static const int *drawBox, *drawRows; /* PortRaster.box and rows */
static uint16_t drawOther; /* changes the color of the memory */
static uint32_t noiseLeft; /* the noise word after the case */

/* The hash covers the colour and depth words, both hidden bit planes and
   the noise state, as raster_table.py computes it on the reference. */
static const char *draw(const Case *k, uint64_t *hash, unsigned *changed) {
    for (unsigned i = 0; i < PIXELS; i++) {
        color[i] = k->color ^ drawOther;
        depth[i] = k->depth;
        coverage[i] = k->coverage;
        delta[i] = k->delta;
    }
    PortRasterNoise noise = {.seed = k->seed, .initialized = 1};
    PortRaster r = {
        .color = color, .depth = depth, .coverage = coverage, .depthDelta = delta, .noise = &noise,
        .stride = WIDTH, .capacity = PIXELS, .left = k->left, .top = k->top, .right = k->right, .bottom = k->bottom,
        .modeHigh = k->modeHigh, .modeLow = k->modeLow, .combineHigh = k->combineHigh,
        .combineLow = k->combineLow, .primitive = k->primitive, .environment = k->environment, .need = drawNeed, .box = drawBox,
        .rows = drawRows,
    };
    static PortTexture texture;
    const char *error = loadTexture(k, &texture);
    /* picture.c keeps the primitive depth as ((w1 >> 16) & 0x7fff) << 3. */
    unsigned z = ((k->primitiveDepth >> 16) & 0x7fff) << 3;
    if (!error && isFill(k)) error = port_spriteFillRectangle(&r, &texture, z, k->rect[0], k->rect[1]);
    else if (!error) error = port_spriteRectangle(&r, &texture, z, k->rect[0], k->rect[1], k->rect[2], k->rect[3]);
    if (!error && k->second[1]) {
        r.environment = k->second[0];
        error = port_spriteRectangle(&r, &texture, z, k->second[1], k->second[2], k->second[3], k->second[4]);
    }
    uint64_t h = 0xcbf29ce484222325u;
    *changed = 0;
    for (unsigned i = 0; i < PIXELS; i++) h = fnv(h, color[i], 2);
    for (unsigned i = 0; i < PIXELS; i++) h = fnv(h, depth[i], 2);
    for (unsigned i = 0; i < PIXELS; i++) h = fnv(h, coverage[i] & 3, 1);
    for (unsigned i = 0; i < PIXELS; i++) h = fnv(h, delta[i] & 3, 1);
    h = fnv(h, noise.seed, 4);
    for (unsigned i = 0; i < PIXELS; i++)
        *changed += color[i] != k->color || depth[i] != k->depth || (coverage[i] & 3) != k->coverage ||
                    (delta[i] & 3) != k->delta;
    *hash = h;
    noiseLeft = noise.seed;
    return error;
}

static uint64_t describe(const Case *k, char *line, size_t size) {
    uint32_t w[MAX_WORDS];
    unsigned n = rdp(k, w);
    int at = snprintf(line, size, "%s seed=%08x color=%04x coverage=%u depth=%04x delta=%u texels=0000,0000,0000,0000 rdp=",
                      k->name, k->seed, k->color, k->coverage, k->depth, k->delta);
    for (unsigned i = 0; i < n && at > 0 && (size_t)at < size; i++)
        at += snprintf(line + at, size - (size_t)at, "%s%08x", i ? "," : "", w[i]);
    for (unsigned i = 0; i < layoutWords(k->layout) && at > 0 && (size_t)at < size; i++)
        at += snprintf(line + at, size - (size_t)at, "%s%08x", i ? "," : " tmem=", layouts[k->layout].words[i]);
    if (hasScissor(k) && at > 0 && (size_t)at < size)
        at += snprintf(line + at, size - (size_t)at, " scissor=%u,%u,%u,%u", k->left, k->top, k->right, k->bottom);
    uint64_t h = 0xcbf29ce484222325u;
    for (const char *p = line; *p; p++) h = fnv(h, (unsigned char)*p, 1);
    return h;
}

/* Near misses of the measured second cycle (102caf 0c1841cc / 111403 ff0fffff, COMBINED * PRIMITIVE, the cases
   twocomb-*): the same words with the second cycle reading TEXEL0, TEXEL1, their alphas or NOISE stop. */
static int checkSecondCycleReads(void) {
    static const struct { uint32_t high, low; int readable; const char *name; } words[] = {
        {0x111403, 0xff0fffff, 1, "the measured second cycle"},
        {0x111443, 0xff0fffff, 0, "RGB A TEXEL1"},
        {0x111423, 0xff0fffff, 0, "RGB A TEXEL0"},
        {0x1114e3, 0xff0fffff, 0, "RGB A NOISE"},
        {0x111402, 0xff0fffff, 0, "RGB C TEXEL1"},
        {0x111409, 0xff0fffff, 0, "RGB C TEXEL1 alpha"},
        {0x111408, 0xff0fffff, 0, "RGB C TEXEL0 alpha"},
        {0x111403, 0xff4fffff, 0, "alpha A TEXEL1"},
        {0x111403, 0xff2fffff, 0, "alpha A TEXEL0"},
        {0x111403, 0xff0bffff, 0, "alpha C TEXEL1"},
    };
    for (unsigned i = 0; i < sizeof words / sizeof words[0]; i++) {
        PortRaster r = {.modeHigh = 0x102caf, .modeLow = 0x0c1841cc, .combineHigh = words[i].high,
                        .combineLow = words[i].low};
        if (port_spriteCombinerReadable(&r) != words[i].readable) {
            fprintf(stderr, "FAIL: second cycle, %s: readable %d, expected %d\n", words[i].name,
                    port_spriteCombinerReadable(&r), words[i].readable);
            return 1;
        }
    }
    return 0;
}

/* Near misses of G_CCMUX_1 (1.0), measured only in the RGB A slot of one cycle (002c3f 00504244 / 62fec5 fffffbfd,
   (1 - 0) * ENVIRONMENT + 0, the cases hoverspot-*) and in the RGB D slot of one cycle (002caf 00504840 / ff9bff
   ff377fbf, (0 - 0) * 0 + 1, the cases white1d-*). D = 1 beside a product that is not zero by its selectors ((1 - 0)
   * ENVIRONMENT + 1 in the hoverspot pair), selector 6 in the alpha slots and in the RGB B slot (CENTER there), each
   set in both cycles' fields, stop; so do A = 1 and D = 1 in the second cycle of the twocomb-* mode (102caf 0c1841cc)
   after its measured first cycle TEXEL0 * TEXEL1, and A = 1 and D = 1 in the first cycle of two cycles before
   (COMBINED - 0) * PRIMITIVE + 0. Each of these four words stops at its own rule: the second-cycle words at
   operand(), the first-cycle words at readable() of picture_sprite.c. */
static int checkOneReads(void) {
    static const struct { uint32_t modeHigh, modeLow, high, low; int readable; const char *name; } words[] = {
        {MAGIC_NONE, ALPHA_BLEND, 0x62fec5, 0xfffffbfd, 1, "the measured RGB A 1"},
        {0x002caf, 0x00504840, 0xff9bff, 0xff377fbf, 1, "the measured RGB D 1"},
        {MAGIC_NONE, ALPHA_BLEND, 0x62fec5, 0xffff7bbd, 0, "RGB D 1 beside (1 - 0) * ENVIRONMENT"},
        {MAGIC_NONE, ALPHA_BLEND, 0x62fec5, 0x66fffbfd, 0, "RGB B CENTER"},
        {MAGIC_NONE, ALPHA_BLEND, 0x62eec5, 0xffdffbfd, 0, "alpha A 1"},
        {MAGIC_NONE, ALPHA_BLEND, 0x62fec5, 0xffffebf5, 0, "alpha B 1"},
        {MAGIC_NONE, ALPHA_BLEND, 0x62fec5, 0xfffffdfe, 0, "alpha D 1"},
        {0x102caf, 0x0c1841cc, 0x1114c3, 0xff0fffff, 0, "second cycle RGB A 1"},
        {0x102caf, 0x0c1841cc, 0x1115ff, 0xff0fffbf, 0, "second cycle RGB D 1"},
        {0x102caf, 0x0c1841cc, 0xff9403, 0xff0f7fff, 0, "first cycle RGB D 1 in two cycles"},
        {0x102caf, 0x0c1841cc, 0x629403, 0xff0fffff, 0, "first cycle RGB A 1 in two cycles"},
    };
    for (unsigned i = 0; i < sizeof words / sizeof words[0]; i++) {
        PortRaster r = {.modeHigh = words[i].modeHigh, .modeLow = words[i].modeLow, .combineHigh = words[i].high,
                        .combineLow = words[i].low};
        if (port_spriteCombinerReadable(&r) != words[i].readable) {
            fprintf(stderr, "FAIL: selector 1.0, %s: readable %d, expected %d\n", words[i].name,
                    port_spriteCombinerReadable(&r), words[i].readable);
            return 1;
        }
    }
    return 0;
}

/* The fill rectangle pairs (port_spriteFillAccepts) are measured in one cycle with a combiner that reads no texel
   (the cases starfill-* and flashfill-*). Each listed pair must have that form, by the triangle decoder of raster_mode.c, and an
   empty fill rectangle in it must pass the fill stops of picture_sprite.c. */
static int checkFillPairs(void) {
    PortRaster r;
    unsigned i = 0;
    for (; memset(&r, 0, sizeof r), port_spriteFillPair(i, &r); i++) {
        unsigned cycleType = (r.modeHigh >> 20) & 3;
        int texels = port_rasterReadsTexels(r.modeHigh, r.combineHigh, r.combineLow, 0);
        static PortTexture texture;
        /* x0 1 past x1 0: an empty rectangle, which returns after the fill stops and draws nothing. */
        const char *error = port_spriteFillRectangle(&r, &texture, 0, 0x00000000, 0x00004000);
        if (cycleType != 0 || texels || error) {
            fprintf(stderr, "FAIL: fill pair %06x %08x / %06x %08x: cycle type %u, reads texels %d, empty rectangle %s\n",
                    r.modeHigh, r.modeLow, r.combineHigh, r.combineLow, cycleType, texels, error ? error : "draws");
            return 1;
        }
    }
    if (!i) {
        fprintf(stderr, "FAIL: no fill pair is listed\n");
        return 1;
    }
    return 0;
}

/* The rows of picture_sprite.c measured over one tile format: picture.c sends a texture rectangle of a listed pair to
   the sprite path only if port_spriteTileAccepts takes its tile, so the HUD's rectangles in the overlay's pair stay on
   its HUD path. A listed overlay-* case is taken exactly when its tile is the overlay's IA tile, and every other case
   of a listed pair is taken as before (no other row has a tile format). */
static int checkTileRows(void) {
    static PortTexture texture;
    for (unsigned i = 0; i < caseCount; i++) {
        const Case *k = &cases[i];
        if (isFill(k) || loadTexture(k, &texture)) continue;
        PortRaster r = {.modeHigh = k->modeHigh, .modeLow = k->modeLow, .combineHigh = k->combineHigh,
                        .combineLow = k->combineLow};
        int listed = port_spriteAccepts(&r) != 0;
        int taken = port_spriteTileAccepts(&r, &texture, (k->rect[1] >> 24) & 7);
        int expected = listed && (strncmp(k->name, "overlay-", 8) || k->layout == OVERLAY);
        if (taken != expected) {
            fprintf(stderr, "FAIL: tile rows, %s: taken %d, expected %d\n", k->name, taken, expected);
            return 1;
        }
    }
    return 0;
}

/* The marks of a case (PortRaster.need) and its box. A pixel without DRAWN keeps its color in full, and a COVERED one
   gets the same color over any other. A draw in a box makes the box of the full draw, and leaves the same noise word.
   With rows, it also makes these rows in their whole width.
   Returns whether one of these is wrong. */
static int checkMarks(const Case *k, const uint8_t *marked, const uint16_t *full, const uint16_t *fullZ,
                      const uint8_t *fullHidden, const uint8_t *fullDz, uint32_t noise) {
    static const int box[4] = {9, 3, 21, 11}, rows[4][2] = {{0, 0}, {6, 8}, {0, 5}, {9, 14}};
    uint64_t hash;
    unsigned changed, bad = 0;
    const char *error = NULL;
    for (int i = 0; i < 4 && !error; i++) {
        drawBox = box;
        drawRows = i ? rows[i] : NULL;
        error = draw(k, &hash, &changed);
        drawBox = drawRows = NULL;
        bad += noise != noiseLeft;
        for (unsigned j = 0; j < PIXELS; j++) {
            int x = (int)(j % WIDTH), y = (int)(j / WIDTH);
            if ((x < box[0] || x >= box[2] || y < box[1] || y >= box[3]) && (y < rows[i][0] || y >= rows[i][1])) continue;
            bad += color[j] != full[j] || depth[j] != fullZ[j] || ((coverage[j] ^ fullHidden[j]) & 3) || ((delta[j] ^ fullDz[j]) & 3);
        }
    }
    if (error || bad) return fprintf(stderr, "%s: the draw in a box differs\n", k->name), 1;
    static const uint16_t others[] = {0xfffe, 0x5294, 0xa52a};
    for (unsigned i = 0; i < 3; i++) {
        drawOther = others[i];
        error = draw(k, &hash, &changed);
        drawOther = 0;
        for (unsigned j = 0; j < PIXELS; j++) {
            bad += (marked[j] & PORT_NEED_COVERED) && ((color[j] ^ full[j]) & 0xfffe);
            bad += !(marked[j] & PORT_NEED_DRAWN) && ((color[j] ^ k->color ^ others[i]) & 0xfffe);
        }
        if (error || bad) return fprintf(stderr, "%s: the marks differ\n", k->name), 1;
    }
    return 0;
}

/* As checkNeed of test_raster_table.c, for the rectangles. */
static unsigned checkNeed(void) {
    static uint16_t fullColor[PIXELS], fullDepth[PIXELS];
    static uint8_t fullCoverage[PIXELS], fullDelta[PIXELS];
    unsigned failed = 0, skipped = 0, stops = 0;
    for (unsigned i = 0; i < 4 * caseCount; i++) {
        /* Each case also over other coverage and at the depth of the rectangle, where only a partly covered pixel of
           an opaque mode passes. */
        Case other = cases[i / 4], *k = &other;
        if (i & 1) other.color ^= 1, other.coverage ^= 2;
        if (i & 2) other.depth = (uint16_t)(port_rasterCompressZ(((k->primitiveDepth >> 16) & 0x7fff) << 3) | 2);
        uint64_t hash;
        unsigned changed;
        const char *fullError = draw(k, &hash, &changed);
        uint32_t noise = noiseLeft;
        memcpy(fullColor, color, sizeof color);
        memcpy(fullDepth, depth, sizeof depth);
        memcpy(fullCoverage, coverage, sizeof coverage);
        memcpy(fullDelta, delta, sizeof delta);
        memset(marks, 0, sizeof marks);
        drawNeed = marks;
        const char *error = draw(k, &hash, &changed);
        drawNeed = NULL;
        if (fullError) {
            stops += !error;
            continue;
        }
        unsigned kept = 0, painted = 0, same = !error && noise == noiseLeft;
        for (unsigned j = 0; j < PIXELS; j++) {
            same &= depth[j] == fullDepth[j] && (coverage[j] & 3) == (fullCoverage[j] & 3) &&
                    (delta[j] & 3) == (fullDelta[j] & 3) && (color[j] & 1) == (fullColor[j] & 1);
            kept += (color[j] | 1) == (k->color | 1);
            painted += (fullColor[j] | 1) != (k->color | 1);
        }
        if (!same || (kept != PIXELS && memcmp(color, fullColor, sizeof color))) {
            fprintf(stderr, "%s, form %u: the draw without the color differs%s%s\n", k->name, i & 3, error ? ": " : "", error ? error : "");
            failed++;
        }
        skipped += kept == PIXELS && painted;
        failed += (unsigned)checkMarks(k, marks, fullColor, fullDepth, fullCoverage, fullDelta, noise);
    }
    printf("without the color: %u of %u draws differ; %u kept the color, %u stop only in full\n", failed,
           4 * caseCount, skipped, stops);
    return failed + stops + !skipped;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: test_rect_table --emit | --dump NAME | TABLE [--write]\n");
        return 2;
    }
    build();
    char line[2048];
    if (!strcmp(argv[1], "--emit")) {
        for (unsigned i = 0; i < caseCount; i++) {
            describe(&cases[i], line, sizeof line);
            puts(line);
        }
        return 0;
    }
    if (!strcmp(argv[1], "--dump") && argc == 3) {
        for (unsigned i = 0; i < caseCount; i++) {
            if (strcmp(cases[i].name, argv[2])) continue;
            uint64_t hash;
            unsigned changed;
            const char *error = draw(&cases[i], &hash, &changed);
            printf("%s %016llx %u %s\n", cases[i].name, (unsigned long long)hash, changed, error ? error : "-");
            for (unsigned y = 0; y < HEIGHT; y++) {
                for (unsigned x = 0; x < WIDTH; x++) {
                    unsigned j = y * WIDTH + x;
                    printf("%04x/%u%s", color[j], ((color[j] & 1) << 2) | (coverage[j] & 3), x + 1 < WIDTH ? " " : "\n");
                }
            }
            return 0;
        }
        fprintf(stderr, "no case %s\n", argv[2]);
        return 2;
    }
    int write = argc == 3 && !strcmp(argv[2], "--write");
    if (checkSecondCycleReads() || checkOneReads() || checkFillPairs() || checkTileRows()) return 1;
    FILE *file = fopen(argv[1], "r");
    if (!file) {
        perror(argv[1]);
        return 2;
    }
    unsigned index = 0, failed = 0, counts[3] = {0};
    char text[512];
    while (fgets(text, sizeof text, file)) {
        if (text[0] == '#' || text[0] == '\n') {
            if (write) fputs(text, stdout);
            continue;
        }
        char name[64], status[32] = "";
        unsigned long long input, reference;
        unsigned referenceChanged;
        int at = 0;
        int fields = sscanf(text, "%63s %llx %llx %u %31s%n", name, &input, &reference, &referenceChanged, status, &at);
        char *reason = fields == 5 && text[at] == '\t' ? text + at + 1 : NULL;
        if (reason) reason[strcspn(reason, "\r\n")] = 0;
        if (fields < 4 || index >= caseCount || strcmp(name, cases[index].name)) {
            fprintf(stderr, "%s: case %u is %s, expected %s: run raster_table.py --reference again\n",
                    argv[1], index, fields >= 1 ? name : "?", index < caseCount ? cases[index].name : "none");
            return 2;
        }
        const Case *k = &cases[index++];
        if (describe(k, line, sizeof line) != input) {
            fprintf(stderr, "%s: the inputs of case %s changed: run raster_table.py --reference again\n", argv[1], k->name);
            return 2;
        }
        uint64_t hash;
        unsigned changed;
        const char *error = draw(k, &hash, &changed);
        const char *have = error ? "pending" : hash == reference && changed == referenceChanged ? "exact" : "differs";
        const char *why = error ? error : "-";
        counts[have[0] == 'e' ? 0 : have[0] == 'p' ? 1 : 2]++;
        if (write) {
            printf("%s\t%016llx\t%016llx\t%u\t%s\t%s\n", k->name, input, reference, referenceChanged, have, why);
        } else if (strcmp(have, status) || !reason || strcmp(why, reason)) {
            fprintf(stderr, "%s: %s (%s), expected %s (%s) (native %016llx, %u changed; reference %016llx, %u changed)\n",
                    k->name, have, why, status, reason ? reason : "no reason", (unsigned long long)hash, changed,
                    reference, referenceChanged);
            failed++;
        }
    }
    fclose(file);
    if (index != caseCount) {
        fprintf(stderr, "%s has %u cases, the generator %u: run raster_table.py --reference again\n", argv[1], index, caseCount);
        return 2;
    }
    if (!write) printf("%u cases: %u exact, %u pending, %u differ; %u changed status\n",
                       caseCount, counts[0], counts[1], counts[2], failed);
    if (!write) failed += checkNeed();
    return failed ? 1 : 0;
}
