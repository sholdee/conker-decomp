#include <ultra64.h>
#include "version.h"
#include "conker/actor.h"
#include "conker/attach.h"
#include "conker/collision.h"
#include "conker/effect.h"
#include "conker/game.h"
#include "conker/math.h"
#include "conker/model.h"
#include "conker/save.h"
#include "conker/sprite.h"

/*
 * A file of its own after game/Actor/ActorMotion/actormotion: in EU, zero padding after actormotion's
 * last function puts actor_swapSlots on a new 16-aligned object start (ACCOUNTING.md, "File boundaries"); the ECTS
 * build has 4 zero bytes there too.
 */

#define OBJ_INDEX(obj) ((u32)((obj) - movement_obj))

/* Swaps two actor slots (b becomes the player with a camera), fixing up indices and carry links. */
#if VERSION == VERSION_DEBUG
void actor_swapSlots(Actor *a, Actor *b) {
    u32 idxA;
    s32 idxB;
    Actor swap;
    SpawnRecord *spawn;
    s32 i;
    s32 attach;

    idxA = OBJ_INDEX(a);
    idxB = OBJ_INDEX(b);
    math_broadcastActorSwap(a, b);
    bcopy(b, &swap, sizeof(Actor));
    bcopy(a, b, sizeof(Actor));
    bcopy(&swap, a, sizeof(Actor));
    b->playernumber = idxB;
    b->unique_id = idxB + 1;
    b->listpos = idxB;
    b->CameraPtr = &camera_global_Cameras[idxB];
    a->playernumber = idxA;
    a->unique_id = idxA + 1;
    a->listpos = idxA;
    a->CameraPtr = NULL;
    spawn = a->listpos_ptr;
    a->listpos_ptr = b->listpos_ptr;
    b->listpos_ptr = spawn;
    camera_global_Cameras[idxB].mv = b->mv;
    attach_swapOwners(b->unique_id, a->unique_id);
    if (b->blobShadow != NULL) {
        effect_destroyObject(b->blobShadow);
        b->blobShadow = NULL;
    }
    if (a->blobShadow != NULL) {
        effect_destroyObject(a->blobShadow);
        a->blobShadow = NULL;
    }
    actor_resetFade(b);
    for (i = 0; i < 25; i++) {
        if (i == idxB || i == idxA) {
            continue;
        }
        if (movement_obj[i].type == ACTOR_TYPE_NONE) {
            continue;
        }
        attach = movement_obj[i].attach_char;
        if (attach != 0) {
            attach--;
            if (attach == idxB) {
                movement_obj[i].attach_char = idxA + 1;
            } else if (attach == idxA) {
                movement_obj[i].attach_char = idxB + 1;
            }
        }
    }
}
#else
void actor_swapSlots(Actor *a, Actor *b) {
    s32 idx0; // matching: idx0, cam and pad are dead, but keep the frame layout
    Camera *cam;
    Actor swap;
    SpawnRecord *pad;
    s32 i;
    s32 u;

    math_broadcastActorSwap(a, b);
    bcopy(b, &swap, sizeof(Actor));
    bcopy(a, b, sizeof(Actor));
    bcopy(&swap, a, sizeof(Actor));
    idx0 = OBJ_INDEX(a);
    cam = &camera_global_Cameras[OBJ_INDEX(b)];
    b->playernumber = OBJ_INDEX(b);
    b->unique_id = OBJ_INDEX(b) + 1;
    b->listpos = OBJ_INDEX(b);
    b->CameraPtr = &camera_global_Cameras[OBJ_INDEX(b)];
    a->playernumber = OBJ_INDEX(a);
    a->unique_id = OBJ_INDEX(a) + 1;
    a->listpos = OBJ_INDEX(a);
    a->CameraPtr = NULL;
    // matching: u carries the spawn pointer here and an index below; a pointer local of its own grows the frame
    u = (s32)a->listpos_ptr;
    a->listpos_ptr = b->listpos_ptr;
    b->listpos_ptr = (SpawnRecord *)u;
    camera_global_Cameras[OBJ_INDEX(b)].mv = b->mv;
#if VERSION >= VERSION_US
    b->mv->SniperState = 0;
#endif
    attach_swapOwners(b->unique_id, a->unique_id);
    if (b->blobShadow != NULL) {
        effect_destroyObject(b->blobShadow);
        b->blobShadow = NULL;
    }
    if (a->blobShadow != NULL) {
        effect_destroyObject(a->blobShadow);
        a->blobShadow = NULL;
    }
    actor_resetFade(b);
    for (i = 0; i < 25; i++) {
        if (i == OBJ_INDEX(b) || i == OBJ_INDEX(a)) {
            continue;
        }
        if (movement_obj[i].type == ACTOR_TYPE_NONE) {
            continue;
        }
        u = movement_obj[i].attach_char;
        if (u != 0) {
            u--;
            if (u == OBJ_INDEX(b)) {
                movement_obj[i].attach_char = OBJ_INDEX(a) + 1;
            } else if (u == OBJ_INDEX(a)) {
                movement_obj[i].attach_char = OBJ_INDEX(b) + 1;
            }
        }
    }
#if VERSION >= VERSION_US
    if (b->lifting >= 100) {
        u8 x = b->lifting - 100;
        movement_obj[x].carried = OBJ_INDEX(b) + 100;
    }
    actor_onAnimChanged(b);
#endif
}
#endif

/* Recomputes the body cylinder ratios: bodyRadiusOverHeight = radius / height, bodyHeightOverRadius = height / radius (radius bodyRadius, height bodyHeight). */
void actor_updateBodyRatios(Actor *actor) {
    if (actor->bodyHeight && actor->bodyRadius) {
        f32 radius = actor->bodyRadius;
        actor->bodyRadiusOverHeight = radius / actor->bodyHeight;
        actor->bodyHeightOverRadius = actor->bodyHeight / radius;
    } else {
        actor->bodyHeightOverRadius = actor->bodyRadiusOverHeight = 0.0f;
    }
}

/* Sets the body radius to scale_xz * radius. */
void actor_setBodyRadius(Actor *actor, f32 radius) {
    actor->bodyRadius = actor->scale_xz * radius;
    actor_updateBodyRatios(actor);
}

/* Sets the body height to scale_y * height. */
void actor_setBodyHeight(Actor *actor, f32 height) {
    actor->bodyHeight = actor->scale_y * height;
    actor_updateBodyRatios(actor);
}

/* actor_updateBodyRatios for the hit cylinder (radius hitRadius, height hitHeight). */
void actor_updateHitRatios(Actor *actor) {
    if (actor->hitHeight && actor->hitRadius) {
        f32 radius = actor->hitRadius;
        actor->hitRadiusOverHeight = radius / actor->hitHeight;
        actor->hitHeightOverRadius = actor->hitHeight / radius;
    } else {
        actor->hitRadiusOverHeight = 0.0f;
        actor->hitHeightOverRadius = 0.0f;
    }
}

/* Sets the actor's scale and rescales its hit and body cylinders from the type info. */
void actor_setScale(Actor *actor, f32 xzScale, f32 yScale) {
    ModelDef *info;

    actor->scale_xz = xzScale;
    actor->scale_y = yScale;
    if (actor->character_type != 255) {
        info = gModelDefs[actor->character_type];
        actor->hitRadius =  (info->hitRadius * actor->scale_xz);
        actor->hitHeight =  (info->hitHeight * actor->scale_y);
        actor->hitOffsetY =  (info->hitOffsetY * actor->scale_y);
        actor->bodyRadius =  (info->unk1A * actor->scale_xz);
        actor->bodyHeight =  (info->unk1C * actor->scale_y);
        actor->bodyOffsetY =  (info->unk1E * actor->scale_y);
        actor_updateBodyRatios(actor);
        actor_updateHitRatios(actor);
    }
}

/*
 * Scrolls texture tile `tile` of actor type `type` (set `set`) by (ds, dt), wrapping at the tile size;
 * with `absolute` set the coordinates are set instead. Coordinates are packed 12:12 in unk0.
 */
void actor_scrollTypeTexture(s32 type, s32 tile, s32 ds, s32 dt, s32 set, s32 absolute) {
    Gfx *base, *entry; /* G_SETTILESIZE-style words: w0 = flags in the top byte, s:t packed 12:12; w1 = tile size - 2 */
    s32 packed, wrapS, wrapT, newS, newT, tmp, flag;

    newS = 0;
    wrapS = 0;
    wrapT = 0;
    if (gModelData[type] == NULL) {
        return;
    }
    base = gModelDlParts[type][set];
    packed = ((Gfx *)((u8 *)base + tile * 8))->words.w1; // matching: byte offsets, not base[tile]
    wrapS = ((packed >> 12) & 0xFFF) + 2;
    wrapT = (packed & 0xFFF) + 2;
    entry = ((Gfx *)((u8 *)base + tile * 8));
    packed = entry->words.w0;
    flag = absolute;
    if (flag != 0) {
        newS = ds & 0xFFF;
    } else {
        tmp = ((packed >> 12) & 0xFFF) + ds;
        newS = tmp;
        if (wrapS < tmp) {
            newS = tmp - wrapS;
        } else if (tmp < 0) {
            newS = tmp + wrapS;
        }
    }
    if (flag != 0) {
        newT = dt & 0xFFF;
    } else {
        tmp = (packed & 0xFFF) + dt;
        newT = tmp;
        if (wrapT < tmp) {
            newT = tmp - wrapT;
        } else if (tmp < 0) {
            newT = tmp + wrapT;
        }
    }
    packed = (packed & 0xFF000000) | (newT & 0xFFF) | ((newS & 0xFFF) << 12);
    entry->words.w0 = packed;
}

/* Rewrites texture coordinates in the current vertex buffer of every visible actor of `type`. */
void actor_rotateModelTexCoords(s32 type, s32 firstVtx, s32 count, s32 firstCoord, s32 angle, s32 set, s32 doubleSize) {
    s32 i;
    s32 w;
    s32 h;
    Vtx *vtx;

    if (gModelSavedTexCoords[type] != 0) {
        for (i = 0; i < 25; i++) {
            if (movement_obj[i].type == ACTOR_TYPE_NONE) continue;
            if (type != movement_obj[i].character_type) continue;
            if (movement_obj[i].activeFlags == 0) continue;
            w = gModelTextures[type][set].width;
            h = gModelTextures[type][set].height;
            if (doubleSize != 0) {
                w *= 2;
                h *= 2;
            }
            vtx = ((Vtx **)movement_obj[i].modelData)[gDrawBufferIndex];
            if (vtx != NULL) {
                vtx += firstVtx;
                sprite_rotateTexcoords(vtx, (s16 (*)[2])gModelSavedTexCoords[type] + firstCoord, count, angle, h, w);
            }
        }
    }
}

/*
 * Scrolls the texture coordinates of `count` vertices (vertex group `group`, or from the start) in the
 * actor's current vertex buffer, copying from the other buffer and wrapping at (wrapS, wrapT).
 */
void actor_scrollVertexTexCoords(Actor *actor, s32 group, s32 arg2, s32 wrapS, s32 wrapT, s32 count, s32 ds, s32 dt) {
    Vtx *source;
    Vtx *target;
    s32 offset;
    s32 i;

    /* two vertex buffers per model (double-buffered by gDrawBufferIndex) */
    target = (Vtx *)actor->modelData[actor->current_lod][gDrawBufferIndex];
    source = (Vtx *)actor->modelData[actor->current_lod][!gDrawBufferIndex];
    if (target == NULL) {
        return;
    }
    if (group != -1) {
        offset = gModelVtxIndices[actor->character_type][group] * sizeof(Vtx);
        target = (Vtx *)((u8 *)target + offset);
        source = (Vtx *)((u8 *)source + offset);
    }
#if VERSION >= VERSION_US
    if (ds != 0) {
        if (wrapS < target->v.tc[0]) {
            ds -= wrapS;
        } else if (target->v.tc[0] < 0) {
            ds += wrapS;
        }
    }
    if (dt != 0) {
        if (wrapT < target->v.tc[1]) {
            dt -= wrapT;
        } else if (target->v.tc[1] < 0) {
            dt += wrapT;
        }
    }
#else
    if (wrapS < target->v.tc[0]) {
        ds -= wrapS;
    } else if (target->v.tc[0] < 0) {
        ds += wrapS;
    }
    if (wrapT < target->v.tc[1]) {
        dt -= wrapT;
    } else if (target->v.tc[1] < 0) {
        dt += wrapT;
    }
#endif
    for (i = 0; i < count; i++) {
        target[i].v.tc[0] = source[i].v.tc[0] + ds;
        target[i].v.tc[1] = source[i].v.tc[1] + dt;
    }
}

/* Calls effect_setOnFire for every other player touching the actor this frame (gCollidedActors mask). */
void actor_igniteTouching(Actor *actor) {
    s32 i;
    s32 self;
    ActorCtl *movement;

    self = actor - movement_obj;
    for (i = 0; i < gPlayerCount; i++) {
        if (i == self) {
            continue;
        }
        if (((1 << i) & gCollidedActors) == 0) {
            continue;
        }
        movement = movement_obj[i].mv;
        if (movement == NULL) {
            continue;
        }
        if (movement->on_fire != 0) {
            continue;
        }
        effect_setOnFire(actor, &movement_obj[i], 1);
    }
}

/* Respawns the actor in place: rebuilds its slot from its spawn entry (spawn), keeping position, angles and camera. */
void actor_respawnInPlace(Actor *actor, s32 type, s32 interaction_state, f32 scale) {
    SpawnRecord *spawn;
    s32 pathIdx;
    s32 index;
    Camera *camera;
    f32 x;
    f32 y;
    f32 z;
    f32 pitch;
    f32 theta;
    f32 leanAngle;
    s32 angle;

    pathIdx = actor->listpos;
    spawn = actor->listpos_ptr;
    spawn->type = type;
    spawn->interaction_state = interaction_state;
    spawn->xz_scale = scale;
    spawn->y_scale = scale;
    spawn->removed = 0;
    camera = actor->CameraPtr;
    x = actor->xpos;
    y = actor->ypos;
    z = actor->zpos;
    pitch = actor->vtilt;
    theta = actor->theta;
    leanAngle = actor->lean_angle;
    angle = actor->angle;
    index = actor - movement_obj;
    actor_remove(actor, 0);
    collision_spawnObject(spawn, pathIdx, 0, 0, index + 1);
    actor->CameraPtr = camera;
    actor->xpos = x;
    actor->ypos = y;
    actor->zpos = z;
    actor->vtilt = pitch;
    actor->theta = theta;
    actor->lean_angle = leanAngle;
    actor->angle = angle;
    actor->langle = angle;
    actor->old_xpos = x;
    actor->old_ypos = y;
    actor->old_zpos = actor->zpos;
    actor->fallStartY = actor->ypos;
    actor->CameraPtr->mv = actor->mv;
}
