#include <ultra64.h>
#include <math.h>
#include "attachmodel.h"
#include "conker/actor.h"
#include "conker/collision.h"
#include "conker/cutscene.h"
#include "conker/effect.h"
#include "conker/game.h"
#include "conker/hud.h"
#include "conker/particle.h"
#include "conker/player.h"
#include "conker/screen.h"
#include "conker/script.h"
#include "conker/sound.h"
#include "conker/sprite.h"
#include "version.h"

/* Extension block of the model effect effect_spawnStatPickup spawns, at 0x120 (StatPickupEffect.params). */
typedef struct {
    /* 0x00 */ f32 angle;   /* func_151BEEE0's angle; the y rotation of effect_buildStatPickupMatrix */
    /* 0x04 */ Vec3f pos;
    /* 0x10 */ u8 count;    /* the stat value given to the player (player_setStat stat 3) */
} StatPickupData;

/* The model effect effect_spawnStatPickup spawns: updateFunc 1 (effect_updateStatPickup) and updateFunc2 2, which the
 * dispatches to gModelEffectUpdate2Funcs[2] (effect_buildStatPickupMatrix).
 * A view of ModelEffect with its 0x18-byte extension: unk11B is the low byte of attach.lightMask (an lbu). */
struct StatPickupEffect {
    /* 0x000 */ EffectHeader header;
#ifdef NATIVE_PORT /* port: phase 6, view padded by real offsets (question 49): a game view of ModelEffect, padded by its real offsets (by reading) */
    u8 flags;
    u8 pad11[(int)__builtin_offsetof(ModelEffect, params.unk38) - (int)__builtin_offsetof(ModelEffect, params.flags) - 1];
    u8 unk48;
    u8 pad49[(int)__builtin_offsetof(ModelEffect, params.pos) - (int)__builtin_offsetof(ModelEffect, params.unk38) - 1];
    Vec3f pos;
    ZoneNode *zone;
    u8 pad64[(int)__builtin_offsetof(ModelEffect, mtx) - (int)__builtin_offsetof(ModelEffect, params.mask) - (int)sizeof(void *)];
    MtxF mtx[2];
    u8 padFC[(int)__builtin_offsetof(ModelEffect, attach) - (int)__builtin_offsetof(ModelEffect, mtx) - (int)sizeof(MtxF) * 2];
    s32 unkFC;
    u8 pad100[(int)__builtin_offsetof(ModelEffect, attach.lightMask) + 3 - (int)__builtin_offsetof(ModelEffect, attach) - 4];
    u8 unk11B;
    u8 pad11C[(int)__builtin_offsetof(ModelEffect, extra) - (int)__builtin_offsetof(ModelEffect, attach.lightMask) - 4];
    StatPickupData params;
#else
    /* 0x010 */ u8 flags;       /* EffectParams.flags */
    /* 0x011 */ u8 pad11[0x37];
    /* 0x048 */ u8 unk48;
    /* 0x049 */ u8 pad49[0xB];
    /* 0x054 */ Vec3f pos;       /* EffectParams.pos */
    /* 0x060 */ ZoneNode *zone; /* EffectParams.mask: collision_findZoneLeaf at the spawn position */
    /* 0x064 */ u8 pad64[0x18];
    /* 0x07C */ MtxF mtx[2];     /* double-buffered, indexed by gDrawBufferIndex */
    /* 0x0FC */ s32 unkFC;
#if VERSION >= VERSION_US
    /* 0x100 */ u8 pad100[0x1B];
#else
    /* 0x100 */ u8 pad100[0xF]; /* debug: the head's ModelLink is smaller */
#endif
    /* 0x11B */ u8 unk11B;
#if VERSION >= VERSION_US
    /* 0x11C */ u8 pad11C[4];
#endif
    /* 0x120 */ StatPickupData params;
#endif
};


/*
 * Spawns an effect (variant 0-2) at `pos`, facing `angle` degrees. In one mode (gTaskDoneBits[0x19] bit 2,
 * or variant 2) it is a model effect 39 units ahead of and 40 below `pos`; otherwise func_151BEEE0 makes it.
 * The callers also pass the usual effect owner and list, which it does not use.
 */
void *effect_spawnStatPickup(Vec3f *pos, f32 angle, u8 count, u8 altObjectType, u8 variant, u8 owner, s32 list) {
    ModelEffect *fx;
    ZoneNode *zone;
    EffectParams params;
    StatPickupData extra;

    collision_selectMap(0);
    zone = collision_findZoneLeaf(pos->x, pos->z);
    if (variant >= 3) {
        return NULL;
    }
#if VERSION >= VERSION_US
    if ((gTaskDoneBits[0x19] & 4) || (variant == 2)) {
#else
    if (gSeenTextBits[8] & 0x10) {
#endif
        const u8 variantIds[3] = { 3, 1, 2 };

        extra.angle = angle;
        params.owner = NULL;
        params.ownerId = 0;
        params.lightMode = 0;
        params.pos = *pos;
        extra.count = count;
        {
            Vec3f offset;

            math_dirFromAngles(angle * 0.01745329238f, 0.0f, 39.0f, &offset);
            extra.pos.x = pos->x + offset.x;
            extra.pos.y = (pos->y + offset.y) - 40.0f;
            extra.pos.z = pos->z + offset.z;
        }
        params.unk38 = variantIds[variant];
        params.flags = (u8)(altObjectType ? 0x10 : 0) | 0xE;
        params.updateFunc = 1;
#if VERSION >= VERSION_US
        if (level == LEVEL_W1_DOG_FISH) {
            params.updateFunc2 = 6;
        } else {
            params.updateFunc2 = 2;
        }
#else
        params.updateFunc2 = 2;
#endif
        params.preDrawFunc = 0;
        params.postDrawFunc = -1;
        params.lifetime = 300;
        params.model = ATTACH_MODEL_0A2;
        params.bank = 8;
        params.render.otherModeH = 0;
        params.render.setGeometryMode = 0x620405;
        params.render.clearGeometryMode = 0x40200;
        params.render.renderMode = 20;
        params.render.combiner = 0x37;
        params.render.colorDither = 0x80;
        params.render.alphaDither = 0x20;
        params.render.primMode = 0;
        params.render.envMode = 8;
        params.color0.red = 0xFF;
        params.color0.green = 0xFF;
        params.color0.blue = 0xFF;
        params.color0.alpha = 0xFF;
        params.color1.red = 0xFF;
        params.color1.green = 0xFF;
        params.color1.blue = 0xFF;
        params.color1.alpha = 0xFF;
        params.mask = zone;
        fx = effect_newModelEffect(&params, 0, 1.0f, 3, 0xFF, 0x18, 0xFF, 1);
        if (fx != NULL) {
            // copies the whole 0x18-byte extension (extraSize above); a 0x18-byte StatPickupData grows the frame
            /* port: extra is 0x14 bytes. The N64 copies 4 more from the next slot of the frame, the start of params. */
#ifdef NATIVE_PORT
            memcpy(&fx->extra, &extra, sizeof(extra));
            memcpy((u8 *)&fx->extra + sizeof(extra), &params, 0x18 - sizeof(extra));
#else
            memcpy(&fx->extra, &extra, 0x18);
#endif
        }
    } else {
        fx = func_151BEEE0(angle, pos, 3, 0xFF, variant, altObjectType, zone, 0xFF, 1);
    }
    return fx;
}

/* Rebuilds this frame's matrix: y rotation by the pickup angle, translation to `pos`, axes scaled by 0.923. */
s32 effect_buildStatPickupMatrix(ModelEffect *fx) {
    f32 scale;

    math_mtxRotateRPYF(fx->mtx[gDrawBufferIndex], 0.0f, fx->extra.statPickupAngle, 0.0f);

    scale = 0.9230000377f;
    fx->mtx[gDrawBufferIndex][3][0] = fx->params.pos.x;
    fx->mtx[gDrawBufferIndex][3][1] = fx->params.pos.y;
    fx->mtx[gDrawBufferIndex][3][2] = fx->params.pos.z;

    fx->mtx[gDrawBufferIndex][0][0] *= scale;
    fx->mtx[gDrawBufferIndex][0][1] *= scale;
    fx->mtx[gDrawBufferIndex][0][2] *= scale;
    fx->mtx[gDrawBufferIndex][1][0] *= scale;
    fx->mtx[gDrawBufferIndex][1][1] *= scale;
    fx->mtx[gDrawBufferIndex][1][2] *= scale;
    fx->mtx[gDrawBufferIndex][2][0] *= scale;
    fx->mtx[gDrawBufferIndex][2][1] *= scale;
    fx->mtx[gDrawBufferIndex][2][2] *= scale;

    return 1;
}

/* Pre-draw callback (gModelEffectPreDrawFuncs[0]): adds nothing and lets the model draw. */
Gfx *effect_preDrawModelEffectNone(Gfx *gfx, ModelEffect *fx, s32 view, u8 *needSync, u8 *proceed) {
    *proceed = TRUE;
    return gfx;
}


/*
 * Proximity check: for every active object whose bounding radius comes within 43 units of
 * params.pos, plays sound 0x511 and runs effect_showStatCounter/effect_spawnStatPickupBurst/func_151BEEE0.
 * Returns 0 if any object was in range, else 1.
 */
s32 effect_updateStatPickup(StatPickupEffect *fx) {
    s32 untouched = 1;

    {
        Actor *obj;
        StatPickupData *params;
        f32 range = 43.0f; // matching: a local keeps 43.0f in $f20 across the loop
        f32 radius;
        f32 height;
        Vec3f objPos;
        Vec3f diff;

        obj = movement_obj;
        do {
            if (effect_isPlayerActor(obj) != 0) {
                f32 dist;

                params = &fx->params;
                sprite_getActorBounds(obj, &objPos, &radius, &height);
                diff.x = objPos.x - params->pos.x;
                diff.y = objPos.y - params->pos.y;
                diff.z = objPos.z - params->pos.z;
                dist = math_vec3Length(&diff);
                if (dist - radius < range) {
                    s32 mode;
                    s32 kind; // matching: switching on fx->unk48 directly changes the frame size

                    player_setStat(obj->playernumber, 3, params->count);
                    untouched = 0;
                    sound_play(0x511, 0x7D00, 0x40, 0, 0);
                    effect_showStatCounter(fx->header.owner, fx->header.kind);
                    effect_spawnStatPickupBurst(&params->pos);
                    kind = fx->unk48;
                    switch (kind) {
                        case 1:
                            mode = 1;
                            break;
                        case 2:
                            mode = 2;
                            break;
                        case 0:
                        case 3:
                        default:
                            mode = 0;
                            break;
                    }
                    func_151BEEE0(params->angle, &fx->pos, fx->unkFC, fx->unk11B, mode, fx->flags & 0x10,
                                  fx->zone, fx->header.owner, fx->header.kind);
                }
            }
            obj++;
        /* port: the host can place gActorFrameCount before the actor array. */
#ifdef NATIVE_PORT
        } while (obj != movement_obj + (sizeof(movement_obj) / sizeof(*movement_obj)));
#else
        } while (obj != (Actor *)&gActorFrameCount); // matching: the end of movement_obj[26] by its own symbol; &movement_obj[26] changes the code
#endif
    }
    return untouched;
}

/* An object counts as active when it has a player slot, an interaction state and a valid id. */
s32 effect_isPlayerActor(Actor *obj) {
    if (obj->playernumber == 0xFF) {
        return 0;
    }
    if (obj->type == ACTOR_TYPE_NONE) {
        return 0;
    }
    if (obj->character_type == 0xFF) {
        return 0;
    }
    return 1;
}


/* Spawns one of three particle variants at pos, turned rotY degrees about the vertical axis. */
void *func_151BEEE0(f32 rotY, Vec3f *pos, s32 maxLights, u8 lightMask, u8 variant, u8 altObjectType, ZoneNode *zone, u8 owner, s32 list) {
    ModelParticle *particle;
    u8 variantIds[3] = { 4, 2, 3 };

    if (variant >= 3) {
        return NULL;
    }
    {
        ParticleSpawn spawn;
#if VERSION >= VERSION_US
        s32 i;
#endif

        spawn.radius = 1.0f;
        spawn.elasticity = 1.0f;
        spawn.sizeY = 0.9230000377f;
        spawn.sizeXZ = 0.9230000377f;
        spawn.rot.x = 0.0f;
        spawn.rot.y = rotY;
        spawn.rot.z = 0.0f;
        spawn.scale.x = 1.0f;
        spawn.scale.y = 1.0f;
        spawn.scale.z = 1.0f;
        spawn.pos = *pos;
        spawn.vel.x = 0.0f;
        spawn.vel.y = 0.0f;
        spawn.vel.z = 0.0f;
        spawn.rotVel.x = 0.0f;
        spawn.rotVel.y = 0.0f;
        spawn.rotVel.z = 0.0f;
        spawn.gravity = 0.0f;
#if VERSION >= VERSION_US
        spawn.flags = (altObjectType ? 0x4000 : 0) | 0x1D00 | 0x80000 | 0x40000;
#else
        spawn.flags = (altObjectType ? 0x4000 : 0) | 0x1F00;
#endif
        spawn.lifetime = 300;
        spawn.model = 0x26;
        spawn.variant = variantIds[variant];
        spawn.zone = zone;
        spawn.alpha = 0xFF;
#if VERSION >= VERSION_US
        if (level == LEVEL_W1_DOG_FISH) {
            spawn.updateFn = 0x18;
        } else {
            spawn.updateFn = 0;
        }
#else
        spawn.updateFn = 0;
#endif
        spawn.update2Fn = 0;
        spawn.floorHitFn = 0;
        spawn.floorType3Fn = 0;
        spawn.wallHitFn = 0;
        spawn.destroyFn = 0;
        spawn.squashFn = 0;
        spawn.matrixFn = 2;
        spawn.lightMode = 0;
        spawn.owner = NULL;
        spawn.ownerId = 0;
        spawn.fadeStart = 1;
        spawn.fadeRate = 0xFF;
        particle = particle_newModelParticle(&spawn, maxLights, lightMask, 0, owner, list);
#if VERSION >= VERSION_US
        if (particle != NULL) {
            for (i = 0; i < 2; i++) {
                particle_buildUniformMatrix(&particle->mtx[i], particle);
            }
        }
#endif
        return particle;
    }
}

/* Spawns two particle bursts at pos: one through particle_spawnPieceSpray, one through particle_spawnSpriteBurst. */
void effect_spawnStatPickupBurst(Vec3f *pos) {
    PieceSpray first;
    SpriteBurst second;

    first.countBase = 24;
    first.countRange = 10;
    first.pos = *pos;
    first.speedBase = 0.06260000169f;
    first.speedRange = 0.05810000002f;
    first.angles.yawBase = 0;
    first.angles.yawRange = 255;
    first.angles.pitchBase = -50;
    first.angles.pitchRange = 60;
    first.directionBase = 13.0f;
    first.directionRange = 13.0f;
    first.jitter = 10.3760004f;
    first.sizeBase = -1.048000097f;
    first.sizeRange = 0.9950000644f;
    first.scale = 0.9424110055f;
    first.kind = 3;
    first.lifeBase = 65;
    first.lifeRange = 30;
    particle_spawnPieceSpray(&first, 1, 0xFF, 1);

    second.countBase = 20;
    second.countRange = 8;
    second.texture = 0x6C;
    second.renderMode = 0x5103;
    second.setGeometryMode = 0x200005;
    second.clearGeometryMode = 0;
    second.timerBase = 40;
    second.timerRange = 40;
    second.frameRateBase = 0;
    second.frameRateRange = 0;
    second.a = 0xFF;
    second.r = 0xFF;
    second.g = 0x91;
    second.b = 6;
    second.r2 = 0xFF;
    second.g2 = 0xFF;
    second.b2 = 0;
    second.alphaBase = 20;
    second.alphaRange = 200;
    second.brightness = 0xFF;
    second.fadeStart = 50;
    second.fadeRate = 5;
    second.scaleStart = 50;
    second.scaleRate = 1.017730951f;
    second.sizeBase = 175.0f;
    second.sizeRange = 160.0f;
    second.pos = *pos;
    second.yawBase = 0;
    second.pitchBase = -51;
    second.yawRange = 255;
    second.pitchRange = 80;
    second.speedBase = 4.0f;
    second.speedRange = 13.0f;
    second.gravityBase = -0.007000000216f;
    second.gravityRange = -0.006000000052f;
    second.flags = 0x840E07;
    second.updateFunc = 16;
    second.deathFunc = -1;
    second.primColorMode = 8;
    second.envColorMode = 6;
    second.kind = 1;
    second.extra = 0.9411770105f;
    particle_spawnSpriteBurst(&second, 0xFF, 0xFF, 1);
}

/* Shows the value of player_getStat(0, 3) (less one, capped at 99) as a two-digit counter that slides in. */
void effect_showStatCounter(u8 owner, s32 kind) {
    CounterDisplay init;
    CounterEffect *effect;
    s32 count;
    s32 digits[2];
    CounterDisplay *display;

#if VERSION >= VERSION_US
    effect_sendEventToTimedEffects(0, MSG_57);
#endif
    count = player_getStat(0, 3);
#if VERSION >= VERSION_US
    if (count != 0) {
        count--;
    }
#endif
    if (count >= 100) {
        count = 99;
    }
    digits[0] = count / 10;
    digits[1] = count % 10;
    init.panel = NULL;
    bzero(init.digits, sizeof(init.digits));
    init.timer = 110.0f;
    init.plateau = sinf(1.905000091f);
    init.flags = 0;
    effect = effect_newTimedEffect(300, -1, 0x60, -1, 0, 0x49, sizeof(CounterDisplay), owner, kind);
    if (effect != NULL) {
        display = &effect->display;
        memcpy(display, &init, sizeof(init));
        {
            EffectParams panelConfig;
            PanelExtra panelExtra;
            s32 pad; // matching: unused stack slot
            ScreenSpriteInfo digitArg;

            panelConfig.unk38 = 0;
            panelConfig.flags = 0xC0;
            panelConfig.updateFunc = -1;
            panelConfig.updateFunc2 = 5;
            panelConfig.preDrawFunc = 3;
            panelConfig.postDrawFunc = 0;
            panelConfig.lifetime = 300;
            panelConfig.model = ATTACH_MODEL_0A3;
            panelConfig.bank = 8;
            panelConfig.render.otherModeH = 0x100000;
            panelConfig.render.setGeometryMode = 0x200004;
            panelConfig.render.clearGeometryMode = 0x60601;
            panelConfig.render.envMode = 8;
            panelConfig.render.renderMode = 1;
            panelConfig.render.combiner = 0x38;
            panelConfig.render.primMode = 0;
            panelConfig.render.colorDither = 0x80;
            panelConfig.render.alphaDither = 0x20;
            panelConfig.color0.red = 0xFF;
            panelConfig.color0.green = 0xFF;
            panelConfig.color0.blue = 0xFF;
            panelConfig.color0.alpha = 0xFF;
            panelConfig.color1.red = 0xFF;
            panelConfig.color1.green = 0xFF;
            panelConfig.color1.blue = 0xFF;
            panelConfig.color1.alpha = 0xFF;
            panelConfig.owner = 0;
            panelConfig.ownerId = 0;
            panelConfig.lightMode = 1;
            panelConfig.fadeStart = 1;
            panelConfig.fadeRate = 0xFF;
            panelConfig.pos.x = 300.0f;
#if VERSION >= VERSION_US
            if (gHudClockShown) {
                panelConfig.pos.y = 32.0f;
            } else {
                panelConfig.pos.y = 79.0f;
            }
#else
            panelConfig.pos.y = 79.0f;
#endif
            panelConfig.pos.z = 0.0f;
            panelExtra.rot = gZeroVec3f;
            panelExtra.scaleXZ = 0.3010000288f;
            panelExtra.scaleY = 0.3010000288f;
            display->panel = effect_newModelEffect(&panelConfig, 0, 1.0f, 0, 0, 0x14, owner, kind);
            if (display->panel != NULL) {
                memcpy(&display->panel->extra, &panelExtra, sizeof(panelExtra));
            }
            {
                const s32 digitSprites[10] = { 0xC4, 0xC5, 0xC6, 0xC7, 0xC8, 0xC9, 0xCA, 0xCB, 0xCC, 0xCD };
                u8 i;

#if VERSION == VERSION_DEBUG
                digitArg.halfWidth = 16.0f;
                digitArg.halfHeight = 16.0f;
#endif
                digitArg.pos.x = -500.0f;
#if VERSION >= VERSION_US
                if (gHudClockShown) {
                    digitArg.pos.y = -15.0f;
                } else {
                    digitArg.pos.y = -62.0f;
                }
#else
                digitArg.pos.y = -62.0f;
#endif
                digitArg.timer = 300;
                digitArg.flags = 0x20;
                digitArg.fadeStart = 1;
                digitArg.fadeRate = 0xFF;
                digitArg.kind = 0;
                digitArg.color1.red = 0xFF;
                digitArg.color1.green = 0xFF;
                digitArg.color1.blue = 0xFF;
                digitArg.color1.alpha = 0xFF;
                digitArg.color2.red = 0xFF;
                digitArg.color2.green = 0xFF;
                digitArg.color2.blue = 0xFF;
                digitArg.color2.alpha = 0xFF;
                digitArg.colorLevel = 0xFF;
                digitArg.render.otherModeH = 0;
                digitArg.render.setGeometryMode = 0x200004;
                digitArg.render.clearGeometryMode = 0x9F0601;
                digitArg.render.primMode = 0;
                digitArg.render.envMode = 0;
                digitArg.render.renderMode = 0x19;
                digitArg.render.combiner = 0x13;
                digitArg.render.colorDither = 0x80;
                digitArg.render.alphaDither = 0x20;
                digitArg.viewport = 0;
#if VERSION == VERSION_DEBUG
                digitArg.scaleX = 1.f; // matching: spelling it 1.0f swaps the FP registers of 0.0f and 1.0f
                digitArg.scaleY = 1.f;
                digitArg.offsetS = 0.0f;
                digitArg.offsetT = 0.0f;
#else
                digitArg.offsetS = 0.0f;
                digitArg.offsetT = 0.0f;
                digitArg.halfHeight = 16.0f;
                digitArg.halfWidth = 16.0f;
                digitArg.scaleX = 1.f; // matching: spelling it 1.0f swaps the FP registers of 0.0f and 1.0f
                digitArg.scaleY = 1.f;
#endif
                if (digits[0] == 0) {
                    digitArg.texture = digitSprites[digits[1]];
                    display->digits[0] = sprite_newScreenSprite(&digitArg, 0, NULL, 0, 0, owner, kind);
                    display->digits[1] = NULL;
                } else {
                    for (i = 0; i < 2; i++) {
                        digitArg.texture = digitSprites[digits[i]];
                        display->digits[i] = sprite_newScreenSprite(&digitArg, 0, NULL, 0, 0, owner, kind);
                    }
                }
            }
        }
    }
}

/* Update of effect_showStatCounter's counter. It waits until gCutsceneStates != 1, screen_isIrisOpen(0) != 0, screen_getViewFadeAlpha(0) == 0
 * and gLevelLoadState == 0; then, as its 110-unit timer runs down by gFrameDelta, it slides in over the first 20.57
 * units, holds, slides out over the last 20.57 and ends the effect. */
void effect_updateStatCounter(CounterEffect *effect) {
    f32 slide;
    CounterDisplay *display;

    display = &effect->display;
    if (gPauseRequested != 0 || gPaused != 0) {
        effect->base.header.state = -1;
        effect->base.header.flags |= 1;
        return;
    }
    if (!(display->flags & 1)) {
        if (gCutsceneStates[0] == 1) {
            return;
        }
        if (screen_isIrisOpen(0) == 0) {
            return;
        }
        if (screen_getViewFadeAlpha(0) != 0 || gLevelLoadState != 0) {
            return;
        }
        display->flags |= 1;
    }
    if (display->timer < 20.5700016f) {
        slide = sinf(display->timer * 0.04861448333f * 1.905000091f);
    } else if (display->timer > 89.42999268f) {
        slide = sinf((110.0f - display->timer) * 0.04861448333f * 1.905000091f);
    } else {
        slide = display->plateau;
    }
    if (display->panel != NULL) {
        display->panel->params.pos.x = slide * -85.0f + 150.0f;
#if VERSION >= VERSION_US
        if (gHudClockShown != 0) {
            display->panel->params.pos.y = 32.0f;
        } else {
            display->panel->params.pos.y = 79.0f;
        }
#endif
    }
    if (display->digits[0] != NULL) {
        // matching: the no-op / 1.0f is needed; without it IDO emits shorter code
        display->digits[0]->x = ((slide * -85.0f + 150.0f) / 1.0f + 48.0f) - 12.0f;
#if VERSION >= VERSION_US
        if (gHudClockShown != 0) {
            display->digits[0]->y = -15.0f;
        } else {
            display->digits[0]->y = -62.0f;
        }
#endif
    }
    if (display->digits[1] != NULL) {
        display->digits[1]->x = ((slide * -85.0f + 150.0f) / 1.0f + 48.0f) + 12.0f;
#if VERSION >= VERSION_US
        if (gHudClockShown != 0) {
            display->digits[1]->y = -15.0f;
        } else {
            display->digits[1]->y = -62.0f;
        }
#endif
    }
    display->timer -= gFrameDelta;
    if (display->timer < 0.0f) {
        effect->base.header.state = -1;
        effect->base.header.flags |= 1;
    }
}

/* Frees the counter's panel and digits. */
void effect_freeStatCounterParts(CounterEffect *effect) {
    u8 i;
    CounterDisplay *display = &effect->display;

    if (display->panel != NULL) {
        effect_destroyObject(&display->panel->header);
    }
    for (i = 0; i < 2; i++) {
        if (display->digits[i] != NULL) {
            effect_destroyObject(&display->digits[i]->header);
        }
    }
}

/* Destructor of effect_showStatCounter's counter effect. */
void effect_destroyStatCounter(CounterEffect *effect) {
    effect_freeStatCounterParts(effect);
    effect_defaultDestroyTimedEffect(&effect->base);
}

/* Destructor of a counter effect: frees its panel and digits, then the effect itself. */
void hud_freeCounter(CounterEffect *effect) {
    effect_freeStatCounterParts(effect);
    effect_defaultFreeTimedEffect(&effect->base);
}

#if VERSION >= VERSION_US
/* Message handler: frees the object on message 0x57. */
void hud_counterMessage(EffectHeader *obj, s32 unused, u8 msg) {
    if (msg == MSG_57) {
        effect_destroyObject(obj);
    }
}
#endif
