#include <ultra64.h>
#include "conker/anim.h"
#include "conker/attach.h"
#include "conker/camera.h"
#include "conker/collision.h"
#include "conker/effect.h"
#include "conker/game.h"
#include "conker/heap.h"
#include "conker/light.h"
#include "conker/particle.h"
#include "conker/prop.h"
#include "conker/text.h"
#include "conker/view.h"
#include "libc/stddef.h"
#include "libc/string.h"
#include "version.h"

/* Each view's orthographic projection (view_buildOrthoMatrices of game/View/ViewOrtho/viewortho builds them). */
Mtx gViewOrthoMtxs[4];

#if VERSION >= VERSION_US
/* The model effect types, for effect_sendEventToModelEffects's event. */
const s32 gModelEffectTypes[3] = { OBJ_TYPE_36, OBJ_TYPE_4C, OBJ_TYPE_5B };
#endif

/* The model effect type's render setup and teardown display lists (object type table). */
/* port: in a 64-bit build an address in a 32-bit word is not a link-time constant. port_fillModelEffect writes these
   addresses at start-up, before any game code runs (phase 6, question 6) */
#ifdef NATIVE_PORT
Gfx gModelEffectRenderSetupDl[] = {
    gsDPPipeSync(),
    gsSPMatrix(0, G_MTX_MODELVIEW | G_MTX_LOAD | G_MTX_NOPUSH),
    gsSPTexture(0x8000, 0x8000, 0, G_TX_RENDERTILE, G_ON),
    gsSPEndDisplayList(),
};
void port_fillModelEffect(void);
void port_fillModelEffect(void) {
    gSPMatrix(&gModelEffectRenderSetupDl[1], &gIdentityMtx, G_MTX_MODELVIEW | G_MTX_LOAD | G_MTX_NOPUSH);
}
#else
Gfx gModelEffectRenderSetupDl[] = {
    gsDPPipeSync(),
    gsSPMatrix(&gIdentityMtx, G_MTX_MODELVIEW | G_MTX_LOAD | G_MTX_NOPUSH),
    gsSPTexture(0x8000, 0x8000, 0, G_TX_RENDERTILE, G_ON),
    gsSPEndDisplayList(),
};
#endif
Gfx gModelEffectRenderTeardownDl[] = {
    gsSPTexture(0, 0, 0, G_TX_RENDERTILE, G_OFF),
    gsSPEndDisplayList(),
};

/* Update callbacks (EffectParams.updateFunc, .updateFunc2, the third set): each returns 0 when the effect
   is done. Declared without a prototype where the entries take their own effect views. */
s32 (*gModelEffectUpdateFuncs[])() = { effect_moveModelEffect, effect_updateStatPickup, particle_bobEffect, effect_updateFadeInEffect };
s32 (*gModelEffectUpdate2Funcs[])(ModelEffect *) = {
    effect_resetModelEffectRoot, effect_setModelEffectRootRotScale,
    effect_buildStatPickupMatrix, text_updateCashModel, effect_placeScreenCashModel, effect_setModelEffectRootFromExtra,
#if VERSION >= VERSION_US
    func_150C52CC,
#endif
};

/* Pre-draw and post-draw callbacks (EffectParams.preDrawFunc, .postDrawFunc). */
Gfx *(*gModelEffectPreDrawFuncs[])(Gfx *, ModelEffect *, s32, u8 *, u8 *) = {
    effect_preDrawModelEffectNone, text_preDrawCashModel, effect_preDrawScreenCashModel, effect_preDrawModelEffectOrtho,
};
Gfx *(*gModelEffectPostDrawFuncs[])(Gfx *, ModelEffect *, s32, u8 *) = { effect_postDrawModelEffectProjection };

/*
 * Spawns a model effect from `params`, with `extraSize` bytes of extension at 0x120. The object type
 * is 0x5B or 0x4C when params->flags has 0x80 or 0x10 set, else 0x36.
 */
ModelEffect *effect_newModelEffect(EffectParams *params, s32 anim, f32 speed, s32 attachArg, s32 arg4, s32 extraSize,
                      u8 owner, s32 list) {
    ModelEffect *fx;
    s32 type;
#if VERSION >= VERSION_US
    s32 i;
#endif

    type = OBJ_TYPE_36;
    if (params->flags & 0x80) {
        type = OBJ_TYPE_5B;
    } else if (params->flags & 0x10) {
        type = OBJ_TYPE_4C;
    }
#if VERSION >= VERSION_US
    fx = effect_newObject(type, list, extraSize + offsetof(ModelEffect, extra), 1, owner, 1);
#else
    fx = effect_newObject(type, list, extraSize + offsetof(ModelEffect, extra), 1, owner);
#endif
    if (fx == NULL) {
        return NULL;
    }
    memcpy(&fx->params, params, sizeof(EffectParams));
    anim_createInstance(fx->params.model, fx->params.bank, &fx->displayLists, &fx->displayListCount, &fx->segment1,
                  &fx->unk78, &fx->model);
    guMtxIdentF(fx->mtx[0]);
    guMtxIdentF(fx->mtx[1]);
    fx->model->matrices[0] = fx->mtx[0];
    fx->model->matrices[1] = fx->mtx[1];
    anim_play(fx->model, 1, anim, speed, 0.0f, 0);
    fx->attach.maxLights = attachArg;
    fx->attach.lightMask = arg4;
    fx->attach.lightCount = 0;
#if VERSION >= VERSION_US
    for (i = 0; i < 4; i++) {
        fx->attach.handles[i] = NULL;
    }
    fx->attach.sharedHandle = NULL;
    if (attachArg) {
        for (i = 0; i <= gScreenLayout; i++) {
            fx->attach.handles[i] = light_allocGfxLights(attachArg);
        }
        fx->attach.sharedHandle = light_allocAmbients();
    }
#else
    if (attachArg) {
        fx->attach.handles[0] = light_allocGfxLights(attachArg);
        fx->attach.sharedHandle = light_allocAmbients();
    } else {
        fx->attach.handles[0] = NULL;
        fx->attach.sharedHandle = NULL;
    }
#endif
    return fx;
}

#if VERSION >= VERSION_US
/* Frees the attachment's light buffers made by effect_newModelEffect. */
void effect_freeModelEffectLights(ModelEffect *fx) {
    s32 i;

    // matching: the (s32) round-trips make IDO copy the buffer pointer through an int temp
    for (i = 0; i <= gScreenLayout; i++) {
        if (fx->attach.handles[i] != NULL) {
            heap_setTag((void *)(s32)fx->attach.handles[i], 4);
        }
    }
    if (fx->attach.sharedHandle != NULL) {
        heap_setTag((void *)(s32)fx->attach.sharedHandle, 4);
    }
}
#endif


/* Destroy handler: frees the attachments and model instance, then the object (effect_defaultDestroy). */
void effect_destroyModelEffect(ModelEffect *fx) {
#if VERSION >= VERSION_US
    effect_freeModelEffectLights(fx);
#endif
    attach_releaseModel(fx->params.model);
    anim_freeInstance(fx->model);
    effect_defaultDestroy(&fx->header);
}

/* As effect_destroyModelEffect, but releases the object through effect_defaultFree. */
void effect_freeModelEffect(ModelEffect *fx) {
#if VERSION >= VERSION_US
    effect_freeModelEffectLights(fx);
#endif
    attach_releaseModel(fx->params.model);
    anim_freeInstance(fx->model);
    effect_defaultFree(&fx->header);
}

/*
 * Update handler: counts the lifetime down (flag 1), runs both update callbacks and animates the
 * model. With flag 0x20 the alpha fades out over the last fadeStart ticks. The effect is destroyed
 * when its lifetime runs out or a callback returns 0.
 */
void effect_updateModelEffect(ModelEffect *fx) {
    s32 value; // matching: one local for both callback indices and the faded alpha
    u8 dead;
    s16 lifetime;

    dead = FALSE;
    if (fx->params.flags & 1) {
        fx->params.lifetime -= gFrameTicks;
        if (fx->params.lifetime < 0) {
            dead = TRUE;
        }
    }
    if (!dead) {
        value = fx->params.updateFunc;
        if (value != -1) {
            if (gModelEffectUpdateFuncs[value](fx) == 0) {
                dead = TRUE;
            }
        }
        value = fx->params.updateFunc2;
        if (value != -1) {
            if (gModelEffectUpdate2Funcs[value](fx) == 0) {
                dead = TRUE;
            }
        }
    }
    if (!dead) {
        anim_updateInstance(fx->model);
    }
    if (!dead && (fx->params.flags & 0x20)) {
        lifetime = fx->params.lifetime;
        if (lifetime < fx->params.fadeStart) {
            value = lifetime * fx->params.fadeRate;
            if (value < fx->params.color0.alpha) {
                fx->params.color0.alpha = value;
            }
        }
    }
    if (dead) {
        effect_destroyObject(&fx->header);
    }
}

/*
 * Draw handler for `view`: runs the pre-draw callback (which may cancel the draw), honours the view
 * mask, sets up geometry mode, prim/env colours and other modes, binds segments 3 (model matrices),
 * 1 and 8 (opaque or translucent variant), then calls the model's display lists.
 */
Gfx *effect_drawModelEffect(Gfx *gfx, ModelEffect *fx, s16 view) {
    s32 i;
    u8 needSync;
    s16 primR, primG, primB, primA;
    s16 envR, envG, envB, envA;

    needSync = TRUE;
    if (fx->params.preDrawFunc != -1) {
        u8 proceed;

        gfx = gModelEffectPreDrawFuncs[fx->params.preDrawFunc](gfx, fx, view, &needSync, &proceed);
        if (!proceed) {
            return gfx;
        }
    }
    if ((fx->params.flags & 8) && (fx->params.mask != NULL) && !(fx->params.mask->views & (1 << view))) {
        return gfx;
    }
    gfx = math_gfxUpdateGeometryMode(gfx, fx->params.render.setGeometryMode, fx->params.render.clearGeometryMode);
    math_pickPrimColour(&primR, &primG, &primB, &primA, fx->params.color0.red, fx->params.color0.green, fx->params.color0.blue,
                  fx->params.color0.alpha, fx->params.color1.red, fx->params.color1.green, fx->params.color1.blue,
                  fx->params.color1.alpha, 0xFF, fx->params.render.primMode);
    math_pickEnvColour(&envR, &envG, &envB, &envA, fx->params.color0.red, fx->params.color0.green, fx->params.color0.blue,
                  fx->params.color0.alpha, fx->params.color1.red, fx->params.color1.green, fx->params.color1.blue,
                  fx->params.color1.alpha, 0xFF, fx->params.render.envMode);
    gfx = math_gfxSetEnvColor(gfx, envR, envG, envB, envA, &needSync);
    gfx = math_gfxSetPrimColor(gfx, 0, 0, primR, primG, primB, primA, &needSync);
    gfx = particle_setCombineMode(gfx, fx->params.render.combiner, &needSync);
    gfx = math_gfxSetOtherMode(gfx,
                        fx->params.render.otherModeH | G_TP_PERSP | G_TF_BILERP | G_TC_FILT | fx->params.render.colorDither |
                            fx->params.render.alphaDither,
                        gEffectRenderModes[fx->params.render.renderMode].cycle1 | gEffectRenderModes[fx->params.render.renderMode].cycle2, &needSync);
    if (fx->params.flags & 2) {
        s32 flags = fx->params.flags;

        gfx = math_emitPointLights(gfx, &fx->attach, fx->params.lightMode, fx->params.owner, fx->params.ownerId, view,
                            &fx->params.pos, (flags & 4) ? 1 : 0, 0);
    }
#if VERSION >= VERSION_US
    gDPPipeSync(gfx++);
#endif
    gDPSetFogColor(gfx++, 0, 0, 0, 0xFF);
    gSPSegment(gfx++, 3, fx->model->partMtx[gDrawBufferIndex]);
    gSPSegment(gfx++, 1, fx->segment1);
    if (fx->params.color0.alpha < 0xFF || fx->params.color1.alpha < 0xFF) {
        gSPSegment(gfx++, 8, (fx->params.flags & 0x40) ? gEffectXluNoZRenderModes : gEffectXluRenderModes);
    } else {
        gSPSegment(gfx++, 8, (fx->params.flags & 0x40) ? gEffectOpaNoZRenderModes : gEffectOpaRenderModes);
    }
    for (i = 0; i < fx->displayListCount; i++) {
        gSPDisplayList(gfx++, fx->displayLists[i]);
    }
    if (fx->params.postDrawFunc != -1) {
        gfx = gModelEffectPostDrawFuncs[fx->params.postDrawFunc](gfx, fx, view, &needSync);
    }
    return gfx;
}

/* Update callback (gModelEffectUpdate2Funcs[0]): resets this frame's root matrix to identity. */
s32 effect_resetModelEffectRoot(ModelEffect *fx) {
    guMtxIdentF(fx->mtx[gDrawBufferIndex]);
    return TRUE;
}

/* effect_newModelEffect plus a 0x38-byte extension copied from `extra`. */
ModelEffect *effect_newMovingModelEffect(EffectParams *params, EffectMotion *motion, s32 anim, f32 speed, s32 attachArg, s32 arg5,
                      s32 extraSize, u8 owner, s32 list) {
    ModelEffect *fx;

    fx = effect_newModelEffect(params, anim, speed, attachArg, arg5, extraSize + sizeof(EffectExtra), owner, list);
    if (fx == NULL) {
        return NULL;
    }
    /* port: the N64 copies the 4 bytes past the EffectMotion (stale stack bytes of the caller) into extra.raw[13],
       which no code reads; give 0 (question 77) */
#ifdef NATIVE_PORT
    memcpy(&fx->extra, motion, sizeof(EffectMotion));
    fx->extra.raw[13] = 0.0f;
#else
    memcpy(&fx->extra, motion, sizeof(EffectExtra)); /* 4 bytes past an EffectMotion */
#endif
    return fx;
}

/* Update callback (gModelEffectUpdate2Funcs[1]): root matrix = rotation extra.rot, uniform scale, translation pos. */
s32 effect_setModelEffectRootRotScale(ModelEffect *fx) {
    EffectMotion *motion;

    motion = &fx->extra.motion;
    math_mtxRotateRPYF(fx->mtx[gDrawBufferIndex], motion->rot.x, motion->rot.y, motion->rot.z);
    fx->mtx[gDrawBufferIndex][3][0] = fx->params.pos.x;
    fx->mtx[gDrawBufferIndex][3][1] = fx->params.pos.y;
    fx->mtx[gDrawBufferIndex][3][2] = fx->params.pos.z;
    fx->mtx[gDrawBufferIndex][0][0] *= motion->scale;
    fx->mtx[gDrawBufferIndex][0][1] *= motion->scale;
    fx->mtx[gDrawBufferIndex][0][2] *= motion->scale;
    fx->mtx[gDrawBufferIndex][1][0] *= motion->scale;
    fx->mtx[gDrawBufferIndex][1][1] *= motion->scale;
    fx->mtx[gDrawBufferIndex][1][2] *= motion->scale;
    fx->mtx[gDrawBufferIndex][2][0] *= motion->scale;
    fx->mtx[gDrawBufferIndex][2][1] *= motion->scale;
    fx->mtx[gDrawBufferIndex][2][2] *= motion->scale;
    return TRUE;
}

/*
 * Update callback (gModelEffectUpdateFuncs[0]): integrates extra.motion. Drag is applied once per elapsed tick,
 * gravity accelerates vel.y, and pos advances by vel*t + a*t^2/2; rot advances by rotVel.
 */
s32 effect_moveModelEffect(ModelEffect *fx) {
    EffectMotion *motion;
    Vec3f oldVel;
    f32 accelX;
    f32 accelY;
    f32 accelZ;
    s32 i;

    motion = &fx->extra.motion;
    if (motion->flags & 1) {
        oldVel = motion->vel;
        if (motion->flags & 8) {
            for (i = gFrameTicks; i != 0; i--) {
                motion->vel.x *= motion->drag;
                motion->vel.z *= motion->drag;
            }
        }
        if (motion->flags & 4) {
            motion->vel.y += motion->gravity * gFrameDelta;
            accelY = motion->gravity;
        } else {
            accelY = 0.0f;
        }
        accelX = (motion->vel.x - oldVel.x) * gFrameDeltaInv;
        accelZ = (motion->vel.z - oldVel.z) * gFrameDeltaInv;
        fx->params.pos.x += (oldVel.x + 0.5f * accelX * gFrameDelta) * gFrameDelta;
        fx->params.pos.y += (oldVel.y + 0.5f * accelY * gFrameDelta) * gFrameDelta;
        fx->params.pos.z += (oldVel.z + 0.5f * accelZ * gFrameDelta) * gFrameDelta;
    }
    if (motion->flags & 2) {
        motion->rot.x += motion->rotVel.x * gFrameDelta;
        motion->rot.y += motion->rotVel.y * gFrameDelta;
        motion->rot.z += motion->rotVel.z * gFrameDelta;
    }
    return TRUE;
}

/*
 * Event handler: lets effect_handleOwnerActorEvent track or retarget this effect's owner. In the debug build it
 * follows an owner swap itself and, when the owner goes away, clears the owner instead of destroying the effect.
 */
void effect_modelEffectMessage(ModelEffect *fx, s32 event, u8 eventType) {
#if VERSION >= VERSION_US
    effect_handleOwnerActorEvent(event, eventType, &fx->params.owner, &fx->params.ownerId, fx);
#else
    if (eventType == MSG_2D) {
        Actor *actorA = ((ActorSwapMsg *)event)->actorA;

        if (actorA == fx->params.owner) {
            fx->params.owner = ((ActorSwapMsg *)event)->actorB;
            fx->params.ownerId = ((ActorSwapMsg *)event)->idB;
        } else if (fx->params.owner == ((ActorSwapMsg *)event)->actorB) {
            fx->params.owner = actorA;
            fx->params.ownerId = ((ActorSwapMsg *)event)->idA;
        }
    } else if (eventType == MSG_00) {
        Actor *actor = ((ActorRef *)event)->actor;

        if (actor == fx->params.owner || ((ActorRef *)event)->uniqueId == fx->params.ownerId) {
            fx->params.owner = NULL;
            fx->params.ownerId = 0;
        }
    }
#endif
}

/* Update callback (gModelEffectUpdate2Funcs[5]): root matrix from the extension, see effect_setModelEffectRootXform. */
s32 effect_setModelEffectRootFromExtra(ModelEffect *fx) {
    effect_setModelEffectRootXform(fx, fx->extra.raw);
    return TRUE;
}

/*
 * Sets this frame's root matrix to rotation xform[0..2], translated to pos, with the X and Z
 * axes scaled by xform[3] and the Y axis by xform[4].
 */
void effect_setModelEffectRootXform(ModelEffect *fx, f32 *xform) {
    math_mtxRotateRPYF(fx->mtx[gDrawBufferIndex], xform[0], xform[1], xform[2]);
    fx->mtx[gDrawBufferIndex][3][0] = fx->params.pos.x;
    fx->mtx[gDrawBufferIndex][3][1] = fx->params.pos.y;
    fx->mtx[gDrawBufferIndex][3][2] = fx->params.pos.z;
    fx->mtx[gDrawBufferIndex][0][0] *= xform[3];
    fx->mtx[gDrawBufferIndex][0][1] *= xform[3];
    fx->mtx[gDrawBufferIndex][0][2] *= xform[3];
    fx->mtx[gDrawBufferIndex][1][0] *= xform[4];
    fx->mtx[gDrawBufferIndex][1][1] *= xform[4];
    fx->mtx[gDrawBufferIndex][1][2] *= xform[4];
    fx->mtx[gDrawBufferIndex][2][0] *= xform[3];
    fx->mtx[gDrawBufferIndex][2][1] *= xform[3];
    fx->mtx[gDrawBufferIndex][2][2] *= xform[3];
}


/* Pre-draw callback (gModelEffectPreDrawFuncs[3]): loads the identity modelview and this view's projection. */
Gfx *effect_preDrawModelEffectOrtho(Gfx *gfx, ModelEffect *fx, s32 view, u8 *needSync, u8 *proceed) {
    gSPMatrix(gfx++, &gIdentityMtx, G_MTX_MODELVIEW | G_MTX_LOAD | G_MTX_NOPUSH);
    gSPMatrix(gfx++, &gViewOrthoMtxs[view], G_MTX_PROJECTION | G_MTX_LOAD | G_MTX_NOPUSH);
    *proceed = TRUE;
    return gfx;
}

/* Post-draw callback (gModelEffectPostDrawFuncs[0]): reloads this view's projection matrices for the current frame. */
Gfx *effect_postDrawModelEffectProjection(Gfx *gfx, ModelEffect *fx, s32 view, u8 *needSync) {
    gSPMatrix(gfx++, &gViews[view].projectionMtx[gDrawBufferIndex],
              G_MTX_PROJECTION | G_MTX_LOAD | G_MTX_NOPUSH);
    gSPMatrix(gfx++, gViewMtxBuffers[gDrawBufferIndex] + view, G_MTX_PROJECTION | G_MTX_MUL | G_MTX_NOPUSH);
    return gfx;
}


#if VERSION >= VERSION_US
/* Sends an event to every model effect. */
void effect_sendEventToModelEffects(s32 event, u8 eventType) {
    effect_sendEventToTypes(gModelEffectTypes, 3, event, eventType);
}
#endif
