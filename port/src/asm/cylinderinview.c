/*
 * The C versions of the hand-written view_testCylinderInView and collision_findPropsBelow
 * (conker/src/game/View/CylinderInView/cylinderinview.s; ADR 0008). The equivalence tool (port/tools/equiv, spec
 * view.py) compares each with the original routine.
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

/*
 * view_testCylinderInView (game/View/CylinderInView/cylinderinview.s): is the upright cylinder at (x, y, z) inside
 * the view? The depth is row 2 of the view matrix: the cylinder must be between the near plane (gDefaultNear) and
 * farDist. Then the four side planes (frustumPlanes): planes 0 and 1 test the view-space x against -radius, and
 * planes 2 and 3 the view-space y against -height. The result is the depth rounded to an integer (cvt.w.s), or 1
 * if that is 0, or 0 when the cylinder is outside. The float operations are the original's, in its order. Two
 * operations are in the delay slot of a test's branch, so the original does them on the path that returns 0 too:
 * depth + radius after the near test, and the conversion after the last plane. The C keeps them there.
 */
s32 view_testCylinderInView(RenderView *view, MtxF m, f32 x, f32 y, f32 z, f32 radius, f32 height, f32 farDist) {
    f32(*p)[3] = view->frustumPlanes;
    f32 depth, nearNeg, farNeg, back, front, vx, vy;
    s32 d;

    nearNeg = gDefaultNear;
    depth = (m[0][2] * x + m[1][2] * y) + (m[2][2] * z + m[3][2]);
    nearNeg = -nearNeg;
    farNeg = -farDist;
    back = depth - radius;
    front = depth + radius; /* in the delay slot of the next branch */
    keepFloat(front);
    if (back > nearNeg) { /* c.ule, bc1f: a NaN goes on */
        return 0;
    }
    if (front < farNeg) {
        return 0;
    }
    vx = (m[0][0] * x + m[1][0] * y) + (m[2][0] * z + m[3][0]);
    radius = -radius;
    if (!(vx * p[0][0] + depth * p[0][2] >= radius)) { /* c.ult */
        return 0;
    }
    if (!(vx * p[1][0] + depth * p[1][2] >= radius)) {
        return 0;
    }
    vy = (m[0][1] * x + m[1][1] * y) + (m[2][1] * z + m[3][1]);
    height = -height;
    if (!(vy * p[2][1] + depth * p[2][2] >= height)) {
        return 0;
    }
    d = cvtws(depth); /* in the delay slot of the next branch */
    keepInt(d);
    if (!(vy * p[3][1] + depth * p[3][2] >= height)) {
        return 0;
    }
    return d != 0 ? d : 1;
}

/*
 * collision_findPropsBelow (game/View/CylinderInView/cylinderinview.s, after view_testCylinderInView): lists the
 * world objects at the point (x, z) whose height range meets -10000 to y. The original calls
 * collision_findPropsInBox(x, z, groups, 0, x, z, -10000, y) in a frame of 40 bytes, and adds nothing. Group 0 leaves
 * no object out. func_150A64B8 and .L150A64C0, between the two routines, are not part of it: they are the return of
 * view_testCylinderInView and the early return of collision_findPropsInBox.
 *
 * The headers declare the routine void, and so does this C version. The original leaves the result of
 * collision_findPropsInBox in $v0, and the hand-written collision_resolveMapWalls reads it. Its C version
 * (wallcollide.c) calls collision_findPropsInBox with these arguments itself and keeps the result.
 */
void collision_findPropsBelow(s16 x, s16 z, s32 *groups, s32 y) {
    collision_findPropsInBox(x, z, groups, 0, x, z, -10000, y);
}
