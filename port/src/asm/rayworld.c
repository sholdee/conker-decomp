/*
 * The C version of the hand-written collision_castRayWorld and collision_testRayMapTri
 * (conker/src/game/Collision/RayWorld/rayworld.s; ADR 0008). The equivalence tool (port/tools/equiv, spec
 * rayworld.py) compares it with the original routines.
 */

#include "port/memory.h"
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

/*
 * collision_castRayWorld and collision_testRayMapTri (conker/src/game/Collision/RayWorld/rayworld.s). The two
 * routines share registers: the caller keeps the ray and the best hit in $f20 to $f31, $s0, $s5 and $s7, and
 * collision_testRayMapTri reads them and writes the hit there. Here they are the fields of RayWorld. $gp is a
 * field too: collision_testRayMapTri leaves in it the entry of the last triangle that it tested, and the caller
 * reads through it at the end (rayEnd).
 */
/* floor.c; collision.h declares it without a prototype (the matching build's form). */
void collision_selectMap(s32 map);

typedef struct {
    f32 dx, dy, dz;       /* $f20 to $f22: the direction, scaled to the length 65536 */
    f32 x, y, z;          /* $f23 to $f25: the start */
    f32 best;             /* $f28: the distance that a hit must beat */
    f32 hitX, hitY, hitZ; /* $f29 to $f31 */
    MeshTri *hitTri;      /* $s5 */
    s32 found;            /* $s0: 0, 1 (a triangle of the world mesh) or 2 (an object's) */
    s32 hitIndex;         /* $s7: the hit triangle's index */
    u8 *gp;               /* $gp: the entry of the last triangle tested, or an object (rayEnd) */
} RayWorld;

/* The 1/10000 that the original puts in place of a zero denominator (the word 0x38D1B717). */
static const union {
    u32 w;
    f32 f;
} sRayTiny = { 0x38D1B717u };

/*
 * collision_testRayMapTri: does the ray hit triangle `index` of the current map, nearer than r->best? The vertex
 * words of the triangle are offsets from vtxBase. If so, the hit goes into r and the result is 1. The float
 * operations are the original's, in its order. Each comparison is the original's: !(a > b) is c.ule, !(a >= b) is
 * c.ult, so that an unordered result goes the same way.
 */
static s32 rayTestTri(RayWorld *r, s32 index, u32 vtxBase) {
    MeshTri *tri = &gCurMapTris[index];
    s16 *v, *b;
    f32 x0, y0, z0, x1, y1, z1, x2, y2, z2;
    f32 nx, ny, nz, d, dot, num, t, hx, hy, hz, ex, dist, c0, c1, c2, a0, a1, a2;
    s32 neg;

    r->gp = (u8 *)tri;
    v = (s16 *)port_hostPtr((u32)(uintptr_t)tri->verts[0] + vtxBase);
    x0 = v[0], y0 = v[1], z0 = v[2];
    v = (s16 *)port_hostPtr((u32)(uintptr_t)tri->verts[1] + vtxBase);
    x1 = v[0], y1 = v[1], z1 = v[2];
    v = (s16 *)port_hostPtr((u32)(uintptr_t)tri->verts[2] + vtxBase);
    x2 = v[0], y2 = v[1], z2 = v[2];

    /* The plane: the normal (nx, ny, nz) and -(normal . vertex 0). */
    nx = (y1 - y0) * (z2 - z0) - (z1 - z0) * (y2 - y0);
    ny = (z1 - z0) * (x2 - x0) - (x1 - x0) * (z2 - z0);
    nz = (x1 - x0) * (y2 - y0) - (y1 - y0) * (x2 - x0);
    d = -(nx * x0) - ny * y0 - nz * z0;
    dot = nx * r->dx + ny * r->dy + nz * r->dz;
    if (dot == 0.0f) {
        return 0;
    }
    num = -(nx * r->x) - ny * r->y - nz * r->z;
    t = (num - d) / dot;
    if (t < 0.0f) {
        return 0;
    }
    hx = r->x + t * r->dx;
    hy = r->y + t * r->dy;
    hz = r->z + t * r->dz;
    keepFloat(hy); /* the original computes hy and hz before the bounds tests, and a miss does not use them */
    keepFloat(hz);

    /* The triangle's bounds, widened by 1. */
    b = (s16 *)gCurMapTriXZBounds + index * 4;
    if ((f32)(b[0] - 1) > hx || (f32)(b[2] + 1) < hx) {
        return 0;
    }
    if ((f32)(b[1] - 1) > hz || (f32)(b[3] + 1) < hz) {
        return 0;
    }
    b = (s16 *)gCurMapTriYBounds + index * 2;
    if ((f32)(b[0] - 1) > hy) {
        return 0;
    }
    ex = hx - r->x; /* in the delay slot of the next test's branch */
    if ((f32)(b[1] + 1) < hy) {
        return 0;
    }
    dist = __builtin_sqrtf((ex * ex + (hy - r->y) * (hy - r->y)) + (hz - r->z) * (hz - r->z));
    if (dist >= r->best) {
        return 0;
    }

    /* Is the hit inside? The cross products of each edge with the hit, in the plane where the normal is longest. */
    c0 = (y1 - y0) * (hz - z0) - (z1 - z0) * (hy - y0);
    c1 = (z1 - z0) * (hx - x0) - (x1 - x0) * (hz - z0);
    c2 = (x1 - x0) * (hy - y0) - (y1 - y0) * (hx - x0);
    a0 = __builtin_fabsf(c0);
    a1 = __builtin_fabsf(c1);
    if (!(a0 > a1)) {
        a2 = __builtin_fabsf(c2);
        if (!(a2 > a1)) { /* x and z */
            c0 = (z2 - z1) * (hx - x1) - (x2 - x1) * (hz - z1);
            c2 = (z0 - z2) * (hx - x2) - (x0 - x2) * (hz - z2);
            goto inside;
        }
    } else {
        a2 = __builtin_fabsf(c2);
        if (!(a2 > a0)) { /* y and z */
            c1 = (y2 - y1) * (hz - z1) - (z2 - z1) * (hy - y1);
            c2 = (y0 - y2) * (hz - z2) - (z0 - z2) * (hy - y2);
            goto inside;
        }
    }
    /* x and y */
    c0 = (x2 - x1) * (hy - y1) - (y2 - y1) * (hx - x1);
    c1 = (x0 - x2) * (hy - y2) - (y0 - y2) * (hx - x2);
inside:
    neg = 0;
    if (!(c0 >= 0.0f)) {
        neg++;
    }
    if (!(c1 >= 0.0f)) {
        neg++;
    }
    if (!(c2 >= 0.0f)) {
        neg++;
    }
    if (neg != 0 && neg != 3) {
        return 0;
    }
    r->hitX = hx, r->hitY = hy, r->hitZ = hz;
    r->best = dist;
    r->hitTri = tri;
    r->found = 1;
    r->hitIndex = index;
    return 1;
}

/*
 * Does the ray's line in x/z cross the bounds of a triangle (func_150ACBF8 and .L150AD0C8)? The line is
 * w = slope * u + icept. u points at the bounds along u (u[0] the minimum, u[2] the maximum), w along w. The
 * corners are taken in the original's order, and it stops as soon as two corners lie on different sides.
 */
static s32 rayCrossesBounds(f32 slope, f32 icept, s16 *u, s16 *w) {
    f32 p, s, u0 = u[0], w0 = w[0], u1, w1;
    s32 above = 0, n;

    p = slope * u0;
    s = (icept - w0) + p;
    if (!(s < 0.0f)) {
        above++;
    }
    w1 = w[2];
    s = (p + icept) - w1;
    if (!(s < 0.0f)) {
        above++;
    }
    n = 2;
    if (above != 0 && above != n) {
        return 1;
    }
    u1 = u[2];
    p = slope * u1;
    s = p + (icept - w1);
    if (!(s < 0.0f)) {
        above++;
    }
    n = 3;
    if (above != 0 && above != n) {
        return 1;
    }
    s = (p + icept) - w0;
    if (!(s < 0.0f)) {
        above++;
    }
    return above != 0 && above != 4;
}

/* The leaf of quad tree `node` that holds (x, z), skipping the node `skip`, or NULL (func_150ACB50 and
   .L150ACE4C). The tests are the original's: c.ule for three sides and c.ole for the last. */
static ZoneNode *rayFindCell(ZoneNode *node, f32 x, f32 z, ZoneNode *skip) {
    for (;;) {
        f32 cx = node->x, cz = node->z, h = node->halfSize;
        if (node != skip && !(cx - h > x) && !(x > cx + h) && !(cz - h > z) && z <= cz + h) {
            if (node->child == 0) {
                return node;
            }
            node = (ZoneNode *)((u8 *)node + node->child);
        } else {
            if (node->next == 0) {
                return NULL;
            }
            node = (ZoneNode *)((u8 *)node + node->next);
        }
    }
}

/*
 * collision_castRayWorld: casts the ray from (x, y, z) along (dx, dy, dz) through the world mesh (map 0) and then
 * through the triangles of the objects that the ray's line passes near (map 2). The hit is the nearest one, and
 * nearer than maxDist if maxDist is not 0. Returns 0 if nothing is hit. Otherwise it writes each output that is not
 * NULL and returns 1: the hit triangle's entry, its three vertices, the hit point, the distance, the object (-1 for
 * the world mesh) and the triangle's material. The float operations are the original's, in its order.
 *
 * The world mesh: from the quad tree's leaf that holds the start, the routine tests the triangles of the leaf's
 * list whose x/z bounds the ray's line crosses. If none is hit, it finds the point where the ray leaves the leaf in
 * x/z, moves 10 units further, and goes on in the leaf that holds that point. It stops there if maxDist is not 0
 * and the point is maxDist or more from the start, in x/z.
 */
s32 collision_castRayWorld(f32 x, f32 y, f32 z, f32 dx, f32 dy, f32 dz, void *outTriVerts, CollisionTri *outTri,
                           f32 *hitX, f32 *hitY, f32 *hitZ, f32 *outDist, s32 *outObject, s32 *outSurface,
                           f32 maxDist) {
    RayWorld r;
    union {
        f32 f;
        u32 w;
    } a3;
    f32 len, a, b, slope, icept;
    s32 posX, negZ, xMajor;
    s32 index = 0; /* $t3: see the list loop */
    s32 object = -1;
    ZoneNode *cell;
    s16 *bu, *bw;

    collision_selectMap(0);
    /* $a3 after the call. The original tests $a3 here as if it were still dx. It is: neither
       collision_selectMap (compiled floor.c: a call of collision_setCurMap) nor collision_setCurMap writes $a3,
       so $a3 holds the bits of dx on every path. The reference run agrees at all 1004 calls of the attract run
       (port/tools/hasmtrace/a3probe.py). So dx counts by its bits: -0.0 is not 0, and goes on. */
    a3.f = dx;
    if (a3.w == 0 && dy == 0.0f && dz == 0.0f) {
        return 0;
    }
    r.found = 0;
    r.hitTri = NULL;
    r.hitIndex = 0;
    r.gp = NULL;
    r.hitX = r.hitY = r.hitZ = 0.0f;
    len = __builtin_sqrtf((dx * dx + dy * dy) + dz * dz);
    len = 65536.0f / len;
    r.dx = dx * len;
    r.dy = dy * len;
    r.dz = dz * len;
    r.x = x, r.y = y, r.z = z;
    posX = r.dx >= 0.0f;
    negZ = !(r.dz >= 0.0f);

    /* The ray's line in x/z, along the longer of dx and dz: x = slope * z + icept, or z = slope * x + icept. */
    a = x + r.dx;
    b = z + r.dz;
    if (__builtin_fabsf(r.dx) <= __builtin_fabsf(r.dz)) {
        xMajor = 0;
        b = b - z;
        a = a - x;
        if (b == 0.0f) {
            b = sRayTiny.f;
        }
        slope = a / b;
        icept = x - slope * z;
    } else {
        xMajor = 1;
        b = b - z;
        a = a - x;
        if (a == 0.0f) {
            a = sRayTiny.f;
        }
        slope = b / a;
        icept = z - slope * x;
    }
    r.best = maxDist;
    if (r.best == 0.0f) {
        r.best = 65536.0f * 65536.0f * 65536.0f;
    }

    /* The world mesh (map 0), leaf by leaf. */
    cell = rayFindCell((ZoneNode *)gMapQuadTrees[0], x, z, NULL);
    while (cell != NULL) {
        u8 *list = (u8 *)(cell + 1); /* the list follows the 14-byte node */
        f32 cx, cz, h, ex, ez, q;
        bu = bw = (s16 *)gCurMapTriXZBounds;
        if (xMajor) {
            bw++;
        } else {
            bu++;
        }
        for (;;) {
            s32 byte = *list++;
            if (byte == 0) {
                break;
            }
            /* A byte below 0x80 steps from the previous index. The original keeps the index in $t3. In the first
               leaf, $t3 is what collision_selectMap leaves: the address of gCurMapTriCount, which the port cannot
               give, because that global is a host global at another address. In a later leaf, $t3 is 0 or 1 from
               the exit code below. The C does not reproduce $t3: it starts the index at 0. This changes no result,
               because the game builds every tree at run time (collision_writeLeafTris, quadtree.c), and each list
               starts with a full index. */
            if (byte & 0x80) {
                byte = ((byte & 0x7F) << 8) + *list++;
            } else {
                byte += index;
            }
            index = byte;
            if (rayCrossesBounds(slope, icept, bu + index * 4, bw + index * 4)) {
                rayTestTri(&r, index, 0);
            }
        }
        if (r.found != 0) {
            break;
        }

        /* Where the ray leaves the leaf in x/z, 10 units further on. */
        cx = cell->x, cz = cell->z, h = cell->halfSize;
        if (r.dx == 0.0f) {
            ex = x;
            index = 0;
            ez = negZ ? (cz - h) - 10.0f : (cz + h) + 10.0f;
        } else if (r.dz == 0.0f) {
            ez = z;
            index = 1;
            ex = posX ? (cx + h) + 10.0f : (cx - h) - 10.0f;
        } else {
            ex = posX ? cx + h : cx - h;
            q = (ex - x) / r.dx;
            ez = q * r.dz + z;
            if (!(ez < cz - h) && ez <= cz + h) {
                index = 1;
            } else {
                index = 0;
                ez = negZ ? cz - h : cz + h;
                q = (ez - z) / r.dz;
                ex = q * r.dx + x;
            }
            ex = posX ? ex + 10.0f : ex - 10.0f;
            ez = negZ ? ez - 10.0f : ez + 10.0f;
        }
        if (maxDist != 0.0f && !(__builtin_sqrtf((x - ex) * (x - ex) + (z - ez) * (z - ez)) < maxDist)) {
            break;
        }
        cell = rayFindCell((ZoneNode *)gMapQuadTrees[0], ex, ez, cell);
    }

    /* The objects (map 2). */
    collision_selectMap(2);
    {
        WorldObject *obj = db_Object_array;
        WorldObject *end = (WorldObject *)((u8 *)obj + MUL(sizeof(WorldObject), gWorldObjectCount));
        f32 dd, ddx, ddy, ddz;
        s32 n = 0, i = 0;

        if (obj == end) {
            goto objectsDone;
        }
        /* The objects whose cull sphere the ray's line passes through, ahead of the start or around it. */
        dd = ((r.dx * r.dx + r.dy * r.dy) + r.dz * r.dz) * 4.0f;
        ddx = 2.0f * r.dx;
        ddy = 2.0f * r.dy;
        ddz = 2.0f * r.dz;
        do {
            if (obj->inactive == 0 && (obj->object_status & 0x60) != 0x20) {
                f32 px = x - (f32)obj->x, py = y - (f32)obj->y, pz = z - (f32)obj->z, rad, bb, cc, disc;
                s32 radius = obj->cullRadiusXZ;
                if (radius < obj->cullRadiusY) {
                    radius = obj->cullRadiusY;
                }
                rad = (f32)radius;
                rad = rad * rad;
                bb = (ddx * px + ddy * py) + ddz * pz;
                cc = ((px * px + py * py) + pz * pz) - rad;
                disc = bb * bb - cc * dd;
                if (!(disc < 0.0f)) {
                    disc = __builtin_sqrtf(disc);
                    bb = -bb;
                    if (bb + disc >= 0.0f || !(bb - disc < 0.0f)) {
                        surfSetWrite(n, i);
                        n++;
                    }
                }
            }
            obj++;
            i++;
        } while (obj != end);

        if (n != 0) {
            u16 *p, *pend;
            void **blocks;

            collision_transformPropTris(n, gPortSurfSets, 0);
            p = gPortSurfSets;
            pend = p + n;
            blocks = gObjectBlocks;
            bu = bw = (s16 *)gCurMapTriXZBounds;
            if (xMajor) {
                bw++;
            } else {
                bu++;
            }
            do {
                u32 base = (u32)(uintptr_t)blockSlotLoad(&blocks[*p]);
                WorldObject *o = (WorldObject *)((u8 *)db_Object_array + MUL(*p, sizeof(WorldObject)));
                u32 t = o->firstTri, tend = (u32)o->numTris + t;
                do {
                    if (rayCrossesBounds(slope, icept, bu + t * 4, bw + t * 4) && rayTestTri(&r, (s32)t, base)) {
                        object = *p;
                        r.found = 2;
                    }
                    t++;
                } while (t != tend);
                p++;
            } while (p != pend);
        }
    }

objectsDone:
    /* The outputs. */
    if (r.found == 0) {
        return 0;
    }
    if (outTriVerts != NULL) {
        /* rayworld.s stores one word (sw), and every caller that passes this output gives a 4-byte s32 or u32
           (beam_updateTracer, collision_castRay, the hit impact, ray beam and impact streak spawns,
           actor_findTargetInCone). A pointer store would write 4 bytes past it at 64 bits. */
        *(u32 *)outTriVerts = (u32)(uintptr_t)r.hitTri;
    }
    if (hitX != NULL) {
        *hitX = r.hitX;
    }
    if (hitY != NULL) {
        *hitY = r.hitY;
    }
    if (hitZ != NULL) {
        *hitZ = r.hitZ;
    }
    if (outTri != NULL && r.hitTri != NULL) {
        s16 *out = (s16 *)outTri;
        s32 k;
        for (k = 0; k < 3; k++) {
            s16 *vtx;
            if (object == -1) {
                vtx = (s16 *)port_hostPtr((u32)(uintptr_t)r.hitTri->verts[k]);
            } else {
                r.gp = (u8 *)db_Object_array + MUL(sizeof(WorldObject), object);
                vtx = (s16 *)port_hostPtr((u32)(uintptr_t)blockSlotLoad(&gObjectBlocks[object]) +
                                          (u32)(uintptr_t)r.hitTri->verts[k]);
            }
            out[0] = vtx[0], out[1] = vtx[1], out[2] = vtx[2];
            out += 3;
        }
    }
    if (outDist != NULL) {
        *outDist = r.best;
    }
    if (outObject != NULL) {
        *outObject = object;
    }
    if (outSurface != NULL) {
        if (r.found == 1) {
            *outSurface = gMeshTriMaterials[r.hitIndex];
        } else {
            /* Through $gp, the hit object: the copy of the vertices above set it. If outTri is NULL, $gp is still the
               entry of the last triangle tested (rayTestTri). The original then reads that entry's neighbours as a
               WorldObject: the halfword at 0x58 is half of a word, which is the other half on a little-endian
               host, and on the N64 the word at 0x44 is a vertex offset, so the read through it faults. No game call
               reaches this: every caller that passes outSurface also passes outTri. So the port stops here, as at a
               trap stub. */
            if (outTri == NULL) {
                port_fatal("collision_castRayWorld: an object hit with outTri NULL reads its material through $gp, "
                           "the last triangle tested. The port has no such register. Please report this stop");
            }
            WorldObject *o = (WorldObject *)r.gp;
            if (o->materials != NULL) {
                *outSurface = *(s32 *)((u8 *)o->materials + (u32)(r.hitIndex - o->firstTri) * 4);
            } else {
                *outSurface = o->floorHitAttrib;
            }
        }
    }
    return 1;
}
