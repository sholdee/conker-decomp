/* Link these observers to the software and play programs only for the handoff test.
   Write the ordered reads with their STATE and task numbers. No game addresses go
   into the digest. The stale trap still covers every read by the game itself. */
#include <ultra64.h>
#include <stdint.h>
#include <string.h>
#include "conker/camera.h"
#include "conker/flare.h"
#include "conker/screen.h"
#include "conker/sight.h"
#include "conker/view.h"
#include "port/host.h"
#include "../src/replay/avout.h"
#include "../src/picture/picture_texture.h"
#include "../src/replay/stale.h"

extern u16 *gFramebuffers[2], *gZBuffer;
extern u16 gProbeZSamples[3][4], gProbeColourSamples[3][4];
static unsigned task;

static unsigned size(void) {
    return (unsigned)gScreenWidth * (unsigned)gScreenHeight * 2;
}

static void sample(const char *site, unsigned arg, const void *data, unsigned bytes) {
    const u8 *p = data;
    uint64_t hash = 14695981039346656037ull;
    port_staleSuspend();
    for (unsigned i = 0; i < bytes; i++) hash = (hash ^ p[i]) * 1099511628211ull;
    port_staleResume();
    /* A fixed record lets the comparison stream large traces and name the first difference. */
    static int fd = -1;
    if (fd < 0) {
        const char *path = host_getenv("PORT_READ_LOG");
        if (!path || (fd = host_fileOpen(path, 1)) < 0) port_fatal("cannot open PORT_READ_LOG");
    }
    struct {
        char site[16];
        u32 state, task, arg, bytes;
        uint64_t hash;
    } record = {{0}, port_oracleFrameCount(), task, arg, bytes, hash};
    memcpy(record.site, site, strlen(site));
    if (host_fileWrite(fd, &record, sizeof(record)) != sizeof(record)) port_fatal("read log write failed");
}

void probeAudio(const void *audio, unsigned bytes) {
    sample("audio", 0, audio, bytes);
}

void probeCompletion(void) {
    sample("done", 0, NULL, 0);
}

void __real_port_liveVI(u32 field, u32 host, int black);
void __wrap_port_liveVI(u32 field, u32 host, int black) {
    unsigned slot = !host ? 0 : host == (uintptr_t)gFramebuffers[0] ? 1 : 2;
    slot |= !!black << 2;
    sample("field", field, &slot, sizeof(slot));
    __real_port_liveVI(field, host, black);
}

void __real_port_pictureTask(const OSTask *t);
void __wrap_port_pictureTask(const OSTask *t) {
    task++;
    sample("task", t->t.data_size, NULL, 0);
    __real_port_pictureTask(t);
}

void __real_flare_sampleDepths(void);
void __wrap_flare_sampleDepths(void) {
    sample("flare", 0, gZBuffer, size());
    __real_flare_sampleDepths();
    for (LensFlare *flare = gLensFlares; flare; flare = flare->next) {
        if (flare->screenX >= 0 && flare->screenX < gScreenWidth &&
            flare->screenY >= 0 && flare->screenY < gScreenHeight) {
            unsigned at = (s32)flare->screenX + (s32)flare->screenY * gScreenWidth;
            sample("flare-sample", at, &flare->zbufSample, sizeof(flare->zbufSample));
        }
    }
}

void __real_flare_sampleGlowDepths(void);
void __wrap_flare_sampleGlowDepths(void) {
    sample("glow", 0, gZBuffer, size());
    __real_flare_sampleGlowDepths();
}

Gfx *__real_flare_runProbes(Gfx *gfx, s32 view);
Gfx *__wrap_flare_runProbes(Gfx *gfx, s32 view) {
    if (!view) {
        sample("probe-depth", 0, gProbeZSamples, sizeof(gProbeZSamples));
        sample("probe-color", 0, gProbeColourSamples, sizeof(gProbeColourSamples));
    }
    return __real_flare_runProbes(gfx, view);
}

/* camera_scanZRow and its caller share a file, so --wrap cannot intercept the
   call. Between camera_clearZRow and the scan, the only external call is
   view_projectPoint. The bounds test after it sets HitsZBufferReadFlag. */
static Camera *occlusion;
static int projected;
void __real_camera_updateOcclusion(Camera *camera);
void __wrap_camera_updateOcclusion(Camera *camera) {
    occlusion = camera;
    projected = 0;
    __real_camera_updateOcclusion(camera);
    if (projected && camera->HitsZBufferReadFlag)
        sample("scan", camera->HitsZBufferRowIndex, NULL, 0);
    occlusion = NULL;
}

void __real_view_projectPoint(s16 view, f32 x, f32 y, f32 z, f32 *sx, f32 *sy, f32 *depth);
void __wrap_view_projectPoint(s16 view, f32 x, f32 y, f32 z, f32 *sx, f32 *sy, f32 *depth) {
    __real_view_projectPoint(view, x, y, z, sx, sy, depth);
    if (occlusion) {
        sample("row", view, occlusion->HitsZBufferHoriDataPtr, (unsigned)gScreenWidth * 2);
        projected = 1;
    }
}

void __real_screen_blurImage(u16 *image);
void __wrap_screen_blurImage(u16 *image) {
    sample("blur", 0, image, size());
    __real_screen_blurImage(image);
}

void port_needEffects(void *fb) __attribute__((weak));
void __real_colourfb_drawScreenEffects(void *fb);
void __wrap_colourfb_drawScreenEffects(void *fb) {
    if (port_needEffects) port_needEffects(fb);
    sample("effects", 0, fb, size());
    __real_colourfb_drawScreenEffects(fb);
}

void __real_sight_drawLens(SightLensObject *obj, u16 *fb);
void __wrap_sight_drawLens(SightLensObject *obj, u16 *fb) {
    sample("lens", 0, fb, size());
    __real_sight_drawLens(obj, fb);
}

void __real_screen_drawMosaic(MosaicEffect *effect, u16 *fb);
void __wrap_screen_drawMosaic(MosaicEffect *effect, u16 *fb) {
    sample("mosaic", 0, fb, size());
    __real_screen_drawMosaic(effect, fb);
}

void __real_particle_drawGreyscaleScreen(void *effect, u8 *fb);
void __wrap_particle_drawGreyscaleScreen(void *effect, u8 *fb) {
    sample("gray", 0, fb, size());
    __real_particle_drawGreyscaleScreen(effect, fb);
}

/* All four host-order surfaces use NATIVE16. Include the loads for echo,
   tint, pause and row copies. Keep the original walker's extent checks. */
const char *__real_port_textureLoad(PortTexture *, u32, u32, const u8 *, u32, enum PortTextureByteXor);
const char *__wrap_port_textureLoad(PortTexture *tex, u32 w0, u32 w1, const u8 *src, u32 available,
                                     enum PortTextureByteXor order) {
    if (order == PORT_TEXTURE_NATIVE16) {
        if (w0 >> 24 == G_LOADTILE) {
            unsigned x = (w0 >> 14) & 1023, right = (w1 >> 14) & 1023;
            for (unsigned y = (w0 >> 2) & 1023; x <= right && y <= ((w1 >> 2) & 1023); ++y) {
                unsigned at = (y * tex->width + x) * 2, n = (right - x + 1) * 2;
                if (at < available) sample("tile", at, src + at, n < available - at ? n : available - at);
            }
        } else {
            unsigned n = port_textureLoadBytes(tex, w0, w1, order);
            if (n <= available) sample("block", w0 >> 24, src, n);
        }
    }
    return __real_port_textureLoad(tex, w0, w1, src, available, order);
}
