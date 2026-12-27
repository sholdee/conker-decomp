#ifndef PORT_PICTURE_SPRITE_H
#define PORT_PICTURE_SPRITE_H
#include "picture_texture.h"
#include "raster.h"

/* 1 + the index of the measured pair of othermode and combiner words, or 0. */
int port_spriteAccepts(const PortRaster *r);
/* 1 if r has a measured pair (port_spriteAccepts) that is measured over the format of the texture's tile. */
int port_spriteTileAccepts(const PortRaster *r, const PortTexture *texture, unsigned tile);
/* 1 if this file reads every operand of r's combiner cycles in r's cycle
   type. A second cycle that does more than pass COMBINED reads only
   COMBINED, PRIMITIVE, ENVIRONMENT and the constants. */
int port_spriteCombinerReadable(const PortRaster *r);
/* Draws one texture rectangle (the RDP words of G_TEXRECT and its two
   halves) in a measured one-cycle mode. z is the primitive depth. */
const char *port_spriteRectangle(PortRaster *r, const PortTexture *texture, unsigned z,
                                 u32 w0, u32 w1, u32 st, u32 step);
/* 1 + the index of the measured fill rectangle pair (G_FILLRECT outside the fill cycle) of othermode and combiner
   words, or 0. */
int port_spriteFillAccepts(const PortRaster *r);
/* Sets r's othermode and combiner words to the measured fill rectangle pair at index and returns 1, or returns 0
   past the end of the list (for the tests). */
int port_spriteFillPair(unsigned index, PortRaster *r);
/* Draws one fill rectangle (the RDP words of G_FILLRECT) in such a pair: a texture rectangle with S, T and the
   steps at 0, whose combiner reads no texel. */
const char *port_spriteFillRectangle(PortRaster *r, const PortTexture *texture, unsigned z, u32 w0, u32 w1);
#endif
