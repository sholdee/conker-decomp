#include "../src/picture/picture_shadow.h"
#include <stdio.h>

#define CHECK(condition) do { if (!(condition)) { fprintf(stderr, "line %d: %s\n", __LINE__, #condition); return 1; } } while (0)

static int loadTile(PortTexture *texture, const u8 *pixels) {
    port_textureImage(texture, 0xfd900000, 0);
    port_textureTile(texture, 0xf5900000, 0x07018060);
    const char *err = port_textureLoad(texture, 0xf3000000, 0x077ff100, pixels, PORT_SHADOW_BYTES, 0);
    port_textureTile(texture, 0xf5881000, 0x00018060);
    port_textureSize(texture, 0xf2000000, 0x000fc0fc);
    return err == NULL;
}

/* Stale picture memory: the written hook sees each store, also of an unchanged value. */
static unsigned stores;
static void countStores(const void *at, unsigned bytes) {
    (void)at;
    if (bytes == 1) stores++;
}

static void countWrites(void *context, unsigned x, unsigned y, u8 *pixel, u8 oldValue, u8 newValue) {
    unsigned *writes = context;
    if (x < 64 && y < 64 && *pixel == oldValue && oldValue != newValue) (*writes)++;
}

int main(void) {
    u8 guarded[PORT_SHADOW_BYTES + 2];
    for (unsigned i=0; i<sizeof(guarded); i++) guarded[i] = 0x33;
    unsigned writes = 0;
    PortShadowSurface surface = {guarded + 1, 0, 0, 65, 65, countWrites, &writes, NULL};
    CHECK(port_shadowClear(&surface, 0xf60fc0fc, 0, 0xffffffff) == NULL);
    CHECK(writes == PORT_SHADOW_BYTES && guarded[0] == 0x33 && guarded[sizeof(guarded)-1] == 0x33);
    for (unsigned i=0; i<PORT_SHADOW_BYTES; i++) CHECK(surface.pixels[i] == 248);
    writes = 0;
    surface.written = countStores;
    CHECK(port_shadowClear(&surface, 0xf60fc0fc, 0, 0xffffffff) == NULL);
    CHECK(writes == 0 && stores == PORT_SHADOW_BYTES);
    surface.written = NULL;
    CHECK(port_shadowClear(&surface, 0xf61000fc, 0, 0xffffffff) != NULL);
    for (unsigned y=0; y<64; y++) {
        for (unsigned x=0; x<64; x++) surface.pixels[y*64+x] = x <= 29 && y <= 29 ? 248 : 0;
    }
    PortTexture texture = {0};
    CHECK(loadTile(&texture, surface.pixels));
    surface.left = surface.top = 1;
    surface.right = surface.bottom = 63;
    CHECK(port_shadowSoften(&surface, &texture, 0xe40fc0fc, 0, 0x00100010, 0x04000400) == NULL);
    CHECK(surface.pixels[29*64+29] == 64);  /* One of four contributing texels is white. */
    CHECK(surface.pixels[29*64+28] == 124);
    CHECK(surface.pixels[29*64+27] == 128); /* Same average. The dither threshold changes. */
    CHECK(surface.pixels[28*64+28] == 248 && surface.pixels[30*64+29] == 0);
    CHECK(surface.pixels[29] == 248 && surface.pixels[29*64] == 248); /* Scissored borders. */
    CHECK(loadTile(&texture, surface.pixels)); /* The second pass reads the first pass's writes. */
    CHECK(port_shadowSoften(&surface, &texture, 0xe40fc0fc, 0, 0x00100010, 0x04000400) == NULL);
    CHECK(surface.pixels[29*64+29] == 16);
    CHECK(surface.pixels[28*64+28] == 144);
    texture.loaded[511] = 0;
    CHECK(port_shadowSoften(&surface, &texture, 0xe40fc0fc, 0, 0x00100010, 0x04000400) != NULL);
    CHECK(guarded[0] == 0x33 && guarded[sizeof(guarded)-1] == 0x33);
    return 0;
}
