#ifndef PORT_PICTURE_ASSETS_H
#define PORT_PICTURE_ASSETS_H

#include <ultra64.h>

/* Bytes remaining in a recognized linked graphics object at this host address.
   Dynamic game allocations live in emulated RAM and are resolved by the walker. */
u32 port_pictureAssetBytes(u32 address);
u32 port_effectAssetBytes(u32 address);
/* Bytes remaining in the current CPU-generated RGBA32 gradient. */
u32 port_pictureGradientBytes(u32 address);
u32 port_pictureRowCapacity(const u16 *pixels);
/* The z row buffer of camera i, or NULL if the screen layout has no such camera. */
u16 *port_pictureRowBuffer(int i);
int port_pictureUcode(const u64 *text, const u64 *data);

#endif
