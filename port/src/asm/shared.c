/*
 * The code that the C versions of several hand-written collision routines share (ADR 0008): the triangle test of
 * groundquery.s, which propground.s and actorground.s also use, and the writes of collision_findPropsInBox
 * (propboxquery.s) into its lists, which collision_castRayWorld (rayworld.s) also does. shared.h declares them.
 */

#include "port/memory.h"
#include <ultra64.h>
#include <xmmintrin.h>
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

/* SSE sets underflow and inexact when it flushes a tiny result. In directed
 * rounding the VR4300 can return the smallest normal with the same flags.
 * The operand comparison distinguishes a tiny sum from exact cancellation. */
f32 addSingle(f32 a, f32 b, unsigned rounding) {
    f32 sum = a + b;
    if (sum == 0.0f) {
        if (rounding == _MM_ROUND_UP && a > -b) {
            return 0x1p-126f;
        }
        if (rounding == _MM_ROUND_DOWN && a < -b) {
            return -0x1p-126f;
        }
    }
    return sum;
}

/* The last entry of gGroundCandidates: when it is full, each new candidate replaces it. */
#define GROUND_CANDIDATE_LAST 39

/* collision_buildVertexRuns always allocates VtxTri records, even when MeshTri has wider slots. */
static inline u32 vertexOffset(const MeshTri *mesh, const VtxTri *model, unsigned i) {
    return model ? (u32)model->v[i] : (u32)(uintptr_t)mesh->verts[i];
}

/*
 * The test of a mesh or model triangle at (x, z) (groundquery.s, .L150A3BAC to .L150A3F50). `bounds` is the triangle's x/z
 * bounds: minX, minZ, maxX, maxZ. If (x, z) is inside the bounds widened by 2, and inside the triangle in x/z, the triangle's height there
 * (24.8 fixed point, clamped to the triangle's y range) goes into candidate `count`. Returns the new count. The
 * triangle's vertex words are offsets from vtxBase (0 for the world mesh, a prop's vertex block otherwise), and
 * the candidate records vtxBase and owner.
 */
static inline s32 testTri(s32 x, s32 z, s16 *bounds, MeshTri *mesh, VtxTri *model, s32 count, u32 vtxBase, s32 owner) {
    s16 *v;
    s32 x0, y0, z0, x1, y1, z1, x2, y2, z2;
    s32 dzLong, zLong, xLong;            /* the long edge: from the lowest z (vertex 0) to the highest (2) */
    s32 dzShort, zShort, xShort, zToMid; /* the short edge that spans z: 0 to 1 below vertex 1, else 1 to 2 */
    s32 xStart, xEnd, yStart, yEnd;      /* the short edge's ends */
    s32 q, toShort, toLong, step;
    s32 maxY, minY, yLong, yShort, height;

    if (x < bounds[0] - 2 || z < bounds[1] - 2 || bounds[2] + 2 < x || bounds[3] + 2 < z) {
        return count;
    }
    v = (s16 *)port_hostPtr(vertexOffset(mesh, model, 0) + vtxBase);
    x0 = v[0], y0 = v[1], z0 = v[2];
    v = (s16 *)port_hostPtr(vertexOffset(mesh, model, 1) + vtxBase);
    x1 = v[0], y1 = v[1], z1 = v[2];
    v = (s16 *)port_hostPtr(vertexOffset(mesh, model, 2) + vtxBase);
    x2 = v[0], y2 = v[1], z2 = v[2];

    /* Sort the vertices by z. */
    if (z0 < z1) {
        if (z2 < z0) {
            SWAP_VTX(x0, y0, z0, x2, y2, z2);
        }
    } else if (!(z1 < z2)) {
        SWAP_VTX(x0, y0, z0, x2, y2, z2);
    } else {
        SWAP_VTX(x0, y0, z0, x1, y1, z1);
    }
    if (z < z0) {
        return count;
    }
    if (z2 < z1) {
        SWAP_VTX(x1, y1, z1, x2, y2, z2);
    }
    if (z2 < z) {
        return count;
    }

    /* x on the long edge at z, then x on the short edge. */
    dzLong = z2 - z0 + 1;
    q = SHL8(x2 - x0) / dzLong;
    zLong = z - z0;
    xLong = (MUL(zLong, q) >> 8) + x0;
    dzShort = z2 - z1;
    zToMid = z - z1;
    zShort = zToMid;
    xStart = x1;
    xEnd = x2;
    if (zToMid < 0) {
        dzShort = z1 - z0;
        zShort = z - z0;
        xEnd = x1;
        xStart = x0;
    }
    dzShort++;
    q = SHL8(xEnd - xStart) / dzShort;
    xShort = (MUL(zShort, q) >> 8) + xStart;

    /* Is x between the edges? Each distance moves 1 toward the other, and then their signs must differ. */
    toShort = xShort - x;
    toLong = xLong - x;
    step = toShort < toLong ? 1 : -1;
    toShort = (s32)((u32)toShort - (u32)step);
    toLong = (s32)((u32)toLong + (u32)step);
    if ((toLong ^ toShort) >= 0) {
        return count;
    }
    gGroundCandidates[count].tri = model ? model->v : (s32 *)mesh;

    /* y on each edge in 24.8, then along x from the short edge to the long one, clamped to the y range. */
    maxY = y0;
    if (maxY < y1) {
        maxY = y1;
    }
    if (maxY < y2) {
        maxY = y2;
    }
    maxY = SHL8(maxY);
    q = SHL8(y2 - y0) / dzLong;
    minY = y0;
    if (y1 < minY) {
        minY = y1;
    }
    if (y2 < minY) {
        minY = y2;
    }
    yLong = SHL8(y0) + MUL(zLong, q);
    yStart = y1;
    yEnd = y2;
    if (zToMid < 0) {
        yEnd = y1;
        yStart = y0;
    }
    minY = SHL8(minY);
    q = SHL8(yEnd - yStart) / dzShort;
    yShort = MUL(zShort, q) + SHL8(yStart);
    q = divN64(SHL8(yLong - yShort), xLong - xShort);
    height = yShort + (MUL(x - xShort, q) >> 8);
    if (maxY < height) {
        height = maxY;
    }
    if (height < minY) {
        height = minY;
    }
    gGroundCandidates[count].height = height;
    gGroundCandidates[count].vtxBase = (s32)vtxBase;
    gGroundCandidates[count].owner = owner;
    if (count != GROUND_CANDIDATE_LAST) {
        count++;
    }
    return count;
}

s32 groundTestTri(s32 x, s32 z, s16 *bounds, MeshTri *tri, s32 count, u32 vtxBase, s32 owner) {
    return testTri(x, z, bounds, tri, NULL, count, vtxBase, owner);
}

#ifdef PORT_64BIT
s32 groundTestActorTri(s32 x, s32 z, s16 *bounds, VtxTri *tri, s32 count, u32 vtxBase, s32 owner) {
    return testTri(x, z, bounds, NULL, tri, count, vtxBase, owner);
}
#endif

/* A write of collision_findPropsInBox to entry `i` of the block. Past the block, the N64 writes into the script
   interpreter's .bss (gScriptCmdWordCount, 0x800D3840); the port stops there. */
void surfSetWrite(s32 i, s32 value) {
    if (i >= 48) {
        port_fatal("collision_findPropsInBox: past gSurfSetB (entry %d), into gScriptCmdWordCount", (int)i);
    }
    gPortSurfSets[i] = (u16)value;
}
