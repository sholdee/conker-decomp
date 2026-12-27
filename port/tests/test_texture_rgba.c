#include "../src/picture/picture_texture.h"
#include <stdio.h>
#include <string.h>

/* Colors returned by the reference RDP in one-cycle mode with no RGB dither.
   Nonzero fractional origins exercise both wrapping and the odd-row layout. */
static int checkIndexed(int fourBit, int detail) {
    PortTexture tex = {0};
    PortRGBATile view;
    const u8 packed[] = {0x31,0x20,0x74,0x56,0,0,0,0,0,0,0,0,0x26,0x14,0x50,0x73};
    const u8 indices[] = {3,1,2,0,7,4,5,6, 2,6,1,4,5,0,7,3};
    const u8 palette[512] = {0xf8,1,0x07,0xc1,0,0x3f,0x5a,0xd7,0x18,0x31,0xff,0xc1,0xff,0xc1,0xad,0xa5};
    const struct { s32 s,t; u16 pixel; } samples[] = {
        {0,0,0x5ad7}, {8,8,0x6411}, {24,24,0x7685}, {32,0,0x2d4b}, {72,16,0x44c9},
        {-8,-8,0x8411}, {0,32,0xad4b}, {128,32,0x52f3}, {255,57,0x18fb}, {512,64,0xffc1}
    };
    const u16 mirrored[] = {0x5ad7,0x4319,0x139d,0x2d4b,0x46c9,0x5ad7,0x296b,0x0421,0xef47,0x5ad7};
    port_textureImage(&tex,0xfd500000,0);
    port_textureTile(&tex,0xf5500000,0x07000000);
    if (port_textureLoad(&tex,0xf3000000,0x07007000,fourBit ? packed : indices,sizeof(indices),0)) return 1;
    port_textureTile(&tex,detail ? 0xf5600200 : fourBit ? 0xf5000200 : 0xf5480200,fourBit ? 0x144531 : 0x4431);
    port_textureSize(&tex,0xf2000000,0x1c004);
    port_textureImage(&tex,0xfd100000,0);
    port_textureTile(&tex,fourBit ? 0xf5600110 : 0xf5600100,0x06000000);
    if (port_textureLoad(&tex,0xf0000000,fourBit ? 0x0603c000 : 0x063fc000,palette,sizeof(palette),0)) return 1;
    if (port_textureRGBATile(&tex,0,2,&view)) return 1;
    for (unsigned i=0; i<sizeof(samples)/sizeof(samples[0]); i++) {
        u32 color=port_textureRGBASample(&view,0,samples[i].s,samples[i].t);
        u16 pixel=(u16)(((color>>16)&0xf800)|((color>>13)&0x07c0)|((color>>10)&0x3e)|1);
        u16 expected = fourBit ? mirrored[i] : samples[i].pixel;
        if (pixel!=expected) {
            fprintf(stderr,"CI sample %u is %04x expected %04x\n",i,pixel,expected);
            return 1;
        }
    }
    return 0;
}

/* The serial RDP rendered texture RGB and texture alpha into separate RGBA32
   images. The fractional coordinates cover both halves of a three-point cell. */
static int checkIntensity(void) {
    const u8 data[] = {0x31,0x70,0x84,0xff,0x16,0x00,0xe0,0x40,0x09,0x0f,0x42,0x22,0xf1,0x20,0x14,0x60,
                       0x55,0xaa,0x18,0xdf,0x0e,0xea,0xe9,0x7c,0x19,0x1b,0x26,0x5b,0xfa,0x35,0x08,0x60};
    const s32 coords[][2] = {{0,0},{32,0},{16,16},{112,20},{-8,-8},{265,50}};
    const u32 descriptors[] = {0xf5080200,0xf5680200,0xf5700400};
    const u16 expected[][6] = {{0x3131,0x7070,0xb1b1,0x3939,0x6565,0x4a4a},
                               {0x3311,0x7700,0xbb09,0x3939,0x6a0d,0x4e0c},
                               {0x3170,0x84ff,0x49f5,0x2f7c,0x218b,0x5f86}};
    PortTexture tex = {0};
    port_textureImage(&tex,0xfd100000,0);
    port_textureTile(&tex,0xf5100000,0x07000000);
    if (port_textureLoad(&tex,0xf3000000,0x0700f000,data,sizeof(data),0)) return 1;
    for (unsigned fmt=0; fmt<3; fmt++) {
        PortRGBATile view;
        port_textureTile(&tex,descriptors[fmt],0x4030);
        port_textureSize(&tex,0xf2000000,0x1c004);
        if (port_textureRGBATile(&tex,0,0,&view)) return 1;
        for (unsigned i=0; i<6; i++) {
            u16 ia=expected[fmt][i];
            u32 want=(ia>>8)*0x01010100u+(ia&255);
            u32 got=port_textureRGBASample(&view,0,coords[i][0],coords[i][1]);
            if (got!=want) {
                fprintf(stderr,"intensity material %u sample %u is %08x expected %08x\n",fmt,i,got,want);
                return 1;
            }
        }
    }
    return 0;
}

/* Real texture uploads can bind an RGBA16 load tile to IA or I source data.
   The render tile determines the eventual texel format and clamped span. */
static int checkNarrowTiles(void) {
    const u8 data[] = {0x31,0x70,0x84,0xff,0x16,0x00,0xe0,0x40,0x09,0x0f,0x42,0x22,0xf1,0x20,0x14,0x60,
                       0x55,0xaa,0x18,0xdf,0x0e,0xea,0xe9,0x7c,0x19,0x1b,0x26,0x5b,0xfa,0x35,0x08,0x60};
    const s32 coords[][2] = {{0,0},{32,0},{16,16},{112,20},{-8,-8},{265,50},{72,0},{96,25},{203,96}};
    const u16 expected[][9] = {{0x24ff,0x00ff,0x80ff,0x3720,0x92ff,0x3cff,0x52bf,0x0000,0x4800},
                               {0x3311,0x7700,0xbb09,0x3e44,0x3311,0x1144,0x8844,0x2b44,0x1144},
                               {0x3333,0x1111,0x8888,0x3535,0x9999,0x4949,0x5959,0x0000,0x4343}};
    const u32 image[]={0xfd700000,0xfd900000,0xfd900000};
    const u32 renderTile[]={0xf5600200,0xf5680200,0xf5000200};
    for (int format=0; format<3; format++) {
        int narrow=format==1;
        PortTexture tex={0};
        PortRGBATile view;
        port_textureImage(&tex,image[format],0);
        port_textureTile(&tex,0xf5100000,0x07000000);
        if (port_textureLoad(&tex,0xf3000000,0x0700f000,data,sizeof(data),0)) return 1;
        port_textureTile(&tex,renderTile[format],narrow ? 0x84230 : 0x4030);
        port_textureSize(&tex,0xf2000000,narrow ? 0x08004 : 0x1c004);
        if (port_textureRGBATile(&tex,0,0,&view)) return 1;
        for (unsigned i=0; i<9; i++) {
            u16 ia=expected[format][i];
            u32 want=(ia>>8)*0x01010100u+(ia&255);
            if (port_textureRGBASample(&view,0,coords[i][0],coords[i][1])!=want) return 1;
        }
    }
    return 0;
}

static int checkRGBA32Load(void) {
    const u32 gradient[] = {0x12345678, 0x40a0f010, 0xbade9315, 0xffc82b01};
    const u8 raw[] = {0x12,0x34,0x56,0x78, 0x40,0xa0,0xf0,0x10, 0xba,0xde,0x93,0x15, 0xff,0xc8,0x2b,0x01};
    for (unsigned host = 0; host < 2; host++) {
        PortTexture tex = {0};
        const u8 *source = host ? (const u8 *)gradient : raw;
        port_textureImage(&tex, 0xfd180000, 0);
        port_textureTile(&tex, 0xf5180000, 0x07000000);
        if (port_textureLoad(&tex, 0xf3000000, 0x07003000, source, sizeof(raw),
                             host ? PORT_TEXTURE_NATIVE32 : PORT_TEXTURE_RAW)) return 1;
        for (unsigned i = 0; i < 4; i++) {
            if (tex.memory[2*i] != raw[4*i] || tex.memory[2*i+1] != raw[4*i+1] ||
                tex.memory[2048+2*i] != raw[4*i+2] || tex.memory[2049+2*i] != raw[4*i+3]) return 1;
        }
    }
    return 0;
}

/* The same CPU words may supply both an indexed texture load and its TLUT. */
static int checkWordBackedLoads(void) {
    const u32 words[] = {0x01234567,0x89abcdef};
    const u8 expected[] = {1,0x23,0x45,0x67,0x89,0xab,0xcd,0xef};
    PortTexture tex = {0};
    port_textureImage(&tex,0xfd500000,0);
    port_textureTile(&tex,0xf5500000,0x07000000);
    if (port_textureLoad(&tex,0xf3000000,0x07003000,(const u8 *)words,sizeof(words),PORT_TEXTURE_NATIVE32)) return 1;
    port_textureImage(&tex,0xfd100000,0);
    port_textureTile(&tex,0xf5100100,0x06000000);
    if (port_textureLoad(&tex,0xf0000000,0x0600c000,(const u8 *)words,sizeof(words),PORT_TEXTURE_NATIVE32)) return 1;
    for (unsigned i=0; i<sizeof(expected); i++) {
        if (tex.memory[i]!=expected[i]) return 1;
        for (unsigned bank=0; bank<4; bank++) {
            if (tex.memory[2048+(i/2)*8+bank*2+(i&1)]!=expected[i]) return 1;
        }
    }
    return 0;
}

static int checkOddPaletteExtent(void) {
    const u8 raw[] = {0x01, 0x23, 0x45, 0x67, 0x89, 0xab};
    const u16 halfwords[] = {0x0123, 0x4567, 0x89ab};
    const u32 words[] = {0x01234567, 0x89abcdef};
    const struct {
        const u8 *source;
        unsigned extent;
        enum PortTextureByteXor layout;
    } cases[] = {
        {raw, sizeof(raw), PORT_TEXTURE_RAW},
        {(const u8 *)halfwords, sizeof(halfwords), PORT_TEXTURE_NATIVE16},
        {(const u8 *)words, sizeof(words), PORT_TEXTURE_NATIVE32},
    };
    for (unsigned i = 0; i < sizeof(cases)/sizeof(cases[0]); i++) {
        PortTexture tex = {0};
        port_textureImage(&tex, 0xfd100000, 0);
        port_textureTile(&tex, 0xf5100100, 0x06000000);
        if (!port_textureLoad(&tex, 0xf0000000, 0x06008000, cases[i].source,
                              cases[i].extent - 1, cases[i].layout)) {
            fprintf(stderr, "short palette source accepted for layout %u\n", (unsigned)cases[i].layout);
            return 1;
        }
        if (port_textureLoad(&tex, 0xf0000000, 0x06008000, cases[i].source,
                             cases[i].extent, cases[i].layout)) return 1;
        for (unsigned entry = 0; entry < sizeof(raw)/2; entry++) {
            for (unsigned bank = 0; bank < 4; bank++) {
                unsigned dest = 2048 + 8*entry + 2*bank;
                if (tex.memory[dest] != raw[2*entry] || tex.memory[dest+1] != raw[2*entry+1]) return 1;
            }
        }
    }
    return 0;
}

/* A tile with mask 0 and no clamp on both axes. Only one such layout is
   measured (the cases layout-* of raster_table.tsv): I8 at origin 0 with
   shift 0, no clamp and no mirror, on a triangle. It reads as a clamp to the
   tile's extent. Each other layout, and a texture rectangle with the measured
   layout, must stay the named stop "color tile layout". */
static int checkUnmaskedLayouts(void) {
    static u8 data[4096];
    static const struct { const char *name; u32 tile, address, size0, size1; int triangle; } layouts[] = {
        {"measured", 0xf5881000, 0, 0xf2000000, 0x000fc0fc, 1},
        {"rectangle", 0xf5881000, 0, 0xf2000000, 0x000fc0fc, 0},
        {"IA8", 0xf5681000, 0, 0xf2000000, 0x000fc0fc, 1},
        {"I4", 0xf5801000, 0, 0xf2000000, 0x000fc0fc, 1},
        {"RGBA16", 0xf5101000, 0, 0xf2000000, 0x000fc0fc, 1},
        {"shift S 1", 0xf5881000, 0x00001, 0xf2000000, 0x000fc0fc, 1},
        {"shift T 1", 0xf5881000, 0x00400, 0xf2000000, 0x000fc0fc, 1},
        {"origin S 4", 0xf5881000, 0, 0xf2010000, 0x0010c0fc, 1},
        {"origin T 4", 0xf5881000, 0, 0xf2000010, 0x000fc10c, 1},
        {"mirror", 0xf5881000, 0x40100, 0xf2000000, 0x000fc0fc, 1},
        {"mask S only", 0xf5881000, 0x00060, 0xf2000000, 0x000fc0fc, 1},
    };
    for (unsigned i = 0; i < sizeof data; i++) data[i] = (u8)(i * 7);
    for (unsigned i = 0; i < sizeof layouts / sizeof layouts[0]; i++) {
        PortTexture tex = {0};
        PortRGBATile v;
        port_textureImage(&tex, 0xfd900000, 0);
        port_textureTile(&tex, 0xf5900000, 0x07000000);
        if (port_textureLoad(&tex, 0xf3000000, 0x077ff100, data, sizeof data, 0)) return 1;
        port_textureTile(&tex, layouts[i].tile, layouts[i].address);
        port_textureSize(&tex, layouts[i].size0, layouts[i].size1);
        const char *error = layouts[i].triangle ? port_textureTriangleTile(&tex, 0, 0, &v) :
                                                  port_textureRGBATile(&tex, 0, 0, &v);
        if (i == 0 ? error || !v.clampS || !v.clampT || v.lastS != 63 || v.lastT != 63 :
                     !error || strcmp(error, "color tile layout")) {
            fprintf(stderr, "unmasked layout %s: %s\n", layouts[i].name, error ? error : "drawn");
            return 1;
        }
    }
    return 0;
}

/* On a point-sampled sprite rectangle (port_textureSpriteTile with point
   1), the measured unmasked layout is RGBA16 with shift 0, no clamp and no
   mirror, at whole-texel origins (the cases blur-* of rect_table.tsv). It
   reads as a clamp to the tile's extent. The same tile with the
   three-point filter, on a triangle or another rectangle, at a fractional
   origin or extent, and each other layout on a sprite, must stay the named
   stop "color tile layout". Kind 2 is a point-sampled sprite, 3 a sprite
   with the three-point filter. */
static int checkSpriteUnmaskedLayouts(void) {
    static u8 data[4096];
    static const struct { const char *name; u32 tile, address, size0, size1; int kind; } layouts[] = {
        {"measured", 0xf5101000, 0, 0xf2000000, 0x0007c07c, 2},
        {"origin T 4", 0xf5101000, 0, 0xf2000010, 0x0007c08c, 2},
        {"origin S 44 T 23", 0xf5101000, 0, 0xf20b005c, 0x0012c0d8, 2},
        {"three-point filter", 0xf5101000, 0, 0xf2000000, 0x0007c07c, 3},
        {"fractional origin T", 0xf5101000, 0, 0xf2000002, 0x0007c07e, 2},
        {"fractional origin S", 0xf5101000, 0, 0xf2001000, 0x0008007c, 2},
        {"fractional extent", 0xf5101000, 0, 0xf2000000, 0x0007d07c, 2},
        {"triangle", 0xf5101000, 0, 0xf2000000, 0x0007c07c, 1},
        {"rectangle", 0xf5101000, 0, 0xf2000000, 0x0007c07c, 0},
        {"I8", 0xf5881000, 0, 0xf2000000, 0x000fc0fc, 2},
        {"IA16", 0xf5701000, 0, 0xf2000000, 0x0007c07c, 2},
        {"shift S 1", 0xf5101000, 0x00001, 0xf2000000, 0x0007c07c, 2},
        {"mirror", 0xf5101000, 0x40100, 0xf2000000, 0x0007c07c, 2},
        {"mask T only", 0xf5101000, 0x14000, 0xf2000000, 0x0007c07c, 2},
    };
    for (unsigned i = 0; i < sizeof data; i++) data[i] = (u8)(i * 7);
    for (unsigned i = 0; i < sizeof layouts / sizeof layouts[0]; i++) {
        PortTexture tex = {0};
        PortRGBATile v;
        port_textureImage(&tex, 0xfd900000, 0);
        port_textureTile(&tex, 0xf5900000, 0x07000000);
        if (port_textureLoad(&tex, 0xf3000000, 0x077ff100, data, sizeof data, 0)) return 1;
        port_textureTile(&tex, layouts[i].tile, layouts[i].address);
        port_textureSize(&tex, layouts[i].size0, layouts[i].size1);
        const char *error = layouts[i].kind >= 2 ? port_textureSpriteTile(&tex, 0, 0, layouts[i].kind == 2, &v) :
                            layouts[i].kind == 1 ? port_textureTriangleTile(&tex, 0, 0, &v) :
                                                   port_textureRGBATile(&tex, 0, 0, &v);
        if (i < 3 ? error || !v.clampS || !v.clampT || v.lastS != 31 || v.lastT != 31 :
                     !error || strcmp(error, "color tile layout")) {
            fprintf(stderr, "sprite unmasked layout %s: %s\n", layouts[i].name, error ? error : "drawn");
            return 1;
        }
    }
    return 0;
}

/* A CI tile with the TLUT off reads as its index, on a triangle with
   palette 0 only (raster_table.tsv, layout-ci*). A texture rectangle and
   another palette stay the stop. LOADTILE copies rows of one tile line, with
   the 32-bit halves exchanged on odd rows, and stops on other forms. */
/* The index wrap of the glow tile of Cog Land task 11,564 (layout-cogglow-* of raster_table.tsv): an
   RGBA8 tile with the TLUT on, at base 0, line 48 bytes, palette 0, clamp and mask 6 on both axes and the
   extent 0.5 to 43.5 (44 rows), reads past 2,048 bytes on a triangle, wrapped to the start. Each other
   form stays "color tile bounds", also where only one field differs: CI8, another line, another row
   count, mask or origin. */
static int checkIndexWrap(void) {
    static u8 data[4096];
    static const struct { const char *name; u32 tile, address, size0, size1; int kind; } layouts[] = {
        {"measured", 0xf5080c00, 0x00098260, 0xf2002002, 0x000ae0ae, 1},
        {"rectangle", 0xf5080c00, 0x00098260, 0xf2002002, 0x000ae0ae, 0},
        {"base 8", 0xf5080c01, 0x00098260, 0xf2002002, 0x000ae0ae, 1},
        {"CI4", 0xf5000c00, 0x00098260, 0xf2002002, 0x000ae0ae, 1},
        {"past 4 KiB", 0xf5081800, 0x00098260, 0xf2002002, 0x000ae0ae, 1},
        {"CI8", 0xf5480c00, 0x00098260, 0xf2002002, 0x000ae0ae, 1},
        {"line 56", 0xf5080e00, 0x00098260, 0xf2002002, 0x000ae0ae, 1},
        {"45 rows", 0xf5080c00, 0x00098260, 0xf2002002, 0x000ae0b2, 1},
        {"origin 0", 0xf5080c00, 0x00098260, 0xf2000000, 0x000ac0ac, 1},
        {"mask 7", 0xf5080c00, 0x0009c270, 0xf2002002, 0x000ae0ae, 1},
    };
    for (unsigned i = 0; i < sizeof data; i++) data[i] = (u8)(i * 7);
    for (unsigned i = 0; i < sizeof layouts / sizeof layouts[0]; i++) {
        PortTexture tex = {0};
        PortRGBATile v;
        port_textureImage(&tex, 0xfd100000, 0);
        port_textureTile(&tex, 0xf5100000, 0x07000000);
        if (port_textureLoad(&tex, 0xf3000000, 0x077ff000, data, sizeof data, 0)) return 1;
        port_textureTile(&tex, layouts[i].tile, layouts[i].address);
        port_textureSize(&tex, layouts[i].size0, layouts[i].size1);
        const char *error = layouts[i].kind ? port_textureTriangleTile(&tex, 0, 2, &v) : port_textureRGBATile(&tex, 0, 2, &v);
        if (i == 0 ? error || !v.indexWrap || v.palette[0] != data[2048] :
                     !error || strcmp(error, "color tile bounds")) {
            fprintf(stderr, "index wrap %s: %s\n", layouts[i].name, error ? error : "drawn");
            return 1;
        }
    }
    return 0;
}

/* The index wrap of the glow tile of Windy task 9,581 (layout-windyglow-* of raster_table.tsv): CI8 with
   the TLUT on, at base 0, line 48 bytes, palette 0, mask 6 without clamp or mirror on both axes, the extent
   256.5 to 303.5 along S and 256.5 to 297.5 along T. Each near miss stays "color tile bounds": a
   rectangle, base 8, CI4, RGBA8, line 56, another extent along S or T, a clamp, a mirror, mask 7. */
static int checkWindyIndexWrap(void) {
    static u8 data[4096];
    static const struct { const char *name; u32 tile, address, size0, size1; int kind; } layouts[] = {
        {"measured", 0xf5480c00, 0x00018060, 0xf2402402, 0x004be4a6, 1},
        {"rectangle", 0xf5480c00, 0x00018060, 0xf2402402, 0x004be4a6, 0},
        {"base 8", 0xf5480c01, 0x00018060, 0xf2402402, 0x004be4a6, 1},
        {"CI4", 0xf5400c00, 0x00018060, 0xf2402402, 0x004be4a6, 1},
        {"RGBA8", 0xf5080c00, 0x00018060, 0xf2402402, 0x004be4a6, 1},
        {"line 56", 0xf5480e00, 0x00018060, 0xf2402402, 0x004be4a6, 1},
        {"S extent 304.5", 0xf5480c00, 0x00018060, 0xf2402402, 0x004c24a6, 1},
        {"T extent 298.5", 0xf5480c00, 0x00018060, 0xf2402402, 0x004be4aa, 1},
        {"clamp T", 0xf5480c00, 0x00098060, 0xf2402402, 0x004be4a6, 1},
        {"mirror S", 0xf5480c00, 0x00018160, 0xf2402402, 0x004be4a6, 1},
        {"mask 7", 0xf5480c00, 0x0001c070, 0xf2402402, 0x004be4a6, 1},
    };
    for (unsigned i = 0; i < sizeof data; i++) data[i] = (u8)(i * 7);
    for (unsigned i = 0; i < sizeof layouts / sizeof layouts[0]; i++) {
        PortTexture tex = {0};
        PortRGBATile v;
        port_textureImage(&tex, 0xfd100000, 0);
        port_textureTile(&tex, 0xf5100000, 0x07000000);
        if (port_textureLoad(&tex, 0xf3000000, 0x077ff000, data, sizeof data, 0)) return 1;
        port_textureTile(&tex, layouts[i].tile, layouts[i].address);
        port_textureSize(&tex, layouts[i].size0, layouts[i].size1);
        const char *error = layouts[i].kind ? port_textureTriangleTile(&tex, 0, 2, &v) : port_textureRGBATile(&tex, 0, 2, &v);
        if (i == 0 ? error || !v.indexWrap || v.palette[0] != data[2048] :
                     !error || strcmp(error, "color tile bounds")) {
            fprintf(stderr, "Windy index wrap %s: %s\n", layouts[i].name, error ? error : "drawn");
            return 1;
        }
    }
    return 0;
}

/* The index wrap of the glow tile of Cog Land to Bronto task 52,659 (layout-cogci8glow-* of raster_table.tsv):
   the Windy tile's words with the extent 256.0 to 299.0 on both axes. Each near miss stays "color tile
   bounds": a rectangle, base 8, CI4, RGBA8, line 56, the origin 256.5, the extent 300.0 along S or T, a
   clamp, a mirror, mask 7. */
static int checkCogCi8IndexWrap(void) {
    static u8 data[4096];
    static const struct { const char *name; u32 tile, address, size0, size1; int kind; } layouts[] = {
        {"measured", 0xf5480c00, 0x00018060, 0xf2400400, 0x004ac4ac, 1},
        {"rectangle", 0xf5480c00, 0x00018060, 0xf2400400, 0x004ac4ac, 0},
        {"base 8", 0xf5480c01, 0x00018060, 0xf2400400, 0x004ac4ac, 1},
        {"CI4", 0xf5400c00, 0x00018060, 0xf2400400, 0x004ac4ac, 1},
        {"RGBA8", 0xf5080c00, 0x00018060, 0xf2400400, 0x004ac4ac, 1},
        {"line 56", 0xf5480e00, 0x00018060, 0xf2400400, 0x004ac4ac, 1},
        {"origin 256.5", 0xf5480c00, 0x00018060, 0xf2402402, 0x004ac4ac, 1},
        {"S extent 300.0", 0xf5480c00, 0x00018060, 0xf2400400, 0x004b04ac, 1},
        {"T extent 300.0", 0xf5480c00, 0x00018060, 0xf2400400, 0x004ac4b0, 1},
        {"clamp S", 0xf5480c00, 0x00018260, 0xf2400400, 0x004ac4ac, 1},
        {"mirror T", 0xf5480c00, 0x00058060, 0xf2400400, 0x004ac4ac, 1},
        {"mask 7", 0xf5480c00, 0x0001c070, 0xf2400400, 0x004ac4ac, 1},
    };
    for (unsigned i = 0; i < sizeof data; i++) data[i] = (u8)(i * 7);
    for (unsigned i = 0; i < sizeof layouts / sizeof layouts[0]; i++) {
        PortTexture tex = {0};
        PortRGBATile v;
        port_textureImage(&tex, 0xfd100000, 0);
        port_textureTile(&tex, 0xf5100000, 0x07000000);
        if (port_textureLoad(&tex, 0xf3000000, 0x077ff000, data, sizeof data, 0)) return 1;
        port_textureTile(&tex, layouts[i].tile, layouts[i].address);
        port_textureSize(&tex, layouts[i].size0, layouts[i].size1);
        const char *error = layouts[i].kind ? port_textureTriangleTile(&tex, 0, 2, &v) : port_textureRGBATile(&tex, 0, 2, &v);
        if (i == 0 ? error || !v.indexWrap || v.palette[0] != data[2048] :
                     !error || strcmp(error, "color tile bounds")) {
            fprintf(stderr, "Cog CI8 index wrap %s: %s\n", layouts[i].name, error ? error : "drawn");
            return 1;
        }
    }
    return 0;
}

/* The glow tile of Windy to Barn Boys task 43,017 wraps; its near misses whose rows still pass the line stay
   "color tile bounds". */
static int checkGlow16IndexWrap(void) {
    static u8 data[4096];
    static const struct { const char *name; u32 tile, address, size0, size1; int kind; } layouts[] = {
        {"measured", 0xf5480c00, 0x00010060, 0xf2402402, 0x004be43e, 1},
        {"rectangle", 0xf5480c00, 0x00010060, 0xf2402402, 0x004be43e, 0},
        {"base 8", 0xf5480c01, 0x00010060, 0xf2402402, 0x004be43e, 1},
        {"RGBA8", 0xf5080c00, 0x00010060, 0xf2402402, 0x004be43e, 1},
        {"line 56", 0xf5480e00, 0x00010060, 0xf2402402, 0x004be43e, 1},
        {"origin 256.0", 0xf5480c00, 0x00010060, 0xf2400400, 0x004be43e, 1},
        {"S extent 304.0", 0xf5480c00, 0x00010060, 0xf2402402, 0x004c043e, 1},
        {"T extent 272.0", 0xf5480c00, 0x00010060, 0xf2402402, 0x004be440, 1},
        {"mirror T", 0xf5480c00, 0x00050060, 0xf2402402, 0x004be43e, 1},
        {"mask T 5", 0xf5480c00, 0x00014060, 0xf2402402, 0x004be43e, 1},
    };
    for (unsigned i = 0; i < sizeof data; i++) data[i] = (u8)(i * 7);
    for (unsigned i = 0; i < sizeof layouts / sizeof layouts[0]; i++) {
        PortTexture tex = {0};
        PortRGBATile v;
        port_textureImage(&tex, 0xfd100000, 0);
        port_textureTile(&tex, 0xf5100000, 0x07000000);
        if (port_textureLoad(&tex, 0xf3000000, 0x077ff000, data, sizeof data, 0)) return 1;
        port_textureTile(&tex, layouts[i].tile, layouts[i].address);
        port_textureSize(&tex, layouts[i].size0, layouts[i].size1);
        const char *error = layouts[i].kind ? port_textureTriangleTile(&tex, 0, 2, &v) : port_textureRGBATile(&tex, 0, 2, &v);
        if (i == 0 ? error || !v.indexWrap || v.palette[0] != data[2048] :
                     !error || strcmp(error, "color tile bounds")) {
            fprintf(stderr, "glow16 index wrap %s: %s\n", layouts[i].name, error ? error : "drawn");
            return 1;
        }
    }
    return 0;
}

/* The strips of Windy to Barn Boys task 48,155 and the HUD strip of a multiplayer recording wrap their RGBA16 reads
   within 4 KiB on a point-sampled sprite, in the four measured forms only (line 512 with 256.0 by 8.0, line 72 with
   36.0 by 54.0, line 464 with 232.0 by 8.0 and with 232.0 by 2.0); the near misses stay "color tile bounds". */
static int checkStripTexelWrap(void) {
    static u8 data[4096];
    static const struct { const char *name; u32 tile, address, size0, size1; int kind; } layouts[] = {
        {"measured", 0xf5108000, 0x00080200, 0xf2000000, 0x00400020, 2},
        {"column measured", 0xf5101200, 0x00080200, 0xf2000000, 0x000900d8, 2},
        {"HUD measured", 0xf5107400, 0x00080200, 0xf2000000, 0x003a0020, 2},
        {"HUD band measured", 0xf5107400, 0x00080200, 0xf2000000, 0x003a0008, 2},
        {"HUD band T extent 1.0", 0xf5107400, 0x00080200, 0xf2000000, 0x003a0004, 2},
        {"HUD band T extent 3.0", 0xf5107400, 0x00080200, 0xf2000000, 0x003a000c, 2},
        {"HUD S extent 233.0", 0xf5107400, 0x00080200, 0xf2000000, 0x003a4020, 2},
        {"HUD T extent 9.0", 0xf5107400, 0x00080200, 0xf2000000, 0x003a0024, 2},
        {"line 456, 232.0 by 8.0", 0xf5107200, 0x00080200, 0xf2000000, 0x003a0020, 2},
        {"line 464, 256.0 by 8.0", 0xf5107400, 0x00080200, 0xf2000000, 0x00400020, 2},
        {"HUD triangle", 0xf5107400, 0x00080200, 0xf2000000, 0x003a0020, 1},
        {"T extent 9.0", 0xf5108000, 0x00080200, 0xf2000000, 0x00400024, 2},
        {"column T extent 9.0", 0xf5101200, 0x00080200, 0xf2000000, 0x00090024, 2},
        {"column T extent 55.0", 0xf5101200, 0x00080200, 0xf2000000, 0x000900dc, 2},
        {"column T extent 60.0", 0xf5101200, 0x00080200, 0xf2000000, 0x000900f0, 2},
        {"line 128, 64.0 by 64.0", 0xf5102000, 0x00080200, 0xf2000000, 0x00100100, 2},
        {"triangle", 0xf5108000, 0x00080200, 0xf2000000, 0x00400020, 1},
        {"filtered rectangle", 0xf5108000, 0x00080200, 0xf2000000, 0x00400020, 0},
        {"base 8", 0xf5108001, 0x00080200, 0xf2000000, 0x00400020, 2},
        {"line 520", 0xf5108200, 0x00080200, 0xf2000000, 0x00400020, 2},
        {"S extent 257.0", 0xf5108000, 0x00080200, 0xf2000000, 0x00404020, 2},
        {"T origin 1.0", 0xf5108000, 0x00080200, 0xf2000004, 0x00400024, 2},
        {"no clamp", 0xf5108000, 0x00000000, 0xf2000000, 0x00400020, 2},
    };
    for (unsigned i = 0; i < sizeof data; i++) data[i] = (u8)(i * 7);
    for (unsigned i = 0; i < sizeof layouts / sizeof layouts[0]; i++) {
        PortTexture tex = {0};
        PortRGBATile v;
        port_textureImage(&tex, 0xfd100000, 0);
        port_textureTile(&tex, 0xf5100000, 0x07000000);
        if (port_textureLoad(&tex, 0xf3000000, 0x077ff000, data, sizeof data, 0)) return 1;
        port_textureTile(&tex, layouts[i].tile, layouts[i].address);
        port_textureSize(&tex, layouts[i].size0, layouts[i].size1);
        const char *error = layouts[i].kind == 2 ? port_textureSpriteTile(&tex, 0, 0, 1, &v) :
                            layouts[i].kind ? port_textureTriangleTile(&tex, 0, 0, &v) : port_textureRGBATile(&tex, 0, 0, &v);
        if (i < 4 ? error || !v.texelWrap : !error || strcmp(error, "color tile bounds")) {
            fprintf(stderr, "strip texel wrap %s: %s\n", layouts[i].name, error ? error : "drawn");
            return 1;
        }
    }
    return 0;
}

/* A LOADTILE that reads up to 4 bytes past the end of its source marks those TMEM bytes unknown. A sample of a
   marked byte, in this or any later draw, is counted, so the draw stops by name; a later load clears the mark. */
static int checkUnknownTexels(void) {
    static u8 data[32];
    for (unsigned i = 0; i < sizeof data; i++) data[i] = (u8)(i * 7 + 1);
    PortTexture tex = {0};
    PortRGBATile v;
    port_textureImage(&tex, 0xfd100007, 0);
    port_textureTile(&tex, 0xf5100400, 0x07080200);
    /* Texels 2 to 9 of rows 0 and 1 of an image 8 wide: the last row reads texels 8 and 9 of row 1, 4 bytes past
       the 32 bytes of the source. Five bytes past stays the stop. */
    if (port_textureLoad(&tex, 0xf4008000, 0x07024004, data, sizeof data, 0)) {
        fprintf(stderr, "LOADTILE 4 bytes past the source: refused\n");
        return 1;
    }
    PortTexture over = tex;
    const char *error = port_textureLoad(&over, 0xf4008000, 0x07024004, data, sizeof data - 1, 0);
    if (!error || strcmp(error, "load tile bounds")) {
        fprintf(stderr, "LOADTILE 5 bytes past the source: %s\n", error ? error : "loaded");
        return 1;
    }
    /* Row 1 holds texels 6 and 7 of the load at TMEM bytes 24 to 27 (the odd row's exchange). */
    if (!port_textureUnknown(&tex, 24, 4) || port_textureUnknown(&tex, 0, 24) || port_textureUnknown(&tex, 28, 4)) {
        fprintf(stderr, "LOADTILE past the source: marks\n");
        return 1;
    }
    port_textureTile(&tex, 0xf5100400, 0x00080200);
    port_textureSize(&tex, 0xf2000000, 0x0001c004);
    if (port_textureSpriteTile(&tex, 0, 0, 1, &v)) return 1;
    port_textureRGBAPoint(&v, 5 << 5, 1 << 5);
    port_textureRGBAPoint(&v, 7 << 5, 0);
    if (v.unknownSamples) {
        fprintf(stderr, "known texels counted as unknown\n");
        return 1;
    }
    port_textureRGBAPoint(&v, 6 << 5, 1 << 5);
    if (!v.unknownSamples) {
        fprintf(stderr, "unknown texel not counted\n");
        return 1;
    }
    /* The filtered rectangle and the triangle views count the same way (picture.c stops on the count). */
    for (unsigned kind = 0; kind < 2; kind++) {
        const char *view = kind ? "triangle" : "filtered rectangle";
        if (kind ? port_textureTriangleTile(&tex, 0, 0, &v) : port_textureRGBATile(&tex, 0, 0, &v)) {
            fprintf(stderr, "%s tile refused\n", view);
            return 1;
        }
        port_textureRGBASample(&v, 0, 2 << 5, 0);
        if (v.unknownSamples) {
            fprintf(stderr, "%s: known texels counted as unknown\n", view);
            return 1;
        }
        port_textureRGBASample(&v, 0, 6 << 5, 1 << 5);
        if (!v.unknownSamples) {
            fprintf(stderr, "%s: unknown texel not counted\n", view);
            return 1;
        }
    }
    /* A later load of the same bytes from inside the source clears the marks. */
    if (port_textureLoad(&tex, 0xf4000000, 0x0701c004, data, sizeof data, 0) || port_textureUnknown(&tex, 0, 4096) ||
        port_textureSpriteTile(&tex, 0, 0, 1, &v)) {
        fprintf(stderr, "a later load keeps the marks\n");
        return 1;
    }
    port_textureRGBAPoint(&v, 6 << 5, 1 << 5);
    return v.unknownSamples != 0;
}

static unsigned nextRandom(unsigned count) {
    static unsigned seed = 1;
    seed = seed * 214013u + 2531011u;
    return (seed >> 8) % count;
}

/* A view checks its samples only if a mark is in the words that the tile reads. Random tiles and random marks: with the
   check forced on, a view without marks never counts a sample. A mark stays until a load writes its byte, for many
   pictures, so this decides whether later draws take the slow path. */
static int checkUnknownWords(void) {
    static const struct { unsigned format, size; } kinds[] = {
        {G_IM_FMT_RGBA, G_IM_SIZ_16b}, {G_IM_FMT_RGBA, G_IM_SIZ_32b}, {G_IM_FMT_CI, G_IM_SIZ_8b}, {G_IM_FMT_CI, G_IM_SIZ_4b},
        {G_IM_FMT_IA, G_IM_SIZ_16b}, {G_IM_FMT_IA, G_IM_SIZ_8b}, {G_IM_FMT_IA, G_IM_SIZ_4b}, {G_IM_FMT_I, G_IM_SIZ_8b},
        {G_IM_FMT_I, G_IM_SIZ_4b}};
    static PortTexture tex;
    unsigned with = 0, without = 0, counted = 0;
    for (unsigned round = 0; round < 60000; round++) {
        unsigned k = nextRandom(sizeof kinds / sizeof kinds[0]), lookup = kinds[k].format == G_IM_FMT_CI ? 2 : 0;
        u32 masks = 1 + nextRandom(6), maskt = 1 + nextRandom(6), line = 1 + nextRandom(16);
        u32 base = nextRandom(256), flags = nextRandom(16);
        PortRGBATile v;
        memset(tex.loaded, 1, sizeof tex.loaded);
        memset(tex.unknown, 0, sizeof tex.unknown);
        for (unsigned i = 0; i < 4; i++) {
            u32 at = nextRandom(4096);
            tex.unknown[at / 8] |= (u8)(1u << (at & 7));
        }
        tex.anyUnknown = 1;
        port_textureTile(&tex, 0xf5000000u | kinds[k].format << 21 | kinds[k].size << 19 | line << 9 | base,
                         (flags & 3) << 18 | maskt << 14 | (flags >> 2) << 8 | masks << 4);
        unsigned right = nextRandom(64), bottom = nextRandom(64);
        port_textureSize(&tex, 0xf2000000u, right << 14 | bottom << 2);
        if (port_textureTriangleTile(&tex, 0, lookup, &v)) continue;
        int marked = v.unknown != NULL;
        v.unknown = tex.unknown;
        for (unsigned i = 0; i < 64; i++) {
            s32 x = (s32)nextRandom(8192) - 4096, y = (s32)nextRandom(8192) - 4096;
            port_textureRGBASample(&v, 0, x, y);
        }
        if (marked) with++;
        else without++;
        counted += v.unknownSamples != 0;
        if (!marked && v.unknownSamples) {
            fprintf(stderr, "a sample reads a mark that the view does not know: format %u, size %u, round %u\n",
                    kinds[k].format, kinds[k].size, round);
            return 1;
        }
    }
    if (with < 500 || without < 500 || counted < 500) {
        fprintf(stderr, "random marks: %u views with, %u without, %u counted\n", with, without, counted);
        return 1;
    }
    return 0;
}

/* The same for the measured tiles whose texels go on at the start of texture memory: the index wrap (2 KiB) and the texel
   wrap (4 KiB). The random tiles above never have these words. A mark goes on one word of 8 bytes after the other. Each
   texel must count it exactly if the texel is there, and the view must know it exactly if one of its texels is there. */
static int checkUnknownWraps(void) {
    static const struct { const char *name; u32 tile, address, size0, size1; } layouts[] = {
        {"Cog Land RGBA8", 0xf5080c00, 0x00098260, 0xf2002002, 0x000ae0ae},
        {"Windy glow", 0xf5480c00, 0x00018060, 0xf2402402, 0x004be4a6},
        {"Cog Land CI8", 0xf5480c00, 0x00018060, 0xf2400400, 0x004ac4ac},
        {"glow of 16 rows", 0xf5480c00, 0x00010060, 0xf2402402, 0x004be43e},
        {"Cog Land CI8 clamp", 0xf5480c00, 0x00098260, 0xf2402402, 0x004ae4ae},
        {"Barn CI8", 0xf5481000, 0x00018060, 0xf2400400, 0x004fc4fc},
        {"glow of 32 rows", 0xf5480c00, 0x00014060, 0xf2402402, 0x004ae47e},
        {"Tank CI8", 0xf5481000, 0x00098260, 0xf2402402, 0x004fe482},
        {"strip", 0xf5108000, 0x00080200, 0xf2000000, 0x00400020},
        {"column strip", 0xf5101200, 0x00080200, 0xf2000000, 0x000900d8},
        {"HUD strip", 0xf5107400, 0x00080200, 0xf2000000, 0x003a0020},
        {"HUD band", 0xf5107400, 0x00080200, 0xf2000000, 0x003a0008},
    };
    enum { INDEXED = 8 }; /* the other tiles are strips of sprites */
    static PortTexture tex;
    memset(tex.loaded, 1, sizeof tex.loaded);
    tex.anyUnknown = 1;
    for (unsigned i = 0; i < sizeof layouts / sizeof layouts[0]; i++) {
        port_textureTile(&tex, layouts[i].tile, layouts[i].address);
        port_textureSize(&tex, layouts[i].size0, layouts[i].size1);
        for (unsigned word = 0; word < (i < INDEXED ? 256 : 512); word++) { /* behind 256 is the palette */
            PortRGBATile v;
            tex.unknown[word] = 0xff;
            const char *error = i < INDEXED ? port_textureTriangleTile(&tex, 0, 2, &v) :
                                              port_textureSpriteTile(&tex, 0, 0, 1, &v);
            if (error || !(i < INDEXED ? v.indexWrap : v.texelWrap)) {
                fprintf(stderr, "a mark in %s: %s\n", layouts[i].name, error ? error : "no wrap");
                return 1;
            }
            int marked = v.unknown != NULL, counted = 0;
            v.unknown = tex.unknown;
            u32 line = (layouts[i].tile >> 9 & 511) * 8, bytes = i < INDEXED ? 1 : 2, wrap = i < INDEXED ? 2047 : 4095;
            u32 right = v.clampS && v.lastS < v.maskS ? v.lastS : v.maskS;
            u32 bottom = v.clampT && v.lastT < v.maskT ? v.lastT : v.maskT;
            for (u32 y = 0; y <= bottom; y++) {
                for (u32 x = 0; x <= right; x++) {
                    int there = ((y * line + ((x * bytes) ^ (y & 1) * 4)) & wrap) / 8 == word;
                    v.unknownSamples = 0;
                    port_textureRGBAPoint(&v, v.originS + (s32)(x << 5), v.originT + (s32)(y << 5));
                    counted |= there;
                    if ((v.unknownSamples != 0) == there) continue;
                    fprintf(stderr, "a mark in %s, word %u: texel %u,%u %s\n", layouts[i].name, word, x, y,
                            there ? "does not count it" : "counts it");
                    return 1;
                }
            }
            if (marked != counted) {
                fprintf(stderr, "a mark in %s, word %u: the view %s\n", layouts[i].name, word,
                        marked ? "knows it, but no texel is there" : "does not know it");
                return 1;
            }
            tex.unknown[word] = 0;
        }
    }
    return 0;
}

/* The index wrap of the glow tile of Cog Land task 67,525 (layout-cogci8clamp-* of raster_table.tsv): the Windy
   tile's words with clamp on both axes and the extent 256.5 to 299.5 on both axes. Each near miss stays "color tile
   bounds": a rectangle, base 8, CI4, line 56, the origin 256.0, the extent 300.0 along S or T, the extent 0.5 to 43.5,
   clamp along one axis only, a mirror, mask 7, shift 1. RGBA8 is the tile of Cog Land task 11,564 at this extent, and
   no clamp the tile of task 52,659 at this extent. */
static int checkCogCi8ClampIndexWrap(void) {
    static u8 data[4096];
    static const struct { const char *name; u32 tile, address, size0, size1; int kind; } layouts[] = {
        {"measured", 0xf5480c00, 0x00098260, 0xf2402402, 0x004ae4ae, 1},
        {"rectangle", 0xf5480c00, 0x00098260, 0xf2402402, 0x004ae4ae, 0},
        {"base 8", 0xf5480c01, 0x00098260, 0xf2402402, 0x004ae4ae, 1},
        {"CI4", 0xf5400c00, 0x00098260, 0xf2402402, 0x004ae4ae, 1},
        {"RGBA8", 0xf5080c00, 0x00098260, 0xf2402402, 0x004ae4ae, 1},
        {"line 56", 0xf5480e00, 0x00098260, 0xf2402402, 0x004ae4ae, 1},
        {"origin 256.0", 0xf5480c00, 0x00098260, 0xf2400400, 0x004ae4ae, 1},
        {"S extent 300.0", 0xf5480c00, 0x00098260, 0xf2402402, 0x004b04ae, 1},
        {"T extent 300.0", 0xf5480c00, 0x00098260, 0xf2402402, 0x004ae4b0, 1},
        {"extent 0.5 to 43.5", 0xf5480c00, 0x00098260, 0xf2002002, 0x000ae0ae, 1},
        {"no clamp", 0xf5480c00, 0x00018060, 0xf2402402, 0x004ae4ae, 1},
        {"clamp S only", 0xf5480c00, 0x00018260, 0xf2402402, 0x004ae4ae, 1},
        {"clamp T only", 0xf5480c00, 0x00098060, 0xf2402402, 0x004ae4ae, 1},
        {"mirror S", 0xf5480c00, 0x00098360, 0xf2402402, 0x004ae4ae, 1},
        {"mask 7", 0xf5480c00, 0x0009c270, 0xf2402402, 0x004ae4ae, 1},
        {"shift S 1", 0xf5480c00, 0x00098261, 0xf2402402, 0x004ae4ae, 1},
    };
    for (unsigned i = 0; i < sizeof data; i++) data[i] = (u8)(i * 7);
    for (unsigned i = 0; i < sizeof layouts / sizeof layouts[0]; i++) {
        PortTexture tex = {0};
        PortRGBATile v;
        port_textureImage(&tex, 0xfd100000, 0);
        port_textureTile(&tex, 0xf5100000, 0x07000000);
        if (port_textureLoad(&tex, 0xf3000000, 0x077ff000, data, sizeof data, 0)) return 1;
        port_textureTile(&tex, layouts[i].tile, layouts[i].address);
        port_textureSize(&tex, layouts[i].size0, layouts[i].size1);
        const char *error = layouts[i].kind ? port_textureTriangleTile(&tex, 0, 2, &v) : port_textureRGBATile(&tex, 0, 2, &v);
        if (i == 0 ? error || !v.indexWrap || v.palette[0] != data[2048] :
                     !error || strcmp(error, "color tile bounds")) {
            fprintf(stderr, "Cog CI8 clamp index wrap %s: %s\n", layouts[i].name, error ? error : "drawn");
            return 1;
        }
    }
    return 0;
}

/* The index wrap of the tile of Barn task 96,462 (layout-barnci8wrap-* of raster_table.tsv): CI8 at base 0, line 64
   bytes, mask 6 without clamp or mirror on both axes, and the extent 256.0 to 319.0 on both axes. Row 40 reads the
   bytes of row 8. Each near miss stays "color tile bounds": a rectangle, base 8, CI4, RGBA8, line 48, line 72,
   palette 1, the origin 256.5, the extent 318.0 or 320.0 along S or T, a clamp on one axis, a mirror on one axis,
   mask 7 and shift S 1. */
static int checkBarnCi8WrapIndexWrap(void) {
    static u8 data[4096];
    static const struct { const char *name; u32 tile, address, size0, size1; int kind; } layouts[] = {
        {"measured", 0xf5481000, 0x00018060, 0xf2400400, 0x004fc4fc, 1},
        {"rectangle", 0xf5481000, 0x00018060, 0xf2400400, 0x004fc4fc, 0},
        {"base 8", 0xf5481001, 0x00018060, 0xf2400400, 0x004fc4fc, 1},
        {"CI4", 0xf5401000, 0x00018060, 0xf2400400, 0x004fc4fc, 1},
        {"RGBA8", 0xf5081000, 0x00018060, 0xf2400400, 0x004fc4fc, 1},
        {"line 48", 0xf5480c00, 0x00018060, 0xf2400400, 0x004fc4fc, 1},
        {"line 72", 0xf5481200, 0x00018060, 0xf2400400, 0x004fc4fc, 1},
        {"palette 1", 0xf5481000, 0x00118060, 0xf2400400, 0x004fc4fc, 1},
        {"origin 256.5", 0xf5481000, 0x00018060, 0xf2402402, 0x004fc4fc, 1},
        {"S extent 318.0", 0xf5481000, 0x00018060, 0xf2400400, 0x004f84fc, 1},
        {"S extent 320.0", 0xf5481000, 0x00018060, 0xf2400400, 0x005004fc, 1},
        {"T extent 318.0", 0xf5481000, 0x00018060, 0xf2400400, 0x004fc4f8, 1},
        {"T extent 320.0", 0xf5481000, 0x00018060, 0xf2400400, 0x004fc500, 1},
        {"clamp S", 0xf5481000, 0x00018260, 0xf2400400, 0x004fc4fc, 1},
        {"clamp T", 0xf5481000, 0x00098060, 0xf2400400, 0x004fc4fc, 1},
        {"mirror S", 0xf5481000, 0x00018160, 0xf2400400, 0x004fc4fc, 1},
        {"mirror T", 0xf5481000, 0x00058060, 0xf2400400, 0x004fc4fc, 1},
        {"mask 7", 0xf5481000, 0x0001c070, 0xf2400400, 0x004fc4fc, 1},
        {"shift S 1", 0xf5481000, 0x00018061, 0xf2400400, 0x004fc4fc, 1},
    };
    /* Bytes 2,048 apart differ, so a read of the upper half gives another index. */
    for (unsigned i = 0; i < sizeof data; i++) data[i] = (u8)(i * 7 + (i >> 11) * 13);
    for (unsigned i = 0; i < sizeof layouts / sizeof layouts[0]; i++) {
        PortTexture tex = {0};
        PortRGBATile v;
        port_textureImage(&tex, 0xfd100000, 0);
        port_textureTile(&tex, 0xf5100000, 0x07000000);
        if (port_textureLoad(&tex, 0xf3000000, 0x077ff000, data, sizeof data, 0)) return 1;
        port_textureTile(&tex, layouts[i].tile, layouts[i].address);
        port_textureSize(&tex, layouts[i].size0, layouts[i].size1);
        const char *error = layouts[i].kind ? port_textureTriangleTile(&tex, 0, 2, &v) : port_textureRGBATile(&tex, 0, 2, &v);
        if (i == 0 ? error || !v.indexWrap || v.palette[0] != data[2048] ||
                         port_textureRGBAPoint(&v, (256 + 5) << 5, (256 + 40) << 5) !=
                             port_textureRGBAPoint(&v, (256 + 5) << 5, (256 + 8) << 5) :
                     !error || strcmp(error, "color tile bounds")) {
            fprintf(stderr, "Barn CI8 index wrap %s: %s\n", layouts[i].name, error ? error : "drawn");
            return 1;
        }
    }
    return 0;
}

/* The index wrap of the particle tile of segment 13 task 22,045 (layout-glow32-* of raster_table.tsv): CI8 at base 0,
   line 48 bytes, palette 0, mask 6 along S and 5 along T without clamp or mirror, and the extent 256.5 to 299.5 by
   256.5 to 287.5. A texel past the line reads the next row's bytes with its own row's swap: column 50 of rows 3 and 30
   reads the byte of column 6 of rows 4 and 31. Each near miss whose rows still pass the line stays "color tile
   bounds": a rectangle, base 8, RGBA8, line 56, palette 1, the origin 256.0, the extent 300.0 along S or 288.0
   along T, mask 4, 6 or 7 along T, mask 7 along S, a mirror on one axis, a clamp along T and shift S 1. */
static int checkGlow32IndexWrap(void) {
    static u8 data[4096];
    static const struct { const char *name; u32 tile, address, size0, size1; int kind; } layouts[] = {
        {"measured", 0xf5480c00, 0x00014060, 0xf2402402, 0x004ae47e, 1},
        {"rectangle", 0xf5480c00, 0x00014060, 0xf2402402, 0x004ae47e, 0},
        {"base 8", 0xf5480c01, 0x00014060, 0xf2402402, 0x004ae47e, 1},
        {"RGBA8", 0xf5080c00, 0x00014060, 0xf2402402, 0x004ae47e, 1},
        {"line 56", 0xf5480e00, 0x00014060, 0xf2402402, 0x004ae47e, 1},
        {"palette 1", 0xf5480c00, 0x00114060, 0xf2402402, 0x004ae47e, 1},
        {"origin 256.0", 0xf5480c00, 0x00014060, 0xf2400400, 0x004ae47e, 1},
        {"S extent 300.0", 0xf5480c00, 0x00014060, 0xf2402402, 0x004b047e, 1},
        {"T extent 288.0", 0xf5480c00, 0x00014060, 0xf2402402, 0x004ae480, 1},
        {"mask T 4", 0xf5480c00, 0x00010060, 0xf2402402, 0x004ae47e, 1},
        {"mask T 6", 0xf5480c00, 0x00018060, 0xf2402402, 0x004ae47e, 1},
        {"mask T 7", 0xf5480c00, 0x0001c060, 0xf2402402, 0x004ae47e, 1},
        {"mask S 7", 0xf5480c00, 0x00014070, 0xf2402402, 0x004ae47e, 1},
        {"mirror S", 0xf5480c00, 0x00014160, 0xf2402402, 0x004ae47e, 1},
        {"mirror T", 0xf5480c00, 0x00054060, 0xf2402402, 0x004ae47e, 1},
        {"clamp T", 0xf5480c00, 0x00094060, 0xf2402402, 0x004ae47e, 1},
        {"shift S 1", 0xf5480c00, 0x00014061, 0xf2402402, 0x004ae47e, 1},
    };
    for (unsigned i = 0; i < sizeof data; i++) data[i] = (u8)(i * 7);
    for (unsigned i = 0; i < sizeof layouts / sizeof layouts[0]; i++) {
        PortTexture tex = {0};
        PortRGBATile v;
        port_textureImage(&tex, 0xfd100000, 0);
        port_textureTile(&tex, 0xf5100000, 0x07000000);
        if (port_textureLoad(&tex, 0xf3000000, 0x077ff000, data, sizeof data, 0)) return 1;
        port_textureTile(&tex, layouts[i].tile, layouts[i].address);
        port_textureSize(&tex, layouts[i].size0, layouts[i].size1);
        const char *error = layouts[i].kind ? port_textureTriangleTile(&tex, 0, 2, &v) : port_textureRGBATile(&tex, 0, 2, &v);
        const s32 origin = 1026 * 8;
        if (i == 0 ? error || !v.indexWrap || v.palette[0] != data[2048] ||
                         port_textureRGBAPoint(&v, origin + (50 << 5), origin + (3 << 5)) !=
                             port_textureRGBAPoint(&v, origin + (6 << 5), origin + (4 << 5)) ||
                         port_textureRGBAPoint(&v, origin + (50 << 5), origin + (30 << 5)) !=
                             port_textureRGBAPoint(&v, origin + (6 << 5), origin + (31 << 5)) :
                     !error || strcmp(error, "color tile bounds")) {
            fprintf(stderr, "glow32 index wrap %s: %s\n", layouts[i].name, error ? error : "drawn");
            return 1;
        }
    }
    return 0;
}

/* The index wrap of the tile of the multiplayer Tank match (layout-tankci8clamp-* of raster_table.tsv): CI8 at base 0,
   line 64 bytes, palette 0, clamp and mask 6 without mirror on both axes, and the extent 256.5 to 319.5 by 256.5 to
   288.5. The clamped row 32 reads the bytes of row 0, and T past the extent reads row 32. Each near miss stays "color
   tile bounds": a rectangle, base 8, CI4, RGBA8, line 56, line 72, palette 1, the origin 256.0, the extent 320.0
   along S or 289.5 along T, the extent 0.5 to 63.5 by 0.5 to 32.5, no clamp along T, no clamp along S, a mirror along
   S, mask 7 along T and shift S 1. */
static int checkTankCi8ClampIndexWrap(void) {
    static u8 data[4096];
    static const struct { const char *name; u32 tile, address, size0, size1; int kind; } layouts[] = {
        {"measured", 0xf5481000, 0x00098260, 0xf2402402, 0x004fe482, 1},
        {"rectangle", 0xf5481000, 0x00098260, 0xf2402402, 0x004fe482, 0},
        {"base 8", 0xf5481001, 0x00098260, 0xf2402402, 0x004fe482, 1},
        {"CI4", 0xf5401000, 0x00098260, 0xf2402402, 0x004fe482, 1},
        {"RGBA8", 0xf5081000, 0x00098260, 0xf2402402, 0x004fe482, 1},
        {"line 56", 0xf5480e00, 0x00098260, 0xf2402402, 0x004fe482, 1},
        {"line 72", 0xf5481200, 0x00098260, 0xf2402402, 0x004fe482, 1},
        {"palette 1", 0xf5481000, 0x00198260, 0xf2402402, 0x004fe482, 1},
        {"origin 256.0", 0xf5481000, 0x00098260, 0xf2400400, 0x004fe482, 1},
        {"S extent 320.0", 0xf5481000, 0x00098260, 0xf2402402, 0x00500482, 1},
        {"T extent 289.5", 0xf5481000, 0x00098260, 0xf2402402, 0x004fe486, 1},
        {"extent 0.5 to 63.5 by 0.5 to 32.5", 0xf5481000, 0x00098260, 0xf2002002, 0x000fe082, 1},
        {"no clamp T", 0xf5481000, 0x00018260, 0xf2402402, 0x004fe482, 1},
        {"no clamp S", 0xf5481000, 0x00098060, 0xf2402402, 0x004fe482, 1},
        {"mirror S", 0xf5481000, 0x00098360, 0xf2402402, 0x004fe482, 1},
        {"mask T 7", 0xf5481000, 0x0009c260, 0xf2402402, 0x004fe482, 1},
        {"shift S 1", 0xf5481000, 0x00098261, 0xf2402402, 0x004fe482, 1},
    };
    for (unsigned i = 0; i < sizeof data; i++) data[i] = (u8)(i * 7);
    for (unsigned i = 0; i < sizeof layouts / sizeof layouts[0]; i++) {
        PortTexture tex = {0};
        PortRGBATile v;
        port_textureImage(&tex, 0xfd100000, 0);
        port_textureTile(&tex, 0xf5100000, 0x07000000);
        if (port_textureLoad(&tex, 0xf3000000, 0x077ff000, data, sizeof data, 0)) return 1;
        port_textureTile(&tex, layouts[i].tile, layouts[i].address);
        port_textureSize(&tex, layouts[i].size0, layouts[i].size1);
        const char *error = layouts[i].kind ? port_textureTriangleTile(&tex, 0, 2, &v) : port_textureRGBATile(&tex, 0, 2, &v);
        const s32 origin = 1026 * 8;
        if (i == 0 ? error || !v.indexWrap || v.palette[0] != data[2048] || v.lastT != 32 ||
                         port_textureRGBAPoint(&v, origin + (5 << 5), origin + (32 << 5)) !=
                             port_textureRGBAPoint(&v, origin + (5 << 5), origin) ||
                         port_textureRGBAPoint(&v, origin + (9 << 5), origin + (40 << 5)) !=
                             port_textureRGBAPoint(&v, origin + (9 << 5), origin + (32 << 5)) :
                     !error || strcmp(error, "color tile bounds")) {
            fprintf(stderr, "Tank CI8 clamp index wrap %s: %s\n", layouts[i].name, error ? error : "drawn");
            return 1;
        }
    }
    return 0;
}

static int checkIndexWithoutLookup(void) {
    static u8 data[8192];
    for (unsigned i = 0; i < sizeof data; i++) data[i] = (u8)(i * 7);
    static const struct { u32 address; int triangle; const char *error; } cases[] = {
        {0x00098250, 1, NULL}, {0x00098250, 0, "color tile layout"}, {0x00198250, 1, "color tile layout"},
    };
    for (unsigned i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        PortTexture tex = {0};
        PortRGBATile v;
        port_textureImage(&tex, 0xfd900000, 0);
        port_textureTile(&tex, 0xf5900000, 0x07000000);
        if (port_textureLoad(&tex, 0xf3000000, 0x077ff200, data, sizeof data, 0)) return 1;
        port_textureTile(&tex, 0xf5480800, cases[i].address);
        port_textureSize(&tex, 0xf2400400, 0x0047c4fc);
        const char *error = cases[i].triangle ? port_textureTriangleTile(&tex, 0, 0, &v) :
                                                port_textureRGBATile(&tex, 0, 0, &v);
        if (cases[i].error ? !error || strcmp(error, cases[i].error) : error != NULL) {
            fprintf(stderr, "CI without TLUT %u: %s\n", i, error ? error : "drawn");
            return 1;
        }
        /* Texel (1,0) of the tile is byte 1: its index in all four channels. */
        if (!error && port_textureRGBASample(&v, 0, (256 + 1) << 5, 256 << 5) != data[1] * 0x01010101u) {
            fprintf(stderr, "CI8 without TLUT: texel\n");
            return 1;
        }
    }
    PortTexture tex = {0};
    port_textureImage(&tex, 0xfd10007f, 0);
    port_textureTile(&tex, 0xf5102000, 0x07000000);
    if (port_textureLoad(&tex, 0xf4020004, 0x0711c040, data, sizeof data, 0)) return 1;
    /* Row 1 of the load is image row 2, from texel 8: its halves exchanged. */
    if (memcmp(tex.memory + 128 + 4, data + (2 * 128 + 8) * 2, 4) || memcmp(tex.memory, data + (128 + 8) * 2, 8)) {
        fprintf(stderr, "LOADTILE rows\n");
        return 1;
    }
    const char *error = port_textureLoad(&tex, 0xf4000000, 0x0700803c, data, sizeof data, 0);
    if (!error || strcmp(error, "load tile layout")) {
        fprintf(stderr, "LOADTILE of 3 texels: %s\n", error ? error : "loaded");
        return 1;
    }
    /* A row may start off a 64-bit word, and the image rows too (the cases layout-lt292s*-* and layout-lt291s2-*):
       the bytes come from the texel's own address. From S 9 of an image 127 wide, row 1 of the load is image row 2
       from texel 9, with its halves exchanged. */
    PortTexture offset = {0};
    port_textureImage(&offset, 0xfd10007e, 0);
    port_textureTile(&offset, 0xf5102000, 0x07000000);
    if (port_textureLoad(&offset, 0xf4024004, 0x07120040, data, sizeof data, 0) ||
        memcmp(offset.memory + 128 + 4, data + (2 * 127 + 9) * 2, 4) || memcmp(offset.memory, data + (127 + 9) * 2, 8)) {
        fprintf(stderr, "LOADTILE rows off a word\n");
        return 1;
    }
    /* A row may run up to 32 texels past the image width (the cases strip37*-* of rect_table.tsv): texels 32 to 95 of
       an image 64 wide run 32 past, and texel 64 of row 0 is texel 0 of row 1. */
    PortTexture past = {0};
    port_textureImage(&past, 0xfd10003f, 0);
    port_textureTile(&past, 0xf5102000, 0x07000000);
    if (port_textureLoad(&past, 0xf4080000, 0x0717c004, data, sizeof data, 0) ||
        memcmp(past.memory + 64, data + 64 * 2, 8)) {
        fprintf(stderr, "LOADTILE past the image width\n");
        return 1;
    }
    /* Only the measured form loads. Each case changes one property of the load above. */
    static const struct { const char *what; u32 image, tile, w0, w1; } unmeasured[] = {
        {"row bytes below the line", 0xfd10007f, 0xf5102000, 0xf4020004, 0x0710c040},
        {"TMEM base not 0", 0xfd10007f, 0xf5102001, 0xf4020004, 0x0711c040},
        {"IA tile", 0xfd10007f, 0xf5702000, 0xf4020004, 0x0711c040},
        {"33 texels past the image width", 0xfd10003e, 0xf5102000, 0xf4080000, 0x0717c004},
        {"a row wholly past the image width", 0xfd10003f, 0xf5101000, 0xf4100000, 0x0717c004},
    };
    for (unsigned i = 0; i < sizeof unmeasured / sizeof unmeasured[0]; i++) {
        PortTexture other = {0};
        port_textureImage(&other, unmeasured[i].image, 0);
        port_textureTile(&other, unmeasured[i].tile, 0x07000000);
        error = port_textureLoad(&other, unmeasured[i].w0, unmeasured[i].w1, data, sizeof data, 0);
        if (!error || strcmp(error, "load tile layout")) {
            fprintf(stderr, "LOADTILE, %s: %s\n", unmeasured[i].what, error ? error : "loaded");
            return 1;
        }
    }
    return 0;
}

int main(void) {
    PortTexture tex = {0};
    PortRGBATile v;
    const u8 data[] = {0xf8,1,7,0xc1,0,0x3f,0x5a,0xd7, 0xff,0xc1,0xad,0xa5,0x18,0x31,0xff,0xc1};
    const struct { s32 s,t; u16 pixel; } samples[] = {
        {0,0,0xf801}, {8,8,0x820d}, {24,24,0x85cd}, {32,0,0x07c1}, {72,16,0x9495},
        {-8,-8,0x9893}, {0,32,0x1831}, {128,32,0x1831}, {255,57,0xc00b}
    };
    port_textureImage(&tex, 0xfd100000, 0);
    port_textureTile(&tex, 0xf5100000, 0x07000000);
    if (port_textureLoad(&tex, 0xf3000000, 0x07007000, data, sizeof(data), 0)) return 1;
    port_textureTile(&tex, 0xf5100200, 0x4020);
    port_textureSize(&tex, 0xf2402402, 0x40e406);
    if (port_textureRGBATile(&tex, 0, 0, &v)) return 1;
    for (unsigned i = 0; i < sizeof(samples)/sizeof(samples[0]); i++) {
        u32 color = port_textureRGBASample(&v, 0, samples[i].s+0x2010, samples[i].t+0x2010);
        u16 pixel = (u16)(((color >> 16) & 0xf800) | ((color >> 13) & 0x07c0) |
                          ((color >> 10) & 0x003e) | 1);
        if (pixel != samples[i].pixel) {
            fprintf(stderr, "RGBA16 sample %u: %04x expected %04x\n", i, pixel, samples[i].pixel);
            return 1;
        }
    }
    return checkIndexed(0,0) || checkIndexed(1,0) || checkIndexed(1,1) || checkIntensity() ||
           checkNarrowTiles() || checkRGBA32Load() || checkWordBackedLoads() || checkOddPaletteExtent() ||
           checkUnmaskedLayouts() || checkSpriteUnmaskedLayouts() || checkIndexWithoutLookup() || checkIndexWrap() ||
           checkWindyIndexWrap() || checkCogCi8IndexWrap() || checkGlow16IndexWrap() || checkStripTexelWrap() ||
           checkUnknownTexels() || checkUnknownWords() || checkUnknownWraps() || checkCogCi8ClampIndexWrap() ||
           checkBarnCi8WrapIndexWrap() || checkGlow32IndexWrap() || checkTankCi8ClampIndexWrap();
}
