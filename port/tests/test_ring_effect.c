/* effect_newRingEffect puts the segment directions and two vertex buffers behind the RadialEffect header. With the
   32-bit offsets, the first vertex buffer overlaps the last five directions at 64 bits. So the first draw destroys
   those directions while it uses them. The test draws from both buffers and compares each ring point with the
   circle. It reads the vertex addresses from the display list, so it links without PIE. The 32-bit builds pass
   either way. */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "conker/actor.h"
#include "conker/camera.h"
#include "conker/effect.h"
#include "conker/game.h"
#include "conker/particle.h"
#include "conker/texture.h"
#include "conker/view.h"

#define SEGMENTS 16
#define GUARD 0xA5

static union {
    f64 align;
    u8 bytes[0x2000];
} block;
static s32 blockSize;
static Gfx list[1024];

s32 gFrameTicks, gCurrentView;
f32 gFrameDelta;
u8 gDrawBufferIndex;
Mtx gIdentityMtx;
const RenderModePair gEffectRenderModes[28];
static s32 noTexture;
TextureDesc gEffectTextures[207];

void *effect_newObject(s32 type, s32 objects, s32 size, s32 align, s32 owner, s32 mode) {
    (void)type, (void)objects, (void)align, (void)owner, (void)mode;
    memset(block.bytes, GUARD, sizeof(block.bytes));
    blockSize = size;
    return block.bytes;
}
Gfx *math_gfxUpdateGeometryMode(Gfx *gfx, s32 a, s32 b) { (void)a, (void)b; return gfx; }
Gfx *math_gfxSetEnvColor(Gfx *gfx, s32 r, s32 g, s32 b, s32 a, u8 *s) { (void)r, (void)g, (void)b, (void)a, (void)s; return gfx; }
Gfx *math_gfxSetPrimColor(Gfx *gfx, s32 m, s32 l, s32 r, s32 g, s32 b, s32 a, u8 *s) {
    (void)m, (void)l, (void)r, (void)g, (void)b, (void)a, (void)s;
    return gfx;
}
Gfx *math_gfxSetOtherMode(Gfx *gfx, s32 h, s32 l, u8 *s) { (void)h, (void)l, (void)s; return gfx; }
Gfx *particle_setCombineMode(Gfx *gfx, u8 c, u8 *s) { (void)c, (void)s; return gfx; }
void particle_getDepthTint(f32 z, f32 *r, f32 *g, f32 *b) { (void)z; *r = *g = *b = 0.0f; }
s32 texture_getAddress(s32 index, s32 *size, s32 lifetime, s32 count) { (void)index, (void)lifetime, (void)count; *size = 0; return 0; }

/* The callbacks of the update. The ring of the test has none, so none of these runs. */
Camera *camera_global_Cameras;
Actor movement_obj[26];
u32 math_random(void) { return 0; }
f32 math_randomFloat(void) { return 0.0f; }
f32 math_cosBinAngleMasked(u8 angle) { (void)angle; return 0.0f; }
void math_dirFromBinAngles(s16 yaw, s16 pitch, f32 length, Vec3f *out) { (void)yaw, (void)pitch, (void)length, (void)out; }
s32 actor_hitScripted(Actor *victim, s32 flags, u16 angle, s32 slot) { (void)victim, (void)flags, (void)angle, (void)slot; return 0; }
void effect_destroyObject(void *obj) { (void)obj; }
void *particle_newModelParticle(ParticleSpawn *spawn, s32 lights, s32 mask, s32 extra, u8 owner, s32 list2) {
    (void)spawn, (void)lights, (void)mask, (void)extra, (void)owner, (void)list2;
    return NULL;
}
void *particle_newOwnedSpriteParticle(ParticleDesc *desc, u8 kind, s32 size, u8 owner, s32 list2) {
    (void)desc, (void)kind, (void)size, (void)owner, (void)list2;
    return NULL;
}

/* Returns the number of ring points that are not on the circle. */
static int draw(RadialEffect *effect, const RadialEffectDef *def, f32 radius) {
    Gfx *end = effect_drawRingEffect(list, effect, 0);
    int segment = 0, wrong = 0;

    for (Gfx *g = list; g < end; g++) {
        if (g->words.w0 >> 24 != 0x01) { /* G_VTX of F3DEX2: the last segment's 5 points, then this segment's */
            continue;
        }
        const Vtx *point = (const Vtx *)(size_t)g->words.w1 + 5;
        f32 angle = (f32)(++segment % SEGMENTS) * 6.28318548f / SEGMENTS;
        f32 x = def->pos.x + radius * sinf(angle), z = def->pos.z + radius * cosf(angle);

        wrong += fabsf(point->v.ob[0] - x) > 1.5f || fabsf(point->v.ob[2] - z) > 1.5f;
    }
    return segment == SEGMENTS ? wrong : -1;
}

int main(void) {
    RadialEffectDef def;
    RadialEffect *effect;
    int failed = 0;

    gEffectTextures[67].addr = (u32)(size_t)&noTexture;
    memset(&def, 0, sizeof(def));
    def.pos.x = 100.0f;
    def.pos.z = -200.0f;
    def.speed = 400.0f;
    def.count = SEGMENTS;
    def.remaining = 50;
    def.growUntil = 100;
    def.emitCallback = def.checkCallback = def.updateCallback = -1;
    gFrameTicks = 2;
    gFrameDelta = 1.0f;
    effect = effect_newRingEffect(&def, 0, 0xFF, 1);
    effect_updateRingEffect(effect); /* the radius grows to 400 */

    for (int buffer = 0; buffer < 2; buffer++) {
        int wrong;

        gDrawBufferIndex = buffer;
        wrong = draw(effect, &def, 400.0f);
        if (wrong != 0) {
            fprintf(stderr, "draw into buffer %d: %d of %d ring points are not on the circle\n", buffer, wrong, SEGMENTS);
            failed = 1;
        }
    }
    for (unsigned i = (unsigned)blockSize; i < sizeof(block.bytes); i++) {
        if (block.bytes[i] != GUARD) {
            fprintf(stderr, "byte 0x%X behind the 0x%X-byte object was written\n", i, (unsigned)blockSize);
            return 1;
        }
    }
    return failed;
}
