#ifndef PORT_PICTURE_TEXTURE_H
#define PORT_PICTURE_TEXTURE_H

#include <ultra64.h>

typedef struct {
    u32 format, size, line, base, addressMode;
    u32 left, top, right, bottom;
    int sized;
} PortTile;

typedef struct {
    u8 memory[4096], loaded[512]; /* One flag per eight-byte TMEM word. */
    /* One bit per TMEM byte (bit b of unknown[w] is byte 8w + b): a byte that a LOADTILE read from past the end
       of its source surface (picture_texture.c). Every later load of the byte clears it. Any sample of a marked
       byte stops by name. anyUnknown is set once a byte is marked. */
    u8 unknown[512];
    int anyUnknown;
    PortTile tiles[8];
    u32 address, format, size, width; /* width: the image's width in texels */
    int haveImage;
} PortTexture;

typedef struct {
    const u8 *data;
    u32 stride, lastS, lastT;
} PortI8Tile;

/* The stop of a sample of a TMEM byte that a LOADTILE read from past the end of its source surface. */
#define PORT_TEXTURE_UNKNOWN "texel loaded from past the surface"
/* Whether any of count TMEM bytes from byte is marked unknown. */
int port_textureUnknown(const PortTexture *texture, u32 byte, u32 count);

/* XOR masks for byte addresses in raw data and little-endian host surfaces. */
enum PortTextureByteXor { PORT_TEXTURE_RAW = 0, PORT_TEXTURE_NATIVE16 = 1, PORT_TEXTURE_NATIVE32 = 3 };

void port_textureTile(PortTexture *texture, u32 w0, u32 w1);
void port_textureSize(PortTexture *texture, u32 w0, u32 w1);
void port_textureImage(PortTexture *texture, u32 w0, u32 w1);
/* The bytes of the source that a load command reads. */
u32 port_textureLoadBytes(const PortTexture *texture, u32 w0, u32 w1, enum PortTextureByteXor byteXor);
/* The bytes that a LOADTILE's last row may read past the end of its source (picture_texture.c). */
enum { PORT_TEXTURE_PAST_BYTES = 4 };
/* The checks of a LOADTILE (port_textureLoad), with available bytes of source from the image address. NULL if the
   load passes. */
const char *port_textureLoadTileCheck(const PortTexture *texture, u32 w0, u32 w1, u32 available);
const char *port_textureLoad(PortTexture *texture, u32 w0, u32 w1, const u8 *source, u32 available, enum PortTextureByteXor byteXor);
const char *port_textureI8Tile(const PortTexture *texture, unsigned index, PortI8Tile *view);
u32 port_textureI8Sample(const PortI8Tile *view, s32 s, s32 t);

typedef struct {
    const u8 *data;
    u32 stride, maskS, maskT, lastS, lastT;
    int clampS, clampT, mirrorS, mirrorT, splitBanks, fourBit;
    unsigned shiftS, shiftT;
    unsigned format, size;
    const u8 *palette;
    s32 originS, originT;
    int indexWrap; /* index reads wrap within the low 2 KiB of texture memory (picture_texture.c) */
    int texelWrap; /* RGBA16 texel reads wrap within the 4 KiB of texture memory (picture_texture.c) */
    /* With marked TMEM bytes in the tile's words (else unknown is NULL): the texture memory and its marks, and the
       count of samples that read a marked byte (PORT_TEXTURE_UNKNOWN). The draw stops by that name when the count is
       not 0. */
    const u8 *memory, *unknown;
    int unknownSamples;
} PortRGBATile;

/* RGBA16 and split-bank RGBA32 with the three-point filter. Coordinates have five fractional bits. */
const char *port_textureRGBATile(const PortTexture *texture, unsigned index, unsigned lookup, PortRGBATile *view);
/* The same for a triangle. It also reads the one measured unmasked layout as a clamp (picture_texture.c). */
const char *port_textureTriangleTile(const PortTexture *texture, unsigned index, unsigned lookup, PortRGBATile *view);
/* The same for a sprite rectangle. With point sampling (point nonzero), it also reads the one measured unmasked
   RGBA16 layout, at whole-texel origins, as a clamp. */
const char *port_textureSpriteTile(const PortTexture *texture, unsigned index, unsigned lookup, int point,
                                   PortRGBATile *view);
u32 port_textureRGBASample(void *context, unsigned tile, s32 s, s32 t);
/* Point sampling (G_TF_POINT): the texel that holds S and T, without the filter. */
u32 port_textureRGBAPoint(const PortRGBATile *view, s32 s, s32 t);

#endif
