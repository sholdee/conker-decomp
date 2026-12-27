/* View/QuadInView/quadinview.s, including its return through func_150A6354. */
#include <ultra64.h>
#include <xmmintrin.h>
#include "conker/collision.h"
#include "conker/view.h"
#include "shared.h"

/* The two slopes are consecutive words in CullDl/culldl.s. */
extern f32 gFrustumSlopeX[2];

static f32 mulSingle(f32 a, f32 b, unsigned rounding) {
    f32 product = a * b;
    if (product == 0.0f && a != 0.0f && b != 0.0f) {
        /* SSE flushed a nonzero result. Table 7-2 of the VR4300 manual
         * rounds it to the minimum normal if the mode rounds away from zero. */
        int negative = (a < 0.0f) != (b < 0.0f);
        if (rounding == _MM_ROUND_UP && !negative) {
            return 0x1p-126f;
        }
        if (rounding == _MM_ROUND_DOWN && negative) {
            return -0x1p-126f;
        }
    }
    return product;
}

static f32 viewCoord(MtxF m, unsigned axis, f32 x, f32 y, f32 z, unsigned rounding) {
    f32 xy = addSingle(mulSingle(m[0][axis], x, rounding), mulSingle(m[1][axis], y, rounding), rounding);
    f32 zt = addSingle(mulSingle(m[2][axis], z, rounding), m[3][axis], rounding);
    return addSingle(xy, zt, rounding);
}

s32 view_getQuadViewDepth(MtxF m, f32 x, f32 y, f32 z, f32 width, f32 height, f32 farDist) {
    const f32 halfSqrt2 = 0x1.6a09e6p-1f; /* gQuadInViewHalfSqrt2, word 0x3F3504F3 */
    unsigned rounding = _MM_GET_ROUNDING_MODE();
    f32 vz = viewCoord(m, 2, x, y, z, rounding);
    f32 back = addSingle(vz, -width, rounding);
    f32 front = addSingle(vz, width, rounding);
    keepFloat(front); /* near-branch delay slot */
    if (back > -gDefaultNear || front < -farDist) {
        return 0;
    }

    f32 depth = -vz;
    f32 vx = viewCoord(m, 0, x, y, z, rounding);
    f32 halfWidth = mulSingle(width, halfSqrt2, rounding);
    f32 limit = addSingle(depth, halfWidth, rounding); /* both axes use the width here */
    f32 right = mulSingle(addSingle(vx, -halfWidth, rounding), gFrustumSlopeX[0], rounding);
    f32 left = addSingle(vx, halfWidth, rounding);
    keepFloat(left); /* right-plane branch delay slot */
    if (right > limit || mulSingle(left, gFrustumSlopeX[0], rounding) < -limit) {
        return 0;
    }

    f32 vy = viewCoord(m, 1, x, y, z, rounding);
    f32 halfHeight = mulSingle(height, halfSqrt2, rounding);
    f32 top = mulSingle(addSingle(vy, -halfHeight, rounding), gFrustumSlopeX[1], rounding);
    f32 bottom = addSingle(vy, halfHeight, rounding);
    keepFloat(bottom); /* top-plane branch delay slot */
    if (top > limit) {
        return 0;
    }
    f32 bottomScaled = mulSingle(bottom, gFrustumSlopeX[1], rounding);
    s32 rounded = cvtws(depth);
    keepInt(rounded); /* bottom-plane branch delay slot, including a rejected quad */
    return bottomScaled < -limit ? 0 : rounded;
}
