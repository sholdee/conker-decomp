#include <ultra64.h>

#include "structs.h"
#include "effects.h"
#include "conker/collision.h"
#include "conker/game.h"
#include "conker/gfx.h"
#include "conker/level.h"
#include "conker/prop.h"
#include "conker/rom.h"
#include "conker/texture.h"
#include "version.h"

/*
 * This file saw allocate_memory with a u32 tag, not the s32 tag of conker/heap.h, so it does not include
 * conker/heap.h and declares allocate_memory here.
 */
/* matching: this file saw a u32 tag (see level_spawnObjects: the hoisted 1 it passes is shared with the 1U compare) */
void *allocate_memory(s32 size, u32 tag, s32 align, s32 mode); /* init/Heap/Allocator/allocator.c */

static u16 gCullRadiusTooSmallCount; // objects whose preset radius is too small (level_setObjectCullRadius)
static u16 gCullRadiusComputedCount; // objects whose radius was computed
static u16 gCullRadiusLargeEnoughCount; // objects whose preset radius is large enough

/* Creates the level's objects (db_Object_array) from its two placement lists and allocates per-object buffers. */
void level_spawnObjects(s32 levelId, s32 arg1) {
    s32 i;
    s32 found;
    s32 id;
    u32 loaded;
    s32 j;
#ifdef NATIVE_PORT /* port: phase 6, literal offset (question 54): both placement lists contain 0x44-byte records */
    u8 (*spawns)[0x44];
    u8 (*groupedSpawns)[0x44];
    Gfx *displayList;
    s32 *materials;
#else
    ObjectSpawn *spawns;
    ObjectSpawn *groupedSpawns;
#endif
    ModelAsset *model;
    ObjectFunc behavior;
    s32 off; // matching: unused, but IDO reserves its stack slot
    WorldObject *obj;
    s8 setStateBit2;
    s32 isBehavior22;
    ModelAsset *levelModel;
#ifdef NATIVE_PORT /* port: phase 6, literal offset (question 54): step by the 0x44-byte placement size */
    u8 (*base)[0x44];
#else
    ObjectSpawn *base;
#endif

    D_800DBF88 = 0xFF;
    spawns = NULL;
    groupedSpawns = NULL;
    setStateBit2 = FALSE;
    gCullRadiusTooSmallCount = gCullRadiusComputedCount = gCullRadiusLargeEnoughCount = 0;
    i = rom_loadPathTo(&spawns, 2, 0xB, levelId);
#ifdef NATIVE_PORT /* port: phase 6, literal offset (question 54): divide the file size by the 0x44-byte placement stride */
    gUngroupedObjectCount = i / sizeof(*spawns);
#else
    gUngroupedObjectCount = i / sizeof(ObjectSpawn);
#endif
    gWorldObjectCount = gUngroupedObjectCount;
#ifdef NATIVE_PORT /* port: phase 6, literal offset (question 54): divide the file size by the 0x44-byte placement stride */
    gGroupedObjectCount = rom_loadPathTo(&groupedSpawns, 3, 0xC, levelId, 2) / sizeof(*groupedSpawns);
#else
    gGroupedObjectCount = rom_loadPathTo(&groupedSpawns, 3, 0xC, levelId, 2) / sizeof(ObjectSpawn);
#endif
    gWorldObjectCount += gGroupedObjectCount;
    db_Object_array = allocate_memory(gWorldObjectCount * sizeof(WorldObject), 1, 2, 0);
    if (db_Object_array == NULL) {
        gWorldObjectCount = 0;
        gGroupedObjectCount = 0;
        gUngroupedObjectCount = 0;
        return;
    }
    // base[i] is object i's spawn: the first list, then the grouped list
    base = spawns;
    for (i = 0; i < gWorldObjectCount; i++) {
        if (i == gUngroupedObjectCount) {
            base = &groupedSpawns[-i]; // so that base[i] is groupedSpawns[0]
        }
        found = 0;
        isBehavior22 = FALSE;
        obj = &db_Object_array[i];
#ifdef NATIVE_PORT /* port: phase 6, literal offset (question 54): the placement stores six halfwords before its display list and three scales at 0x20 */
        obj->x = *(s16 *)&base[i][0x00];
        obj->y = *(s16 *)&base[i][0x02];
        obj->z = *(s16 *)&base[i][0x04];
        obj->t = *(s16 *)&base[i][0x06];
        obj->u = *(s16 *)&base[i][0x08];
        obj->v = *(s16 *)&base[i][0x0A];
        obj->xScale = *(f32 *)&base[i][0x20];
        obj->yScale = *(f32 *)&base[i][0x24];
        obj->zScale = *(f32 *)&base[i][0x28];
#else
        obj->x = base[i].x;
        obj->y = base[i].y;
        obj->z = base[i].z;
        obj->t = base[i].rotX;
        obj->u = base[i].rotY;
        obj->v = base[i].rotZ;
        obj->xScale = base[i].scaleX;
        obj->yScale = base[i].scaleY;
        obj->zScale = base[i].scaleZ;
#endif
#ifdef NATIVE_PORT /* port: phase 6, literal offset (question 54): copy the word at 0x0C into the low word of the pointer to keep the 32-bit load */
        displayList = NULL;
        __builtin_memcpy(&displayList, &base[i][0x0C], sizeof(u32));
        /* Convert each copied address back to a pointer so R1 restores the window base. */
        obj->displayList = (Gfx *)(size_t)(u32)(size_t)displayList;
#else
        obj->displayList = base[i].displayList;
#endif
#ifdef NATIVE_PORT /* port: phase 6, literal offset (question 54): the placement state byte is at 0x3C */
        obj->state = base[i][0x3C] & ~8;
#else
        obj->state = base[i].state & ~8;
#endif
        obj->fadeDistance = 0;
#ifdef NATIVE_PORT /* port: phase 6, literal offset (question 54): the inactive flag is at 0x34 */
        obj->inactive = base[i][0x34];
#else
        obj->inactive = base[i].inactive;
#endif
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7): read the placement data and behavior addresses from their file words */
        obj->moveData.data = (void *)(size_t)*(u32 *)&base[i][0x18];
        behavior = (ObjectFunc)(size_t)*(u32 *)&base[i][0x14];
#else
        obj->moveData.data = base[i].data;
        behavior = base[i].behavior.func;
#endif
#ifdef NATIVE_PORT /* port: phase 6, literal offset (question 54): the behavior word at 0x14 can hold an index */
        if (*(u32 *)&base[i][0x14] < 0xFFFF) {
#else
        if (base[i].behavior.index < 0xFFFF) {
#endif
            // matching: the (s32) casts keep the compares on a copy of the loaded word
#ifdef NATIVE_PORT /* port: phase 6, literal offset (question 54): the behavior index is at 0x14 */
            if ((s32)*(u32 *)&base[i][0x14] == 0x28 || (s32)*(u32 *)&base[i][0x14] == 0x42) {
#else
            if ((s32)base[i].behavior.index == 0x28 || (s32)base[i].behavior.index == 0x42) {
#endif
                obj->state |= 4;
                setStateBit2 = TRUE;
            }
#ifdef NATIVE_PORT /* port: phase 6, literal offset (question 54): the behavior index is at 0x14 */
            obj->moveProc = gObjectBehaviors[*(u32 *)&base[i][0x14]].moveProc;
            obj->onContact = gObjectBehaviors[*(u32 *)&base[i][0x14]].onContact;
            obj->contactNonPlayers = gObjectBehaviors[*(u32 *)&base[i][0x14]].contactNonPlayers;
            if (*(u32 *)&base[i][0x14] == 22) {
#else
            obj->moveProc = gObjectBehaviors[base[i].behavior.index].moveProc;
            obj->onContact = gObjectBehaviors[base[i].behavior.index].onContact;
            obj->contactNonPlayers = gObjectBehaviors[base[i].behavior.index].contactNonPlayers;
            if (base[i].behavior.index == 22) {
#endif
                isBehavior22 = TRUE;
            }
        } else {
            obj->moveProc = behavior;
            obj->onContact = NULL;
        }
#ifdef NATIVE_PORT /* port: phase 6, literal offset (question 54): the floor material is at 0x38 */
        obj->floorHitAttrib = *(s32 *)&base[i][0x38];
#else
        obj->floorHitAttrib = base[i].material;
#endif
        obj->touch.floor.unk7C = 0;
        obj->touch.floor.tri = 0;
        obj->touch.i.c = 0;
        obj->sound_id = 0;
        obj->attach = 0;
        obj->effectFlags = 0;
        obj->task_flag = TASK_FLAG_LOCKED;
        obj->spinX = obj->spinY = obj->spinZ = 0.0f;
        obj->moveX = obj->moveY = obj->moveZ = obj->spinZ; // matching: 0 via spinZ, not a literal
        obj->yOffset = 0;
        obj->alpha = 0xFF;
        obj->dst_fade_alpha[0] = obj->dst_fade_alpha[1] = obj->dst_fade_alpha[2] = obj->dst_fade_alpha[3] = 0xFF;
        obj->object_num = i;
        obj->shadow = NULL;
        obj->unk98 = 0;
        if (obj->displayList == NULL) {
#ifdef NATIVE_PORT /* port: phase 6, literal offset (question 54): the model ID follows the four-byte display list address */
            id = *(s32 *)&base[i][0x10];
#else
            id = base[i].modelId;
#endif
#if VERSION >= VERSION_US
            for (j = gUngroupedObjectCount; j < i; j++) {
#else
            for (j = 0; j < i; j++) {
#endif
#ifdef NATIVE_PORT /* port: phase 6, literal offset (question 54): compare the display list and model ID words of both placements */
                if (*(u32 *)&base[j][0x0C] == *(u32 *)&base[i][0x0C] && *(s32 *)&base[j][0x10] == *(s32 *)&base[i][0x10]
#else
                if (base[j].displayList == base[i].displayList && base[j].modelId == base[i].modelId
#endif
                    && db_Object_array[j].displayList != NULL) {
                    found = j + 1;
                    break;
                }
            }
            if (!found) {
                model = rom_loadPathTable(&loaded, 0, 0, 2, 3, id);
                obj->model = model;
            }
            if (found) {
                obj->srcVertices = db_Object_array[found - 1].srcVertices;
                obj->displayList = db_Object_array[found - 1].displayList;
                obj->normals = db_Object_array[found - 1].normals;
                obj->numVertices = db_Object_array[found - 1].numVertices;
                obj->materials = db_Object_array[found - 1].materials;
            } else {
#ifdef NATIVE_PORT /* port: phase 6, literal offset (question 54): model vertices start after the ten header words */
                obj->srcVertices = (Vtx *)((u8 *)model + 0x28);
#else
                obj->srcVertices = model->vertices;
#endif
#ifdef NATIVE_PORT /* port: phase 6, literal offset (question 54): read the display list address from the model header */
                displayList = NULL;
                __builtin_memcpy(&displayList, model, sizeof(u32));
                obj->displayList = (Gfx *)(size_t)(u32)(size_t)displayList;
#else
                obj->displayList = model->displayList;
#endif
#ifdef NATIVE_PORT /* port: phase 6, literal offset (question 54): the third model word holds the normals address */
                obj->normals = ((s32 *)model)[2];
#else
                obj->normals = model->normals;
#endif
                obj->numVertices = (Vtx *)obj->displayList - obj->srcVertices;
#ifdef NATIVE_PORT /* port: phase 6, literal offset (question 54): read the materials address from the model header */
                materials = NULL;
                __builtin_memcpy(&materials, (u8 *)model + 0x10, sizeof(u32));
                obj->materials = (s32 *)(size_t)(u32)(size_t)materials;
#else
                obj->materials = model->materials;
#endif
            }
            if (i >= gUngroupedObjectCount) {
                obj->hasShadow = gGroupedObjectDefaults[id].hasShadow;
                obj->shadowSize = gGroupedObjectDefaults[id].shadowSize;
                obj->cullRadiusXZ = gGroupedObjectDefaults[id].cullRadiusXZ;
                obj->cullRadiusY = gGroupedObjectDefaults[id].cullRadiusY;
                obj->object_status = gGroupedObjectDefaults[id].flags;
                obj->state = gGroupedObjectDefaults[id].state & ~8;
                obj->effectFlags = gGroupedObjectDefaults[id].effectFlags;
                if (setStateBit2) { // set once any object of behavior 0x28 or 0x42 is seen: from then on every grouped NULL-list object gets bit 2
                    obj->state |= 4;
                }
                obj->drawDistance = gGroupedObjectDefaults[id].drawDistance;
#ifdef NATIVE_PORT /* port: phase 6, literal offset (question 54): the placement ID is at 0x33 */
                obj->unique_id = base[i][0x33];
#else
                obj->unique_id = base[i].id;
#endif
            } else {
#ifdef NATIVE_PORT /* port: phase 6, literal offset (question 54): read cull, shadow, distance and ID fields at their placement offsets */
                obj->cullRadiusXZ = *(u16 *)&base[i][0x2E];
                obj->cullRadiusY = *(u16 *)&base[i][0x30];
                obj->object_status = base[i][0x32];
                obj->hasShadow = base[i][0x2C];
                obj->shadowSize = base[i][0x2D];
                obj->drawDistance = *(u16 *)&base[i][0x40];
                if (base[i][0x33] != 0) {
                    obj->unique_id = base[i][0x33];
#else
                obj->cullRadiusXZ = base[i].cullRadiusXZ;
                obj->cullRadiusY = base[i].cullRadiusY;
                obj->object_status = base[i].flags;
                obj->hasShadow = base[i].hasShadow;
                obj->shadowSize = base[i].shadowSize;
                obj->drawDistance = base[i].drawDistance;
                if (base[i].id != 0) {
                    obj->unique_id = base[i].id;
#endif
                } else {
                    obj->unique_id = level_findFreeObjectId(TRUE);
                }
            }
#if VERSION >= VERSION_US
            if (id == 0x71) {
                obj->floorHitAttrib = 0xE;
            }
#endif
            if (obj->moveProc != NULL || isBehavior22) {
                if (obj->inactive == 0) {
                    obj->viewFlags = 0xF;
                } else {
                    obj->viewFlags = 0;
                }
            } else {
                obj->viewFlags = 0x80;
            }
            obj->modelId = id;
        } else {
#ifdef NATIVE_PORT /* port: phase 6, literal offset (question 54): the model ID follows the four-byte display list address */
            obj->modelId = *(s32 *)&base[i][0x10] | 0x8000;
#else
            obj->modelId = base[i].modelId | 0x8000;
#endif
            if ((s32)obj->displayList == 1 || (s32)obj->displayList == 2) {
                for (j = 0; j < i; j++) {
#ifdef NATIVE_PORT /* port: phase 6, literal offset (question 54): compare the display list and model ID words of both placements */
                    if (*(u32 *)&base[j][0x0C] == *(u32 *)&base[i][0x0C] && *(s32 *)&base[j][0x10] == *(s32 *)&base[i][0x10]
#else
                    if (base[j].displayList == base[i].displayList && base[j].modelId == base[i].modelId
#endif
                        && db_Object_array[j].displayList != NULL) {
                        found = j + 1;
                        break;
                    }
                }
                if (!found) {
#ifdef NATIVE_PORT /* port: phase 6, literal offset (question 54): the model ID follows the four-byte display list address */
                    id = *(s32 *)&base[i][0x10];
#else
                    id = base[i].modelId;
#endif
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7): read the model address from a level table word */
                    levelModel = (ModelAsset *)(size_t)((u32 (*)[2])gLevelModels)[id][0];
#else
                    levelModel = gLevelModels[id].model;
#endif
#ifdef NATIVE_PORT /* port: phase 6, literal offset (question 54): the display list follows the vertices at file offset 0x28 */
                    obj->numVertices = (*(u32 *)levelModel - (u32)(size_t)((u8 *)levelModel + 0x28)) / sizeof(Vtx);
#else
                    obj->numVertices = ((u32)levelModel->displayList - (u32)levelModel->vertices) / sizeof(Vtx);
#endif
#ifdef NATIVE_PORT /* port: phase 6, literal offset (question 54): model vertices start after the ten header words */
                    obj->srcVertices = (Vtx *)((u8 *)levelModel + 0x28);
#else
                    obj->srcVertices = levelModel->vertices;
#endif
#ifdef NATIVE_PORT /* port: phase 6, literal offset (question 54): read the materials address from the model header */
                    materials = NULL;
                    __builtin_memcpy(&materials, (u8 *)levelModel + 0x10, sizeof(u32));
                    obj->materials = (s32 *)(size_t)(u32)(size_t)materials;
#else
                    obj->materials = levelModel->materials;
#endif
#ifdef NATIVE_PORT /* port: phase 6, literal offset (question 54): the third model word holds the normals address */
                    obj->normals = ((s32 *)levelModel)[2];
#else
                    obj->normals = levelModel->normals;
#endif
                } else {
                    obj->numVertices = db_Object_array[found - 1].numVertices;
                    obj->srcVertices = db_Object_array[found - 1].srcVertices;
                    obj->materials = db_Object_array[found - 1].materials;
                    obj->normals = db_Object_array[found - 1].normals;
                }
                if ((s32)obj->displayList == 2) {
                    obj->viewFlags = 0;
                } else {
                    obj->viewFlags = 0x80;
                }
                if (!found) {
#ifdef NATIVE_PORT /* port: phase 6, literal offset (question 54): read the display list address from the model header */
                    displayList = NULL;
                    __builtin_memcpy(&displayList, levelModel, sizeof(u32));
                    obj->displayList = (Gfx *)(size_t)(u32)(size_t)displayList;
#else
                    obj->displayList = levelModel->displayList;
#endif
                } else {
                    obj->displayList = db_Object_array[found - 1].displayList;
                }
#ifdef NATIVE_PORT /* port: phase 6, literal offset (question 54): the effect flags are at 0x3E */
                obj->effectFlags = *(u16 *)&base[i][0x3E];
#else
                obj->effectFlags = base[i].effectFlags;
#endif
                obj->model = NULL;
            }
#ifdef NATIVE_PORT /* port: phase 6, literal offset (question 54): read cull, shadow, distance and ID fields at their placement offsets */
            obj->cullRadiusXZ = *(u16 *)&base[i][0x2E];
            obj->cullRadiusY = *(u16 *)&base[i][0x30];
            obj->object_status = base[i][0x32];
            obj->hasShadow = base[i][0x2C];
            obj->shadowSize = base[i][0x2D];
            obj->drawDistance = *(u16 *)&base[i][0x40];
            if (base[i][0x33] != 0) {
                obj->unique_id = base[i][0x33];
#else
            obj->cullRadiusXZ = base[i].cullRadiusXZ;
            obj->cullRadiusY = base[i].cullRadiusY;
            obj->object_status = base[i].flags;
            obj->hasShadow = base[i].hasShadow;
            obj->shadowSize = base[i].shadowSize;
            obj->drawDistance = base[i].drawDistance;
            if (base[i].id != 0) {
                obj->unique_id = base[i].id;
#endif
            } else {
                obj->unique_id = level_findFreeObjectId(TRUE);
            }
        }
#ifdef NATIVE_PORT /* port: phase 6, literal offset (question 54): pass the placement at its file stride to the radius calculation */
        level_setObjectCullRadius(obj, (ObjectSpawn *)base[i]);
#else
        level_setObjectCullRadius(obj, &base[i]);
#endif
        if (obj->moveProc == NULL && !isBehavior22) {
            obj->viewFlags |= 0x20;
        }
        if (!found) {
            texture_resolveDl(obj->displayList, 0, 1, 0x3F, 0);
            level_rebaseDlNormals((DlCommand *)obj->displayList, (u32)model);
        }
    }
    for (i = 0; i < gWorldObjectCount; i++) {
        obj = &db_Object_array[i];
        if (obj->srcVertices == NULL) {
            continue;
        }
        if ((obj->state & 1) == 1U) {
            obj->vertices[0] = allocate_memory(obj->numVertices * sizeof(Vtx), 1, 2, 0);
            obj->vertices[1] = allocate_memory(obj->numVertices * sizeof(Vtx), 1, 2, 0);
        } else {
            obj->vertices[0] = obj->vertices[1] = obj->srcVertices;
        }
        if (obj->vertices[0] != obj->srcVertices) {
            for (j = 0; j < obj->numVertices; j++) {
                obj->vertices[0][j] = obj->srcVertices[j];
            }
            if (obj->vertices[0] != obj->vertices[1]) {
                for (j = 0; j < obj->numVertices; j++) {
                    obj->vertices[1][j] = obj->srcVertices[j];
                }
            }
        }
    }
    gObjectMtxsA = allocate_memory(gWorldObjectCount * 0x40, 1, 2, 0);
    gObjectMtxsB = allocate_memory(gWorldObjectCount * 0x40, 1, 2, 0);
    gObjectBlocks = allocate_memory(gWorldObjectCount * sizeof(void *), 1, 0, 0);
    gObjectBlockDelays = allocate_memory(gWorldObjectCount, 1, 0, 0);
    for (i = 0; i < 4; i++) {
        gViewDrawLists[i] = allocate_memory(gWorldObjectCount * 4, 1, 0, 0);
    }
    gWorldObjectContacts = allocate_memory(gWorldObjectCount * sizeof(s32), 1, 0, 0);
    for (i = 0; i < gWorldObjectCount; i++) {
        gWorldObjectContacts[i] = 0;
    }
    for (i = gUngroupedObjectCount; i < gWorldObjectCount; i++) {
        if (db_Object_array[i].unique_id == 0) {
            db_Object_array[i].unique_id = level_findFreeObjectId(FALSE);
        }
    }
}

/* Saves the display list and source vertices of object D_800DBF88, unless it is 0xFF (none). */
void func_15004574(void) {
    if (D_800DBF88 != 0xFF) {
        D_800DBF8C = db_Object_array[D_800DBF88].displayList;
        D_800DBF90 = db_Object_array[D_800DBF88].srcVertices;
    }
}

/* Does nothing. */
void func_150045BC(void) {
}

/*
 * Prepares the objects for the level: builds each object's matrices for both frames (or, for objects with
 * state bit 0, transforms its vertices into its per-frame copies), then probes the floor under objects
 * with view flag 0x20.
 */
void level_prepareObjects(s32 levelId) {
    s32 i;
    WorldObject *obj;
    MtxF mtx;
    s32 j;
    u32 floorFlags;
    f32 floorY;
    void *floorTri;
    f32 x;
    f32 y;
    f32 z;

    level_clearObjectBlocks();
    guMtxIdentF(gObjectIdentityMtxs[0]);
    guMtxIdentF(gObjectIdentityMtxs[1]);
    for (i = 0; i < gWorldObjectCount; i++) {
        obj = &db_Object_array[i];
        if (obj->moveProc == NULL || obj->moveProc == prop_scrollTexture || obj->moveProc == prop_registerTextureScroll) {
            obj->attach = 3;
        }
        if (!(obj->state & 1)) {
            gfx_getObjectModelMtx(mtx, obj);
            guMtxF2L(mtx, &(*gObjectMtxBuffers[gDrawBufferIndex])[i]);
            bcopy(&(*gObjectMtxBuffers[gDrawBufferIndex])[i], &(*gObjectMtxBuffers[!gDrawBufferIndex])[i], sizeof(Mtx));
        }
        if (obj->moveProc == prop_emptyBehavior22) {
            obj->moveProc = NULL;
        }
        if ((obj->state & 1) == 1) {
            gfx_getObjectModelMtx(mtx, obj);
            for (j = 0; j < obj->numVertices; j++) {
                math_transformPoint(mtx, obj->srcVertices[j].v.ob[0], obj->srcVertices[j].v.ob[1],
                              obj->srcVertices[j].v.ob[2], &x, &y, &z);
                obj->vertices[0][j].v.ob[0] = x;
                obj->vertices[0][j].v.ob[1] = y;
                obj->vertices[0][j].v.ob[2] = z;
            }
            bcopy(obj->vertices[0], obj->vertices[1], obj->numVertices * sizeof(Vtx));
        }
        collision_selectMap(2);
        if ((obj->viewFlags & 0x80) == 0x80 && (obj->object_status & 0x60) != 0x20) {
            gSurfSetA[0] = i;
            collision_transformPropTris(1, gSurfSetA, 1);
        }
    }
    for (i = 0; i < gWorldObjectCount; i++) {
        obj = &db_Object_array[i];
        if (obj->inactive == 1) {
            continue;
        }
        if ((obj->viewFlags & 0x20) == 0x20) {
            collision_findFloorInRange(&floorTri, NULL, &floorY, NULL, &floorFlags, NULL, obj->x, obj->y, obj->z, obj->y,
                          i + 1, NULL, -10000.0f, 20000.0f);
#ifdef NATIVE_PORT /* port: phase 6, runtime-view cast (question 51): store the floor probe's triangle in one word of touch */
            obj->touch.floor.tri = (__typeof__(obj->touch.floor.tri))(size_t)floorTri;
#else
            obj->touch.floor.tri = floorTri;
#endif
            obj->touch.floor.y = floorY;
        }
    }
}
/*
 * Relocates a display list: adds `offset` to the address of each G_VTX (and G_DL) command and
 * `normalsOffset` to the address of each G_MOVEMEM of the vertex normals (G_MV_NORMALS).
 */
void level_relocateDl(DlCommand *dl, s32 offset, s32 normalsOffset) {
    s32 i;
    DlCommand *p;
    s8 cmd;

    i = 0;
    // matching: the byte reload through a u8 pointer picks IDO's register for p
    /* port: byte 0 of a host-order command word is not its opcode */
#ifndef NATIVE_PORT
    if ((s8)*(u8 *)&dl[i] != (s8)G_ENDDL) {
#else
    if (dl[i].opcode != (s8)G_ENDDL) {
#endif
        p = &dl[i];
        cmd = p->opcode;
        do {
            i++;
            switch (cmd) {
                case G_DL: // never matches: cmd is signed
                    p->addr += offset;
                    break;
                case G_VTX:
                    p->addr += offset;
                    break;
                case (s8)G_MOVEMEM:
                    if (p->index == G_MV_NORMALS) {
                        p->addr += normalsOffset;
                    }
                    break;
            }
            p = &dl[i];
            cmd = p->opcode;
        } while ((s8)G_ENDDL - cmd != 0); // matching: as a subtraction, for the bne operand order
    }
}

/* Clears every object's handle and release delay. */
void level_clearObjectBlocks(void) {
    s32 i;

    for (i = 0; i < gWorldObjectCount; i++) {
        gObjectBlocks[i] = 0;
        gObjectBlockDelays[i] = 0;
    }
}


/*
 * Sets the object's bounding radius (cullRadiusXZ, cullRadiusY) from its farthest scaled vertex if it has none,
 * and counts in gCullRadiusTooSmallCount/2/4 whether a preset radius is too small, was computed, or is large enough.
 */
void level_setObjectCullRadius(WorldObject *obj, ObjectSpawn *spawn) {
    s32 i;
    f32 x;
    f32 y;
    f32 z;
    s32 distSq;
    s32 maxDistSq = 0;
    s32 radius;
    Vtx *vtx;
    f32 scaleX;
    f32 scaleY;
    f32 scaleZ;

    i = 0;
    if (obj->numVertices > 0) {
        vtx = obj->srcVertices;
        scaleZ = obj->zScale;
        z = 0.0f; // matching: these dead stores of z and x set IDO's FP register order
        scaleX = obj->xScale;
        x = 0.0f;
        scaleY = obj->yScale;
        do {
            z = vtx[i].v.ob[2] * scaleZ;
            x = vtx[i].v.ob[0] * scaleX;
            y = vtx[i].v.ob[1] * scaleY;
            distSq = z * z + (x * x + y * y);
            if (maxDistSq < distSq) {
                maxDistSq = distSq;
            }
            i++;
        } while (i < obj->numVertices);
    }
    if (maxDistSq != 0) {
        f32 root = sqrtf(maxDistSq);

        if (obj->cullRadiusXZ == 0) {
            radius = root;
            obj->cullRadiusXZ = radius;
            obj->cullRadiusY = radius;
            gCullRadiusComputedCount++;
        } else {
            radius = root;
            if (obj->cullRadiusXZ < radius || obj->cullRadiusY < radius) {
                gCullRadiusTooSmallCount++;
            } else {
                gCullRadiusLargeEnoughCount++;
            }
        }
    }
}

/*
 * Returns an object id that no object uses yet. With `fromTop` 0, counts up from 1 over the grouped
 * objects (0xFF if all are taken); otherwise counts down from 0xFF - gUngroupedObjectCount over all objects.
 */
s32 level_findFreeObjectId(s32 fromTop) {
    s32 i;
    s32 id;

    // matching: the parameter doubles as the start value so that IDO keeps it in a0
    if (fromTop == 0) {
        id = 1;
        for (i = fromTop = gUngroupedObjectCount; i < gWorldObjectCount; i++) {
            if (id == db_Object_array[i].unique_id) {
                id++;
                i = fromTop - 1; // rescan with the next id
            }
            if (id >= 0x100) {
                id = 0xFF;
                break;
            }
        }
    } else {
        fromTop = 0xFF - gUngroupedObjectCount;
        id = fromTop;
        for (i = 0; i < gWorldObjectCount; i++) {
            if (id == db_Object_array[i].unique_id) {
                id--;
                i = -1; // rescan with the next id
            }
            if (id <= 0) {
                id = fromTop;
                break;
            }
        }
    }
    return id;
}
/* Rebases the segment-relative (below 0x80000000) normals addresses of a display list's G_MOVEMEMs (G_MV_NORMALS) by `base`. */
void level_rebaseDlNormals(DlCommand *dl, u32 base) {
    s32 i = 0;
    DlCommand *p = dl;
    s8 cmd;

    if (dl->opcode == (s8)G_ENDDL) {
        return;
    }
    p = &dl[i];
    cmd = p->opcode;
    do {
        i++;
        if (p->opcode == (s8)G_MOVEMEM && p->index == G_MV_NORMALS && p->addr < 0x80000000) {
            p->addr += base;
        }
        p = &dl[i];
        do { cmd = p->opcode; } while (0); // matching: the wrapper keeps this dead reload, as in the original
    } while (p->opcode != (s8)G_ENDDL);
}
