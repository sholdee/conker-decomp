#include <ultra64.h>
#include "conker/actor.h"
#include "conker/collision.h"
#include "conker/effect.h"
#include "conker/game.h"
#include "conker/math.h"
#include "conker/particle.h"
#include "conker/prop.h"
#include "conker/sound.h"
#include "conker/sprite.h"
#include "version.h"

u8 gStyleEmitterTimers[4];

/* not referenced */
static const u8 D_800A6DF0[16] = {
    0xFF, 0x00, 0x00, 0xFF, 0xFF, 0x00, 0x00, 0xFF, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0x00, 0xFF, 0x00,
};

/* The intensity ramps of particle_updateStyleColorRamp: descending thresholds and the colour at each. */
static const u8 gStyleRampThresholds[12] = { 255, 40, 35, 30, 25, 20, 15, 0, 255, 40, 0, 0 };
static const u8 gStyleRampColors[12][3] = {
    { 0xFF, 0xFF, 0x00 }, { 0xFF, 0xFF, 0x00 }, { 0xFF, 0x80, 0x00 }, { 0xFF, 0x80, 0x00 },
    { 0xFF, 0x00, 0x00 }, { 0xFF, 0x00, 0x00 }, { 0xC0, 0x00, 0x00 }, { 0x80, 0x00, 0x00 },
    { 0x5A, 0x5A, 0x5A }, { 0x5A, 0x5A, 0x5A }, { 0x00, 0x00, 0x00 }, { 0x00, 0x00, 0x00 },
};

/* Emission segments of particle_updateSpriteEmitter by emitter->x: from (x, y, z), to (x, y, z), random z mask. */
static const s16 gSpriteEmitterSegments[6][7] = {
    { 0, 0, 34, 0, 0, 96, 0 },
    { 0, 0, 190, 0, 0, 0, 0 },
    { 0, 10, 20, 0, 10, 120, 0 },
    { 0, 0, -20, 0, 0, -128, 0 },
    { 0, 0, 0, 0, 0, 0, 0 },
    { 0, 50, -30, 0, -260, 390, 127 },
};

/* Render setup and teardown of the style particles (object types 18 and 103 of gObjectTypes). */
/* port: in a 64-bit build an address in a 32-bit word is not a link-time constant. port_fillStyleParticle writes these
   addresses at start-up, before any game code runs (phase 6, question 6) */
#ifdef NATIVE_PORT
Gfx gStyleParticleSetupDl[] = {
    gsSPDisplayList(0),
    gsDPSetCombineLERP(PRIMITIVE, ENVIRONMENT, TEXEL0, ENVIRONMENT, PRIMITIVE, 0, TEXEL0, 0,
                       PRIMITIVE, ENVIRONMENT, TEXEL0, ENVIRONMENT, PRIMITIVE, 0, TEXEL0, 0),
    gsDPSetRenderMode(G_RM_AA_ZB_XLU_SURF, G_RM_AA_ZB_XLU_SURF2),
    gsSPEndDisplayList(),
};
Gfx gStyleParticleEndDl[] = {
    gsSPDisplayList(0),
    gsSPEndDisplayList(),
};
void port_fillStyleParticle(void);
void port_fillStyleParticle(void) {
    gSPDisplayList(&gStyleParticleSetupDl[0], gSpriteRenderDl);
    gSPDisplayList(&gStyleParticleEndDl[0], gSpriteEndDl);
}
#else
Gfx gStyleParticleSetupDl[] = {
    gsSPDisplayList(gSpriteRenderDl),
    gsDPSetCombineLERP(PRIMITIVE, ENVIRONMENT, TEXEL0, ENVIRONMENT, PRIMITIVE, 0, TEXEL0, 0,
                       PRIMITIVE, ENVIRONMENT, TEXEL0, ENVIRONMENT, PRIMITIVE, 0, TEXEL0, 0),
    gsDPSetRenderMode(G_RM_AA_ZB_XLU_SURF, G_RM_AA_ZB_XLU_SURF2),
    gsSPEndDisplayList(),
};
Gfx gStyleParticleEndDl[] = {
    gsSPDisplayList(gSpriteEndDl),
    gsSPEndDisplayList(),
};
#endif

/* u8 tables indexed by a particle style */
struct StyleTable {
    u8 v[11];
};

void particle_tickStyleEmitterTimers(void) {
    s32 i;
    s32 intensity;

    for (i = 0; i < 4; i++) {
        if (gStyleEmitterTimers[i] < 0xFF) {
            intensity = gStyleEmitterTimers[i] + gFrameSteps;
            if (intensity > 0xFF) {
                intensity = 0xFF;
            }
            gStyleEmitterTimers[i] = intensity;
        }
    }
}

// matching: only a K&R definition makes IDO narrow the u8/s16 args by reloading them from the stack
void particle_newStyleParticle(x, y, z, texture, frame, r, g, b, alpha, envR, envG, envB, kind, velocityXHigh,
    velocityXLow, velocityZHigh, velocityZLow, xFraction, zFraction, unk2C, unk2D, unk2E, unk2F, scaleX, scaleY,
    lifetime, velocityY, isAlt, linkArg, owner, list)
    s16 x; s16 y; s16 z; u8 texture; u8 frame; u8 r; u8 g; u8 b; u8 alpha; u8 envR; u8 envG; u8 envB;
    u8 kind; u8 velocityXHigh; u8 velocityXLow; u8 velocityZHigh; u8 velocityZLow; u8 xFraction; u8 zFraction;
    u8 unk2C; u8 unk2D; u8 unk2E; u8 unk2F; s16 scaleX; s16 scaleY; u8 lifetime; s16 velocityY;
    s32 isAlt; s32 linkArg; u8 owner; s32 list;
{
    StyleParticle *particle;

#if VERSION >= VERSION_US
    particle = effect_newObject(isAlt != 0 ? OBJ_TYPE_67 : OBJ_TYPE_12, list, sizeof(StyleParticle), 0, owner, 1);
#else
    particle = effect_newObject(isAlt != 0 ? OBJ_TYPE_67 : OBJ_TYPE_12, list, sizeof(StyleParticle), 0, owner);
#endif
    if (particle != NULL) {
        particle->x = x;
        particle->y = y;
        particle->z = z;
        particle->texture = texture;
        particle->frame = frame;
        particle->r = r;
        particle->g = g;
        particle->b = b;
        particle->alpha = alpha;
        particle->envR = envR;
        particle->envG = envG;
        particle->envB = envB;
        particle->kind = kind;
        particle->scaleX = scaleX;
        particle->scaleY = scaleY;
        particle->lifetime = lifetime;
        particle->velocityY = velocityY;
        particle->yFraction = 0;
        particle->u.drift.velocityXHigh = velocityXHigh;
        particle->u.drift.velocityXLow = velocityXLow;
        particle->u.drift.velocityZHigh = velocityZHigh;
        particle->u.drift.velocityZLow = velocityZLow;
        particle->u.drift.xFraction = xFraction;
        particle->u.drift.zFraction = zFraction;
        particle->u.drift.unk2C = unk2C;
        particle->u.drift.unk2D = unk2D;
        particle->u.drift.unk2E = unk2E;
        particle->u.drift.unk2F = unk2F;
        if (linkArg != 0) {
            particle->link = collision_addTriggerVolume(-1, 0, linkArg, 20, 20, 20, 0, &particle->x, &particle->scaleX);
        } else {
            particle->link = NULL;
        }
    }
}

/* Update handlers by StyleParticle.kind (1 frees the particle), declared without a prototype. */
static s32 (*gStyleUpdateFuncs[])() = {
    particle_updateStyleColorRamp, particle_updateStylePulse, particle_updateStyleDrift, particle_updateStyleDamped, particle_updateStyleTint,
    particle_updateStyleAccelY, particle_updateStyleSlide, particle_updateStyleBounce, prop_updateStyleFadeGrow,
};

void particle_updateStyleParticle(StyleParticle *particle) {
    s32 value;
    TriggerVolume *link;

    value = particle->lifetime;
    if (value != 0) {
        value -= gFrameTicks;
        if (value < 0) {
            value = 0;
        }
        particle->lifetime = value;
    }
    if (gStyleUpdateFuncs[particle->kind](particle) == 1) {
        link = particle->link;
        if (link != NULL) {
            link->node.lifetime = 0;
        }
        effect_destroyObject(particle);
    } else {
        /* y is 8.8 fixed point with its fraction in yFraction */
        value = particle->y;
        value = (value << 8) + particle->yFraction;
        value += particle->velocityY * gFrameTicks;
        particle->y = value >> 8;
        particle->yFraction = value & 0xFF;
    }
}


Gfx *particle_drawStyleParticle(Gfx *gfx, StyleParticle *particle, s32 view) {
    SpriteParams sprite; // math_gfxLoadTextureFrame points it at the texture, sprite_drawWorld draws it
    s32 pad; // matching: unused stack slot in the original frame
    TextureDesc *texture;
    s32 synced;
    s32 r;
    s32 g;
    s32 b;
    s32 cycles;
    s32 frame;
    u8 frameIndex;
    s32 cycleType;

    synced = FALSE;
    gSpriteKeepPrimColor = 0;
    texture = gEffectAnimTextures[particle->texture];
    frame = particle->frame;
    frameIndex = frame++; // matching: the dead increment steers IDO's register choice here
    // matching: the pointer goes through an integer (IDO keeps the converted value in a temporary)
    /* port: synced is a host-order s32; the N64 passes its byte 0, the top byte, which is byte 3 on the host */
#ifndef NATIVE_PORT
    gfx = math_gfxLoadTextureFrame(gfx, (TextureDesc *)(s32)gEffectAnimTextures[particle->texture], frameIndex << 8, 2, 0x100, 0x100, 0, 6,
                        &sprite, (u8 *)&synced, 3);
#else
    gfx = math_gfxLoadTextureFrame(gfx, (TextureDesc *)(s32)gEffectAnimTextures[particle->texture], frameIndex << 8, 2, 0x100, 0x100, 0, 6,
                        &sprite, (u8 *)&synced + 3, 3);
#endif
    if (texture->fmt == 5) {
        cycles = 2;
    } else {
        cycles = 1;
    }
    /* port: when the key is already cycles, the N64 reads cycleType unset from 92($sp); the measured constant is G_CYC_1CYCLE at all 96,247 such reads of seven recordings (question 69) */
#ifdef NATIVE_PORT
    cycleType = G_CYC_1CYCLE;
#endif
    if (cycles != gCachedRenderModeKey) {
        if (!synced) {
            gDPPipeSync(gfx++);
            synced = TRUE;
        }
        gCachedRenderModeKey = cycles;
        if (cycles == 1) {
            cycleType = G_CYC_1CYCLE;
            gDPSetCombineLERP(gfx++, PRIMITIVE, ENVIRONMENT, TEXEL0, ENVIRONMENT, PRIMITIVE, 0, TEXEL0, 0,
                              PRIMITIVE, ENVIRONMENT, TEXEL0, ENVIRONMENT, PRIMITIVE, 0, TEXEL0, 0);
        } else {
            cycleType = G_CYC_2CYCLE;
            gDPSetCombineLERP(gfx++, PRIMITIVE, ENVIRONMENT, TEXEL0, ENVIRONMENT, PRIMITIVE, 0, TEXEL1, 0,
                              0, 0, 0, COMBINED, 0, 0, 0, COMBINED);
        }
    }
    /* port: as above, the N64 passes the top byte of synced */
#ifndef NATIVE_PORT
    gfx = math_gfxSetOtherMode(gfx, cycleType | gSpriteTlutMode | G_TF_BILERP | G_TC_FILT, 0x5049DC, (u8 *)&synced);
#else
    gfx = math_gfxSetOtherMode(gfx, cycleType | gSpriteTlutMode | G_TF_BILERP | G_TC_FILT, 0x5049DC, (u8 *)&synced + 3);
#endif
    sprite.x = particle->x;
    sprite.y = particle->y;
    sprite.z = particle->z;
    sprite.scaleX = particle->scaleX;
    sprite.scaleY = particle->scaleY;
    sprite.alpha = particle->alpha;
    sprite.flip = 0;
    gSpritePrimR = particle->r;
    gSpritePrimG = particle->g;
    gSpritePrimB = particle->b;
    r = particle->envR;
    g = particle->envG;
    b = particle->envB;
    if (r != gCachedEnvR || g != gCachedEnvG || b != gCachedEnvB) {
        gCachedEnvR = r;
        gCachedEnvG = g;
        gCachedEnvB = b;
        if (!synced) {
            gDPPipeSync(gfx++);
        }
        gDPSetEnvColor(gfx++, r, g, b, 0);
    }
    return sprite_drawWorld(gfx, &sprite);
}

// matching: only a K&R definition makes IDO narrow the u8/s16 args by reloading them from the stack
void particle_newSpriteEmitter(x, y, z, texture, frame, r, g, b, alpha, envR, envG, envB, kind, velocityXHigh,
    velocityXLow, velocityZHigh, velocityZLow, unk32, unk33, unk34, unk35, unk36, unk37,
    velocityXHighRandom, velocityXLowRandom, velocityZHighRandom, velocityZLowRandom, scaleX, scaleY,
    scaleXRandom, scaleYRandom, timer, radiusXZ, radiusY, object, particleLifetime, velocityY,
    velocityYRandom, flags, interval, chance, burst, speed, startOffset, isAlt, bone, particleLink, owner,
    list)
    s16 x; s16 y; s16 z; u8 texture; u8 frame; u8 r; u8 g; u8 b; u8 alpha; u8 envR; u8 envG; u8 envB;
    u8 kind; u8 velocityXHigh; u8 velocityXLow; u8 velocityZHigh; u8 velocityZLow; u8 unk32; u8 unk33;
    u8 unk34; u8 unk35; u8 unk36; u8 unk37; u8 velocityXHighRandom; u8 velocityXLowRandom;
    u8 velocityZHighRandom; u8 velocityZLowRandom; s16 scaleX; s16 scaleY; s16 scaleXRandom;
    s16 scaleYRandom; u16 timer; u8 radiusXZ; u8 radiusY; u8 object; u8 particleLifetime; s16 velocityY;
    u16 velocityYRandom; u16 flags; u8 interval; u8 chance; u8 burst; u8 speed; u8 startOffset;
    s32 isAlt; u8 bone; u8 particleLink; u8 owner; s32 list;
{
    SpriteEmitter *emitter;

#if VERSION >= VERSION_US
    emitter = effect_newObject(isAlt != 0 ? OBJ_TYPE_66 : OBJ_TYPE_11, list, sizeof(SpriteEmitter), 0, owner, 1);
#else
    emitter = effect_newObject(isAlt != 0 ? OBJ_TYPE_66 : OBJ_TYPE_11, list, sizeof(SpriteEmitter), 0, owner);
#endif
    if (emitter != NULL) {
        emitter->x = x;
        emitter->y = y;
        emitter->z = z;
        emitter->scaleX = scaleX;
        emitter->scaleY = scaleY;
        emitter->scaleXRandom = scaleXRandom;
        emitter->scaleYRandom = scaleYRandom;
        emitter->texture = texture;
        emitter->frame = frame;
        emitter->r = r;
        emitter->g = g;
        emitter->b = b;
        emitter->envR = envR;
        emitter->envG = envG;
        emitter->envB = envB;
        emitter->alpha = alpha;
        emitter->kind = kind;
        emitter->velocityXHigh = velocityXHigh;
        emitter->velocityXLow = velocityXLow;
        emitter->velocityZHigh = velocityZHigh;
        emitter->velocityZLow = velocityZLow;
        emitter->unk32 = unk32;
        emitter->unk33 = unk33;
        emitter->unk34 = unk34;
        emitter->unk35 = unk35;
        emitter->unk36 = unk36;
        emitter->unk37 = unk37;
        emitter->velocityXHighRandom = velocityXHighRandom;
        emitter->velocityXLowRandom = velocityXLowRandom;
        emitter->velocityZHighRandom = velocityZHighRandom;
        emitter->velocityZLowRandom = velocityZLowRandom;
        emitter->timer = timer;
        emitter->initialTimer = timer;
        emitter->radiusXZ = radiusXZ;
        emitter->radiusY = radiusY;
        emitter->object = object;
        emitter->particleLifetime = particleLifetime;
        emitter->velocityY = velocityY;
        emitter->velocityYRandom = velocityYRandom;
        emitter->flags = flags;
        emitter->interval = interval;
        emitter->countdown = 0;
        emitter->chance = chance;
        if (isAlt != 0 && burst >= 4) {
            burst = 3;
        }
        emitter->burst = burst;
        emitter->speed = speed;
        emitter->startOffset = startOffset;
        emitter->bone = bone;
        emitter->particleLink = particleLink;
    }
}




void particle_updateSpriteEmitter(SpriteEmitter *obj) {
    SpriteEmitter *emitter; // matching: IDO keeps this copy of the argument in its own register
    s32 i;
    s16 scaleX;
    s16 scaleY;
    s32 velocityY;
    s16 x;
    s16 y;
    union {
        s32 word;
        u8 bytes[4];
    } fixed;
    s32 velXHigh;
    s32 velXLow;
    s32 velZHigh;
    s32 velZLow;
    s16 z;
    s32 pad; // matching: unused stack slot in the original frame
    s16 pad24, pad25; // matching: unused stack slots in the original frame
    // matching: the template bytes are copied into s16 locals before the call, in this order
    s16 r, g, b, envR, envG, envB, unk32, unk33, unk34, unk35;
    f32 fromX;
    f32 fromY;
    f32 fromZ;
    f32 toX;
    f32 toY;
    f32 toZ;
    f32 velX;
    f32 velY;
    f32 velZ;
    f32 speed;
    f32 offset;
    f32 s;
    f32 c;
    u8 angle;
    u8 pad2; // matching: unused stack slot in the original frame
    u8 roll;
    s32 threshold;
    s32 scaleRandom;
    s32 isAlt;
    s32 countdown;

    emitter = obj;
    if (emitter->type == 0x11) {
        isAlt = 0;
    } else {
        isAlt = 1;
    }
    countdown = emitter->countdown;
    countdown -= gFrameTicks;
    while (countdown < 0) {
        if (emitter->interval != 0) {
            countdown += emitter->interval;
        } else {
            countdown = 0;
        }
        for (i = 0; i < emitter->burst; i++) {
            if (emitter->chance != 0) {
                roll = math_random() & 0xFF;
                if (emitter->flags & 4) {
                    threshold = emitter->chance;
                    threshold = (emitter->timer * threshold) / emitter->initialTimer;
                } else {
                    threshold = emitter->chance;
                }
            }
            if (emitter->chance == 0 || roll < threshold) {
                if (emitter->object == 0xFF) {
                    if (emitter->flags & 0x10) {
                        /* x:y hold a pointer to an s16 position */
                        s16 *sv = (s16 *)((u16)emitter->y | (emitter->x << 16));
                        x = sv[0];
                        y = sv[1] + emitter->z;
                        z = sv[2];
                    } else if (emitter->flags & 0x20) {
                        /* x:y hold a pointer to an f32 position */
                        f32 *fv = (f32 *)((u16)emitter->y | (emitter->x << 16));
                        x = fv[0];
                        y = fv[1] + emitter->z;
                        z = fv[2];
                    } else {
                        x = emitter->x;
                        y = emitter->y;
                        z = emitter->z;
                    }
                } else {
                    if (movement_obj[emitter->object].ob_matrix_ptr == NULL) {
                        continue;
                    }
                    fromX = gSpriteEmitterSegments[emitter->x][0];
                    fromY = gSpriteEmitterSegments[emitter->x][1];
                    fromZ = gSpriteEmitterSegments[emitter->x][2];
                    toX = gSpriteEmitterSegments[emitter->x][3];
                    toY = gSpriteEmitterSegments[emitter->x][4];
                    toZ = gSpriteEmitterSegments[emitter->x][5];
                    if (gSpriteEmitterSegments[emitter->x][6] != 0) {
                        toZ += math_random() & gSpriteEmitterSegments[emitter->x][6];
                    }
                    math_transformPoint(movement_obj[emitter->object].ob_matrix_ptr[emitter->bone], fromX, fromY, fromZ, &fromX, &fromY, &fromZ);
                    math_transformPoint(movement_obj[emitter->object].ob_matrix_ptr[emitter->bone], toX, toY, toZ, &toX, &toY, &toZ);
                    velX = (toX - fromX) * 8.0f;
                    velY = (toY - fromY) * 8.0f;
                    velZ = (toZ - fromZ) * 8.0f;
                    velocityY = velY;
                    angle = 0x40 - movement_obj[emitter->object].angle;
                    velX -= movement_obj[emitter->object].speed * math_sinBinAngle(angle) * 64.0f;
                    velZ -= movement_obj[emitter->object].speed * math_cosBinAngle(angle) * 64.0f;
                    fixed.word = velX;
                    /* port: fixed.word is a host-order value; bytes 2 and 3 on the N64 are bits 8-15 and 0-7 */
#ifndef NATIVE_PORT
                    velXHigh = fixed.bytes[2];
                    velXLow = fixed.bytes[3];
                    fixed.word = velZ;
                    velZHigh = fixed.bytes[2];
                    velZLow = fixed.bytes[3];
#else
                    velXHigh = (u8)(fixed.word >> 8);
                    velXLow = (u8)fixed.word;
                    fixed.word = velZ;
                    velZHigh = (u8)(fixed.word >> 8);
                    velZLow = (u8)fixed.word;
#endif
                    x = fromX;
                    y = fromY;
                    z = fromZ;
                }
                if (emitter->flags & 8) {
                    particle_getRandomDirection(emitter->flags, &velX, &velY, &velZ);
                    speed = emitter->speed * 16;
                    offset = (u32)emitter->startOffset;
                    y += offset * velY;
                    velY = speed * velY;
                    velocityY = velY;
                    math_random();
                    x += velX * offset;
                    z += velZ * offset;
                    velX *= speed;
                    velZ *= speed;
                    fixed.word = velX;
                    /* port: fixed.word is a host-order value; bytes 2 and 3 on the N64 are bits 8-15 and 0-7 */
#ifndef NATIVE_PORT
                    velXHigh = fixed.bytes[2];
                    velXLow = fixed.bytes[3];
                    fixed.word = velZ;
                    velZHigh = fixed.bytes[2];
                    velZLow = fixed.bytes[3];
#else
                    velXHigh = (u8)(fixed.word >> 8);
                    velXLow = (u8)fixed.word;
                    fixed.word = velZ;
                    velZHigh = (u8)(fixed.word >> 8);
                    velZLow = (u8)fixed.word;
#endif
                }
                if (emitter->radiusXZ != 0) {
                    angle = math_random();
                    s = math_sinBinAngle(angle);
                    c = math_cosBinAngle(angle);
                    speed = (math_random() & 0xFFFF) * emitter->radiusXZ * (1.0f / 65536.0f);
                    x += speed * s;
                    z += speed * c;
                }
                if (emitter->radiusY != 0) {
                    s = math_sinBinAngle(math_random() & 0xFF);
                    speed = (math_random() & 0xFFFF) * emitter->radiusY * (1.0f / 65536.0f);
                    y += (s32)(speed * s);
                }
                scaleX = emitter->scaleX;
                scaleY = emitter->scaleY;
                if (emitter->scaleXRandom != 0) {
                    scaleRandom = math_random() % emitter->scaleXRandom;
                } else {
                    scaleRandom = 0;
                }
                if (emitter->flags & 1) {
                    scaleX += scaleRandom;
                    scaleY += scaleRandom;
                } else {
                    scaleX += scaleRandom;
                    if (emitter->scaleYRandom != 0) {
                        scaleY += math_random() % emitter->scaleYRandom;
                    }
                }
                if (!(emitter->flags & 8) && !(emitter->flags & 0x80)) {
                    velocityY = emitter->velocityY;
                    if (emitter->velocityYRandom != 0) {
                        velocityY += math_random() % emitter->velocityYRandom;
                    }
                    velXHigh = emitter->velocityXHigh;
                    if (emitter->velocityXHighRandom != 0) {
                        velXHigh += math_random() % emitter->velocityXHighRandom;
                        if (velXHigh >= 0x100) {
                            velXHigh = 0xFF;
                        }
                    }
                    velXLow = emitter->velocityXLow;
                    if (emitter->velocityXLowRandom != 0) {
                        velXLow += math_random() % emitter->velocityXLowRandom;
                        if (velXLow >= 0x100) {
                            velXLow = 0xFF;
                        }
                    }
                    velZHigh = emitter->velocityZHigh;
                    if (emitter->velocityZHighRandom != 0) {
                        velZHigh += math_random() % emitter->velocityZHighRandom;
                        if (velZHigh >= 0x100) {
                            velZHigh = 0xFF;
                        }
                    }
                    velZLow = emitter->velocityZLow;
                    if (emitter->velocityZLowRandom != 0) {
                        velZLow += math_random() % emitter->velocityZLowRandom;
                        if (velZLow >= 0x100) {
                            velZLow = 0xFF;
                        }
                    }
                }
                unk32 = emitter->unk32;
                unk33 = emitter->unk33;
                unk34 = emitter->unk34;
                unk35 = emitter->unk35;
                envR = emitter->envR;
                envG = emitter->envG;
                envB = emitter->envB;
                r = emitter->r;
                g = emitter->g;
                b = emitter->b;
                particle_newStyleParticle(x, y, z, emitter->texture, emitter->frame, r, g, b, emitter->alpha, envR, envG, envB,
                              emitter->kind, velXHigh, velXLow, velZHigh, velZLow, unk32, unk33, unk34, unk35,
                              emitter->unk36, emitter->unk37, scaleX, scaleY, emitter->particleLifetime, velocityY,
                              isAlt, emitter->particleLink, emitter->owner, emitter->list);
            }
        }
    }
    emitter->countdown = countdown;
    i = emitter->timer;
    if (i != 0xFFFF) {
        i -= gFrameTicks;
        if (i > 0) {
            emitter->timer = i;
        } else {
            effect_destroyObject(emitter);
        }
    }
}

/* Emitter that follows the f32 position vector at `position` (flags 0x20). */
void particle_spawnEmitterFollowingPos(f32 *position, s32 duration, u8 texture, u8 owner, s32 list) {
    particle_newSpriteEmitter((u32)position >> 16, (u32)position & 0xFFFF, 0, texture,
        0, 0, 0, 0, 0, 0, 0, 0, 4, 0, 0, 0, 0xFF, 0xFF, 0xFF, 0,
        8, 8, 1, 0, 0, 0, 0, 0x155, 0x155, 0x155, 0x155, duration,
        0x1E, 0, 0xFF, 0x28, 0x168, 0x18, 0x21, 4, 0, 1,
        0, 0, 0, 0, 0, owner, list);
}

s32 particle_updateStyleColorRamp(StyleParticle *particle) {
    s32 alpha;
    s32 intensity;
    s32 scale;
    s32 i;
    f32 t;
    f32 u;
    StyleParticle *p; // matching: IDO keeps this copy of the argument in its own register

    p = particle;
    alpha = particle->alpha;
    if (particle->lifetime != 0) {
        if (alpha != 0xFF) {
            alpha += gFrameTicks << 5;
            if (alpha >= 0x100) {
                alpha = 0xFF;
            }
            p->alpha = alpha;
        }
    } else {
        if (alpha != 0) {
            alpha -= gFrameTicks << 4;
            if (alpha < 0) {
                alpha = 0;
            }
            p->alpha = alpha;
        }
    }

    if (particle->lifetime == 0 && alpha == 0) {
        return 1;
    }

    scale = particle->scaleX;
    intensity = particle->lifetime;
    scale += gFrameTicks * 10;
    particle->scaleY = scale;
    particle->scaleX = scale;

    if (particle->lifetime == 0) {
        intensity += particle->alpha >> 5;
    } else {
        intensity = intensity + 8;
    }

    for (i = p->u.ramp.start; i < p->u.ramp.start + 8; i++) {
        if (intensity >= gStyleRampThresholds[i]) {
            t = (f32)(intensity - gStyleRampThresholds[i]) / (f32)(gStyleRampThresholds[i - 1] - gStyleRampThresholds[i]);
            u = 1.0f - t;
            particle->r = gStyleRampColors[i][0] * u + gStyleRampColors[i - 1][0] * t;
            particle->g = gStyleRampColors[i][1] * u + gStyleRampColors[i - 1][1] * t;
            particle->b = gStyleRampColors[i][2] * u + gStyleRampColors[i - 1][2] * t;
            break;
        }
    }
    return 0;
}

/* The ROM has 8 bytes of `jr ra; nop` between particle_updateStyleColorRamp and particle_updateStylePulse.
 * splat has no symbol for them so they fold into particle_updateStyleColorRamp's size; they are an
 * empty leaf function, the same shape game/Event/TimedEvent/timedevent.c event_emptyTimedEvent120 and
 * game/Swarm/SwarmCentre/swarmcentre.c func_15178750_pad already reconstruct. */
static void func_1516ECA4_pad(void) {
}

s32 particle_updateStylePulse(StyleParticle *particle) {
    s32 alpha;
    s32 size;
    s32 scale;

    alpha = particle->alpha;
    if (particle->lifetime != 0) {
        if (alpha != 0xFF) {
            alpha += gFrameTicks << 7;
            if (alpha >= 0x100) {
                alpha = 0xFF;
            }
            particle->alpha = alpha;
        }
    } else {
        if (alpha != 0) {
            alpha -= gFrameTicks * particle->u.pulse.fadeRate;
            if (alpha < 0) {
                alpha = 0;
            }
            particle->alpha = alpha;
        }
    }

    if (particle->lifetime == 0 && alpha == 0) {
        return 1;
    }

    size = (particle->u.pulse.sizeHigh << 8) | particle->u.pulse.sizeLow;
    scale = (size * alpha) >> 7;
    particle->scaleY = scale;
    particle->scaleX = scale;
    return 0;
}


void particle_spawnFireImpEmitter(s32 object, s32 duration, u8 owner, s32 list) {
    u8 id;

    id = movement_obj[object].character_type;
    if (id != MODEL_FIRE_IMP) {
        return;
    }
    particle_newSpriteEmitter(5, 0, 0, 4,
        0, 0xFF, 0xFF, 0xFF, 0, 0, 0, 0,
        2, 0, 0, 0, 0, 0, 0, 8,
        0, 0, 0, 0, 0, 0, 0, 0x124,
        0x124, 0, 0, duration, 0, 0, object, 0xC,
        0, 0, 0x81, 2, 0, 1, 0, 0,
        0, 5, 0, owner, list);
}

void particle_spawnThrottledEmitter(s32 object, s32 threshold, u8 owner, s32 list) {
    if (object < 4 && gStyleEmitterTimers[object] >= threshold) {
        gStyleEmitterTimers[object] = 0;
        particle_newSpriteEmitter(0, 0, 0, 4,
            0, 0xFF, 0xFF, 0xFF, 0, 0, 0, 0,
            2, 0, 0, 0, 0, 0, 0, 0,
            0, 0, 0, 0, 0, 0, 0, 0x200,
            0x200, 0, 0, 0x1E, 0, 0, object, 0x14,
            0, 0, 0x81, 8, 0, 1, 0, 0,
            0, 0xC, 0, owner, list);
    }
}

/* Per-style tables, indexed by u.drift.unk2C. */
s32 particle_updateStyleDrift(StyleParticle *particle) {
    u8 pad[16]; // matching: the original frame has 16 unused bytes here
    s32 style;
    struct StyleTable damping = { { 250, 250, 235, 235, 250, 250, 220, 210, 210, 220, 210 } };
    struct StyleTable growth = { { 16, 7, 7, 7, 20, 8, 40, 40, 40, 20, 20 } };
    struct StyleTable maxAlpha = { { 255, 255, 255, 255, 190, 170, 120, 200, 60, 120, 200 } };
    struct StyleTable fadeRate = { { 8, 2, 10, 1, 8, 10, 255, 10, 2, 255, 10 } };
    s32 alpha;
    s32 limit;

    style = particle->u.drift.unk2C;
    alpha = particle->alpha;
    if (particle->lifetime != 0) {
        limit = maxAlpha.v[style];
        if (alpha != limit) {
            alpha += gFrameTicks << 4;
            if (limit < alpha) {
                alpha = limit;
            }
            particle->alpha = alpha;
        }
    } else {
        if (alpha != 0) {
            alpha -= gFrameTicks * fadeRate.v[style];
            if (alpha < 0) {
                alpha = 0;
            }
            particle->alpha = alpha;
        }
    }

    if (particle->lifetime == 0 && alpha == 0) {
        return 1;
    }

    particle_moveStyleXZ(particle);
    alpha = particle->scaleX;
    alpha += gFrameTicks * growth.v[style];
    particle->scaleY = alpha;
    particle->scaleX = alpha;
    if (style == 3) {
        particle->velocityY = 100;
    }
    particle_scaleStyleVelXZ(particle, damping.v[style]);
    return 0;
}


void func_1516F1C0(s32 object, s32 duration, u8 owner, s32 list) {
    particle_newSpriteEmitter(2, 0, 0, 0x2D,
        0, 0xFF, 0xFF, 0xFF, 0, 0, 0, 0,
        2, 0, 0, 0, 0, 0, 0, 1,
        0, 0, 0, 0, 0, 0, 0, 0x50,
        0x50, 0, 0, duration, 0xA, 0xA, object, 0x3C,
        0, 0, 0x81, 4, 0, 1, 0, 0,
        0, 4, 2, owner, list);
}

void func_1516F2F8(object, duration, particleLifetime, speed, owner, list)
    u8 object;
    s32 duration;
    s32 particleLifetime;
    s32 speed;
    u8 owner;
    s32 list;
{
    particle_newSpriteEmitter(3, 0, 0, 0x2B,
        0, 0xFF, 0xFF, 0xFF, 0, 0, 0, 0,
        2, 0, 0, 0, 0, 0, 0, 2,
        0, 0, 0, 0, 0, 0, 0, 0x50,
        0x50, 0, 0, duration, 4, 4, object, 0x10,
        0, 0, 0x81, 4, 0, 1, 0, 0,
        0, 1, 0, owner, list);
    particle_newSpriteEmitter(3, 0, 0, 0x2B,
        0, 0xFF, 0xFF, 0xFF, 0, 0, 0, 0,
        2, 0, 0, 0, 0, 0, 0, 3,
        0, 0, 0, 0, 0, 0, 0, 0x50,
        0x50, 0, 0, 7, 4, 4, object, particleLifetime,
        0, 0, 0x81, 5, 0, 1, 0, 0,
        0, 1, speed, owner, list);
}

/* Spawns two emitters at (x, y, z) that differ only in their particles' style (style0,
 * style1) and the second one's spawn interval, then plays sound 7 there with duration as
 * its user data. */
void func_1516F548(
    s32 x, s32 y, s32 z, s32 duration,
    s32 velocityXHigh, s32 velocityY, s32 velocityZHigh, s32 scale,
    s32 scaleRandom, s32 radius, s32 style0, s32 style1,
    s32 arg12, s32 arg13, s32 arg14, u8 owner,
    s32 list) {
    particle_newSpriteEmitter(x, y, z, 0xD,
        0, 0x67, 0x17, 0xD, 0, 0, 0x12, 0,
        2, (u8)velocityXHigh, 0, (u8)velocityZHigh, 0, 0, 0, style0,
        0, 0, 0, 0, 0, 0, 0, (s16)((scale << 12) / 4096),
        (s16)((scale << 12) / 4096), (s16)((scaleRandom << 12) / 4096), (s16)((scaleRandom << 12) / 4096), (u16)duration, (u8)radius, 0x14, 0xFF, 0x10,
        (s16)velocityY, 0xC8, 1, 0, 0, 1, 0, 0,
        0, 0, 0, owner, list);
    particle_newSpriteEmitter(x, y, z, 0xD,
        0, 0x67, 0x17, 0xD, 0, 0, 0x12, 0,
        2, (u8)velocityXHigh, 0, (u8)velocityZHigh, 0, 0, 0, style1,
        0, 0, 0, 0, 0, 0, 0, (s16)((scale << 12) / 4096),
        (s16)((scale << 12) / 4096), (s16)((scaleRandom << 12) / 4096), (s16)((scaleRandom << 12) / 4096), (u16)duration, (u8)radius, 0x14, 0xFF, 0x10,
        (s16)velocityY, 0xC8, 1, 6, 0, 1, 0, 0,
        0, 0, 0, owner, list);
    sound_addDynamicSound(7, x, y, z, 0x36B0, 0x3E8, 0x64,
        (SoundRecordCallback)sound_fadeOutCallback, (void *)duration, 0, 0, 0);
}

/* x and z are 8.8 fixed point with their fractions in u.drift; the velocities are 8.8 too. */
void particle_moveStyleXZ(StyleParticle *particle) {
    s32 x;
    s32 velocity;
    s32 z;

    x = particle->x;
    x <<= 8;
    x += particle->u.drift.xFraction;
    velocity = particle->u.drift.velocityXHigh;
    velocity <<= 8;
    velocity += particle->u.drift.velocityXLow;
    x += velocity * gFrameTicks;
    particle->x = x >> 8;
    x = (u8)x;
    particle->u.drift.xFraction = x;
    z = particle->z;
    z <<= 8;
    z += particle->u.drift.zFraction;
    velocity = particle->u.drift.velocityZHigh;
    velocity <<= 8;
    velocity += particle->u.drift.velocityZLow;
    z += velocity * gFrameTicks;
    particle->z = z >> 8;
    z = (u8)z;
    particle->u.drift.zFraction = z;
}

/* Scales the X velocity by factor / 256. */
void particle_scaleStyleVelX(StyleParticle *particle, s32 factor) {
    s32 velocity;

    velocity = particle->u.drift.velocityXHigh << 8;
    velocity += particle->u.drift.velocityXLow;
    velocity = (velocity * factor) >> 8;
    particle->u.drift.velocityXHigh = velocity >> 8;
    particle->u.drift.velocityXLow = velocity & 0xFF;
}

/* Scales the Z velocity by factor / 256. */
void particle_scaleStyleVelZ(StyleParticle *particle, s32 factor) {
    s32 velocity;

    velocity = particle->u.drift.velocityZHigh << 8;
    velocity += particle->u.drift.velocityZLow;
    velocity = (velocity * factor) >> 8;
    particle->u.drift.velocityZHigh = velocity >> 8;
    particle->u.drift.velocityZLow = velocity & 0xFF;
}

void particle_scaleStyleVelXZ(StyleParticle *particle, s32 factor) {
    particle_scaleStyleVelX(particle, factor);
    particle_scaleStyleVelZ(particle, factor);
}

void particle_scaleStyleVel(StyleParticle *particle, s32 factor) {
    s32 velocity;

    particle_scaleStyleVelXZ(particle, factor);
    velocity = particle->velocityY;
    velocity = velocity * factor;
    particle->velocityY = velocity >> 8;
}

s32 particle_updateStyleDamped(StyleParticle *particle) {
    s32 alpha;
    s32 scale;

    alpha = particle->alpha;
    if (particle->lifetime != 0) {
        if (alpha != 0xFF) {
            alpha += gFrameTicks << 4;
            if (alpha >= 0x100) {
                alpha = 0xFF;
            }
            particle->alpha = alpha;
        }
    } else {
        if (alpha != 0) {
            alpha -= gFrameTicks << 3;
            if (alpha < 0) {
                alpha = 0;
            }
            particle->alpha = alpha;
        }
        scale = (alpha << 9) >> 8;
        particle->scaleY = scale;
        particle->scaleX = scale;
    }

    if (particle->lifetime == 0 && alpha == 0) {
        return 1;
    }

    particle_moveStyleXZ(particle);
    particle_scaleStyleVel(particle, 0xF0);
    return 0;
}

void func_1516FA88(s16 x, s16 y, s16 z, s32 isAlt, u8 owner, s32 list) {
    particle_newSpriteEmitter(x, y, z, 0x1B,
        0, 0xFF, 0xFF, 0xFF, 0, 0xFF, 0xFF, 0xFF,
        3, 0, 0, 0, 0, 0, 0, 0,
        0, 0, 0, 0, 0, 0, 0, 0x400,
        0x400, 0, 0, 2, 0, 0, 0xFF, 0xF,
        0, 0, 9, 0, 0xFF, 0xA, 0x5A, 5,
        isAlt, 0, 0, owner, list);
}

s32 particle_updateStyleTint(StyleParticle *particle) {
    s32 v; /* alpha, then growth, then blend */
    s32 from;
    s32 to;

    v = particle->alpha;
    if (particle->lifetime != 0) {
        if (v != 0xFF) {
            v += gFrameTicks << 4;
            if (v >= 0x100) {
                v = 0xFF;
            }
            particle->alpha = v;
        }
    } else {
        if (v != 0) {
            v -= gFrameTicks << particle->u.tint.fadeShift;
            if (v < 0) {
                v = 0;
            }
            particle->alpha = v;
        }
    }
    if (particle->lifetime == 0 && v == 0) {
        return 1;
    }
    v = particle->u.tint.growX;
    v *= gFrameTicks;
    particle->scaleX += v;
    v = particle->u.tint.growY;
    v *= gFrameTicks;
    particle->scaleY += v;
    /* BUG (original game): scaleX is tested twice, scaleY never */
    if (particle->scaleX <= 0 || particle->scaleX <= 0) {
        particle->scaleX = particle->scaleY = 0;
        return 1;
    }
    v = particle->u.tint.blend;
    v += gFrameTicks;
    if (v >= 0x80) {
        v = 0x7F;
    }
    particle->u.tint.blend = v;
    v *= 2;
    from = particle->u.tint.r0;
    to = particle->u.tint.r1;
    particle->r = (((to - from) * v) >> 8) + from;
    from = particle->u.tint.g0;
    to = particle->u.tint.g1;
    particle->g = (((to - from) * v) >> 8) + from;
    from = particle->u.tint.b0;
    to = particle->u.tint.b1;
    particle->b = (((to - from) * v) >> 8) + from;
    return 0;
}

s32 particle_updateStyleAccelY(StyleParticle *particle) {
    s32 alpha;
    s32 scale;

    alpha = particle->alpha;
    if (particle->lifetime != 0) {
        if (alpha != 0xFF) {
            alpha += gFrameTicks << 4;
            if (alpha >= 0x100) {
                alpha = 0xFF;
            }
            particle->alpha = alpha;
        }
    } else {
        if (alpha != 0) {
            alpha -= gFrameTicks << 3;
            if (alpha < 0) {
                alpha = 0;
            }
            particle->alpha = alpha;
        }
        scale = (alpha << 9) >> 8;
        particle->scaleY = scale;
        particle->scaleX = scale;
    }

    if (particle->lifetime == 0 && alpha == 0) {
        return 1;
    }

    particle_moveStyleXZ(particle);
    particle->velocityY = particle->velocityY + (s8)particle->u.drift.unk2C;
    return 0;
}

void particle_spawnActorSmokeEmitters(s32 object, s32 duration, u8 owner, s32 list) {
    s32 bone;
    s16 posHigh;
    s16 posLow;
    s32 flags;
    s32 i;
    s32 velocityXHigh;
    s32 position;

    velocityXHigh = 0;
    if (movement_obj[object].type == ACTOR_TYPE_PLAYER) {
        /* follow the object's bone, gSpriteEmitterSegments row 4 */
        posHigh = 4;
        posLow = 0;
        bone = 0x19;
        flags = 1;
    } else {
        /* follow the object's position vector; bone is left unset (unused without an object) */
        position = (s32)&movement_obj[object].xpos;
        posHigh = position >> 16;
        posLow = position & 0xFFFF;
        object = 0xFF;
        flags = 0x21;
    }
    for (i = 0; i < 2; i++) {
        if (i == 1) {
            bone = 0x1B;
            velocityXHigh = 8;
        }
        particle_newSpriteEmitter(posHigh, posLow, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, velocityXHigh, 0, 0, 0, 0, 0, 0, 0, 0,
                      0, 0, 0, 0, 0, 0xAA, 0xAA, 0xAA, 0xAA, (u16)duration, 0x1E, 0, (u8)object, 0x1E, 0x168,
                      0x18, (u16)flags, 4, 0, 1, 0, 0, 0, bone, 0, owner, list);
    }
}


/* A random unit direction vector; flags & 0x40 halves the range of its first angle. */
void particle_getRandomDirection(s32 flags, f32 *outX, f32 *outY, f32 *outZ) {
    s32 mask;
    f32 yawA;
    f32 yawB;
    f32 horizontal;
    s32 angle;

    mask = (flags & 0x40) ? 0x3F : 0x7F;
    angle = math_random() & mask;
    *outY = math_cosBinAngle(angle);
    horizontal = math_sinBinAngle(angle);
    angle = math_random() & 0xFF;
    yawB = math_cosBinAngle(angle);
    yawA = math_sinBinAngle(angle);
    *outX = horizontal * yawA;
    *outZ = horizontal * yawB;
}

struct Vec3fTable { f32 v[3]; };
struct RGBTable { u8 c[3][3]; };

void particle_spawnQuadEdgeStyleParticles(f32 (*verts)[3], f32 x, f32 z, u8 style, f32 scale, s32 type, s32 countA, s32 countB, u8 owner, s32 list) {
    s32 i;
    s32 j;
    s32 next;
    s32 lifetime;
    s32 size;
    u8 *color;
    f32 t;
    f32 px;
    f32 py;
    f32 pz;
    s32 velocityX;
    s32 velocityZ;
    f32 *p1;
    s32 sizeMin;
    s32 sizeRandom;
    s32 velocityYRandom;
    s32 velocityYMin;
    s32 velocityY;
    f32 *p0;
    s32 particleStyle;
    s32 pad; // matching: unused stack slot in the original frame
    s32 count;
    struct Vec3fTable unused = { { 143.0f, 30.0f, 30.0f } }; /* copied but never read, as in the original */
    struct Vec3fTable velocityYRandoms = { { 571.0f, 130.0f, 130.0f } };
    struct RGBTable colors = { { { 0x86, 0x6A, 0x3C }, { 0xC8, 0xBE, 0xB4 }, { 0xFF, 0xD2, 0x80 } } };

    velocityYRandom = velocityYRandoms.v[type] * scale;
    sizeMin = 731.0f * scale;
    sizeRandom = 836.0f * scale;
    velocityYMin = 143.0f * scale;
    p0 = verts[0];
    for (i = 0; i < 4; i++) {
        if (i != 3) {
            next = i + 1;
        } else {
            next = 0;
        }
        if (i == 0 || i == 2) {
            count = countA;
        } else {
            count = countB;
        }
        p1 = verts[next];
        velocityX = (((p0[0] + p1[0]) * 0.5f) - x) * 2.0f;
        px = (p0[1] + p1[1]) * 0.5f; // matching: dead store, overwritten in the loop below
        velocityZ = (((p0[2] + p1[2]) * 0.5f) - z) * 2.0f;
        for (j = 0; j < count; j++) {
            t = j * (1.0f / (count - 1));
            color = colors.c[type];
            particleStyle = style;
            px = p0[0] + (p1[0] - p0[0]) * t;
            py = p0[1] + (p1[1] - p0[1]) * t;
            pz = p0[2] + (p1[2] - p0[2]) * t;
            if (i) { // matching: the empty branch on i steers IDO's register allocation
            }
            lifetime = (math_random() & 0x1F) + 0xF;
            size = (math_random() % sizeRandom) + sizeMin;
            velocityY = (math_random() % velocityYRandom) + velocityYMin;
            particle_newStyleParticle(px, py, pz, 0xD, 0,
                color[0], color[1], color[2], 0, 0, 0, 0, 2,
                (u8)((velocityX >> 8) & 0xFF), (u8)(velocityX & 0xFF), (u8)((velocityZ >> 8) & 0xFF), (u8)(velocityZ & 0xFF),
                0, 0, particleStyle, 0, 0, 0,
                (s16)size, (s16)size, lifetime, velocityY,
                0, 0, owner, list);
        }
        p0 += 3;
    }
}


/* Spawns a single particle (isParticle) or an emitter heading off along `angle`, which
 * defaults to object 0's facing angle. */
void func_15170500(x, y, z, angle, isParticle, owner, list)
    s16 x;
    s16 y;
    s16 z;
    s32 angle;
    s32 isParticle;
    u8 owner;
    s32 list;
{
    f32 dirX;
    f32 rise;
    f32 dirZ;
    f32 spread;
    s32 velocityX;
    s32 velocityZ;
    s32 velocityY;
    f32 dirY;
    s32 pad; // matching: unused stack slot in the original frame
    s32 tilt;

    rise = 0.0f;
    if (isParticle == 0) {
        angle = movement_obj[0].langle;
    }
    tilt = math_rand() % 50;
    dirX = math_cosBinAngle(angle);
    dirZ = -math_sinBinAngle(angle);
    spread = math_cosBinAngle(tilt);
    dirX *= spread;
    dirZ *= spread;
    dirY = rise * spread;
    dirX += dirX; dirZ += dirZ; dirY += dirY;
    if (isParticle != 0) {
        velocityX = dirX * 256.0f;
        velocityZ = dirZ * 256.0f;
        velocityY = dirY * 256.0f;
        particle_newStyleParticle(x, y, z, 0x2A, 0, 0xFF, 0xFF, 0xFF, 0, 0, 0, 0, 6,
            velocityX >> 8, velocityX & 0xFF, velocityZ >> 8, velocityZ & 0xFF, 0, 0, 0, 0, 0, 1, 0x200, 0x166, 0xFF,
            velocityY - 50, 0, 0, owner, list);
    } else {
        velocityX = dirX * 256.0f;
        velocityZ = dirZ * 256.0f;
        velocityY = dirY * 256.0f;
        particle_newSpriteEmitter(x, y, z, 0x2A, 0, 0xFF, 0xFF, 0xFF, 0, 0, 0, 0, 6,
            velocityX >> 8, velocityX & 0xFF, velocityZ >> 8, velocityZ & 0xFF, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x200, 0x166,
            0, 0, 0x14, 0, 0, 0xFF, 0xFF, velocityY - 50, 0xC8, 9, 1, 0, 1, 0x32, 0x14, 0, 0, 0,
            owner, list);
    }
}

s32 particle_updateStyleSlide(StyleParticle *particle) {
    s32 lifetime;
    s32 alpha;
    s32 velocityX;

    lifetime = particle->lifetime;
    alpha = particle->alpha;
    if (lifetime != 0) {
        if (alpha == 0) {
            particle->lifetime = (math_random() % 25U) + 200;
        }
        if (alpha != 0xFE) {
            alpha += gFrameTicks << 6;
            if (alpha >= 0xFF) {
                alpha = 0xFE;
            }
            particle->alpha = alpha;
        }
    } else {
        if (alpha != 0) {
            alpha -= gFrameTicks << 4;
            if (alpha < 0) {
                alpha = 0;
            }
            particle->alpha = alpha;
        }
    }

    if (particle->lifetime == 0 && alpha == 0) {
        return 1;
    }

    particle_moveStyleXZ(particle);
    if (particle->u.drift.unk2F != 0) {
        particle_scaleStyleVelX(particle, (math_rand() % 32) + 230);
        particle_scaleStyleVelZ(particle, (math_rand() % 32) + 230);
        particle->velocityY = 0;
    } else {
        /* BUG (original game): the speed test squares the X velocity twice and ignores Z */
        velocityX = (particle->u.drift.velocityXHigh << 8) + particle->u.drift.velocityXLow;
        alpha = particle->u.drift.velocityXHigh * 0x100; // matching: the original reuses alpha's local here
        alpha += particle->u.drift.velocityXLow;
        if (velocityX * velocityX + alpha * alpha > 2000) {
            particle_scaleStyleVelX(particle, (math_rand() % 32) + 220);
            particle_scaleStyleVelZ(particle, (math_rand() % 32) + 220);
        }
        particle->velocityY = 0;
    }
    return 0;
}

/* Spawns `count` particles flying off at `speed` in random directions from particle_getRandomDirection. */
void particle_spawnStyleBurst(s32 x, s32 y, s32 z, s32 count, f32 speed, u8 owner, s32 list) {
    s32 i;
    f32 dirX;
    f32 dirY;
    f32 dirZ;
    s32 velocityX;
    s32 velocityZ;
    s32 velocityY;
    s32 pad[2]; // matching: unused stack slots in the original frame

    for (i = 0; i < count; i++) {
        particle_getRandomDirection(0x40, &dirX, &dirY, &dirZ);
        dirX *= speed;
        dirY *= speed + speed;
        dirZ *= speed;
        velocityX = dirX;
        velocityZ = dirZ;
        velocityY = dirY;
        particle_newStyleParticle(x, y, z, 0x2F, 0, 0xFF, 0xFF, 0xFF, 0, 0xFF, 0, 0, 7,
            velocityX >> 8, velocityX & 0xFF, velocityZ >> 8, velocityZ & 0xFF, 0, 0, 0, 0, 0, 0, 0x200, 0x200, 0x28,
            velocityY, 0, 0, owner, list);
    }
}
