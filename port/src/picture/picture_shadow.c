#include "picture_shadow.h"

/* Shadow color images are CI8. The next pass reads these same bytes as I8.
   The game uses integral coordinates, including the lower-right fill pixel. */
static const char *rectangle(const PortShadowSurface *surface, u32 w0, u32 w1, int fill,
                             u32 *left, u32 *top, u32 *right, u32 *bottom) {
    if (!surface->pixels || ((w0 | w1) & 0x003003)) return "shadow rectangle state";
    *left = (w1 >> 14) & 1023;
    *top = (w1 >> 2) & 1023;
    *right = ((w0 >> 14) & 1023) + fill;
    *bottom = ((w0 >> 2) & 1023) + fill;
    if (*left < surface->left) *left = surface->left;
    if (*top < surface->top) *top = surface->top;
    if (*left >= surface->right) *right = *left;
    else if (*right > surface->right + fill) *right = surface->right + fill;
    if (*bottom > surface->bottom) *bottom = surface->bottom;
    if (*left < *right && *top < *bottom && (*right > PORT_SHADOW_SIDE || *bottom > PORT_SHADOW_SIDE))
        return "shadow rectangle bounds";
    return NULL;
}

static void writeIntensity(const PortShadowSurface *surface, u32 x, u32 y, u8 value) {
    u8 *pixel = &surface->pixels[y * PORT_SHADOW_SIDE + x];
    if (surface->written) surface->written(pixel, 1);
    if (*pixel != value) {
        if (surface->changed) surface->changed(surface->context, x, y, pixel, *pixel, value);
        *pixel = value;
    }
}

const char *port_shadowClear(const PortShadowSurface *surface, u32 w0, u32 w1, u32 fill) {
    u32 left, top, right, bottom;
    const char *error = rectangle(surface, w0, w1, 1, &left, &top, &right, &bottom);
    if (error) return error;
    if (fill != 0xffffffffu) return "shadow clear color";
    for (u32 y=top; y<bottom; y++) {
        for (u32 x=left; x<right; x++) writeIntensity(surface, x, y, 0xf8);
    }
    return NULL;
}

static u32 texel(const u8 *memory, u32 x, u32 y) {
    y &= PORT_SHADOW_SIDE - 1;
    return memory[y * PORT_SHADOW_SIDE + ((x & (PORT_SHADOW_SIDE-1)) ^ ((y & 1)*4))];
}

const char *port_shadowSoften(const PortShadowSurface *surface, const PortTexture *texture,
                              u32 w0, u32 w1, u32 st, u32 step) {
    static const u8 dither[4][4] = {
        {0, 6, 1, 7}, {4, 2, 5, 3}, {3, 5, 2, 4}, {7, 1, 6, 0}
    };
    u32 left, top, right, bottom;
    const char *error = rectangle(surface, w0, w1, 0, &left, &top, &right, &bottom);
    if (error) return error;
    const PortTile *tile = &texture->tiles[(w1 >> 24) & 7];
    /* In average mode a half-texel in each direction selects all four texels.
       The load tile has already copied the surface into TMEM for this pass. */
    if (st != 0x00100010 || step != 0x04000400 || !tile->sized || tile->format != G_IM_FMT_I ||
        tile->size != G_IM_SIZ_8b || tile->line != PORT_SHADOW_SIDE || tile->base ||
        tile->left || tile->top || tile->right != 252 || tile->bottom != 252 ||
        tile->addressMode != 0x018060) return "shadow softening tile";
    for (unsigned i=0; i<sizeof(texture->loaded); i++) {
        if (!texture->loaded[i]) return "unloaded shadow texels";
    }
    if (port_textureUnknown(texture, 0, sizeof(texture->memory))) return PORT_TEXTURE_UNKNOWN;
    u32 originX = (w1 >> 14) & 1023, originY = (w1 >> 2) & 1023;
    for (u32 y=top; y<bottom; y++) {
        u32 t = y - originY;
        for (u32 x=left; x<right; x++) {
            u32 s = x - originX;
            u32 value = (texel(texture->memory,s,t) + texel(texture->memory,s+1,t) +
                         texel(texture->memory,s,t+1) + texel(texture->memory,s+1,t+1) + 2) >> 2;
            if ((value & 7) > dither[y & 3][x & 3]) value = value < 248 ? (value & ~7u) + 8 : 255;
            writeIntensity(surface, x, y, (u8)value);
        }
    }
    return NULL;
}
