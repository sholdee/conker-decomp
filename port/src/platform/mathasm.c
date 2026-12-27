/*
 * C equivalents of the game's hand-written maths routines (ADR 0008). Each one follows its .s file
 * instruction by instruction, with the same order of single-precision operations, so the results are the same
 * bits (the port compiles with SSE maths and no contraction, ADR 0010). port/tools/equiv (spec mathasm.py) compares
 * them with the originals.
 *
 * cvt.w.s rounds with the FPU's mode, which the game leaves at round-to-nearest-even. cvtss2si does the same
 * with the MXCSR's mode, which is also round-to-nearest-even.
 *
 * An Mtx (fixed point) is kept as host-order 32-bit words, as libultra's C (gu/mtxutil.c) writes it: word w of
 * the integer half holds the integer parts of elements 2w (high half) and 2w + 1 (low half), and word 8 + w
 * holds their fractions. The .s files store halfwords at big-endian byte offsets; the C stores the same
 * values into the same words.
 */
#include "port/mathasm.h"
#include "libc/math.h"

static s32 cvtws(f32 f) {
    s32 r;
    __asm__("cvtss2si %1, %0" : "=r"(r) : "x"(f));
    return r;
}

static f32 bitsToFloat(u32 bits) {
    union {
        u32 u;
        f32 f;
    } v;
    v.u = bits;
    return v.f;
}

/* libultra/gu/guMtxIdentF.s */
void guMtxIdentF(float mf[4][4]) {
    int i, j;
    for (i = 0; i < 4; i++) {
        for (j = 0; j < 4; j++) {
            mf[i][j] = i == j ? 1.0f : 0.0f;
        }
    }
}

/* libultra/gu/guMtxF2L.s: each element times 65536, rounded to an integer, split into its two halves. */
void guMtxF2L(float mf[4][4], Mtx *m) {
    u32 *w = (u32 *)m;
    s32 e[16];
    int k;
    for (k = 0; k < 16; k++) {
        e[k] = cvtws(mf[k / 4][k % 4] * 65536.0f);
    }
    for (k = 0; k < 8; k++) {
        w[k] = ((u32)e[2 * k] & 0xFFFF0000u) | ((u32)e[2 * k + 1] >> 16);
        w[8 + k] = ((u32)e[2 * k] << 16) | ((u32)e[2 * k + 1] & 0xFFFFu);
    }
}

/* Math/MtxFToL/mtxftol.s: count float matrices, each turned in place into a fixed-point Mtx. It reads only columns 0
   to 2 of the four rows, and writes column 3 as 0, 0, 0 and 1. Each element times 65536 is rounded (cvt.w.s), in the
   order of the rows. It reads the whole matrix before its first store that another element needs. The loop tests
   count after the first matrix: a count of 0 runs 2^32 times on the N64. */
void math_mtxFToLInPlace(void *mtx, s32 count) {
    u32 *w = mtx;
    s32 e[12];
    int k;
    do {
        for (k = 0; k < 12; k++) {
            e[k] = cvtws(((f32 *)w)[(k / 3) * 4 + k % 3] * 65536.0f);
        }
        for (k = 0; k < 4; k++) {
            w[2 * k] = ((u32)e[3 * k] & 0xFFFF0000u) | ((u32)e[3 * k + 1] >> 16);
            w[2 * k + 1] = (u32)e[3 * k + 2] & 0xFFFF0000u;
            w[8 + 2 * k] = ((u32)e[3 * k] << 16) | ((u32)e[3 * k + 1] & 0xFFFFu);
            w[9 + 2 * k] = (u32)e[3 * k + 2] << 16;
        }
        w[7] += 1;
        w += 16;
    } while (--count != 0);
}

/* trunc.w.s: cvttss2si. Out of range and NaN, the N64 traps (E) and the host raises invalid and gives 0x80000000. A
   C cast there is undefined, and Clang's sanitizer stops at it. */
static s32 truncws(f32 f) {
    s32 r;
    __asm__("cvttss2si %1, %0" : "=r"(r) : "x"(f));
    return r;
}

/* pi / 180 (gRotateRPYDegToRad). */
static const union {
    u32 w;
    f32 f;
} sRotateRPYDegToRad = { 0x3C8EFA35u };

/* game/Math/MtxRotateRPY/mtxrotaterpy.s: the fixed-point matrix of the rotations rx, ry and rz (degrees) about x,
 * y and z. It calls cosf and sinf (libultra, the game's own C: CMakeLists.txt compiles this file with
 * -fno-builtin-cosf and -fno-builtin-sinf, so that no compiler joins them into a call of the host's sincosf) in the
 * original's order: cos, then sin, of rx, then ry, then rz. The products are the original's, in its order. Each
 * element times 65536 is truncated (trunc.w.s), not rounded as in guMtxF2L. Rows 0 to 2 have a 0 in column 3, and
 * row 3 is (0, 0, 0, 1). */
void math_mtxRotateRPY(Mtx *m, f32 rx, f32 ry, f32 rz) {
    u32 *w = (u32 *)m;
    f32 cx, sx, cy, sy, cz, sz, sxsy, cxsy;
    f32 e0, e1, e2, e4, e5, e6, e8, e9, e10;
    s32 e[16];
    int k;

    rx = rx * sRotateRPYDegToRad.f;
    cx = cosf(rx);
    sx = sinf(rx);
    ry = ry * sRotateRPYDegToRad.f;
    cy = cosf(ry);
    sy = sinf(ry);
    rz = rz * sRotateRPYDegToRad.f;
    cz = cosf(rz);
    sz = sinf(rz);
    e0 = cy * cz;
    e2 = -sy;
    e1 = cy * sz;
    sxsy = sx * sy;
    e4 = sxsy * cz - cx * sz;
    e5 = sxsy * sz + cx * cz;
    e6 = sx * cy;
    cxsy = cx * sy;
    e8 = cxsy * cz + sx * sz;
    e9 = cxsy * sz - sx * cz;
    e10 = cx * cy;
    for (k = 0; k < 16; k++) {
        e[k] = 0;
    }
    e[0] = truncws(e0 * 65536.0f);
    e[1] = truncws(e1 * 65536.0f);
    e[2] = truncws(e2 * 65536.0f);
    e[4] = truncws(e4 * 65536.0f);
    e[5] = truncws(e5 * 65536.0f);
    e[6] = truncws(e6 * 65536.0f);
    e[8] = truncws(e8 * 65536.0f);
    e[9] = truncws(e9 * 65536.0f);
    e[10] = truncws(e10 * 65536.0f);
    e[15] = 0x10000; /* the integer part 1, the fraction 0 */
    for (k = 0; k < 8; k++) {
        w[k] = ((u32)e[2 * k] & 0xFFFF0000u) | ((u32)e[2 * k + 1] >> 16);
        w[8 + k] = ((u32)e[2 * k] << 16) | ((u32)e[2 * k + 1] & 0xFFFFu);
    }
}

/* game/Math/TranslateMtx/translatemtx.s: the fixed-point identity matrix with the translation (x, y, z) in row 3.
   The original clears the matrix, then takes x, then y, then z times 65536 and truncates it (trunc.w.s), as
   math_mtxRotateRPY does. Elements 12 to 14 get the high halves as integer parts and the low halves as fractions. */
void math_mtxTranslate(Mtx *m, f32 x, f32 y, f32 z) {
    u32 *w = (u32 *)m;
    s32 tx, ty, tz;
    int k;

    for (k = 0; k < 16; k++) {
        w[k] = 0;
    }
    tx = truncws(x * 65536.0f);
    ty = truncws(y * 65536.0f);
    tz = truncws(z * 65536.0f);
    w[0] = 0x00010000u;                                   /* element 0 */
    w[2] = 0x00000001u;                                   /* element 5 */
    w[5] = 0x00010000u;                                   /* element 10 */
    w[6] = ((u32)tx & 0xFFFF0000u) | ((u32)ty >> 16);     /* elements 12 and 13 */
    w[7] = ((u32)tz & 0xFFFF0000u) | 0x00000001u;         /* elements 14 and 15 */
    w[14] = ((u32)tx << 16) | ((u32)ty & 0xFFFFu);        /* their fractions */
    w[15] = (u32)tz << 16;
}

/* game/Math/MtxIdentity/mtxidentity.s: integer parts 1 on the diagonal, all else 0. */
void math_mtxIdentity(Mtx *m) {
    u32 *w = (u32 *)m;
    int k;
    for (k = 0; k < 16; k++) {
        w[k] = 0;
    }
    w[0] = 0x00010000u; /* element 0 */
    w[2] = 0x00000001u; /* element 5 */
    w[5] = 0x00010000u; /* element 10 */
    w[7] = 0x00000001u; /* element 15 */
}

/* game/Math/MtxTranslateF/mtxtranslatef.s */
void math_mtxTranslateF(MtxF mtx, f32 x, f32 y, f32 z) {
    guMtxIdentF(mtx);
    mtx[3][0] = x;
    mtx[3][1] = y;
    mtx[3][2] = z;
}

/* game/Math/MtxScaleF/mtxscalef.s */
void math_mtxScaleF(MtxF mtx, f32 x, f32 y, f32 z) {
    guMtxIdentF(mtx);
    mtx[0][0] = x;
    mtx[1][1] = y;
    mtx[2][2] = z;
}

/* game/Math/MtxMulF/mtxmulf.s: out = a * b. b is read whole first and each row of a before its row of out
   is written, so out may be a or b. */
void math_mtxMulF(MtxF a, MtxF b, MtxF out) {
    f32 bb[4][4], r[4];
    int i, j;
    for (i = 0; i < 4; i++) {
        for (j = 0; j < 4; j++) {
            bb[i][j] = b[i][j];
        }
    }
    for (i = 0; i < 4; i++) {
        for (j = 0; j < 4; j++) {
            r[j] = a[i][j];
        }
        for (j = 0; j < 4; j++) {
            f32 s = r[0] * bb[0][j];
            s = s + r[1] * bb[1][j];
            s = s + r[2] * bb[2][j];
            s = s + r[3] * bb[3][j];
            out[i][j] = s;
        }
    }
}

/* game/Math/TransformPoint/transformpoint.s: (m0 x + m4 y) + (m8 z + m12), for each column. */
static f32 column(MtxF m, int c, f32 x, f32 y, f32 z) {
    f32 a = m[0][c] * x, b = m[1][c] * y, d = m[2][c] * z;
    a = a + b;
    d = d + m[3][c];
    return a + d;
}

void math_transformPoint(MtxF mtx, f32 x, f32 y, f32 z, f32 *outX, f32 *outY, f32 *outZ) {
    f32 rx = column(mtx, 0, x, y, z), ry = column(mtx, 1, x, y, z), rz = column(mtx, 2, x, y, z);
    *outX = rx;
    *outY = ry;
    *outZ = rz;
}

/* game/Math/TransformPointW/transformpointw.s and TransformW/transformw.s (math_storeTransformW): the same,
   then w from the fourth column. */
void math_transformPointW(MtxF mtx, f32 x, f32 y, f32 z, f32 *outX, f32 *outY, f32 *outZ, f32 *outW) {
    math_transformPoint(mtx, x, y, z, outX, outY, outZ);
    *outW = column(mtx, 3, x, y, z);
}

/* game/Math/DotLength/dotlength.s */
f32 math_dot3(f32 *a, f32 *b) {
    f32 x = a[0] * b[0], y = a[1] * b[1], z = a[2] * b[2];
    x = x + y;
    return x + z;
}

f32 math_length3(f32 *v) {
    f32 x = v[0] * v[0], y = v[1] * v[1], z = v[2] * v[2];
    x = x + y;
    x = x + z;
    return __builtin_sqrtf(x);
}

/* game/Math/Cross3/cross3.s */
void math_cross3(f32 *a, f32 *b, f32 *out) {
    f32 ox = a[1] * b[2] - a[2] * b[1];
    f32 oy = a[2] * b[0] - a[0] * b[2];
    f32 oz = a[0] * b[1] - a[1] * b[0];
    out[2] = oz;
    out[0] = ox;
    out[1] = oy;
}

/* game/Math/Distance2D/distance2d.s: with a >= b the absolute differences, a + b - min(a, b) / 2. */
s32 math_distance2D(s32 x1, s32 y1, s32 x2, s32 y2) {
    s32 dx = (s32)((u32)x2 - (u32)x1), dy = (s32)((u32)y2 - (u32)y1);
    if (dx < 0) {
        dx = (s32)(0u - (u32)dx);
    }
    if (dy < 0) {
        dy = (s32)(0u - (u32)dy);
    }
    return (s32)((u32)dx + (u32)dy - (u32)((dy < dx ? dy : dx) >> 1));
}

/* game/Math/SinCos/sincos.s, with its constants (the .rodata words). */
#define SIN_C9 0x362EDEF8u
#define SIN_C7 0xB94FB7FFu
#define SIN_C5 0x3C08876Au
#define SIN_C3 0xBE2AAAA6u

f32 math_sin(f32 x) {
    union {
        f32 f;
        u32 u;
    } v;
    s32 key, n;
    f32 x2, p, fn;
    v.f = x;
    key = (s32)((v.u >> 22) & 0x1FF); /* the exponent and the top bit of the mantissa */
    if (key < 0xFF) {                  /* |x| < 1.5 */
        if (key < 0xE6) {
            return x;
        }
        x2 = x * x;
        p = bitsToFloat(SIN_C9) * x2;
        p = bitsToFloat(SIN_C7) + p;
        p = p * x2;
        p = bitsToFloat(SIN_C5) + p;
        p = p * x2;
        p = bitsToFloat(SIN_C3) + p;
        return p * (x2 * x) + x;
    }
    if (key >= 0x136) { /* |x| >= 2^28 */
        return 0.0f;
    }
    n = cvtws(bitsToFloat(0x3EA2F983u) * x);
    fn = (f32)n;
    x = x - bitsToFloat(0x40490FDBu) * fn;
    x = x - bitsToFloat(0x330885A3u) * fn;
    x2 = x * x;
    p = bitsToFloat(SIN_C9) * x2;
    p = bitsToFloat(SIN_C7) + p;
    p = p * x2;
    p = bitsToFloat(SIN_C5) + p;
    p = p * x2;
    p = bitsToFloat(SIN_C3) + p;
    p = p * x2;
    p = p * x;
    x = p + x;
    return (n & 1) ? -x : x;
}

f32 math_cos(f32 x) {
    return math_sin(x + bitsToFloat(0x3FC90FDBu));
}

/* game/Math/MtxRotateRPYF/mtxrotaterpyf.s: the float matrix of math_mtxRotateRPY, with the C versions of math_cos and
 * math_sin in place of cosf and sinf, in the same order. Rows 0 to 2 have a 0 in column 3, and row 3 is (0, 0, 0,
 * 1). */
void math_mtxRotateRPYF(MtxF mtx, f32 rx, f32 ry, f32 rz) {
    f32 cx, sx, cy, sy, cz, sz, sxsy, cxsy;

    rx = rx * sRotateRPYDegToRad.f;
    cx = math_cos(rx);
    sx = math_sin(rx);
    ry = ry * sRotateRPYDegToRad.f;
    cy = math_cos(ry);
    sy = math_sin(ry);
    rz = rz * sRotateRPYDegToRad.f;
    cz = math_cos(rz);
    sz = math_sin(rz);
    mtx[0][0] = cy * cz;
    mtx[0][2] = -sy;
    mtx[0][3] = 0.0f;
    mtx[1][3] = 0.0f;
    mtx[2][3] = 0.0f;
    mtx[0][1] = cy * sz;
    sxsy = sx * sy;
    mtx[1][0] = sxsy * cz - cx * sz;
    mtx[1][1] = sxsy * sz + cx * cz;
    mtx[1][2] = sx * cy;
    mtx[3][0] = 0.0f;
    mtx[3][1] = 0.0f;
    mtx[3][2] = 0.0f;
    cxsy = cx * sy;
    mtx[2][0] = cxsy * cz + sx * sz;
    mtx[2][1] = cxsy * sz - sx * cz;
    mtx[2][2] = cx * cy;
    mtx[3][3] = 1.0f;
}

/* game/Math/MtxRotScaleF/mtxrotscalef.s: the rotation part (rows and columns 0 to 2) of a float matrix, from the angles
 * rx, ry and rz (degrees, gRotScaleFDegToRad), with row i scaled by sx, sy or sz. Column 3 and row 3 are not written.
 * It calls the C versions of math_cos and math_sin in the original's order: cos, then sin, of rx, then ry, then rz.
 * The original keeps its values in $f1 to $f9 and $f13 across those calls, and its return address in $t7: the code of
 * sincos.s writes only $f0, $f10, $f12, $f16, $f18, $at, $t0 and $t1. The products are the original's, in its order. */
void math_mtxRotScaleF(MtxF mtx, f32 rx, f32 ry, f32 rz, f32 sx, f32 sy, f32 sz) {
    f32 c1, s1, ns1, c2, s2, ns2, c3, s3, ns3, e00, e02, e10, e11, e12, e20, e21, e22, a, b;

    rx = rx * sRotateRPYDegToRad.f;
    c1 = math_cos(rx);
    s1 = math_sin(rx);
    ns1 = -s1;
    ry = ry * sRotateRPYDegToRad.f;
    c2 = math_cos(ry);
    s2 = math_sin(ry);
    rz = rz * sRotateRPYDegToRad.f;
    ns2 = -s2;
    c3 = math_cos(rz);
    s3 = math_sin(rz);
    e11 = c1 * c3;
    e21 = ns1 * c3;
    ns3 = -s3;
    a = c1 * ns3;
    b = ns1 * ns3;
    e00 = c3 * c2;
    e02 = c3 * ns2;
    e10 = a * c2 + s1 * s2;
    e12 = a * ns2 + s1 * c2;
    e20 = b * c2 + c1 * s2;
    e22 = b * ns2 + c1 * c2;
    mtx[0][0] = e00 * sx;
    mtx[0][1] = s3 * sx;
    mtx[0][2] = e02 * sx;
    mtx[1][0] = e10 * sy;
    mtx[1][1] = e11 * sy;
    mtx[1][2] = e12 * sy;
    mtx[2][0] = e20 * sz;
    mtx[2][1] = e21 * sz;
    mtx[2][2] = e22 * sz;
}
