#include <ultra64.h>
#include "version.h"
#include "conker/camera.h"
#include "conker/effect.h"
#include "conker/flamethrower.h"
#include "conker/game.h"
#include "conker/heap.h"
#include "conker/light.h"
#include "conker/particle.h"
#include "conker/trail.h"
#include "conker/view.h"

/* This file's .rodata: the two object types of the effect objects (effect_newEffectObj), read by game/Effects/Trail/LevelStream/levelstream.c too. */
const s32 gEffectObjTypes[2] = { OBJ_TYPE_4D, OBJ_TYPE_22 };

/*
 * This file's .data. The render setup and reset display lists of the effect objects; their entry in the object
 * type table D_8008B4D4 points to them.
 */
/* port: in a 64-bit build an address in a 32-bit word is not a link-time constant. port_fillEffectObj writes these
   addresses at start-up, before any game code runs (phase 6, question 6) */
#ifdef NATIVE_PORT
Gfx gEffectObjRenderSetupDl[] = {
    gsDPPipeSync(),
    gsSPMatrix(0, G_MTX_NOPUSH | G_MTX_LOAD | G_MTX_MODELVIEW),
    gsSPTexture(0x8000, 0x8000, 0, G_TX_RENDERTILE, G_ON),
    gsSPEndDisplayList(),
};
void port_fillEffectObj(void);
void port_fillEffectObj(void) {
    gSPMatrix(&gEffectObjRenderSetupDl[1], &gIdentityMtx, G_MTX_NOPUSH | G_MTX_LOAD | G_MTX_MODELVIEW);
}
#else
Gfx gEffectObjRenderSetupDl[] = {
    gsDPPipeSync(),
    gsSPMatrix(&gIdentityMtx, G_MTX_NOPUSH | G_MTX_LOAD | G_MTX_MODELVIEW),
    gsSPTexture(0x8000, 0x8000, 0, G_TX_RENDERTILE, G_ON),
    gsSPEndDisplayList(),
};
#endif
Gfx gEffectObjRenderResetDl[] = {
    gsSPTexture(0, 0, 0, G_TX_RENDERTILE, G_OFF),
    gsSPEndDisplayList(),
};

/*
 * The handler tables, by EffectObj kind. Each kind keeps its own view of the object, so the tables are declared
 * without a prototype.
 */
/* Update handlers (head.updateKind, then head.updateKind2), (obj, dead): 0 destroys the object. */
static s32 (*gEffectObjUpdateFuncs[15])() = {
    NULL,          trail_updateMotionTrail, flamethrower_updateJet, trail_ageMatrixTrail, effect_updateFallingStream, trail_ageSurfaceTrail, trail_ageBoneTrail,
    trail_ageScatterTrail, trail_moveFallingTrail, trail_moveStreamParticles, effect_ageRibbonTrail, trail_ageFollowTrail, flamethrower_updateFlame, trail_fallAnchoredTrail,
    trail_movePissPoints,
};
static s32 (*gEffectObjUpdate2Funcs[18])() = {
    NULL,          trail_emitPissPoints, flamethrower_emitJet, trail_followMatrixTrail, effect_updateFallingStreamTrail, trail_followSurfaceTrail, trail_followBoneTrail,
    trail_emitScatterTrail, trail_fadeFallingTrail, trail_spawnStreamParticles, effect_followRibbonTrail, trail_followTarget, flamethrower_emitFlame, trail_updateCharacterTrail,
    trail_moveRibbon, trail_followWaveTrail, trail_followAnchoredTrail, trail_sampleTrackerTrail,
};
/* Shape handlers by head.tmpl.shapeKind (flag 0x10). */
static s32 (*gEffectObjShapeFuncs[8])() = {
    flamethrower_shapeFlame, trail_trimCharacterTrail, trail_shapeRibbon, trail_shapeWaveTrail, trail_shapeAnchoredTrail, trail_tracePissTrail, trail_shapeTrackerTrail,
    trail_fadeStreamEnds,
};
/* Draw handlers (head.drawKind), (obj, gfx, view): return the advanced display list. */
static Gfx *(*gEffectObjDrawFuncs[19])() = {
    NULL,          trail_drawMotionTrail, flamethrower_drawJet, trail_drawMatrixTrail, effect_drawFallingStream, trail_drawSurfaceTrail, trail_drawBoneTrail,
    trail_drawScatterTrail, trail_drawFallingTrail, trail_drawStream, effect_drawRibbonTrail, trail_drawFollowTrail, flamethrower_drawFlame, trail_drawCharacterTrail,
    trail_drawRibbon, trail_drawWaveRibbon, trail_drawAnchoredTrail, trail_drawPissTrail, trail_drawTrackerTrail,
};
/* Destroy handlers (head.tmpl.kind). */
static void (*gEffectObjDestroyFuncs[20])() = {
    effect_defaultDestroyEffectObj, trail_destroyEffectObj, trail_destroyPissTrail, flamethrower_destroyJet, trail_destroyMatrixTrail, effect_defaultDestroyEffectObj, trail_destroySurfaceTrail,
    trail_destroySurfaceTrail, effect_defaultDestroyEffectObj, trail_destroyScatterTrail, effect_defaultDestroyEffectObj, trail_destroyStreamEmitter, effect_defaultDestroyEffectObj, effect_defaultDestroyEffectObj,
    flamethrower_destroyFlame, trail_destroyCharacterTrail, effect_destroyRibbon, effect_defaultDestroyEffectObj, trail_destroyAnchoredTrail, trail_destroyTrackerTrail,
};
/* Free handlers (head.tmpl.kind). */
static void (*gEffectObjFreeFuncs[20])() = {
    effect_defaultFreeEffectObj, trail_destroyEffectObj, trail_freePissTrail, flamethrower_freeJet, trail_freeMatrixTrail, effect_defaultFreeEffectObj, trail_freeSurfaceTrail,
    trail_freeSurfaceTrail, effect_defaultFreeEffectObj, trail_freeScatterTrail, effect_defaultFreeEffectObj, trail_freeStreamEmitter, effect_defaultFreeEffectObj, effect_defaultFreeEffectObj,
    flamethrower_freeFlame, trail_freeCharacterTrail, effect_freeRibbon, effect_defaultFreeEffectObj, trail_freeAnchoredTrail, trail_freeTrackerTrail,
};
/* Message handlers (head.tmpl.kind); optional. effect_handleEffectObjMessage calls them through this prototype (the ROM
 * passes msgType as a u8). */
static void (*gEffectObjMessageFuncs[20])(EffectObj *obj, s32 msg, u8 msgType) = {
    NULL,          NULL,          trail_onPissTrailMessage, flamethrower_onJetMessage, trail_onMatrixTrailEvent, NULL,          trail_onSurfaceTrailEvent,
    trail_onSurfaceTrailEvent, trail_onBoneTrailMessage, trail_onScatterTrailMessage, NULL,          NULL,          effect_ribbonTrailMessage, trail_onFollowTrailMessage,
    flamethrower_onFlameMessage, trail_onCharacterTrailMessage, trail_onRibbonMessage, trail_onFollowerMessage, NULL,          NULL,
};

/* Per-frame update: counts down the life and runs the update handlers; any failure destroys the object. */
#if VERSION < VERSION_US
/* debug: the kinds are one word, no kind is range-checked, and the handlers get only the object */
void effect_updateEffectObj(EffectObj *obj) {
    s32 kind;
    s8 dead;

    dead = FALSE;
    if (obj->head.tmpl.flags & 1) {
        obj->head.tmpl.life -= gFrameTicks;
        if (obj->head.tmpl.life < 0) {
            dead = TRUE;
        }
    }

    if ((obj->head.kinds & 0xFF) != 0 && !dead) {
        if (gEffectObjUpdateFuncs[obj->head.kinds & 0xFF](obj) == 0) {
            dead = TRUE;
        }
    }

    if ((obj->head.kinds & 0xFF00) != 0 && !dead) {
        if (gEffectObjUpdate2Funcs[(obj->head.kinds & 0xFF00) >> 8](obj) == 0) {
            dead = TRUE;
        }
    }

    if (!dead && (obj->head.tmpl.flags & 0x10)) {
        kind = obj->head.tmpl.shapeKind;
        if (kind != -1) {
            if (gEffectObjShapeFuncs[kind](obj) == 0) {
                dead = TRUE;
            }
        }
    }

    if (dead) {
        effect_destroyObject(&obj->head.header);
    }
}
#else
void effect_updateEffectObj(EffectObj *obj) {
    s32 kind;
    s8 dead;

    dead = FALSE;
    if (obj->head.tmpl.flags & 1) {
        obj->head.tmpl.life -= gFrameTicks;
        if (obj->head.tmpl.life < 0) {
            dead = TRUE;
        }
    }

    if (obj->head.updateKind >= 15) {
        effect_destroyObject(&obj->head.header);
        return;
    }
    if (obj->head.updateKind != 0 && !dead) {
        if (gEffectObjUpdateFuncs[obj->head.updateKind](obj, dead) == 0) {
            dead = TRUE;
        }
    }

    if (obj->head.updateKind2 >= 18) {
        effect_destroyObject(&obj->head.header);
        return;
    }
    if (obj->head.updateKind2 != 0 && !dead) {
        if (gEffectObjUpdate2Funcs[obj->head.updateKind2](obj, dead) == 0) {
            dead = TRUE;
        }
    }

    if (obj->head.tmpl.flags & 0x10) {
        kind = obj->head.tmpl.shapeKind;
        if (kind < -1 || kind >= 8) {
            effect_destroyObject(&obj->head.header);
            return;
        }
        if (kind != -1 && !dead) {
            if (gEffectObjShapeFuncs[kind](obj, dead) == 0) {
                dead = TRUE;
            }
        }
    }

    if (dead) {
        effect_destroyObject(&obj->head.header);
    }
}
#endif

void effect_releaseEffectObjBuffers(EffectObj *obj) {
    particle_freeViewBuffers(obj->head.buffers);
}

/* Frees the object's buffers, then hands it to effect_defaultDestroy. obj is any view of a effect_newEffectObj object. */
void effect_defaultDestroyEffectObj(void *arg) {
    EffectObj *obj = arg;

    effect_releaseEffectObjBuffers(obj);
    effect_freeEffectObjLights(obj);
    effect_defaultDestroy(&obj->head.header);
}

/* Frees the object's buffers, then hands it to effect_defaultFree. obj is any view of a effect_newEffectObj object. */
void effect_defaultFreeEffectObj(void *arg) {
    EffectObj *obj = arg;

    effect_releaseEffectObjBuffers(obj);
    effect_freeEffectObjLights(obj);
    effect_defaultFree(&obj->head.header);
}

/* Frees the buffers effect_newEffectObj allocated. */
void effect_freeEffectObjLights(EffectObj *obj) {
    s32 i;

    // matching: the (s32) round-trips make IDO copy the buffer pointer through an int temp
#if VERSION < VERSION_US
    if (obj->head.model.handles[0] != NULL) {
        heap_setTag((void *)(s32)obj->head.model.handles[0], 4);
    }
#else
    for (i = 0; i <= gScreenLayout; i++) {
        if (obj->head.model.handles[i] != NULL) {
            heap_setTag((void *)(s32)obj->head.model.handles[i], 4);
        }
    }
#endif

    if (obj->head.model.sharedHandle != NULL) {
        heap_setTag((void *)(s32)obj->head.model.sharedHandle, 4);
    }
}

/* Runs the gEffectObjDestroyFuncs handler for header.kind (out-of-range kinds use handler 0). */
void effect_destroyEffectObj(EffectObj *obj) {
    s32 kind = obj->head.tmpl.kind;

    if (kind < 0) {
        kind = 0;
    } else if (kind >= 20) {
        kind = 0;
    }
    gEffectObjDestroyFuncs[kind](obj);
}

/* Runs the gEffectObjFreeFuncs handler for header.kind (out-of-range kinds use handler 0). */
void effect_freeEffectObj(EffectObj *obj) {
    s32 kind = obj->head.tmpl.kind;

    if (kind < 0) {
        kind = 0;
    } else if (kind >= 20) {
        kind = 0;
    }
    gEffectObjFreeFuncs[kind](obj);
}

/* Allocates an effect object with dataSize bytes of user data and header->itemCount items of itemSize bytes.
 * Returns it as void *: each caller keeps it in its own view of the object. */
#if VERSION >= VERSION_US
void *effect_newEffectObj(EffectTemplate *header, s32 dataSize, s32 itemSize, s32 updateKind, s32 updateKind2,
                    s32 drawKind, s32 maxLights, s32 lightMask, CollisionHit *hit, u8 owner, s32 list) {
#else
void *effect_newEffectObj(EffectTemplate *header, s32 unk4, s32 itemSize, s32 updateKind, s32 updateKind2,
                    s32 drawKind, s32 maxLights, s32 lightMask, CollisionHit *hit, s32 dataSize, u8 owner, s32 list) {
#endif
    EffectObj *obj;
    u8 type;
    s32 itemsSize;
#if VERSION >= VERSION_US
    s32 i;
#else
    s32 size;
#endif

    itemsSize = header->itemCount * itemSize;
#if VERSION < VERSION_US
    size = itemsSize + dataSize + sizeof(EffectObj);
#endif
    if (header->flags & 0x40) {
        type = OBJ_TYPE_4D;
    } else {
        type = OBJ_TYPE_22;
    }

#if VERSION >= VERSION_US
    obj = effect_newObject(type, list, dataSize + itemsSize + sizeof(EffectObj), 1, owner, 1);
#else
    obj = effect_newObject(type, list, size, 1, owner);
#endif
    if (obj == NULL) {
        return NULL;
    }

#if VERSION >= VERSION_US
    obj->head.userData = (u8 *)obj + sizeof(EffectObj);
    obj->head.items = (u8 *)obj->head.userData + dataSize;
#else
    obj->head.userData = (u8 *)obj + size - dataSize;
    obj->head.items = (u8 *)obj + sizeof(EffectObj);
#endif
    memcpy(&obj->head.tmpl, header, sizeof(EffectTemplate));
    obj->head.count = 0;
    obj->head.start = 0;
    obj->head.end = 0;
#if VERSION >= VERSION_US
    obj->head.updateKind = updateKind;
    obj->head.updateKind2 = updateKind2;
    obj->head.drawKind = drawKind;
#else
    obj->head.kinds = (u32)updateKind | updateKind2 << 8 | drawKind << 16;
#endif

    if (hit != NULL) {
        obj->head.collision = *hit;
    } else {
        obj->head.collision.flags = 0;
    }

    obj->head.model.maxLights = maxLights;
    obj->head.model.lightMask = lightMask;
    obj->head.model.lightCount = 0;

#if VERSION >= VERSION_US
    for (i = 0; i < 4; i++) {
        obj->head.model.handles[i] = NULL;
    }
    obj->head.model.sharedHandle = NULL;

    if (maxLights != 0) {
        for (i = 0; i <= gScreenLayout; i++) {
            obj->head.model.handles[i] = light_allocGfxLights(maxLights);
        }
        obj->head.model.sharedHandle = light_allocAmbients();
    }
#else
    if (maxLights != 0) {
        obj->head.model.handles[0] = light_allocGfxLights(maxLights);
        obj->head.model.sharedHandle = light_allocAmbients();
    } else {
        obj->head.model.handles[0] = NULL;
        obj->head.model.sharedHandle = NULL;
    }
#endif

    obj->head.modelPos.x = 0.0f;
    obj->head.modelPos.y = 0.0f;
    obj->head.modelPos.z = 0.0f;
    bzero(obj->head.buffers, sizeof(obj->head.buffers));
    return obj;
}

/* Draws the object through math_emitPointLights and then its drawKind handler; returns the advanced display list. */
void *effect_drawEffectObj(void *gfx, EffectObj *obj, s16 view) {
    s32 material;

    if (obj->head.tmpl.flags & 0x20) {
        material = obj->head.tmpl.material;
    } else {
        material = 0;
    }
    gfx = math_emitPointLights(gfx, &obj->head.model, 0, NULL, 0, view, &obj->head.modelPos, 2, material);
#if VERSION < VERSION_US
    if ((obj->head.kinds & 0xFF0000) != 0) {
        return gEffectObjDrawFuncs[(obj->head.kinds & 0xFF0000) >> 16](obj, gfx, view);
    }
#else
    if (obj->head.drawKind >= 19) {
        effect_destroyObject(&obj->head.header);
        return gfx;
    }
    if (obj->head.drawKind != 0) {
        return gEffectObjDrawFuncs[obj->head.drawKind](obj, gfx, view);
    }
#endif
    return gfx;
}

/* Runs the optional gEffectObjMessageFuncs handler for header.kind. */
void effect_handleEffectObjMessage(EffectObj *obj, s32 event, u8 eventType) {
    void (*handler)(EffectObj *, s32, u8) = gEffectObjMessageFuncs[obj->head.tmpl.kind];

    if (handler != NULL) {
        handler(obj, event, eventType);
    }
}

void effect_sendEventToEffectObjs(s32 event, u8 eventType) {
    effect_sendEventToTypes(gEffectObjTypes, 2, event, eventType);
}
