#include <ultra64.h>
#include <math.h>
#include "conker/camera.h"
#include "conker/collision.h"
#include "conker/effect.h"
#include "conker/game.h"
#include "conker/script.h"
#include "conker/weapon.h"
#include "version.h"


static const Vec3f gLegBonePointOffset = { 0.0f, -45.0f, 0.0f };

/* Transforms the fixed point gLegBonePointOffset by the bone selected by `slot` (3-8); returns 0 for other slots. */
s32 effect_getLegBonePoint(Vec3f *out, Actor *owner, u8 slot) {
    s32 bone;

    switch (slot) {
    case 3:
        bone = 41;
        break;
    case 4:
        bone = 45;
        break;
    case 5:
        bone = 49;
        break;
    case 6:
        bone = 53;
        break;
    case 7:
        bone = 57;
        break;
    case 8:
        bone = 61;
        break;
    default:
        return 0;
    }
    math_transformOffset(&gLegBonePointOffset, out, &owner->ob_matrix_ptr[bone]);
    return 1;
}

s32 effect_selectLegImpactEffect(s32 arg0, s32 arg1) {
    return 14;
}

/* Spawns a weapon_spawnImpactBurst effect at the bone point of `slot`, if the owner has a skeleton. */
void effect_spawnLegImpactBurst(Actor *owner, s32 slot, s32 arg2) {
    Vec3f pos;

    if (owner->ob_matrix_ptr != NULL) {
        effect_getLegBonePoint(&pos, owner, slot);
        weapon_spawnImpactBurst(&pos, 0xFF, 0);
    }
}

struct SwayObject {
#ifdef NATIVE_PORT /* port: phase 6, view padded by real offsets (question 49): a game view of ModelParticle, padded by the real offsets of its fields; the sway is at MODEL_PARTICLE_DATA */
    u8 pad0[(int)__builtin_offsetof(ModelParticle, rot)];
    f32 rotX;
    f32 unk24;
    f32 rotZ;
    u8 pad2C[(int)__builtin_offsetof(ModelParticle, pos) - (int)__builtin_offsetof(ModelParticle, rot) - 12];
    f32 x;
    f32 y;
    f32 z;
    u8 pad44[(int)sizeof(ModelParticle) - (int)__builtin_offsetof(ModelParticle, pos) - 12];
#else
    u8 pad0[0x20];
    f32 rotX;
    f32 unk24;
    f32 rotZ;
    u8 pad2C[0xC];
    f32 x;
    f32 y;
    f32 z;
#if VERSION >= VERSION_US
    u8 pad44[0x12C];
#else
    u8 pad44[0x11C]; /* debug: the sway at 0x160 (effect_updateSway), as ModelParticle is 0x10 shorter */
#endif
#endif
    Sway sway;
};

/* Steps the object's sway and stores the resulting X/Z rotation. */
s32 effect_updateSway(SwayObject *obj) {
    Sway *sway = &obj->sway;

    obj->rotX = sway->amplitudeX * sinf(sway->phaseX);
    obj->rotZ = sway->amplitudeZ * sinf(sway->phaseZ);
    sway->phaseX = math_wrapRadians(sway->phaseX + sway->speedX * gFrameDelta);
    sway->phaseZ = math_wrapRadians(sway->phaseZ + sway->speedZ * gFrameDelta);
    return 1;
}

/* Same as effect_updateSway for the model's embedded SwayBlock. */
s32 effect_updateModelSway(DynModel *model) {
    SwayBlock *block = (SwayBlock *)&model->buffers[model->buffersSize];

    block->rotX = block->sway.amplitudeX * sinf(block->sway.phaseX);
    block->rotZ = block->sway.amplitudeZ * sinf(block->sway.phaseZ);
    block->sway.phaseX = math_wrapRadians(block->sway.phaseX + block->sway.speedX * gFrameDelta);
    block->sway.phaseZ = math_wrapRadians(block->sway.phaseZ + block->sway.speedZ * gFrameDelta);
    return 1;
}

/* Builds the model's matrix for this frame from its SwayBlock rotation and position. */
s32 effect_buildSwayMatrix(DynModel *model, s32 viewport) {
    MtxF mtx;
    SwayBlock *block;

    block = DYNMODEL_USERDATA(model);
    math_mtxRotateRPYF(mtx, block->rotX, 0.0f, block->rotZ);
    mtx[3][0] = block->pos.x;
    mtx[3][1] = block->pos.y;
    mtx[3][2] = block->pos.z;
    guMtxF2L(mtx, &model->mtx[gDrawBufferIndex]);
    return 1;
}

/* Places the point (0, -495, 0) of the linked object's exaggerated sway frame into the effect's light. */
s32 effect_placeSwayLight(LightEffect *effect) {
    SwayObject **link;
    f32 outZ;
    f32 outY;
    f32 outX;
    MtxF mtx;

    link = (SwayObject **)&effect->data;
    math_mtxRotateRPYF(mtx, (*link)->rotX * 3.0f, 0.0f, (*link)->rotZ * 3.0f);
    mtx[3][0] = (*link)->x;
    mtx[3][1] = (*link)->y;
    mtx[3][2] = (*link)->z;
    math_transformPoint(mtx, 0.0f, -495.0f, 0.0f, &outX, &outY, &outZ);
    effect->light->x = outX;
    effect->light->y = outY;
    effect->light->z = outZ;
    return 1;
}

void effect_levelHookW3HauntedHouse(Camera *actor) {
    Actor *state;
    s32 mode;

    state = actor->CharPtr;
#if VERSION >= VERSION_US
    if (state->unk102 != 0 && state->stunned == 0) {
        effect_setZonesDisabledForTransport(actor, TRUE);
        if (actor->Mode != 0x100 && actor->cmdRunning == 0) {
            if (camera_pushMode(actor, 0x80, 0, 0, CAMERA_MODE_TRANSPORT) != 0) {
                actor->AvailableModes |= 0x300400;
                actor->AvailableModes &= ~6;
                actor->DistIndex = 1;
                actor->DistMask = 3;
                camera_loadDistancePreset(actor);
            }
            actor->height = 29.0f;
            actor->idealHeight = 29.0f;
            actor->IdealTripodMagnitude = 200.0f;
            actor->YOffsetTget = -19.0f;
            if (actor->TonyHitsClear == 0) {
                if (actor->TripodMagnitude - actor->IdealTripodMagnitude > 0.5f * actor->IdealTripodMagnitude) {
                    camera_placeAtObject(actor, actor->CharPtr);
                }
            }
        }
    } else {
        state->alpha = 0xFF;
        if (actor->CharContext == 59) {
            effect_setZonesDisabledForTransport(actor, TRUE);
            if (actor->Mode != 0x100 && actor->cmdRunning == 0) {
                if (camera_pushMode(actor, 8, 0, 0, CAMERA_MODE_TRANSPORT) != 0) {
                    actor->AvailableModes |= 0x300000;
                    actor->AvailableModes &= ~4;
                    actor->DistIndex = 1;
                    actor->DistMask = 3;
                }
                actor->Tightness = 0;
                actor->height = 125.0f;
                actor->idealHeight = 125.0f;
                actor->IdealTripodMagnitude = 220.0f;
                actor->YOffsetTget = 30.0f;
            }
        } else {
            mode = actor->Mode;
            if ((mode == 8 || mode == 0x80) && actor->cmdRunning == 0) {
                camera_popMode(actor, CAMERA_MODE_TRANSPORT);
            }
            if (actor->DistIndex == 1) {
                actor->DistIndex = 2;
                camera_loadDistancePreset(actor);
            }
            effect_setZonesDisabledForTransport(actor, FALSE);
        }
    }
    if (script_query(1, 0x405A, ZONE_QUERY_CONTAINS, 0x9000) != 0) {
        actor->AvailableModes |= 0x80000000;
    } else {
        actor->AvailableModes &= ~0x80000000;
    }
    if (script_query(1, 0x405E, ZONE_QUERY_CONTAINS, 0x9000) != 0) {
        actor->AvailableModes |= 0x10000;
    } else {
        actor->AvailableModes &= ~0x10000;
    }
    if (script_query(1, 0x405F, ZONE_QUERY_CONTAINS, 0x2000) != 0) {
        actor->AvailableModes |= 0x10;
    } else {
        actor->AvailableModes &= ~0x10;
    }
#else
    if (state->unk102 != 0 && state->stunned == 0) {
        if (actor->Mode != 0x100) {
            if (camera_pushMode(actor, 0x80, 0, 0, CAMERA_MODE_TRANSPORT) != 0) {
                actor->AvailableModes |= 0x300000;
                actor->AvailableModes &= ~6;
                actor->DistIndex = 1;
                actor->DistMask = 3;
                camera_loadDistancePreset(actor);
            }
            actor->height = 29.0f;
            actor->idealHeight = 29.0f;
            actor->IdealTripodMagnitude = 200.0f;
            actor->YOffsetTget = -19.0f;
        }
    } else if (actor->CharContext == 59) {
        if (actor->Mode != 0x100 && actor->cmdRunning == 0) {
            if (camera_pushMode(actor, 8, 0, 0, CAMERA_MODE_TRANSPORT) != 0) {
                actor->AvailableModes |= 0x300000;
                actor->AvailableModes &= ~4;
                actor->DistIndex = 1;
                actor->DistMask = 3;
                camera_loadDistancePreset(actor);
                actor->Tightness = 0;
            }
        }
    } else {
        mode = actor->Mode;
        if ((mode == 8 || mode == 0x80) && actor->cmdRunning == 0) {
            camera_popMode(actor, CAMERA_MODE_TRANSPORT);
        }
    }
#endif
}

#if VERSION >= VERSION_US
/* Calls script_command(0, id, disabled) for ids 0x4016-0x4023, 0x405D and 0x405F, and 0x4063-0x4065 when bit 3 of gTaskDoneBits byte 0x15 is set. */
void effect_setZonesDisabledForTransport(Camera *camera, s32 disabled) {
    s32 i;

    for (i = 0; i < 14; i++) {
        script_command(0, 0x4016 + i, disabled);
    }
    script_command(0, 0x405D, disabled);
    script_command(0, 0x405F, disabled);
    if (gTaskDoneBits[0x15] & 8) {
        script_command(0, 0x4063, disabled);
        script_command(0, 0x4064, disabled);
        script_command(0, 0x4065, disabled);
    }
}
#endif
