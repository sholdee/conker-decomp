#include <ultra64.h>
#include <math.h>
#include "conker/prop.h"

/*
 * A file of its own after game/Prop/Clock/clock: in EU, zero padding after clock's last function puts
 * prop_isOutsideFrustum on a new 16-aligned object start (ACCOUNTING.md, "File boundaries").
 */

/*
 * Tests the point (x, y, z) against a view frustum given by the view matrix `mtx`: depth must lie in
 * [nearZ, farZ] and the projected offsets within depth * slopeX / slopeY. Returns 1 when outside, else 0
 * and (optionally) how far inside the frustum the point lies horizontally / vertically.
 */
s32 prop_isOutsideFrustum(MtxF mtx, f32 x, f32 y, f32 z, f32 nearZ, f32 farZ, f32 slopeX, f32 slopeY,
                  f32 *marginX, f32 *marginY) {
    f32 offsetY;
    f32 offsetX;
    f32 depth;

    depth = -((mtx[0][2] * x) + (mtx[1][2] * y) + (mtx[2][2] * z) + mtx[3][2]);
    if (depth < nearZ) {
        return 1;
    }
    if (farZ < depth) {
        return 1;
    }

    offsetX = (mtx[0][0] * x) + (mtx[1][0] * y) + (mtx[2][0] * z) + mtx[3][0];
    offsetX = fabsf(offsetX) * slopeX;
    if (depth < offsetX) {
        return 1;
    }

    offsetY = (mtx[0][1] * x) + (mtx[1][1] * y) + (mtx[2][1] * z) + mtx[3][1];
    offsetY = fabsf(offsetY) * slopeY;
    if (depth < offsetY) {
        return 1;
    }

    if (marginX != NULL) {
        *marginX = 1.0f - (offsetX / depth);
    }
    if (marginY != NULL) {
        *marginY = 1.0f - (offsetY / depth);
    }
    return 0;
}
