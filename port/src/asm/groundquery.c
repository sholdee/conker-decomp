/*
 * The C versions of the hand-written collision_gatherGroundTris and collision_getTriHeightAt
 * (conker/src/game/Collision/GroundQuery/groundquery.s; ADR 0008), with the .bss of groundquery.s. The triangle test
 * of collision_gatherGroundTris is in shared.c, because propground.s and actorground.s use it too. The equivalence
 * tool (port/tools/equiv, spec groundquery.py) compares each routine with the original.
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

/* The .bss of groundquery.s. It reserves 0x284 bytes for the candidates: 40 entries and 4 bytes. The routines
   that fill it stop at entry 39, and no code reads past it. */
GroundCandidate gGroundCandidates[40];
/* The next 0x58 bytes. collision_gatherGroundTris clears the first word when it walks the quad tree. No code
   reads them. */
s32 D_800D3584[0x58 / 4];

/*
 * collision_gatherGroundTris: gathers into gGroundCandidates the triangles of the current map that lie under or
 * over (x, z), with their heights there, and returns their count. Before the mesh is built (gMeshBuilt 0), it
 * tests every triangle (proptris.s, .L150A4A94). After, it walks the quad tree to the leaf that holds (x, z),
 * and tests the triangles of the leaf's list: a byte below 0x80 is the step from the previous index, else the
 * byte's low 7 bits and the next byte are the index.
 */
s32 collision_gatherGroundTris(s32 x, s32 z) {
    ZoneNode *node;
    u8 *list;
    s32 count = 0;
    s32 index = 0;
    s32 i, n;

    if (gMeshBuilt == 0) {
        n = gCurMapTriCount;
        for (i = 0; i != n; i++) {
            /* The scan of every triangle stores the caller's gp as the owner. gp is 0 in every game thread: no game
               code sets it, and each thread's context starts zeroed (its OSThread is in .bss). */
            count = groundTestTri(x, z, (s16 *)gCurMapTriXZBounds + i * 4, &gCurMapTris[i], count, 0, 0);
        }
        return count;
    }
    D_800D3584[0] = 0;
    node = gCurMapQuadTree;
    for (;;) {
        s32 dx = (s32)((u32)x - (u32)node->x);
        s32 dz;
        /* negu: the distance of INT_MIN stays negative, so it counts as inside */
        if (dx <= 0) {
            dx = (s32)(0u - (u32)dx);
        }
        dz = (s32)((u32)z - (u32)node->z);
        if (dz < 0) {
            dz = (s32)(0u - (u32)dz);
        }
        if ((s32)node->halfSize < dx || (s32)node->halfSize < dz) {
            if (node->next == 0) {
                return 0;
            }
            node = (ZoneNode *)((u8 *)node + node->next);
        } else if (node->child != 0) {
            node = (ZoneNode *)((u8 *)node + node->child);
        } else {
            break;
        }
    }
    for (list = (u8 *)(node + 1); *list != 0; list++) { /* the list follows the 14-byte node */
        if (*list & 0x80) {
            index = ((*list & 0x7F) << 8) | list[1];
            list++;
        } else {
            index += *list;
        }
        count = groundTestTri(x, z, (s16 *)gCurMapTriXZBounds + index * 4, &gCurMapTris[index], count, 0, 0); /* the tree walk stores owner 0 */
    }
    return count;
}

/*
 * collision_getTriHeightAt: the height of a triangle at (x, z). x and z are rounded to integers in the game's
 * rounding mode (cvt.w.s). The triangle is the three vertices of `tri` or, if tri is NULL, the three vertices that
 * triVerts points to. If the first four or the next four halfwords of `tri` are all 0, there is no triangle, and the
 * routine returns 0. If (x, z) is outside the triangle in x/z, it returns 0. Else it writes the height there to *y
 * (24.8 fixed point, clamped to the triangle's y range, as a float) and returns y, the pointer, as its value.
 *
 * The original keeps $s5, $s6, $s7 and $fp in $f1 to $f4 while it runs and restores them; it has no frame. It
 * reads no register that the caller does not pass. The probe tools/hasmtrace/heightprobe.py measured the reference
 * attract run (port/docs/research/hasm-equiv.md, "collision_getTriHeightAt").
 */
s32 collision_getTriHeightAt(f32 x, f32 z, Vec3s **triVerts, Vec3s *tri, f32 *y) {
    s32 ix, iz;
    s32 x0, y0, z0, x1, y1, z1, x2, y2, z2;
    s32 dzLong, zLong, xLong;            /* the long edge: from the lowest z (vertex 0) to the highest (2) */
    s32 dzShort, zShort, xShort, zToMid; /* the short edge that spans z: 0 to 1 below vertex 1, else 1 to 2 */
    s32 xStart, xEnd, yStart, yEnd;      /* the short edge's ends */
    s32 q, toShort, toLong, step;
    s32 maxY, minY, yLong, yShort, height;

    ix = cvtws(x);
    iz = cvtws(z);
    keepInt(ix);
    keepInt(iz);
    if (tri != NULL) {
        /* Two doubleword loads (ldl/ldr): halfwords 0 to 3, then 4 to 7. */
        if ((tri[0].x | tri[0].y | tri[0].z | tri[1].x) == 0) {
            return 0;
        }
        if ((tri[1].y | tri[1].z | tri[2].x | tri[2].y) == 0) {
            return 0;
        }
        x0 = tri[0].x, y0 = tri[0].y, z0 = tri[0].z;
        x1 = tri[1].x, y1 = tri[1].y, z1 = tri[1].z;
        x2 = tri[2].x, y2 = tri[2].y, z2 = tri[2].z;
    } else {
        x0 = triVerts[0]->x, y0 = triVerts[0]->y, z0 = triVerts[0]->z;
        x1 = triVerts[1]->x, y1 = triVerts[1]->y, z1 = triVerts[1]->z;
        x2 = triVerts[2]->x, y2 = triVerts[2]->y, z2 = triVerts[2]->z;
    }

    /* Sort the vertices by z (func_150A40A8). */
    if (z0 < z1) {
        if (z2 < z0) {
            SWAP_VTX(x0, y0, z0, x2, y2, z2);
        }
    } else if (!(z1 < z2)) {
        SWAP_VTX(x0, y0, z0, x2, y2, z2);
    } else {
        SWAP_VTX(x0, y0, z0, x1, y1, z1);
    }
    /* func_150A411C */
    if (iz < z0) {
        return 0;
    }
    if (z2 < z1) {
        SWAP_VTX(x1, y1, z1, x2, y2, z2);
    }
    if (z2 < iz) {
        return 0;
    }

    /* x on the long edge at z, then x on the short edge. z0 is the lowest z and z2 the highest, so both divisors
       are 1 or more. */
    dzLong = z2 - z0 + 1;
    q = SHL8(x2 - x0) / dzLong;
    zLong = iz - z0;
    xLong = (MUL(zLong, q) >> 8) + x0;
    dzShort = z2 - z1;
    zToMid = iz - z1;
    zShort = zToMid;
    xStart = x1;
    xEnd = x2;
    if (zToMid < 0) {
        dzShort = z1 - z0;
        zShort = iz - z0;
        xEnd = x1;
        xStart = x0;
    }
    dzShort++;
    q = SHL8(xEnd - xStart) / dzShort;
    xShort = (MUL(zShort, q) >> 8) + xStart;

    /* Is x between the edges? Each distance moves 1 toward the other, and then their signs must differ. The two
       differences are `sub`: the N64 traps if x is so far away that one overflows. */
    toShort = xShort - ix;
    toLong = xLong - ix;
    step = toShort < toLong ? 1 : -1;
    toShort = (s32)((u32)toShort - (u32)step);
    toLong = (s32)((u32)toLong + (u32)step);
    if ((toLong ^ toShort) >= 0) {
        return 0;
    }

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
    q = SHL8(yEnd - yStart) / dzShort;
    minY = SHL8(minY);
    yShort = MUL(zShort, q) + SHL8(yStart);
    q = divN64(SHL8(yLong - yShort), xLong - xShort);
    height = yShort + (MUL(ix - xShort, q) >> 8);
    if (maxY < height) {
        height = maxY;
    }
    if (height < minY) {
        height = minY;
    }
    *y = (1.0f / 256.0f) * (f32)height;
    return (s32)(uintptr_t)y;
}
