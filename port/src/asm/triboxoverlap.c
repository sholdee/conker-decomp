/*
 * The C equivalent of the game's hand-written triangle-box test (ADR 0008): math_triBoxOverlap
 * (conker/src/game/Math/TriBoxOverlap/triboxoverlap.s) and the routines that it calls with its own register
 * convention: math_triBoxFacePlane (TriBoxFace/triboxface.s), math_triBoxBevel2D, math_triBoxBevel3D,
 * math_triBoxCheckPoint, math_triBoxCheckLine and math_triBoxSign3 (TriBoxBevel/triboxbevel.s),
 * math_triBoxPointInTri (TriBoxPointInTri/triboxpointintri.s) and math_storeTriPlane (TriCube/tricube.s).
 *
 * Each single-precision operation is one C operation on f32, in the order of the instructions, so each
 * result is rounded as the MIPS instruction rounds it (the port compiles with SSE maths and no contraction,
 * ADR 0010). Each compare is written so that a NaN gives the branch that the MIPS compare gives:
 * c.ule.s and c.ult.s are true when unordered, c.olt.s and c.eq.s are false. port/tools/equiv (spec tribox.py) runs
 * the .s files themselves in a model of the MIPS instructions and compares the results bit for bit.
 *
 * The box is centred on the origin, with the half sizes of math_setTestBox (game/Math/TriBox/tribox.c).
 * The outcode bits say on which side of each box face (bits 0-5), each edge plane (bits 8-19) and each
 * corner plane (bits 24-31) a vertex lies.
 */
#include <ultra64.h>
#include "structs.h"
#include "conker/math.h"
#include "conker/collision.h"

extern f32 gTriPlaneNormalX, gTriPlaneNormalY, gTriPlaneNormalZ, gTriPlaneDist;

typedef struct {
    f32 hx, hy, hz; /* $f0-$f2: the half sizes */
    f32 v[9];       /* $f23-$f31: the three vertices */
} TriBox;

/* abs.s clears the sign bit: also of -0 and of a NaN. */
static f32 absS(f32 f) {
    union {
        f32 f;
        u32 u;
    } v;
    v.f = f;
    v.u &= 0x7FFFFFFFu;
    return v.f;
}

/* math_triBoxFacePlane: bits 0-5, the box faces that the point (x, y, z) lies outside of. */
static u32 facePlane(const TriBox *b, f32 x, f32 y, f32 z) {
    u32 r = 0;
    if (!(x <= b->hx)) { /* c.ule.s, bc1fl */
        r |= 0x1;
    }
    if (x < -b->hx) { /* c.olt.s, bc1tl */
        r |= 0x2;
    }
    if (!(y <= b->hy)) {
        r |= 0x4;
    }
    if (y < -b->hy) {
        r |= 0x8;
    }
    if (!(z <= b->hz)) {
        r |= 0x10;
    }
    if (z < -b->hz) {
        r |= 0x20;
    }
    return r;
}

/* math_triBoxBevel2D: bits 0-11, the 12 edge planes of the box that the point lies outside of. */
static u32 bevel2D(const TriBox *b, f32 x, f32 y, f32 z) {
    u32 r = 0;
    f32 lim, s, d;

    lim = b->hx + b->hy;
    s = x + y;
    d = x - y;
    if (!(s <= lim)) {
        r |= 0x1;
    }
    s = -s;
    if (!(d <= lim)) {
        r |= 0x2;
    }
    d = -d;
    if (!(s <= lim)) {
        r |= 0x8;
    }
    if (!(d <= lim)) {
        r |= 0x4;
    }
    lim = b->hx + b->hz;
    s = x + z;
    d = x - z;
    if (!(s <= lim)) {
        r |= 0x10;
    }
    s = -s;
    if (!(d <= lim)) {
        r |= 0x20;
    }
    d = -d;
    if (!(s <= lim)) {
        r |= 0x80;
    }
    if (!(d <= lim)) {
        r |= 0x40;
    }
    lim = b->hy + b->hz;
    s = y + z;
    d = y - z;
    if (!(s <= lim)) {
        r |= 0x100;
    }
    s = -s;
    if (!(d <= lim)) {
        r |= 0x200;
    }
    d = -d;
    if (!(s <= lim)) {
        r |= 0x800;
    }
    if (!(d <= lim)) {
        r |= 0x400;
    }
    return r;
}

/* math_triBoxBevel3D: bits 0-7, the 8 corner planes of the box that the point lies outside of. */
static u32 bevel3D(const TriBox *b, f32 x, f32 y, f32 z) {
    u32 r = 0;
    f32 lim, xy, a, c, e, f;

    lim = b->hx + b->hy;
    xy = x + y;
    lim = lim + b->hz;
    a = xy + z;
    c = xy - z;
    if (!(a <= lim)) {
        r |= 0x1;
    }
    xy = x - y;
    if (!(c <= lim)) {
        r |= 0x2;
    }
    e = xy + z;
    f = xy - z;
    if (!(e <= lim)) {
        r |= 0x4;
    }
    if (!(f <= lim)) {
        r |= 0x8;
    }
    a = -a;
    c = -c;
    e = -e;
    f = -f;
    if (!(a <= lim)) {
        r |= 0x80;
    }
    if (!(c <= lim)) {
        r |= 0x40;
    }
    if (!(e <= lim)) {
        r |= 0x20;
    }
    if (!(f <= lim)) {
        r |= 0x10;
    }
    return r;
}

/* math_triBoxCheckPoint: the point B + (A - B) * t, tested against the faces in mask. */
static u32 checkPoint(const TriBox *b, const f32 *A, const f32 *B, f32 t, u32 mask) {
    f32 x, y, z;
    x = A[0] - B[0];
    y = A[1] - B[1];
    x = x * t;
    z = A[2] - B[2];
    y = y * t;
    x = x + B[0];
    z = z * t;
    y = y + B[1];
    z = z + B[2];
    return facePlane(b, x, y, z) & mask;
}

/* math_triBoxCheckLine: 0 if the segment AB crosses a face plane (of those in the outcodes `codes`) at a
   point inside the box's other faces, else 1. */
static u32 checkLine(const TriBox *b, const f32 *A, const f32 *B, u32 codes) {
    f32 one = 1.0f, inv, t;

    if (codes & 0x3) {
        inv = A[0] - B[0];
        inv = one / inv;
        if (codes & 0x1) {
            t = b->hx - B[0];
            t = t * inv;
            if (checkPoint(b, A, B, t, 0x3E) == 0) {
                return 0;
            }
        }
        if (codes & 0x2) {
            t = b->hx + B[0];
            t = -t;
            t = t * inv;
            if (checkPoint(b, A, B, t, 0x3D) == 0) {
                return 0;
            }
        }
    }
    if (codes & 0xC) {
        inv = A[1] - B[1];
        inv = one / inv;
        if (codes & 0x4) {
            t = b->hy - B[1];
            t = t * inv;
            if (checkPoint(b, A, B, t, 0x3B) == 0) {
                return 0;
            }
        }
        if (codes & 0x8) {
            t = b->hy + B[1];
            t = -t;
            t = t * inv;
            if (checkPoint(b, A, B, t, 0x37) == 0) {
                return 0;
            }
        }
    }
    if (codes & 0x30) {
        inv = A[2] - B[2];
        inv = one / inv;
        if (codes & 0x10) {
            t = b->hz - B[2];
            t = t * inv;
            if (checkPoint(b, A, B, t, 0x2F) == 0) {
                return 0;
            }
        }
        if (codes & 0x20) {
            t = b->hz + B[2];
            t = -t;
            t = t * inv;
            if (checkPoint(b, A, B, t, 0x1F) == 0) {
                return 0;
            }
        }
    }
    return 1;
}

/* math_triBoxSign3: the signs (bits 2, 1, 0) of the cross product of A - B and A - P. A component with a
   magnitude below 1 clears its bit in *mask. */
static u32 sign3(const f32 *P, const f32 *A, const f32 *B, u32 *mask) {
    f32 f6, f7, f8, f9, f10, f11, f13, f14, f15;
    u32 r;

    f10 = A[1] - B[1];
    f11 = A[2] - B[2];
    f7 = A[1] - P[1];
    f8 = A[2] - P[2];
    f13 = f10 * f8;
    f9 = A[0] - B[0];
    f15 = f11 * f7;
    f6 = A[0] - P[0];
    f13 = f13 - f15;
    f14 = f9 * f8;
    r = f13 < 0.0f ? 0x4 : 0;
    f15 = f11 * f6;
    f14 = f15 - f14;
    f15 = f9 * f7;
    f8 = f10 * f6;
    if (f14 < 0.0f) {
        r |= 0x2;
    }
    f15 = f15 - f8;
    if (f15 < 0.0f) {
        r |= 0x1;
    }
    if (absS(f13) < 1.0f) { /* abs.s, c.olt.s */
        *mask &= 0x3;
    }
    if (absS(f14) < 1.0f) {
        *mask &= 0x5;
    }
    if (absS(f15) < 1.0f) {
        *mask &= 0x6;
    }
    return r;
}

/* The bounds of one coordinate of the three vertices, widened by 0.005 (D_8009F6E0). */
static void bounds(f32 a, f32 b, f32 c, f32 *lo, f32 *hi) {
    const f32 eps = 0.005f;
    *lo = a;
    *hi = a;
    if (b < a) {
        *lo = b;
    } else {
        *hi = b;
    }
    if (c < *lo) {
        *lo = c;
    } else if (!(c <= *hi)) {
        *hi = c;
    }
    *lo = *lo - eps;
    *hi = *hi + eps;
}

/* math_triBoxPointInTri: 0 if the point P lies in the triangle (within its bounds, and on the same side of
   its three edges), else 1. */
static u32 pointInTri(const TriBox *b, const f32 *P) {
    const f32 *v = b->v;
    f32 lo, hi;
    u32 mask, s0, s1, s2;
    s32 k;

    for (k = 0; k < 3; k++) {
        bounds(v[k], v[3 + k], v[6 + k], &lo, &hi);
        if (!(P[k] <= hi)) {
            return 1;
        }
        if (P[k] < lo) {
            return 1;
        }
    }
    mask = 7;
    s0 = sign3(P, &v[0], &v[3], &mask);
    s1 = sign3(P, &v[3], &v[6], &mask);
    s2 = sign3(P, &v[6], &v[0], &mask);
    s0 &= mask;
    s1 &= mask;
    s2 &= mask;
    if (s0 != s1 || s1 != s2) {
        return 1;
    }
    return 0;
}

/* math_storeTriPlane: the triangle's plane, into gTriPlaneNormalX/Y/Z and gTriPlaneDist. */
static void storeTriPlane(const f32 *v, f32 *n) {
    f32 f3, f4, f5, f6, f7, f8, f9, f10;

    f4 = v[1] - v[4];
    f8 = v[2] - v[8];
    f7 = v[1] - v[7];
    n[0] = f4 * f8;
    f5 = v[2] - v[5];
    f3 = v[0] - v[3];
    f9 = f5 * f7;
    f6 = v[0] - v[6];
    n[1] = f3 * f8;
    n[0] = n[0] - f9;
    f9 = f5 * f6;
    n[2] = f3 * f7;
    n[1] = f9 - n[1];
    f9 = f4 * f6;
    f10 = n[1] * v[1];
    n[2] = n[2] - f9;
    f9 = n[0] * v[0];
    n[3] = f9 + f10;
    f10 = n[2] * v[2];
    n[3] = n[3] + f10;
    gTriPlaneNormalX = n[0];
    gTriPlaneNormalY = n[1];
    gTriPlaneNormalZ = n[2];
    gTriPlaneDist = n[3];
}

/* One of the four diagonals of the box: where the plane meets it, if that is inside the box's width. */
static s32 diagonalOutside(const TriBox *b, f32 d, f32 den, f32 hr, f32 dr, f32 sy, f32 sz) {
    f32 P[3];
    if (den == 0.0f) {
        den = 0.0001f; /* 0x38D1B717 */
    }
    P[0] = d / den;
    if (!(absS(P[0]) > b->hx)) { /* c.ule.s, bc1f */
        P[1] = P[0] * hr;
        P[2] = P[0] * dr;
        if (sy < 0.0f) {
            P[1] = -P[1];
        }
        if (sz < 0.0f) {
            P[2] = -P[2];
        }
        return pointInTri(b, P);
    }
    return 1;
}

static s32 triBoxTest(TriBox *bp);

s32 math_triBoxOverlap(Tri3f tri) {
    TriBox b;
    s32 k;

    b.hx = gTestBoxHalfWidth;
    b.hy = gTestBoxHalfHeight;
    b.hz = gTestBoxHalfDepth;
    for (k = 0; k < 3; k++) {
        b.v[k * 3 + 0] = tri.pts[k].x;
        b.v[k * 3 + 1] = tri.pts[k].y;
        b.v[k * 3 + 2] = tri.pts[k].z;
    }
    return triBoxTest(&b);
}

/*
 * math_triCubeOverlap (TriCube/tricube.s): the same test as math_triBoxOverlap, with its register convention: the
 * half sizes in $f0 to $f2 and the triangle in $f23 to $f31, which it does not change. Its words after the set-up are
 * those of math_triBoxOverlap, with no frame. Returns 0 if the triangle meets the box (and stores its plane), else 1.
 * At its returns through func_150AAD84 it moves $a0 and $a1 into $f20 and $f21 (the plane's y and z after the
 * diagonal test, else whatever its caller left in $a0 and $a1); collision_resolveMapWalls writes both again before
 * it reads them.
 */
s32 math_triCubeOverlap(f32 hx, f32 hy, f32 hz, const f32 *v) {
    TriBox b;
    s32 k;

    b.hx = hx;
    b.hy = hy;
    b.hz = hz;
    for (k = 0; k < 9; k++) {
        b.v[k] = v[k];
    }
    return triBoxTest(&b);
}

/* The body of math_triBoxOverlap and math_triCubeOverlap. */
static s32 triBoxTest(TriBox *bp) {
    TriBox b = *bp;
    f32 n[4], hr, dr, a, c, den;
    u32 t4, t5, t6, t1;

    /* a vertex inside the box */
    t4 = facePlane(&b, b.v[0], b.v[1], b.v[2]);
    if (t4 == 0) {
        storeTriPlane(b.v, n);
        return 0;
    }
    t5 = facePlane(&b, b.v[3], b.v[4], b.v[5]);
    if (t5 == 0) {
        storeTriPlane(b.v, n);
        return 0;
    }
    t6 = facePlane(&b, b.v[6], b.v[7], b.v[8]);
    if (t6 == 0) {
        storeTriPlane(b.v, n);
        return 0;
    }
    /* all three vertices outside one face, edge plane or corner plane */
    if (t4 & t5 & t6) {
        return 1;
    }
    t4 |= bevel2D(&b, b.v[0], b.v[1], b.v[2]) << 8;
    t5 |= bevel2D(&b, b.v[3], b.v[4], b.v[5]) << 8;
    t6 |= bevel2D(&b, b.v[6], b.v[7], b.v[8]) << 8;
    if (t4 & t5 & t6) {
        return 1;
    }
    t4 |= bevel3D(&b, b.v[0], b.v[1], b.v[2]) << 24;
    t5 |= bevel3D(&b, b.v[3], b.v[4], b.v[5]) << 24;
    t6 |= bevel3D(&b, b.v[6], b.v[7], b.v[8]) << 24;
    t1 = t4 & t5;
    if (t1 & t6) {
        return 1;
    }
    /* an edge that crosses the box */
    if (t1 == 0 && checkLine(&b, &b.v[0], &b.v[3], t4 | t5) == 0) {
        storeTriPlane(b.v, n);
        return 0;
    }
    if ((t4 & t6) == 0 && checkLine(&b, &b.v[0], &b.v[6], t4 | t6) == 0) {
        storeTriPlane(b.v, n);
        return 0;
    }
    if ((t5 & t6) == 0 && checkLine(&b, &b.v[3], &b.v[6], t5 | t6) == 0) {
        storeTriPlane(b.v, n);
        return 0;
    }
    /* a diagonal of the box that crosses the triangle */
    storeTriPlane(b.v, n);
    if (!(n[2] >= 0.0f)) { /* c.ult.s, bc1f */
        n[0] = -n[0];
        n[1] = -n[1];
        n[2] = -n[2];
        n[3] = -n[3];
    }
    hr = gTestBoxHeightRatio;
    dr = gTestBoxDepthRatio;
    a = n[1] * hr;
    c = n[2] * dr;
    den = n[0] + a;
    den = den + c;
    if (diagonalOutside(&b, n[3], den, hr, dr, 1.0f, 1.0f) == 0) {
        return 0;
    }
    den = n[0] + a;
    den = den - c;
    if (diagonalOutside(&b, n[3], den, hr, dr, 1.0f, -1.0f) == 0) {
        return 0;
    }
    den = n[0] - a;
    den = den + c;
    if (diagonalOutside(&b, n[3], den, hr, dr, -1.0f, 1.0f) == 0) {
        return 0;
    }
    den = n[0] - a;
    den = den - c;
    if (diagonalOutside(&b, n[3], den, hr, dr, -1.0f, -1.0f) == 0) {
        return 0;
    }
    return 1;
}
