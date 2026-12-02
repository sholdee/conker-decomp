#ifndef CONKER_SHADOW_H
#define CONKER_SHADOW_H

#include <ultra64.h>
#include "structs.h"
#include "version.h"

/*
 * Subsystem "shadow": prototypes of the non-static functions and declarations of the globals
 * that these files define, grouped by file in address order:
 *   game/Shadow/BlobShadow/blobshadow.c
 *   game/Shadow/RealTimeShadow/realtimeshadow.c
 */

/* A shadow-polygon vertex while it is clipped in light space. */
typedef struct ClipVtx {
    f32 x;       /* light-space position, clipped against the shadow frustum */
    f32 y;
    f32 z;
    s16 modelX;  /* model-space position, interpolated along */
    s16 modelY;
    s16 modelZ;
} ClipVtx;       /* size 0x14 */

/* A shadow-receiving vertex: light-space position and a pointer to its model-space position. */
typedef struct ShadowVtx {
    f32 x;
    f32 y;
    f32 z;
    s16 *model;
    s32 unk10;
} ShadowVtx; /* size 0x14 */

#if VERSION == VERSION_DEBUG
/* A record of the debug-only table that debug_15016E40 loads (*D_debug_800AC4B4, 0x24 bytes each); a blob shadow
 * of owner type 2 follows one. */
typedef struct Struct_debug_800AC4B4 {
    /* 0x00 */ s16 x;
    /* 0x02 */ s16 y;
    /* 0x04 */ s16 z;
    /* 0x06 */ u8 type;        /* 1-based index into D_debug_8005FA00; 0: none */
    /* 0x07 */ u8 pad7[5];
    /* 0x0C */ Vec3s **triPtrs;
    /* 0x10 */ s32 floorY;
    /* 0x14 */ u16 unk14;
    /* 0x16 */ u8 scale;       /* 3.5 fixed point */
    /* 0x17 */ u8 pad17[0xD];
} Struct_debug_800AC4B4; /* size 0x24 */

/* An entry of the debug-only table D_debug_8005FA00 (0x14 bytes each). */
typedef struct Struct_debug_8005FA00 {
    /* 0x00 */ TextureDesc *tex;
    /* 0x04 */ u8 pad4[0x10];
} Struct_debug_8005FA00; /* size 0x14 */

extern Struct_debug_8005FA00 D_debug_8005FA00[];
#endif

/* game/Shadow/BlobShadow/blobshadow.c */
extern Gfx gBlobShadowSetupDl[]; /* render setup (object type table gObjectTypes) */
Shadow *shadow_createBlob(s32 ownerType, void *owner, s32 texture, s32 createFlags, s32 flags);
void shadow_updateBlob(Shadow *shadow);
Gfx *shadow_drawBlob(Gfx *gfx, Shadow *shadow, s16 view);
s32 shadow_getTriSlopes(Vec3s **triPtrs, Vec3s *tri, f32 *slopeX, f32 *slopeZ);
Gfx *shadow_loadIdentityMtx(Gfx *gfx, s32 arg1, s32 arg2);

/* game/Shadow/RealTimeShadow/realtimeshadow.c */
extern u8 D_800DF0E0;
extern u8 D_800DF0E1; /* nonzero: halve the light distance term of the shadow near plane */
s32 shadow_getObjectHalfExtents(s32 objIndex, f32 *halfX, f32 *halfY, f32 *halfZ);
f32 shadow_setupLight(s32 objIndex, s32 slot, f32 halfX, f32 halfY, f32 halfZ, f32 minDist);
s32 shadow_getObjectBounds(s32 objIndex, s32 view, f32 *halfX, f32 *halfY, f32 *halfZ);
Gfx *shadow_renderSilhouette(Gfx *gfx, s32 objIndex, s32 slot, s32 view);
ClipVtx *shadow_clipEdgeYZ(ClipVtx *a, ClipVtx *b, ClipVtx *out);
s32 shadow_isInsideYZ(ClipVtx *v);
ClipVtx *shadow_clipEdgeXNegZ(ClipVtx *a, ClipVtx *b, ClipVtx *out);
s32 shadow_isInsideXNegZ(ClipVtx *v);
ClipVtx *shadow_clipEdgeYNegZ(ClipVtx *a, ClipVtx *b, ClipVtx *out);
s32 shadow_isInsideYNegZ(ClipVtx *v);
ClipVtx *shadow_clipEdgeXZ(ClipVtx *a, ClipVtx *b, ClipVtx *out);
s32 shadow_isInsideXZ(ClipVtx *v);
ClipVtx *shadow_clipEdgeNear(ClipVtx *a, ClipVtx *b, ClipVtx *out);
s32 shadow_isInsideNear(ClipVtx *v);
ClipVtx *shadow_clipEdgeFar(ClipVtx *a, ClipVtx *b, ClipVtx *out);
s32 shadow_isInsideFar(ClipVtx *v);
ClipVtx *shadow_clipEdgeX0(ClipVtx *a, ClipVtx *b, ClipVtx *out);
s32 shadow_isXNonPositive(ClipVtx *v);
ClipVtx *shadow_clipEdgeY0(ClipVtx *a, ClipVtx *b, ClipVtx *out);
s32 shadow_isYNonPositive(ClipVtx *v);
s32 shadow_isXPositive(ClipVtx *v);
s32 shadow_isYPositive(ClipVtx *v);
ClipVtx *shadow_clipPolygonToPlane(ClipVtx *in, s32 count, s32 plane, ClipVtx *out);
s32 shadow_emitClippedPolygon(ShadowVtx *in, s32 count, s32 maxVerts, Vtx *out, s32 *quadEnd, s32 split);
s32 shadow_gatherLevelFaces(s32 x, s32 z, s32 radius, ShadowVtx *out, f32 *mtx, ShadowVtx *end);
Gfx *shadow_drawRealTime(Gfx *gfx, s32 view);
void shadow_initLevelSettings(s32 levelId);
s32 shadow_gatherObjectFaces(s32 x, s32 z, s32 range, ShadowVtx *out, f32 *mtx, ShadowVtx *end, s32 count);

#endif
