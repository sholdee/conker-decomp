/* RDP texture memory. The game's texture-pool payloads retain their ROM byte
   order. Its font unpacker exchanges the four-byte halves on odd rows. */
#include "picture_texture.h"

void port_textureTile(PortTexture *texture, u32 w0, u32 w1) {
    PortTile *tile = &texture->tiles[(w1 >> 24) & 7];
    tile->format = (w0 >> 21) & 7;
    tile->size = (w0 >> 19) & 3;
    tile->line = ((w0 >> 9) & 511) * 8;
    tile->base = (w0 & 511) * 8;
    tile->addressMode = w1 & 0xffffff;
}

void port_textureSize(PortTexture *texture, u32 w0, u32 w1) {
    PortTile *tile = &texture->tiles[(w1 >> 24) & 7];
    tile->left = (w0 >> 12) & 4095;
    tile->top = w0 & 4095;
    tile->right = (w1 >> 12) & 4095;
    tile->bottom = w1 & 4095;
    tile->sized = 1;
}

void port_textureImage(PortTexture *texture, u32 w0, u32 w1) {
    texture->address = w1;
    texture->format = (w0 >> 21) & 7;
    texture->size = (w0 >> 19) & 3;
    texture->width = (w0 & 4095) + 1;
    texture->haveImage = 1;
}

u32 port_textureLoadBytes(const PortTexture *texture, u32 w0, u32 w1, enum PortTextureByteXor byteXor) {
    if ((w0 >> 24) == G_LOADTLUT) {
        unsigned sourceBytes = (((w1 >> 14) & 1023) + 1) * 2;
        /* The byte swap can read the end of the last host word. */
        return byteXor == PORT_TEXTURE_NATIVE32 ? (sourceBytes + 3) & ~3u : sourceBytes;
    }
    unsigned count = ((w1 >> 12) & 4095) + 1;
    return (count * (texture->size == G_IM_SIZ_32b ? 4 : 2) + 7) & ~7u;
}

int port_textureUnknown(const PortTexture *texture, u32 byte, u32 count) {
    if (!texture->anyUnknown) return 0;
    for (u32 i = 0; i < count; i++) {
        u32 at = (byte + i) & 4095;
        if (texture->unknown[at / 8] & (1u << (at & 7))) return 1;
    }
    return 0;
}

/* A load stores a known byte. */
static void store(PortTexture *texture, u32 at, u8 value) {
    texture->memory[at] = value;
    texture->unknown[at / 8] &= (u8)~(1u << (at & 7));
}

/* The LOADTILE checks of port_textureLoad, apart from a null source. available counts the source's bytes from the
   image address. RT64 play takes the same checks for a load from a GPU surface (picture.c, liveLoadTile). */
const char *port_textureLoadTileCheck(const PortTexture *texture, u32 w0, u32 w1, u32 available) {
    const PortTile *tile = &texture->tiles[(w1 >> 24) & 7];
    u32 left = (w0 >> 12) & 4095, top = w0 & 4095, right = (w1 >> 12) & 4095, bottom = w1 & 4095;
    if (!texture->haveImage || texture->format != G_IM_FMT_RGBA || texture->size != G_IM_SIZ_16b ||
        tile->format != G_IM_FMT_RGBA || tile->size != G_IM_SIZ_16b || tile->base != 0 ||
        ((left | top | right | bottom) & 3) || right < left || bottom < top) {
        return "load tile layout";
    }
    left /= 4, top /= 4, right /= 4, bottom /= 4;
    u32 rowBytes = (right - left + 1) * 2, rows = bottom - top + 1;
    /* A row may run up to 32 texels past the image width: the bytes past a row's end are the next row's,
       at the linear address of paraLLEl-RDP (parallel-rdp/rdp_renderer.cpp line 3472). Measured 1, 2, 16 and
       32 texels past (the cases strip37*-*; the game's column load of Windy to Barn Boys task 48,155 runs
       2 past). A load further past the width stays the stop, and so does a load that starts at or past the
       width: every measured load starts inside the image. */
    if (rowBytes != tile->line || right >= texture->width + 32 || left >= texture->width)
        return "load tile layout";
    /* The last row may run up to 4 bytes past the end of the source surface: the RDP reads RDRAM linearly
       past it (parallel-rdp/rdp_renderer.cpp line 3472), but what RDRAM holds there is not known. Those
       bytes go into TMEM marked unknown, and any later sample of them stops by the name
       PORT_TEXTURE_UNKNOWN (stale.h; the cases strip37end-* of rect_table.tsv). The
       game's last column load of Windy to Barn Boys task 48,155 reads 4 bytes past its framebuffer, into
       texels that the scissor clips. */
    if ((u64)((bottom * texture->width + right + 1) * 2) > (u64)available + PORT_TEXTURE_PAST_BYTES ||
        tile->base + (rows - 1) * tile->line + rowBytes > sizeof(texture->memory)) {
        return "load tile bounds";
    }
    return NULL;
}

const char *port_textureLoad(PortTexture *texture, u32 w0, u32 w1, const u8 *source, u32 available, enum PortTextureByteXor byteXor) {
    const PortTile *tile = &texture->tiles[(w1 >> 24) & 7];
    if ((w0 >> 24) == G_LOADTLUT) {
        unsigned entries = ((w1 >> 14) & 1023) + 1;
        if (!texture->haveImage || texture->format != G_IM_FMT_RGBA || texture->size != G_IM_SIZ_16b ||
            (w0 & 0xffffff) || (w1 & 0x3fff) || tile->base < 2048) return "palette layout";
        unsigned sourceBytes = port_textureLoadBytes(texture, w0, w1, byteXor);
        if (!source || sourceBytes > available || tile->base + entries*8 > sizeof(texture->memory)) {
            return "palette bounds";
        }
        /* Each 16-bit palette entry is available to all four texture banks. */
        for (unsigned i=0; i<entries; i++) {
            unsigned dest = tile->base + 8*i;
            for (unsigned bank=0; bank<4; bank++) {
                store(texture, dest+2*bank, source[(2*i) ^ byteXor]);
                store(texture, dest+2*bank+1, source[(2*i+1) ^ byteXor]);
            }
            texture->loaded[dest/8] = 1;
        }
        return NULL;
    }
    if ((w0 >> 24) == G_LOADTILE) {
        /* One row of texture memory for each row of the rectangle, at the
           tile's line, with the 32-bit halves exchanged on odd rows (the
           cases layout-lt* of raster_table.tsv). Only the measured form
           loads: an RGBA16 image into an RGBA16 tile at TMEM 0, from texel
           corners, each row exactly one tile line long. Any other form stops.
           A row of the image need not start on a 64-bit word: the load reads
           the row's bytes from the texel's own address, as paraLLEl-RDP does
           (parallel-rdp/rdp_renderer.cpp line 3472, the row address from the
           first texel, and shaders/tmem_update.comp lines 445 to 453 in update_tmem_16, which
           read the bytes at any alignment). The cases layout-lt292s1-*,
           -lt292s2-* and -lt292s3-* start 2, 4 and 6 bytes past a word (the
           game's load of Windy to Barn Boys task 48,155 is lt292s2), and
           layout-lt291s2-* has image rows off a word. */
        const char *error = port_textureLoadTileCheck(texture, w0, w1, available);
        if (error) return error;
        if (!source) return "load tile bounds";
        u32 left = ((w0 >> 12) & 4095) / 4, top = (w0 & 4095) / 4, right = ((w1 >> 12) & 4095) / 4;
        u32 rowBytes = (right - left + 1) * 2, rows = (w1 & 4095) / 4 - top + 1;
        for (u32 y = 0; y < rows; y++) {
            u32 from = ((top + y) * texture->width + left) * 2;
            u32 dest = tile->base + y * tile->line, swap = (y & 1) * 4;
            for (u32 i = 0; i < rowBytes; i++) {
                u32 at = dest + (i ^ swap);
                if (from + i < available) {
                    store(texture, at, source[(from + i) ^ byteXor]);
                } else {
                    texture->memory[at] = 0;
                    texture->unknown[at / 8] |= (u8)(1u << (at & 7));
                    texture->anyUnknown = 1;
                }
            }
            for (u32 i = 0; i < rowBytes; i += 8) texture->loaded[(dest + i) / 8] = 1;
        }
        return NULL;
    }
    int split = texture->size == G_IM_SIZ_32b;
    unsigned bytes = port_textureLoadBytes(texture, w0, w1, byteXor);
    unsigned dxt = w1 & 4095;
    if (!texture->haveImage || (!split && texture->size != G_IM_SIZ_16b) || tile->size != texture->size ||
        (split && tile->format != texture->format) || (w0 & 0xffffff)) {
        return "texture load layout";
    }
    if (!source || bytes > available || bytes > sizeof(texture->memory) - tile->base) {
        return "texture load bounds";
    }
    if (split) {
        if (texture->format != G_IM_FMT_RGBA || byteXor == PORT_TEXTURE_NATIVE16 || dxt || (bytes & 15)) return "RGBA32 load layout";
        unsigned bankSize = sizeof(texture->memory)/2;
        if (tile->base + bytes/2 > bankSize) return "RGBA32 load bounds";
        for (unsigned i = 0; i < bytes; i += 4) {
            unsigned rg = tile->base + i/2, ba = rg + bankSize;
            store(texture, rg, source[i ^ byteXor]);
            store(texture, rg+1, source[(i+1) ^ byteXor]);
            store(texture, ba, source[(i+2) ^ byteXor]);
            store(texture, ba+1, source[(i+3) ^ byteXor]);
            texture->loaded[rg/8] = texture->loaded[ba/8] = 1;
        }
        return NULL;
    }
    for (unsigned i = 0; i < bytes; i++) {
        unsigned oddRow = (((i / 8) * dxt) >> 11) & 1;
        store(texture, tile->base + (i ^ (oddRow * 4)), source[i ^ byteXor]);
    }
    for (unsigned i = 0; i < bytes; i += 8) {
        texture->loaded[(tile->base + i) / 8] = 1;
    }
    return NULL;
}

const char *port_textureI8Tile(const PortTexture *texture, unsigned index, PortI8Tile *view) {
    const PortTile *tile = &texture->tiles[index];
    if (!tile->sized || tile->format != G_IM_FMT_I || tile->size != G_IM_SIZ_8b ||
        (tile->addressMode & ~0x03c0f0u) != 0x080200 || tile->left || tile->top || ((tile->right | tile->bottom) & 3)) {
        return "I8 tile layout";
    }
    view->stride = tile->line;
    view->lastS = tile->right / 4;
    view->lastT = tile->bottom / 4;
    u32 masks = (tile->addressMode >> 4) & 15, maskt = (tile->addressMode >> 14) & 15;
    if ((masks && view->lastS >= (1u << masks)) || (maskt && view->lastT >= (1u << maskt))) {
        return "I8 tile mask";
    }
    u32 lastRow = tile->base + view->lastT * view->stride;
    u32 rowBytes = (view->lastS + 8) & ~7u;
    if (rowBytes > view->stride || lastRow + rowBytes > sizeof(texture->memory)) {
        return "I8 tile bounds";
    }
    for (u32 y = 0; y <= view->lastT; y++) {
        for (u32 x = 0; x < rowBytes; x += 8) {
            if (!texture->loaded[(tile->base + y * view->stride + x) / 8]) {
                return "unloaded I8 texels";
            }
            if (port_textureUnknown(texture, tile->base + y * view->stride + x, 8)) return PORT_TEXTURE_UNKNOWN;
        }
    }
    view->data = texture->memory + tile->base;
    return NULL;
}

static s32 texel(const PortI8Tile *v, s32 x, s32 y) {
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if ((u32)x > v->lastS) x = (s32)v->lastS;
    if ((u32)y > v->lastT) y = (s32)v->lastT;
    return v->data[y * v->stride + (x ^ ((y & 1) * 4))];
}

u32 port_textureI8Sample(const PortI8Tile *v, s32 s, s32 t) {
    s32 x = s >> 5, y = t >> 5, u = s & 31, w = t & 31;
    s32 b = texel(v,x+1,y), c = texel(v,x,y+1);
    if (u + w >= 32) {
        s32 d = texel(v,x+1,y+1);
        return (u32)(d + (((32-u)*(c-d) + (32-w)*(b-d) + 16) >> 5));
    }
    s32 a = texel(v,x,y);
    return (u32)(a + ((u*(b-a) + w*(c-a) + 16) >> 5));
}

enum { TILE_RECTANGLE, TILE_TRIANGLE, TILE_POINT_SPRITE };

static const char *colorTile(const PortTexture *texture, unsigned index, unsigned lookup, int kind, PortRGBATile *v) {
    int triangle = kind == TILE_TRIANGLE;
    const PortTile *tile = &texture->tiles[index];
    u32 masks = (tile->addressMode >> 4) & 15, maskt = (tile->addressMode >> 14) & 15;
    int indexed = lookup == 2 &&
        (((tile->format == G_IM_FMT_CI || tile->format == G_IM_FMT_RGBA) &&
          (tile->size == G_IM_SIZ_4b || tile->size == G_IM_SIZ_8b)) ||
         (tile->format == G_IM_FMT_IA && tile->size == G_IM_SIZ_4b));
    int rgba = lookup==0 && tile->format==G_IM_FMT_RGBA;
    int intensity = lookup==0 && tile->format==G_IM_FMT_I && (tile->size==G_IM_SIZ_8b || tile->size==G_IM_SIZ_4b);
    int ia = lookup==0 && tile->format==G_IM_FMT_IA &&
             tile->size<=G_IM_SIZ_16b;
    /* On a triangle with the TLUT off, a CI texel reads as its index in all
       four channels: the byte of CI8, and the nibble (0 to 15) of CI4 with
       palette 0 (the cases layout-ci*-tex of raster_table.tsv). Reading CI4
       as I4 (the nibble times 17) or as IA makes them differ. Another
       palette and texture rectangles are not measured. */
    int rawIndex = triangle && lookup==0 && tile->format==G_IM_FMT_CI &&
                (tile->size==G_IM_SIZ_8b || tile->size==G_IM_SIZ_4b) && !(tile->addressMode >> 20);
    v->format=tile->format;
    v->size=tile->size;
    v->shiftS = tile->addressMode & 15;
    v->shiftT = (tile->addressMode >> 10) & 15;
    v->clampS = (tile->addressMode & 0x200) != 0;
    v->clampT = (tile->addressMode & 0x80000) != 0;
    /* On a triangle, an I8 tile at origin 0 with mask 0, shift 0, no clamp
       and no mirror on both axes reads as a clamp to the tile's extent (the
       cases layout-* of raster_table.tsv: the 64 x 64 tile of the game and a
       32 x 32 tile inside other texels). Only this layout is measured. Every
       other unmasked layout, and each texture rectangle, stays a stop. */
    if (triangle && intensity && tile->size == G_IM_SIZ_8b && !tile->left && !tile->top &&
        !(tile->addressMode & 0xfffff)) v->clampS = v->clampT = 1;
    /* On a point-sampled sprite rectangle (picture_sprite.c), an RGBA16
       tile with mask 0, shift 0, no clamp and no mirror on both axes also
       reads as a clamp to its extent, if its origin and extent are whole
       texels. The cases blur-* of rect_table.tsv measure the game's LOADTILE
       strips (128 x 16 tiles at S 0 and 128 and a 36 x 16 tile at S 256, T 0,
       16 and 32), T 4 and 8, and the origin S 44, T 23. A fractional origin
       or extent, and the three-point filter, are not measured: they stay
       the stop "color tile layout". */
    if (kind == TILE_POINT_SPRITE && rgba && tile->size == G_IM_SIZ_16b && !(tile->addressMode & 0xfffff) &&
        !((tile->left | tile->top | tile->right | tile->bottom) & 3)) v->clampS = v->clampT = 1;
    if (!tile->sized || (!rgba && !indexed && !intensity && !ia && !rawIndex) ||
        (!masks && !v->clampS) || (!maskt && !v->clampT) || masks > 10 || maskt > 10) return "color tile layout";
    if ((v->clampS && tile->right<tile->left) || (v->clampT && tile->bottom<tile->top)) return "color tile extent";
    v->lastS = (tile->right - tile->left)/4;
    v->lastT = (tile->bottom - tile->top)/4;
    v->maskS = masks ? (1u<<masks)-1 : 0xffffffffu;
    v->maskT = maskt ? (1u<<maskt)-1 : 0xffffffffu;
    u32 width = (v->clampS && v->lastS<v->maskS ? v->lastS : v->maskS)+1;
    u32 height = (v->clampT && v->lastT<v->maskT ? v->lastT : v->maskT)+1;
    v->mirrorS = (tile->addressMode & 0x100) != 0;
    v->mirrorT = (tile->addressMode & 0x40000) != 0;
    v->fourBit = tile->size == G_IM_SIZ_4b;
    v->splitBanks = tile->size == G_IM_SIZ_32b;
    unsigned paletteBase = v->fourBit ? (tile->addressMode >> 20)*16 : 0;
    v->palette = indexed ? texture->memory + 2048 + 8*paletteBase : NULL;
    if (indexed) {
        unsigned entries = v->fourBit ? 16 : 256;
        for (unsigned i=0; i<entries; i++) if (!texture->loaded[256+paletteBase+i]) return "unloaded palette";
        if (port_textureUnknown(texture, 2048 + 8*paletteBase, 8*entries)) return PORT_TEXTURE_UNKNOWN;
    }
    u32 limit = (v->splitBanks || indexed) ? 2048 : sizeof(texture->memory);
    u32 rowBytes = (v->fourBit ? (width + 1)/2 : tile->size==G_IM_SIZ_8b ? width : 2*width);
    rowBytes = (rowBytes + 7) & ~7u;
    /* On a triangle with the TLUT on, an index read past the low 2 KiB of texture memory wraps
       to its start (the cases layout-cogglow-* of raster_table.tsv; reading the TLUT half there
       makes 12 of 26 differ). With the TLUT on, paraLLEl-RDP reads a texel of every format as an
       index, by its size (parallel-rdp/shaders/texture.h lines 538 to 554, sample_texel_ci8_tlut
       at line 580). "indexed" above has the formats that the port reads so. Only the measured
       tiles wrap: the one of Cog Land task 11,564, RGBA8 at base 0, line 48 bytes, palette 0,
       clamp and mask 6 with shift 0 and no mirror on both axes, and the extent 0.5 to 43.5 on
       both axes (44 rows, so its last rows pass 2,048), and the CI8 tile of Windy task 9,581,
       the CI8 tiles of Cog Land to Bronto task 52,659, Windy to Barn Boys task 43,017, Cog Land
       task 67,525, Barn task 96,462 and segment 13 task 22,045 and the multiplayer Tank tile
       below. Every other tile that passes 2 KiB or its line stays "color tile bounds". */
    v->indexWrap = triangle && indexed && tile->format == G_IM_FMT_RGBA && tile->size == G_IM_SIZ_8b &&
                   !tile->base && tile->line == 48 && tile->addressMode == 0x098260 &&
                   tile->left == 2 && tile->top == 2 && tile->right == 174 && tile->bottom == 174;
    /* The glow tile of Windy task 9,581 (flare_sampleGlowDepths) wraps too (the cases layout-windyglow-*):
       CI8 at base 0, line 48 bytes, palette 0, mask 6 with shift 0 and no clamp or mirror on both axes, the
       extent 256.5 to 303.5 along S and 256.5 to 297.5 along T. Its rows of 64 texels pass the line: a texel
       past the line reads the next row's bytes, at base + T * line + S, as on the reference. */
    v->indexWrap |= triangle && indexed && tile->format == G_IM_FMT_CI && tile->size == G_IM_SIZ_8b &&
                    !tile->base && tile->line == 48 && tile->addressMode == 0x018060 &&
                    tile->left == 1026 && tile->top == 1026 && tile->right == 1214 && tile->bottom == 1190;
    /* The glow tile of Cog Land to Bronto task 52,659 wraps in the same way (the cases layout-cogci8glow-*): the
       Windy tile's words with the extent 256.0 to 299.0 on both axes (44 rows of 48 bytes, so its last rows
       pass 2,048). */
    v->indexWrap |= triangle && indexed && tile->format == G_IM_FMT_CI && tile->size == G_IM_SIZ_8b &&
                    !tile->base && tile->line == 48 && tile->addressMode == 0x018060 &&
                    tile->left == 1024 && tile->top == 1024 && tile->right == 1196 && tile->bottom == 1196;
    /* The glow tile of Windy to Barn Boys task 43,017 reads in the same way (the cases
       layout-glow16-*): the Windy tile's words with mask 4 along T and the extent 256.5 to 271.5 along T (16 rows,
       inside 2,048 bytes). paraLLEl-RDP computes a TLUT texel's byte as base + line * T + S, kept to 2 KiB
       (parallel-rdp/shaders/texture.h, sample_texel_ci8_tlut, line 169), and exchanges its 32-bit halves on odd
       rows of T (lines 175 to 176): a texel past the line reads the next row's bytes, with its own row's swap. */
    v->indexWrap |= triangle && indexed && tile->format == G_IM_FMT_CI && tile->size == G_IM_SIZ_8b &&
                    !tile->base && tile->line == 48 && tile->addressMode == 0x010060 &&
                    tile->left == 1026 && tile->top == 1026 && tile->right == 1214 && tile->bottom == 1086;
    /* The glow tile of Cog Land tasks 67,525 to 72,742 reads in the same way (the cases
       layout-cogci8clamp-*): the Windy tile's words with clamp on both axes and the extent 256.5 to 299.5 on both
       axes (44 rows of 48 bytes, so rows 42 and 43 pass 2,048). paraLLEl-RDP clamps S and T to the extent before
       the mask (parallel-rdp/shaders/texture.h: clamp_and_shift_coord, line 317, at lines 502 and 503, then the
       mask calls at lines 514 to 517), so only columns 0 to 43 and rows 0 to 43 are read, and keeps the TLUT
       texel's byte to 2 KiB (sample_texel_ci8_tlut, line 173). */
    v->indexWrap |= triangle && indexed && tile->format == G_IM_FMT_CI && tile->size == G_IM_SIZ_8b &&
                    !tile->base && tile->line == 48 && tile->addressMode == 0x098260 &&
                    tile->left == 1026 && tile->top == 1026 && tile->right == 1198 && tile->bottom == 1198;
    /* The tile of Barn tasks 96,462 to 101,356 wraps too (the cases layout-barnci8wrap-*):
       CI8 at base 0, line 64 bytes, palette 0, mask 6 with shift 0 and no clamp or mirror on both axes, and the
       extent 256.0 to 319.0 on both axes. Its 64 rows of 64 bytes reach 4,096, so rows 32 to 63 pass 2,048. The
       mask keeps S and T to 0 to 63 (parallel-rdp/shaders/texture.h: texel_mask_s and texel_mask_t, lines 34 and
       62, called at lines 514 to 517), and the TLUT texel's byte is kept to 2 KiB (sample_texel_ci8_tlut, line
       169, the mask at line 173): rows 32 to 63 read the bytes of rows 0 to 31. */
    v->indexWrap |= triangle && indexed && tile->format == G_IM_FMT_CI && tile->size == G_IM_SIZ_8b &&
                    !tile->base && tile->line == 64 && tile->addressMode == 0x018060 &&
                    tile->left == 1024 && tile->top == 1024 && tile->right == 1276 && tile->bottom == 1276;
    /* The particle tile of segment 13 task 22,045 (also segment 12 tasks 16,565 to 80,574) reads in
       the same way (the cases layout-glow32-*): the Windy tile's words with mask 5 along T and the extent 256.5 to
       299.5 by 256.5 to 287.5, after a block of 768 16-bit texels (1,536 bytes, 32 rows of 48). Its 32 rows of 64
       texels pass the line but stay inside 2,048 bytes. paraLLEl-RDP masks S to 0 to 63 and T to 0 to 31
       (parallel-rdp/shaders/texture.h: texel_mask_s and texel_mask_t, lines 34 and 62, called at lines 514 to 517),
       computes a TLUT texel's byte as base + line * T + S, kept to 2 KiB (sample_texel_ci8_tlut, line 169, the mask
       at line 173), and exchanges its 32-bit halves on odd rows of T (line 176): a texel past the line reads the next
       row's bytes, with its own row's swap. */
    v->indexWrap |= triangle && indexed && tile->format == G_IM_FMT_CI && tile->size == G_IM_SIZ_8b &&
                    !tile->base && tile->line == 48 && tile->addressMode == 0x014060 &&
                    tile->left == 1026 && tile->top == 1026 && tile->right == 1198 && tile->bottom == 1150;
    /* The tile of the multiplayer Tank match (a recording, picture tasks 13,744 to 13,747 and on) reads in the
       same way (the cases layout-tankci8clamp-*): the clamp and mask 6 of the Cog Land tile above with line 64 bytes and
       the extent 256.5 to 319.5 by 256.5 to 288.5, after a block of 1,056 16-bit texels (2,112 bytes, 33 rows of 64).
       Its clamped row 32 passes 2,048 bytes. paraLLEl-RDP clamps T to the extent before the mask
       (parallel-rdp/shaders/texture.h: clamp_and_shift_coord, line 317, at lines 502 and 503), and keeps the TLUT
       texel's byte to 2 KiB (sample_texel_ci8_tlut, line 169, the mask at line 173): row 32 reads the bytes of row 0. */
    v->indexWrap |= triangle && indexed && tile->format == G_IM_FMT_CI && tile->size == G_IM_SIZ_8b &&
                    !tile->base && tile->line == 64 && tile->addressMode == 0x098260 &&
                    tile->left == 1026 && tile->top == 1026 && tile->right == 1278 && tile->bottom == 1154;
    /* The strips of Windy to Barn Boys task 48,155, read by a point-sampled sprite rectangle:
       RGBA16 at base 0, a clamp and mask 0 on both axes, from 0.0, with the extent along S one texel past the
       line: 0.0 to 256.0 by 0.0 to 8.0 with line 512 bytes (the cases strip257-*), and 0.0 to 36.0 by 0.0 to
       54.0 with line 72 bytes (strip37-*). Their clamped rows pass the line, and row 8 of the first passes
       4 KiB. paraLLEl-RDP computes an RGBA16 texel's byte as base + line * T + 2 * S, kept to 4 KiB, and
       exchanges its 32-bit halves on odd rows of T (parallel-rdp/shaders/texture.h, sample_texel_rgba16, lines
       274 to 282). */
    /* The HUD strip of a multiplayer recording (picture tasks 2,000 to 2,005 and on) reads in the
       same way (the cases strip233-*): RGBA16 at base 0 with line 464 bytes, a clamp and mask 0 on both axes, and
       the extent 0.0 to 232.0 by 0.0 to 8.0. Its clamped rows of 233 texels pass the line, and row 8 passes 4 KiB. The
       strip's last band of 2 rows (the cases strip233r2-*) has the extent 0.0 to 232.0 by 0.0 to 2.0: its clamped
       rows pass the line, and its clamped row 2 is a row of texture memory that the band's load does not write. */
    v->texelWrap = kind == TILE_POINT_SPRITE && rgba && tile->size == G_IM_SIZ_16b && !tile->base &&
                   tile->addressMode == 0x080200 && !tile->left && !tile->top &&
                   ((tile->line == 512 && tile->right == 1024 && tile->bottom == 32) ||
                    (tile->line == 72 && tile->right == 144 && tile->bottom == 216) ||
                    (tile->line == 464 && tile->right == 928 && (tile->bottom == 32 || tile->bottom == 8)));
    if (!v->indexWrap && !v->texelWrap &&
        (rowBytes > tile->line || tile->base + (height-1)*tile->line + rowBytes > limit)) {
        return "color tile bounds";
    }
    unsigned marked = 0;
    for (u32 y = 0; y < height; y++) {
        for (u32 x = 0; x < rowBytes; x += 8) {
            u32 word = ((tile->base + y*tile->line+x) & (v->indexWrap ? limit-1 : v->texelWrap ? 4095 : ~0u))/8;
            if (!texture->loaded[word] || (v->splitBanks && !texture->loaded[word+256])) return "unloaded RGBA texels";
            marked |= texture->unknown[word] | (v->splitBanks ? texture->unknown[word+256] : 0);
        }
    }
    v->data = texture->memory + tile->base;
    /* With marked bytes in the tile's own words, each sample checks the bytes that it reads. A mark elsewhere, or a
       palette (checked above), changes nothing for this tile. */
    v->memory = texture->memory;
    v->unknown = marked ? texture->unknown : NULL;
    v->unknownSamples = 0;
    v->stride = tile->line;
    v->originS = (s32)tile->left * 8;
    v->originT = (s32)tile->top * 8;
    return NULL;
}

const char *port_textureRGBATile(const PortTexture *texture, unsigned index, unsigned lookup, PortRGBATile *view) {
    return colorTile(texture, index, lookup, TILE_RECTANGLE, view);
}

const char *port_textureTriangleTile(const PortTexture *texture, unsigned index, unsigned lookup, PortRGBATile *view) {
    return colorTile(texture, index, lookup, TILE_TRIANGLE, view);
}

const char *port_textureSpriteTile(const PortTexture *texture, unsigned index, unsigned lookup, int point,
                                   PortRGBATile *view) {
    return colorTile(texture, index, lookup, point ? TILE_POINT_SPRITE : TILE_RECTANGLE, view);
}

static u32 expand5(u32 value) {
    return (value << 3) | (value >> 2);
}

/* A sample read count bytes at p: count it if any of them is marked unknown. The view's count is the one
   value that a sample changes. */
static void sampled(const PortRGBATile *v, const u8 *p, unsigned count) {
    u32 at = (u32)(p - v->memory);
    for (unsigned i = 0; i < count; i++, at++)
        if (v->unknown[(at & 4095) / 8] & (1u << (at & 7))) ((PortRGBATile *)v)->unknownSamples++;
}

/* The texel column of S: clamped, masked and mirrored. */
static inline u32 texelColumn(const PortRGBATile *v, s32 s) {
    if (v->clampS) s = s < 0 ? 0 : s > (s32)v->lastS ? (s32)v->lastS : s;
    u32 x = (u32)s & v->maskS;
    if (v->mirrorS && ((u32)s & (v->maskS+1))) x = v->maskS-x;
    return x;
}

/* The texel row of T, as texelColumn. */
static inline u32 texelRow(const PortRGBATile *v, s32 t) {
    if (v->clampT) t = t < 0 ? 0 : t > (s32)v->lastT ? (s32)v->lastT : t;
    u32 y = (u32)t & v->maskT;
    if (v->mirrorT && ((u32)t & (v->maskT+1))) y = v->maskT-y;
    return y;
}

/* The texel at column x and row y. */
static inline u32 texelAt(const PortRGBATile *v, u32 x, u32 y) {
    u32 row = y*v->stride, swap = (y & 1)*4;
    const u8 *p;
    if (!v->palette && v->fourBit) {
        if (v->unknown) sampled(v, &v->data[row+((x/2)^swap)], 1);
        u32 byte=v->data[row+((x/2)^swap)], nibble=(x&1) ? byte&15 : byte>>4;
        if (v->format==G_IM_FMT_CI) return nibble*0x01010101u;
        if (v->format!=G_IM_FMT_IA) return nibble*17*0x01010101u;
        u32 i=nibble>>1;
        return ((i<<5)|(i<<2)|(i>>1))*0x01010100u + (nibble&1)*255;
    }
    if (!v->palette && v->size==G_IM_SIZ_8b) {
        if (v->unknown) sampled(v, &v->data[row+(x^swap)], 1);
        u32 value=v->data[row+(x^swap)];
        if (v->format!=G_IM_FMT_IA) return value*0x01010101u;
        return (value>>4)*17*0x01010100u + (value&15)*17;
    }
    if (v->palette) {
        u32 at = row + ((v->fourBit ? x/2 : x) ^ swap);
        if (v->unknown) sampled(v, &v->data[v->indexWrap ? at & 2047 : at], 1);
        u32 index = v->data[v->indexWrap ? at & 2047 : at];
        if (v->fourBit) index = (x & 1) ? index & 15 : index >> 4;
        p = v->palette + 8*index;
    } else {
        p = v->data + (v->texelWrap ? (row + ((x*2) ^ swap)) & 4095 : row + ((x*2) ^ swap));
    }
    if (v->unknown) {
        sampled(v, p, 2);
        if (v->splitBanks) sampled(v, p + 2048, 2);
    }
    if (!v->palette && v->format==G_IM_FMT_IA) return p[0]*0x01010100u+p[1];
    if (v->splitBanks) return ((u32)p[0] << 24) | ((u32)p[1] << 16) | (p[2048] << 8) | p[2049];
    u32 color = (p[0] << 8) | p[1];
    return (expand5(color >> 11) << 24) | (expand5((color >> 6) & 31) << 16) |
           (expand5((color >> 1) & 31) << 8) | ((color & 1) * 255);
}

static u32 rgbaTexel(const PortRGBATile *v, s32 s, s32 t) {
    return texelAt(v, texelColumn(v, s), texelRow(v, t));
}

/* The tile's shift and origin applied to S and T. */
static void tileCoordinates(const PortRGBATile *v, s32 *s, s32 *t) {
    *s = (v->shiftS <= 10 ? *s >> v->shiftS : (s16)((u32)*s << (16-v->shiftS))) - v->originS;
    *t = (v->shiftT <= 10 ? *t >> v->shiftT : (s16)((u32)*t << (16-v->shiftT))) - v->originT;
}

u32 port_textureRGBAPoint(const PortRGBATile *v, s32 s, s32 t) {
    tileCoordinates(v, &s, &t);
    return rgbaTexel(v, s >> 5, t >> 5);
}

u32 port_textureRGBASample(void *context, unsigned tile, s32 s, s32 t) {
    const PortRGBATile *v = context;
    (void)tile;
    tileCoordinates(v, &s, &t);
    s32 x = s >> 5, y = t >> 5, u = s & 31, w = t & 31;
    /* Each column and row once: the three texels share them. */
    u32 x0 = texelColumn(v, x), x1 = texelColumn(v, x+1), y0 = texelRow(v, y), y1 = texelRow(v, y+1);
    u32 b = texelAt(v, x1, y0), c = texelAt(v, x0, y1);
    u32 a;
    if (u + w >= 32) {
        a = texelAt(v, x1, y1);
        u32 tmp = b; b = c; c = tmp;
        u = 32 - u;
        w = 32 - w;
    } else {
        a = texelAt(v, x0, y0);
    }
    u32 color = 0;
    for (int shift = 0; shift < 32; shift += 8) {
        s32 ca = (a >> shift) & 255, cb = (b >> shift) & 255, cc = (c >> shift) & 255;
        color |= (u32)(ca + ((u*(cb-ca) + w*(cc-ca) + 16) >> 5)) << shift;
    }
    return color;
}
