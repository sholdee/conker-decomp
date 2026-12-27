/*
 * The C versions of the hand-written collision_setCurMap and collision_transformPropTris
 * (conker/src/game/Collision/PropTris/proptris.s; ADR 0008). collision_transformPropTris calls the game's
 * allocate_memory and heap_free, and the C versions of math_cos and math_sin. Each one does what its .s routine
 * does, in the same order. The equivalence tool (port/tools/equiv, spec proptris.py) compares them with the
 * original routines.
 */

#include <ultra64.h>
#include "structs.h"
#include "conker/collision.h"
#include "conker/gfx.h"
#include "conker/game.h"
#include "conker/heap.h"
#include "conker/actor.h"
#include "conker/model.h"
#include "conker/zone.h"
#include "conker/view.h"
#include "port/mathasm.h"
#include "port/host.h"
#include "shared.h"
#include <stdint.h>

/* collision_setCurMap: makes map `map`'s triangle tables, bounds, quadtree and count the current ones. */
void collision_setCurMap(s32 map) {
    gCurMapTris = gMapTriTables[map];
    gCurMapTriXZBounds = gMapTriXZBounds[map];
    gCurMapTriYBounds = gMapTriYBounds[map];
    gCurMapQuadTree = (ZoneNode *)gMapQuadTrees[map];
    gCurMapTriCount = gMapTriCounts[map];
    gCurMap = map;
}

/* The .rodata of proptris.s: pi / 180, the word 0x3C8EFA35. */
static const union {
    u32 w;
    f32 f;
} sPropTrisDegToRad = { 0x3C8EFA35u };


/*
 * Writes the world-space positions of object `obj`'s vertices into `out` (16 bytes each, only x, y and z),
 * with the object's rotation, scale and position, or with the frame's identity matrix if obj->attach is 0xFF
 * (proptris.s, func_150A4670 to func_150A4898). The float operations are the original's, in its order.
 */
static void propTransformVerts(WorldObject *obj, u8 *out, u32 drawBuffer) {
    f32 m00, m01, m02, m10, m11, m12, m20, m21, m22, tx, ty, tz;
    u8 *end, *src;

    if (obj->attach == 0xFF) {
        f32 *m = (f32 *)&gObjectIdentityMtxs[drawBuffer != 0 ? 1 : 0];
        m00 = m[0], m01 = m[1], m02 = m[2];
        m10 = m[4], m11 = m[5], m12 = m[6];
        m20 = m[8], m21 = m[9], m22 = m[10];
        tx = m[12], ty = m[13], tz = m[14];
    } else {
        f32 a, b, c, c0, s0, c1, s1, c2, s2, ns0, ns1, ns2, t, u;
        a = obj->t, b = obj->u, c = obj->v;
        a = a * sPropTrisDegToRad.f;
        c0 = math_cos(a);
        s0 = math_sin(a);
        ns0 = -s0;
        b = b * sPropTrisDegToRad.f;
        c1 = math_cos(b);
        s1 = math_sin(b);
        c = c * sPropTrisDegToRad.f;
        ns1 = -s1;
        c2 = math_cos(c);
        s2 = math_sin(c);
        m11 = c0 * c2;
        m01 = s2;
        m21 = ns0 * c2;
        ns2 = -s2;
        t = c0 * ns2;
        u = ns0 * ns2;
        m00 = c2 * c1;
        m02 = c2 * ns1;
        m10 = t * c1 + s0 * s1;
        m12 = t * ns1 + s0 * c1;
        m20 = u * c1 + c0 * s1;
        m22 = u * ns1 + c0 * c1;
        m00 = m00 * obj->xScale;
        m01 = m01 * obj->xScale;
        m02 = m02 * obj->xScale;
        tx = (f32)obj->x;
        ty = (f32)obj->y;
        ty = ty + obj->yOffset;
        m10 = m10 * obj->yScale;
        tz = (f32)obj->z;
        m11 = m11 * obj->yScale;
        m12 = m12 * obj->yScale;
        m20 = m20 * obj->zScale;
        m21 = m21 * obj->zScale;
        m22 = m22 * obj->zScale;
    }
    end = out + ((u32)obj->numVertices << 4);
    src = (u8 *)obj->srcVertices;
    do {
        f32 x = (f32)((s16 *)src)[0], y = (f32)((s16 *)src)[1], z = (f32)((s16 *)src)[2];
        ((s16 *)out)[0] = (s16)cvtws(((x * m00 + y * m10) + tx) + z * m20);
        ((s16 *)out)[1] = (s16)cvtws(((x * m01 + y * m11) + ty) + z * m21);
        ((s16 *)out)[2] = (s16)cvtws(((x * m02 + y * m12) + tz) + z * m22);
        out += 16;
        src += 16;
    } while (out != end);
}

/* One vertex into the running bounds: a new minimum, or else a new maximum. */
#define BOUND(v, lo, hi)  \
    do {                  \
        if ((v) < (lo)) { \
            lo = (v);     \
        } else if ((hi) < (v)) { \
            hi = (v);     \
        }                 \
    } while (0)

/* The x/z and y bounds of the object's collision triangles, from the vertices at `verts` (proptris.s, from
   func_150A4898 on). The triangles hold byte offsets into the vertices. */
static void propTriBounds(WorldObject *obj, u8 *verts, s16 *xzBounds, s16 *yBounds, MeshTri *tris) {
    s16 *xz = xzBounds + obj->firstTri * 4;
    s16 *y = yBounds + obj->firstTri * 2;
    MeshTri *tri = tris + obj->firstTri;
    s16 *end = xz + obj->numTris * 4;
    do {
        s16 *v = (s16 *)(verts + (u32)(uintptr_t)tri->verts[0]);
        s16 *p = (s16 *)(verts + (u32)(uintptr_t)tri->verts[1]);
        s16 *last = (s16 *)(verts + (u32)(uintptr_t)tri->verts[2]);
        s32 minX = v[0], minY = v[1], minZ = v[2], maxX = minX, maxY = minY, maxZ = minZ;
        for (;;) {
            BOUND(p[0], minX, maxX);
            BOUND(p[1], minY, maxY);
            BOUND(p[2], minZ, maxZ);
            if (p == last) {
                break;
            }
            p = last;
        }
        xz[0] = minX, xz[2] = maxX, xz[1] = minZ, xz[3] = maxZ;
        y[0] = minY, y[1] = maxY;
        xz += 4, y += 2, tri++;
    } while (xz != end);
}

/*
 * collision_transformPropTris: for each object of props[0..count-1] that has no vertex block yet
 * (gObjectBlocks), puts its vertices in world space into a block and recomputes the bounds of its collision
 * triangles. With `temporary` 0 the block is kept in gObjectBlocks (or the object's own per-frame vertices are
 * used, if state bit 1 is set), and a hidden object's bounds are left alone. Otherwise the block is freed after
 * the bounds. Each object's gObjectBlockDelays entry becomes 3. count must not be 0 or less (0 returns at once).
 */
void collision_transformPropTris(s32 count, u16 *props, s32 temporary) {
    u32 drawBuffer;
    s16 *xzBounds, *yBounds;
    MeshTri *tris;
    void **blocks;
    WorldObject *objects;
    u8 *delays;
    u16 *p, *last;

    if (count == 0) {
        return;
    }
    last = (u16 *)((u8 *)props + (u32)count * 2 - 2);
    drawBuffer = gDrawBufferIndex * (u32)sizeof(Vtx *); /* the byte offset of obj->vertices[gDrawBufferIndex] */
    xzBounds = (s16 *)gCurMapTriXZBounds;
    yBounds = (s16 *)gCurMapTriYBounds;
    tris = gCurMapTris;
    blocks = gObjectBlocks;
    objects = db_Object_array;
    delays = gObjectBlockDelays;
    for (p = props;; p++) {
        u16 index = *p;
        void **slot = &blocks[index];
        WorldObject *obj;
        u8 *verts;
        void *tmp = NULL;

        delays[index] = 3;
        if (blockSlotLoad(slot) != NULL) {
            goto next;
        }
        obj = (WorldObject *)((u8 *)objects + MUL(sizeof(WorldObject), index));
        if (temporary == 0 && (obj->state & 1)) {
            verts = *(u8 **)((u8 *)obj->vertices + drawBuffer);
            blockSlotStore(slot, verts);
            goto bounds;
        }
        if (temporary != 0) {
            tmp = allocate_memory(obj->numVertices << 4, 1, 0, 2);
            verts = tmp;
        } else {
            if (obj->attach == 3 && blockSlotLoad(slot) != NULL) {
                goto next;
            }
            verts = allocate_memory(obj->numVertices << 4, 1, 0, 2);
            blockSlotStore(slot, verts);
            if (verts == NULL) {
                goto next;
            }
        }
        propTransformVerts(obj, verts, drawBuffer);
    bounds:
        if (temporary == 0 && (obj->viewFlags & 0x80)) {
            goto next;
        }
        propTriBounds(obj, verts, xzBounds, yBounds, tris);
    next:
        if (tmp != NULL) {
            heap_free(tmp);
        }
        if (p == last) {
            break;
        }
    }
}
