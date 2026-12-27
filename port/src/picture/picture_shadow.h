#ifndef PORT_PICTURE_SHADOW_H
#define PORT_PICTURE_SHADOW_H

#include "picture_texture.h"

enum { PORT_SHADOW_SIDE = 64, PORT_SHADOW_BYTES = PORT_SHADOW_SIDE * PORT_SHADOW_SIDE };

typedef struct {
    u8 *pixels;
    u32 left, top, right, bottom; /* Whole-pixel scissor, exclusive right and bottom. */
    void (*changed)(void *context, unsigned x, unsigned y, u8 *pixel, u8 oldValue, u8 newValue);
    void *context;
    /* Stale picture memory: called for each pixel store. NULL unless the trap is armed. */
    void (*written)(const void *at, unsigned bytes);
} PortShadowSurface;

int port_shadowTarget(u32 address, u32 cimg);
u32 port_shadowAssetBytes(u32 address);
const char *port_shadowClear(const PortShadowSurface *surface, u32 w0, u32 w1, u32 fill);
const char *port_shadowSoften(const PortShadowSurface *surface, const PortTexture *texture,
                              u32 w0, u32 w1, u32 st, u32 step);

#endif
