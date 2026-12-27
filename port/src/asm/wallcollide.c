/*
 * The C versions of collision_resolveMapWalls and collision_findLedge (conker/src/game/Collision/WallCollide/
 * wallcollide.s; ADR 0008). It calls the game's actor_computeSize, math_setTestBox and collision_findPropsInBox,
 * and the C versions of collision_transformPropTris (proptris.c) and math_triCubeOverlap (triboxoverlap.c). The
 * equivalence tool (port/tools/equiv, spec wallcollide.py) compares it with the original routine.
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
#include "conker/math.h"
#include "port/mathasm.h"
#include "port/host.h"
#include "shared.h"
#include <string.h>
#include <stdint.h>

/*
 * collision_resolveMapWalls (conker/src/game/Collision/WallCollide/wallcollide.s): moves an actor from its position
 * toward (x, y, z) and pushes it out of the walls of the current map that a box around its path meets. Returns 1 if
 * a wall pushed it, else 0. The actor's position becomes the result, and its yspd becomes 0 if a wall that faces
 * down stopped it (see wallPushOut).
 *
 * The original keeps four code addresses in its frame (0x1D0 to 0x1DC) and jumps through them; collision_findLedge
 * stores four others and jumps into the same body at func_150AB228. For this routine the slots always hold
 * D_150AB4A8 (wallSetBox), func_150AB644 (the walk), D_150AB988 (wallTestTri) and D_150AC2AC (the end). Its
 * subroutine func_150AC1C4 (wallSweep) returns through $t0, to D_150AB5C8 or to func_150AB6F0. Here each jump is
 * the call of the function that its slot names. The float operations are the original's, in its order. Each
 * comparison is the original's: !(a >= b) is c.ult, so that an unordered result goes the same way.
 *
 * What the original reads across code that it does not own (port/docs/research/hasm-equiv.md,
 * "collision_resolveMapWalls"):
 * - $f12 and $f14 after actor_computeSize: its compiled code writes no $f12 to $f15 and calls nothing, so they are
 *   still x and y. The reference agrees at all 4426 calls of the attract run (port/tools/hasmtrace/wallprobe.py).
 * - $v0 after collision_findPropsBelow, which the headers declare void: its compiled code is a call of
 *   collision_findPropsInBox(x, z, groups, 0, x, z, -10000, y) and leaves that result in $v0. The reference agrees
 *   at all 1204 calls. So the C calls collision_findPropsInBox with those arguments and keeps the result.
 * - The frame word 0x144 on the prop path (wallTouch): reachable, but only for a probe that no caller reads. See
 *   sWallSlot144.
 * - The frame word 0x64, the previous index of a leaf list, before the first write: not reachable. See wallNext.
 */
typedef struct {
    Actor *actor;    /* 0x140 */
    s32 nProps;      /* $s1: the props of map 2, 0 otherwise */
    s32 cur148;      /* 0x148: map 2, the object; map 3, the actor (as an address); else 0 */
    s32 end14C;      /* 0x14C: map 2, the object's first triangle; map 3, the end of movement_obj */
    u32 base150;     /* 0x150: the vertex base of the triangles */
    s32 n154;        /* 0x154: map 2, the place in gSurfSetA; map 3, the actor's triangle count */
    s32 slot144;     /* 0x144: map 3, the actor's slot + 1 */
    s32 arg4;        /* 0x168 */
    u32 materialMask; /* 0x28: required bits of a triangle's material */
    s32 result;      /* 0x164 */
    u32 yspd4C;      /* 0x4C: the bits of actor->yspd, 0 if a wall that faces down stops the actor */
    f32 dy50;        /* 0x50: the height of the move */
    f32 sinD, ncosD; /* 0x30, 0x2C: the direction of the move in x/z */
    f32 cur[3];      /* 0x34 to 0x3C: the position so far */
    f32 tgt[3];      /* 0x40 to 0x48: x, y, z */
    f32 mid54;       /* 0x54: gProbeMidHeight */
    f32 half[3];     /* 0x58 to 0x60: the box's half sizes */
    f32 depth160;    /* 0x160: the actor's depth */
    s32 width158;    /* 0x158 */
    u32 flag16C;     /* 0x16C: bit 0x01000000 of the triangle's material */
    f32 centre[3];   /* 0x134 to 0x13C: the middle of the move */
    s32 x0, x1, z0, z1, y; /* $s2 to $s5, $fp: the box of the move, in integers */
    ZoneNode *node;  /* $s0 */
    u8 *list;        /* $s7 */
    s32 index;       /* $s6 */
    s32 prev64;      /* 0x64: the previous index of the leaf list */
    s32 seen;        /* $gp, 0x68: the number of triangles in seenList */
    u16 seenList[100]; /* 0x6C: the triangles that the walk already found (maps 0 and 1) */
    s16 *xz;         /* $t4 */
    s16 *yb;         /* $a3 */
    u32 material;    /* $t7 */
} WallMove;

/* The frame word 0x144 of the previous call. On the prop path with arg4 0, the original stores the low byte of its
   frame word 0x144 into actor->touching_char, and only the map-3 path writes that word. The path is reachable: map 2
   with arg4 0 and a contact with an object other than object 0. The reference run reaches it 0 times in 2400
   frames. The C keeps the last value that this routine wrote there. That is the N64's value when the map-3 call of
   the same collision_resolveActorWalls ran just before. If map 3 was skipped, the N64 has stack garbage. Either way
   the store goes to the touching_char of a local probe: every caller that passes arg4 0 (cameraocclusion.c twice,
   modelparticle.c, swarmcentre.c) passes one, and none reads it. So no result of the game shows the difference. */
static s32 sWallSlot144;

/* game/Collision/ActorWalls/actorwalls.c; no header declares them. */
extern f32 gProbeHeight, gProbeMidHeight;

/* A float that the original computes on a path that does not use it (in a branch's delay slot), kept so that its
   flags are raised as on the N64. Without it, the inexact or underflow flag can differ when flag16C or
   gWallProbeIsCamera is set: then this division is the first one of n[1] / norm. Its divisor is never 0 or NaN. */
static volatile f32 sWallKeep;

/* 2.0f, 0.5f, 60.0f, 65536.0f, 0.8f (0x3F4CCCCD) and -0.2f (0xBE4CCCCD). */
static const union {
    u32 w;
    f32 f;
} sWall08 = { 0x3F4CCCCDu }, sWallM02 = { 0xBE4CCCCDu };

/* func_150AC1C4: the direction and the integer box of the move from the position so far to the target. */
static void wallSweep(WallMove *w) {
    f32 dx, dy, dz, len, lo, hi, zlo, zhi;

    w->y = cvtws(w->cur[1]);
    dx = w->cur[0] - w->tgt[0];
    dy = w->cur[1] - w->tgt[1];
    dz = w->cur[2] - w->tgt[2];
    w->dy50 = dy;
    len = dx * dx;
    len = len + dz * dz;
    if (!(len == 0.0f)) {
        len = __builtin_sqrtf(len);
        dz = -dz;
        w->sinD = dx / len;
        w->ncosD = dz / len;
    }
    if (!(w->tgt[0] >= w->cur[0])) {
        lo = w->tgt[0], hi = w->cur[0];
    } else {
        lo = w->cur[0], hi = w->tgt[0];
    }
    if (!(w->tgt[2] >= w->cur[2])) {
        zlo = w->tgt[2], zhi = w->cur[2];
    } else {
        zlo = w->cur[2], zhi = w->tgt[2];
    }
    w->x0 = truncws(lo);
    w->x1 = truncws(hi);
    w->z0 = truncws(zlo);
    w->z1 = truncws(zhi);
    /* `sub` and `add` trap on an overflow; positions of the game are far from 2^31. */
    w->x0 = (s32)((u32)w->x0 - (u32)w->width158);
    w->x1 = (s32)((u32)w->x1 + (u32)w->width158);
    w->z0 = (s32)((u32)w->z0 - (u32)w->width158);
    w->z1 = (s32)((u32)w->z1 + (u32)w->width158);
}

/* The leaf of the walk from w->node on: the first node in w->node's sibling chain (and their children) whose
   square meets the box of the move (func_150AB644 and func_150AB6B0). It sets the list and the walk's next node.
   Returns 0 when the walk has no node left. */
static s32 wallNextLeaf(WallMove *w) {
    ZoneNode *n = w->node;
    s32 next;

    for (;;) {
        s32 h = n->halfSize;
        if (w->x1 < n->x - h || n->x + h < w->x0 || w->z1 < n->z - h || n->z + h < w->z0) {
            next = n->next;
            if (next == 0) {
                return 0;
            }
            n = (ZoneNode *)((u8 *)n + next);
            continue;
        }
        if (n->child != 0) {
            n = (ZoneNode *)((u8 *)n + n->child); /* `add`: the tree is in KSEG0, far from an overflow */
            continue;
        }
        break;
    }
    w->list = (u8 *)n + 14;
    next = n->next;
    w->node = next == 0 ? NULL : (ZoneNode *)((u8 *)n + next);
    if (w->nProps != 0) {
        w->list += w->end14C;
        w->prev64 = w->end14C - 1;
    }
    return 1;
}

/* The next actor of map 3 with hit triangles, after w->cur148 (.L150AB718). Returns 0 at the end of movement_obj. */
static s32 wallNextActor(WallMove *w) {
    u8 *a = (u8 *)port_hostPtr((u32)w->cur148);
    s32 slot = w->slot144;
    Actor *o;

    for (;;) {
        a += sizeof(Actor);
        slot++;
        if ((s32)(uintptr_t)a == w->end14C) {
            return 0;
        }
        o = (Actor *)a;
        if (o == w->actor || o->type == 0 || !(o->noshove & 0x4000) || o->hit_vtx_array == 0) {
            continue;
        }
        break;
    }
    w->cur148 = (s32)(uintptr_t)a;
    w->slot144 = slot;
    sWallSlot144 = slot;
    w->base150 = (u32)o->hit_vtx_array;
    gCurMapTris = (MeshTri *)gModelTris[o->character_type];
    w->n154 = gModelTriCounts[o->character_type];
    w->index = 0;
    return 1;
}

/*
 * The walk's next triangle that passes the box tests (func_150AB6F0 to .L150AB980). Returns 1 with w->index, or 0
 * when the walk ends (func_150AC2A0). Map 3 takes each hit triangle of each other actor. Maps 0 and 1 take the
 * triangles of the leaf lists, each one once (seenList). Map 2 walks the leaf lists from each object's first
 * triangle, object by object (gSurfSetA). A list byte below 0x80 steps from the previous index (0x64). Before the
 * first write, the original's 0x64 is what the frame held. That is not reachable: every list starts with a full
 * index (collision_writeLeafTris), and map 2 sets 0x64 to end14C - 1 before it reads it. The reference run takes 0
 * steps before a write in 2400 frames. The C starts at 0.
 */
static s32 wallNext(WallMove *w) {
    for (;;) {
        if (w->nProps == 0 && w->cur148 != 0) { /* map 3 */
            Actor *o;
            w->index++;
            if (w->index == w->n154 && !wallNextActor(w)) {
                return 0;
            }
            o = (Actor *)port_hostPtr((u32)w->cur148);
            w->xz = (s16 *)port_hostPtr((u32)o->hit_box_array) + w->index * 4;
            w->material = 0;
            w->yb = (s16 *)port_hostPtr((u32)o->hit_ylimit_array);
        } else {
            s16 *xzAll = (s16 *)gCurMapTriXZBounds;
            s32 byte;

            w->yb = (s16 *)gCurMapTriYBounds;
            if (w->list == NULL) {
                if (w->node == NULL || !wallNextLeaf(w)) {
                    return 0;
                }
            }
            byte = *w->list++;
            if (byte == 0) { /* .L150AC290: the end of the leaf's list */
                w->list = NULL;
                continue;
            }
            if (byte & 0x80) {
                w->index = ((byte & 0x7F) << 8) | *w->list++;
            } else {
                w->index = byte + w->prev64;
            }
            if (w->nProps != 0) {
                WorldObject *obj = (WorldObject *)((u8 *)db_Object_array + MUL(w->cur148, sizeof(WorldObject)));
                s32 first = w->end14C, count = obj->numTris;
                if (!(w->index < count + first)) {
                    /* past the object's triangles: the next object of gSurfSetA, at its first triangle */
                    s32 next;
                    w->n154++;
                    if (w->n154 == w->nProps) {
                        return 0;
                    }
                    w->cur148 = gPortSurfSets[w->n154];
                    obj = (WorldObject *)((u8 *)db_Object_array + MUL(w->cur148, sizeof(WorldObject)));
                    next = obj->firstTri;
                    w->index = next;
                    w->end14C = next;
                    w->base150 = (u32)(uintptr_t)blockSlotLoad(&gObjectBlocks[w->cur148]);
                    w->list += next - first - count;
                    w->material = (u32)obj->floorHitAttrib;
                    goto material;
                }
            }
            w->material = gMeshTriMaterials != NULL ? gMeshTriMaterials[w->index] : 0;
        material:
            w->prev64 = w->index;
            w->xz = xzAll + w->index * 4;
            if ((w->material & w->materialMask) != w->materialMask) {
                continue;
            }
            w->flag16C = w->material & 0x01000000;
        }
        /* func_150AB8DC: the triangle's bounds against the box of the move, and its y range against y +- 200 */
        if (!(w->xz[0] < w->x1) || !(w->x0 < w->xz[2]) || !(w->xz[1] < w->z1) || !(w->z0 < w->xz[3])) {
            continue;
        }
        if (!(w->yb[w->index * 2] < w->y + 200) || !(w->y - 200 < w->yb[w->index * 2 + 1])) {
            continue;
        }
        if (w->cur148 == 0 && w->nProps == 0) { /* maps 0 and 1: each triangle once */
            s32 k;
            for (k = 0; k < w->seen; k++) {
                if (w->seenList[k] == (u16)w->index) {
                    break;
                }
            }
            if (k < w->seen) {
                continue;
            }
            if (w->seen != 100) {
                w->seenList[w->seen++] = (u16)w->index;
            }
        }
        return 1;
    }
}

/* func_150ABD20: projects p onto the triangle's plane (n: the normal and the distance) and tells whether the
   projection is inside the triangle v (three vertices): the cross products of each edge with it, along the axis
   where the first one is longest, all of one sign. *f4 is what the original leaves in $f4: the second edge's. */
static s32 wallInside(const f32 *n, const f32 *p, const f32 *v, f32 *f4) {
    static const s32 edgeA[3] = { 3, 6, 0 }, edgeB[3] = { 0, 3, 6 };
    f32 c[9], t, len, q0, q1, q2, a0, a1, a2, e0, e1, e2;
    s32 k, axis, neg = 0;

    t = n[3] - n[0] * p[0];
    t = t - n[1] * p[1];
    t = t - n[2] * p[2];
    len = n[0] * n[0];
    len = len + n[1] * n[1];
    len = len + n[2] * n[2];
    t = t / len;
    q0 = t * n[0] + p[0];
    q1 = t * n[1] + p[1];
    q2 = t * n[2] + p[2];
    for (k = 0; k < 3; k++) {
        const f32 *A = &v[edgeA[k]], *B = &v[edgeB[k]];
        f32 b0 = q0 - B[0], b1 = q1 - B[1], b2 = q2 - B[2];
        e0 = A[0] - B[0];
        e1 = A[1] - B[1];
        e2 = A[2] - B[2];
        c[k * 3 + 0] = e1 * b2 - e2 * b1;
        c[k * 3 + 1] = e2 * b0 - e0 * b2;
        c[k * 3 + 2] = e0 * b1 - e1 * b0;
    }
    a0 = __builtin_fabsf(c[0]);
    a1 = __builtin_fabsf(c[1]);
    a2 = __builtin_fabsf(c[2]);
    if (a0 <= a1) {
        axis = a2 > a1 ? 2 : 1; /* !(c.ule.s) */
    } else {
        axis = a2 > a0 ? 2 : 0;
    }
    if (c[axis] < 0.0f) {
        neg |= 1;
    }
    if (c[3 + axis] < 0.0f) {
        neg |= 2;
    }
    if (c[6 + axis] < 0.0f) {
        neg |= 4;
    }
    *f4 = c[3 + axis];
    return neg == 0 || neg == 7;
}

/* func_150ABEEC: the nearest point to p on the edges of the triangle v. If it is nearer than the actor's depth, the
   position moves away from it to that distance (in the frame of the move, turned back). Returns 0 if not. */
static s32 wallPushFromEdge(WallMove *w, const f32 *p, const f32 *v) {
    static const s32 edgeA[3] = { 3, 6, 0 }, edgeB[3] = { 0, 3, 6 };
    f32 best = 65536.0f, near[3] = { 0.0f, 0.0f, 0.0f }, d0, d1, d2, len, f5, f6, f11;
    s32 k;

    for (k = 0; k < 3; k++) {
        const f32 *A = &v[edgeA[k]], *B = &v[edgeB[k]];
        f32 e0 = B[0] - A[0], e1 = B[1] - A[1], e2 = B[2] - A[2], t, l, c0, c1, c2, dist;
        t = e0 * p[0];
        t = t + e1 * p[1];
        t = t + e2 * p[2];
        t = t - e0 * A[0];
        t = t - e1 * A[1];
        t = t - e2 * A[2];
        l = e0 * e0;
        l = l + e1 * e1;
        l = l + e2 * e2;
        t = t / l;
        if (t < 0.0f) {
            t = 0.0f;
        } else if (t > 1.0f) { /* c.ule.s: a NaN stays */
            t = 1.0f;
        }
        c0 = A[0] + t * e0;
        c1 = A[1] + t * e1;
        c2 = A[2] + t * e2;
        dist = (c0 - p[0]) * (c0 - p[0]);
        dist = dist + (c1 - p[1]) * (c1 - p[1]);
        dist = dist + (c2 - p[2]) * (c2 - p[2]);
        dist = __builtin_sqrtf(dist);
        if (!(dist >= best)) {
            best = dist;
            near[0] = c0, near[1] = c1, near[2] = c2;
        }
    }
    if (best >= w->depth160) { /* c.ult.s */
        return 0;
    }
    d0 = p[0] - near[0];
    d1 = p[1] - near[1];
    d2 = p[2] - near[2];
    len = d0 * d0;
    len = len + d1 * d1;
    len = len + d2 * d2;
    len = __builtin_sqrtf(len);
    len = (w->depth160 - best) / len;
    d0 = d0 * len;
    d1 = d1 * len;
    d2 = d2 * len;
    f5 = d0 * w->ncosD - d2 * w->sinD;
    f6 = d0 * w->sinD;
    f11 = d2 * w->ncosD + f6;
    w->cur[0] = w->cur[0] + f5;
    w->cur[1] = w->cur[1] + d1;
    w->cur[2] = w->cur[2] + f11;
    return 1;
}

/*
 * D_150AB988 to func_150AC1B4: the test of triangle w->index. The triangle goes into the frame of the move: relative
 * to the middle of the move (raised by gProbeMidHeight) and turned by its direction. If it meets the box
 * (math_triCubeOverlap) and faces the move, the position is pushed out: along the plane's normal if the target
 * (or the position) lies over the inside of the triangle, else away from the nearest edge. Returns 1 if pushed.
 */
/* func_150AC344: place the three vertices in the local frame of the test box. */
static void wallVertices(const WallMove *w, f32 cx, f32 cy, f32 cz, f32 *v) {
    u32 *entry = (u32 *)((u8 *)gCurMapTris + w->index * 12);
    for (s32 k = 0; k < 3; k++) {
        /* Map 3 uses packed actor triangles. The other maps use MeshTri. */
        u32 vertex = sizeof(MeshTri) == 12 || gCurMap == 3 ? entry[k] : (u32)(uintptr_t)gCurMapTris[w->index].verts[k];
        const s16 *vtx = (const s16 *)port_hostPtr(vertex + w->base150);
        f32 x = (f32)vtx[0] - cx, y = (f32)vtx[1] - cy, z = (f32)vtx[2] - cz;
        f32 a = x * w->ncosD, b = z * w->sinD, e = x * w->sinD, g = z * w->ncosD;
        v[k * 3 + 1] = y;
        v[k * 3 + 0] = a + b;
        v[k * 3 + 2] = g - e;
    }
}

static s32 wallTestTri(WallMove *w) {
    f32 v[9], n[4], s, c, len2, norm, d, f3, f4, f5, f6, f7, f8, f9, f10, f11, p[3], p2[3], ins4;
    f32 cx, cy, cz;
    s32 in1, in2;

    cx = w->tgt[0] + w->cur[0];
    cy = w->tgt[1] + w->cur[1];
    cz = w->tgt[2] + w->cur[2];
    cx = cx * 0.5f;
    cy = cy * 0.5f;
    w->centre[0] = cx;
    w->centre[1] = cy;
    cy = cy + w->mid54;
    cz = cz * 0.5f;
    w->centre[2] = cz;
    wallVertices(w, cx, cy, cz, v);
    if (math_triCubeOverlap(w->half[0], w->half[1], w->half[2], v) != 0) {
        return 0;
    }

    /* .L150ABA10: the contact */
    if (w->nProps != 0 && w->arg4 != 0) {
        WorldObject *obj = (WorldObject *)((u8 *)db_Object_array + MUL(w->cur148, sizeof(WorldObject)));
        s32 actorSlot = ((s32)(uintptr_t)w->actor - (s32)(uintptr_t)movement_obj) / (s32)sizeof(Actor);
        obj->object_status |= 0x80;
        gWorldObjectContacts[w->cur148] |= (s32)(1u << (actorSlot & 31));
    } else if (w->cur148 != 0) {
        /* map 3: the actor's slot + 1. The prop path with arg4 0: the frame word of before the call (sWallSlot144) */
        w->actor->touching_char = (u8)(w->nProps != 0 ? sWallSlot144 : w->slot144);
    }

    /* func_150ABAA8: the plane that math_triCubeOverlap stored */
    n[0] = gTriPlaneNormalX;
    n[1] = gTriPlaneNormalY;
    n[2] = gTriPlaneNormalZ;
    n[3] = gTriPlaneDist;
    len2 = n[0] * n[0];
    len2 = len2 + n[1] * n[1];
    len2 = len2 + n[2] * n[2];
    if (len2 == 0.0f) {
        len2 = 1.0f;
    }
    norm = __builtin_sqrtf(len2);
    f3 = w->centre[0] - w->tgt[0];
    f4 = w->centre[1] - w->tgt[1];
    f5 = w->centre[2] - w->tgt[2];
    s = w->sinD;
    c = w->ncosD;
    f9 = f3 * c;
    f9 = f9 + v[0];
    f9 = f9 + f5 * s;
    f11 = f3 * s;
    f11 = v[2] - f11;
    f11 = f11 + f5 * c;
    f10 = v[1] + f4;
    /* vertex 0 seen from the target: the triangle faces the move if the target is behind its plane */
    f3 = n[0] * f9;
    f3 = f3 + n[1] * f10;
    f3 = f3 + n[2] * f11;
    if (f3 >= 0.0f) {
        return 0;
    }
    if (w->flag16C == 0 && gWallProbeIsCamera == 0) {
        f4 = n[1] / norm;
        if (f4 >= 0.5f) { /* !(c.ult.s): a floor (ny / |n| 0.5 or more) is not a wall */
            return 0;
        }
    }

    /* .L150ABBB4: with D_800CBDD4 0, a move longer than 60 is cut to 60 (the original clears D_800CBDD4 there) */
    f6 = w->cur[0];
    f7 = w->cur[1];
    if (D_800CBDD4 == 0) {
        f8 = w->cur[2];
        f9 = f6 - w->tgt[0];
        f10 = f7 - w->tgt[1];
        f11 = f8 - w->tgt[2];
        f3 = f9 * f9;
        f4 = f10 * f10;
        f5 = f11 * f11;
        f3 = f3 + f4;
        D_800CBDD4 = 0;
        f3 = f3 + f5;
        f3 = __builtin_sqrtf(f3);
        if (!(f3 == 0.0f) && !(f3 <= 60.0f)) {
            f3 = 60.0f / f3;
            f9 = f9 * f3 + w->tgt[0];
            w->cur[0] = f9;
            w->centre[0] = (f9 + w->tgt[0]) * 0.5f;
            f10 = f10 * f3 + w->tgt[1];
            w->cur[1] = f10;
            w->centre[1] = (f10 + w->tgt[1]) * 0.5f;
            f11 = f11 * f3 + w->tgt[2];
            w->cur[2] = f11;
            w->centre[2] = (f11 + w->tgt[2]) * 0.5f;
        }
    } else {
        f8 = w->centre[2]; /* $f8 still holds 0x13C from func_150ABAA8 */
    }

    /* .L150ABC64: the target, from the old position, in the frame of the move */
    f3 = w->tgt[0] - f6;
    p[1] = w->tgt[1] - f7;
    f5 = w->tgt[2] - f8;
    p[0] = f3 * c + f5 * s;
    p[2] = f5 * c - f3 * s;
    in1 = wallInside(n, p, v, &ins4);
    /* the position, from the middle, in the frame of the move */
    f3 = w->cur[0] - w->centre[0];
    p2[1] = w->cur[1] - w->centre[1];
    f5 = w->cur[2] - w->centre[2];
    f6 = f3 * c;
    f8 = f5 * s;
    p2[0] = f6 + f8;
    f3 = f3 * s;
    f5 = f5 * c;
    p2[2] = f5 - f3;
    if ((D_800CBDD3 != 0 && ins4 <= sWall08.f) || in1 == 1) {
        goto alongNormal;
    }
    in2 = wallInside(n, p2, v, &ins4);
    if (in2 != 1) {
        if (!wallPushFromEdge(w, p2, v)) {
            return 0;
        }
        return 1;
    }

alongNormal: /* .L150AC0F8: out along the normal, to the actor's depth from the plane */
    f9 = w->cur[0];
    f10 = w->cur[1];
    f11 = w->cur[2];
    d = n[3] + w->depth160 * norm;
    f6 = d - n[0] * p2[0];
    f6 = f6 - n[1] * p2[1];
    f6 = f6 - n[2] * p2[2];
    f7 = n[1] / norm; /* in the delay slot of the next branch */
    if (f6 <= 0.0f) {
        sWallKeep = f7;
        return 0;
    }
    if (!(f7 >= sWallM02.f) && !(w->dy50 <= 0.0f)) {
        w->yspd4C = 0; /* a wall that faces down, and the move goes up */
    }
    len2 = f6 / len2;
    f3 = n[0] * c - n[2] * s;
    f4 = n[2] * c + n[0] * s;
    w->cur[0] = len2 * f3 + f9;
    w->cur[1] = len2 * n[1] + f10;
    w->cur[2] = len2 * f4 + f11;
    return 1;
}

/* func_150AB228 through func_150AB3E8: both entries use the same map and actor setup. */
static s32 wallSetup(WallMove *w, f32 x, f32 y, f32 z, Actor *actor, s32 arg4, u32 materialMask, s16 *size) {
    s32 groups;  /* 0x1CC again, as collision_findPropsInBox's *groups */

    w->actor = actor;
    w->base150 = 0;
    w->result = 0;
    w->arg4 = arg4;
    w->materialMask = materialMask;
    w->cur148 = 0;
    w->tgt[0] = x, w->tgt[1] = y, w->tgt[2] = z;
    actor_computeSize(actor, &size[0], &size[1], &size[2]);
    w->nProps = 0;
    w->slot144 = sWallSlot144;
    w->end14C = 0;
    w->n154 = 0;
    w->index = 0;
    if (gCurMap == 2) {
        s32 ix = cvtws(x), iz = cvtws(z), iy = cvtws(y);
        iy = (s32)((u32)iy + (u32)size[0]); /* `add`: game heights are far from 2^31 */
        groups = size[0];
        w->nProps = collision_findPropsInBox((s16)ix, (s16)iz, &groups, 0, ix, iz, -10000, iy);
        if (w->nProps == 0) {
            return 0;
        }
        collision_transformPropTris(w->nProps, gPortSurfSets, 0);
        w->cur148 = gPortSurfSets[0];
        w->end14C = ((WorldObject *)((u8 *)db_Object_array + MUL(w->cur148, sizeof(WorldObject))))->firstTri;
        w->base150 = (u32)(uintptr_t)blockSlotLoad(&gObjectBlocks[w->cur148]);
        if (w->base150 == 0) {
            return 0;
        }
    } else if (gCurMap == 3) {
        w->end14C = (s32)(uintptr_t)&movement_obj[25];
        w->cur148 = (s32)(uintptr_t)movement_obj - (s32)sizeof(Actor);
        w->index = -1;
        w->slot144 = sWallSlot144 = 0;
    }
    w->flag16C = 0;
    w->mid54 = gProbeMidHeight;
    return 1;
}

static void wallStart(WallMove *w) {
    Actor *actor = w->actor;
    /* func_150AB540 */
    w->seen = 0;
    w->sinD = 0.0f;
    w->ncosD = -1.0f;
    w->cur[0] = actor->xpos;
    w->cur[1] = actor->ypos;
    w->cur[2] = actor->zpos;
    wallSweep(w);
    /* D_150AB5C8 */
    memcpy(&w->yspd4C, &actor->yspd, 4); /* 0x4C and 0x50: the original overwrites the height of the move */
    memcpy(&w->dy50, &actor->yspd, 4);
    w->half[0] = gTestBoxHalfWidth;
    w->half[1] = gTestBoxHalfHeight;
    w->half[2] = gTestBoxHalfDepth;
    w->node = gCurMapQuadTree;
    w->list = NULL;
    w->prev64 = 0;
}

s32 collision_resolveMapWalls(f32 x, f32 y, f32 z, Actor *actor, s32 arg4) {
    WallMove w;
    s16 size[3]; /* 0x1CC, 0x158, 0x15C: height, width, depth */

    if (!wallSetup(&w, x, y, z, actor, arg4, 0, size)) {
        return 0;
    }

    /* D_150AB4A8: the box of the move for math_triCubeOverlap. */
    w.depth160 = (f32)size[2];
    w.width158 = size[1];
    f32 depth = (f32)size[2] * 2.0f;
    f32 dx = w.tgt[0] - actor->xpos;
    f32 dz = w.tgt[2] - actor->zpos;
    depth = depth + __builtin_sqrtf(dx * dx + dz * dz);
    math_setTestBox((f32)size[1] * 2.0f, gProbeHeight, depth);
    wallStart(&w);

    /* the slot 0x1D4: func_150AB644, the walk; the slot 0x1D8: D_150AB988, the test of each triangle */
    while (wallNext(&w)) {
        if (wallTestTri(&w)) {
            w.result = 1; /* func_150AC1B4: the box of the move from the new position; $t0 = func_150AB6F0 */
            wallSweep(&w);
        }
    }

    /* the slot 0x1DC: D_150AC2AC */
    actor->xpos = w.cur[0];
    actor->ypos = w.cur[1];
    actor->zpos = w.cur[2];
    if (w.yspd4C == 0) {
        memset(&actor->yspd, 0, 4);
    }
    return w.result;
}

/* Use the game symbols directly and keep the two calls separate for both compilers. */
extern f32 ledgeSine(f32 radians) __asm__("sinf");
extern f32 ledgeCosine(f32 radians) __asm__("cosf");

typedef struct {
    f32 slope, intercept;
    f32 lineX, lineZ;
    f32 minX, maxX;
    f32 distance;
} LedgeEdge;

static void swapLedgePoints(f32 *x0, f32 *z0, f32 *x1, f32 *z1) {
    f32 x = *x0, z = *z0;
    *x0 = *x1, *z0 = *z1;
    *x1 = x, *z1 = z;
}

/* func_150AC5FC through func_150AC778: choose the edge nearest the local origin. */
static LedgeEdge nearestLedgeEdge(const f32 *v) {
    LedgeEdge best = {0};
    s32 found = 0;
    for (s32 i = 0; i < 3; i++) {
        const f32 *a = &v[i * 3], *b = &v[((i + 1) % 3) * 3];
        f32 x0 = a[0], z0 = a[2], x1 = b[0], z1 = b[2];
        f32 dx = x1 - x0;
        LedgeEdge edge;
        if (!(__builtin_fabsf(dx) >= 4.0f) && !(__builtin_fabsf(z1 - z0) >= 4.0f) && (found || i != 2)) {
            continue;
        }

        if (dx == 0.0f) {
            edge.slope = 90000.0f;
            edge.intercept = x1;
            edge.lineX = x1;
            edge.lineZ = 0.0f;
        } else {
            edge.slope = (z1 - z0) / dx;
            if (edge.slope == 0.0f) {
                edge.intercept = z1;
                edge.lineX = 0.0f;
                edge.lineZ = z1;
            } else {
                edge.intercept = z0 - edge.slope * x0;
                f32 x = -edge.intercept * edge.slope;
                f32 divisor = edge.slope * edge.slope + 1.0f;
                edge.lineX = x / divisor;
                edge.lineZ = edge.intercept / divisor;
            }
        }

        if (!(x0 <= x1)) {
            swapLedgePoints(&x0, &z0, &x1, &z1);
        }
        f32 x = edge.lineX, z = edge.lineZ;
        if (!(x0 <= x)) {
            x = x0, z = z0;
        } else if (!(x1 >= x)) {
            x = x1, z = z1;
        } else {
            if (!(z0 <= z1)) {
                swapLedgePoints(&x0, &z0, &x1, &z1);
            }
            if (!(z0 <= z)) {
                x = x0, z = z0;
            } else if (!(z1 >= z)) {
                x = x1, z = z1;
            }
        }
        edge.minX = x0;
        edge.maxX = x1;
        edge.distance = x * x + z * z;
        if (!found || !(edge.distance >= best.distance)) {
            best = edge;
            found = 1;
        }
    }
    return best;
}

/* func_150AC480: find a nearly horizontal face within the player’s ledge height range. */
static void ledgeTestTri(const WallMove *w, s32 actorSlot, f32 *nearest) {
    f32 v[9];
    f32 centerY = (w->tgt[1] + w->cur[1]) * 0.5f + w->mid54;
    wallVertices(w, w->cur[0], centerY, w->cur[2], v);
    if (math_triCubeOverlap(w->half[0], w->half[1], w->half[2], v) != 0) {
        return;
    }
    f32 nx = gTriPlaneNormalX, ny = gTriPlaneNormalY, nz = gTriPlaneNormalZ;
    f32 norm = __builtin_sqrtf(nx * nx + ny * ny + nz * nz);
    if (norm == 0.0f || ny / norm <= 0x1.ccccccp-1f) {
        return;
    }
    f32 plane = gTriPlaneDist / ny;
    f32 heightDelta = (w->tgt[1] - w->cur[1]) * 0.5f;
    f32 height = plane + w->mid54;
    f32 upper = height + heightDelta, lower = height - heightDelta;
    sWallKeep = lower; /* The height test computes this in its branch delay slot. */
    if (upper <= 64.0f || lower >= 65.0f) {
        return;
    }

    LedgeEdge edge = nearestLedgeEdge(v);
    if (edge.distance >= *nearest) {
        return;
    }
    *nearest = edge.distance;
    if ((edge.minX <= 0.0f && edge.maxX <= 0.0f) ||
        (!(edge.minX < -0.0f) && !(edge.maxX < -0.0f)) ||
        __builtin_fabsf(edge.slope) >= 4.0f || ny == 0.0f) {
        return;
    }

    f32 ledgeHeight = gTriPlaneDist / ny + (centerY - 54.0f);
    f32 a = 1.0f + edge.slope * edge.slope;
    f32 b = 2.0f * (edge.slope * edge.lineX - edge.lineZ);
    f32 c = edge.lineX * edge.lineX - 441.0f + edge.lineZ * edge.lineZ;
    f32 discriminant = b * b - (4.0f * a) * c;
    if (!(discriminant > 0.0f)) {
        discriminant = 0.0f;
    }
    f32 root = __builtin_sqrtf(discriminant);
    if (edge.intercept > 0.0f) {
        root = -root;
    }
    f32 z = (root - b) / (2.0f * a);
    f32 x = -edge.slope * z;
    gLedgeX = (x * w->ncosD - z * w->sinD) + w->actor->xpos;
    gLedgeZ = (x * w->sinD + z * w->ncosD) + w->actor->zpos;
    f32 angle = math_atan2(1.0f, edge.slope) * 0x1.ca5dc2p+5f - 90.0f;
    u32 interceptBits;
    memcpy(&interceptBits, &edge.intercept, sizeof(interceptBits));
    if (interceptBits >> 31) {
        gLedgeHeight1 = ledgeHeight;
        gLedgeAngle1 = angle;
    } else {
        gLedgeHeight2 = ledgeHeight;
        gLedgeAngle2 = angle;
    }
    gActorTouchedObject[actorSlot] = 1;
}

void collision_findLedge(f32 x, f32 y, f32 z, Actor *actor, s32 arg4) {
    u32 yspd;
    memcpy(&yspd, &actor->yspd, sizeof(yspd));
    if ((s32)yspd > 0) {
        return;
    }
    s32 slot = (s32)((u32)(uintptr_t)actor - (u32)(uintptr_t)movement_obj) / (s32)sizeof(*actor);
    gActorTouchedObject[slot] = 0;

    WallMove w;
    s16 size[3];
    if (!wallSetup(&w, x, y, z, actor, arg4, 0x0e000000, size)) {
        return;
    }

    w.width158 = size[1] + 10;
    math_setTestBox((f32)w.width158 * 2.0f, gProbeHeight + 0.0f, (f32)(size[2] + 10) * 2.0f);
    wallStart(&w);
    f32 angle = actor->theta * 0x1.1df46ap-6f;
    w.sinD = ledgeSine(angle);
    w.ncosD = -ledgeCosine(angle);
    f32 nearest = 65536.0f;
    while (wallNext(&w)) {
        ledgeTestTri(&w, slot, &nearest);
    }
}
