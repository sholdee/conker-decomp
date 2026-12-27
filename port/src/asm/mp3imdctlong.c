/*
 * The C version of the hand-written mp3_imdctLong (conker/src/game/Audio/Mp3Decoder/mp3imdctlong.s; ADR 0008): the
 * inverse MDCT of one subband with a long window (18 lines to 36 values), and the overlap-add. The equivalence tool
 * (port/tools/equiv, spec mp3imdctlong.py) compares it with the original.
 *
 * The routine has no call, no computed jump and only one branch: the test of sb & 1. Its frame holds two arrays of
 * 18 floats (tmp at sp, sum at sp + 0x48). The window is the fifth argument, at sp + 0x10 of the caller. It:
 * 1. adds neighbours in place in xr: xr[i] += xr[i - 1] from i = 17 down to 1, then xr[i] += xr[i - 2] for the odd i
 *    from 17 down to 3 (the original writes them back to xr),
 * 2. makes tmp[0..8] from the even lines and tmp[9..17] from the odd lines, with the same twenty constants
 *    (imdct9: the even lines 0, 4, 8, 12, 16 and the odd lines 2, 6, 10, 14 of the half),
 * 3. makes sum[0..17] from pairs of tmp, each with three constants,
 * 4. writes out[i] = v * window[i] + overlap[i], where v is -sum[9 + i] for i < 9 and sum[26 - i] for i >= 9. For an
 *    odd sb, each odd element is (-v) * window[i] - overlap[i] (the original negates v, or loads sum unnegated),
 * 5. writes overlap[i] = sum[8 - i] * window[18 + i] for i < 9 and sum[i - 9] * window[18 + i] for i >= 9.
 * Each element of steps 4 and 5 reads its inputs before it writes, in the original's order. The spec has no case
 * where the arrays overlap, and the probe of the attract run saw none (tools/hasmtrace/mp3probe.py).
 *
 * The C keeps the order and the operands of every float operation, so the flags are the original's.
 */
#include <ultra64.h>
#include "structs.h"
#include "conker/mp3.h"

/* The words of the .rodata of mp3imdctlong.s. D_800B0CA0 to D_800B0CEC repeat D_800B0C50 to D_800B0C9C. */
#define C50 0x1.e11f64p+0f  /* 0x3FF08FB2 */
#define C54 0x1.8836fap+0f  /* 0x3FC41B7D */
#define C58 0x1.63a1a8p-2f  /* 0x3EB1D0D4 */
#define C5C -0x1.63a1a8p-2f /* 0xBEB1D0D4 */
#define C60 -0x1.e11f64p+0f /* 0xBFF08FB2 */
#define C64 0x1.8836fap+0f  /* 0x3FC41B7D */
#define C68 -0x1.8836fap+0f /* 0xBFC41B7D */
#define C6C 0x1.63a1a8p-2f  /* 0x3EB1D0D4 */
#define C70 -0x1.e11f64p+0f /* 0xBFF08FB2 */
#define C74 0x1.bb67aep+0f  /* 0x3FDDB3D7 */
#define C78 0x1.f838b8p+0f  /* 0x3FFC1C5C */
#define C7C 0x1.491b76p+0f  /* 0x3FA48DBB */
#define C80 0x1.5e3a88p-1f  /* 0x3F2F1D44 */
#define C84 0x1.491b76p+0f  /* 0x3FA48DBB */
#define C88 -0x1.5e3a88p-1f /* 0xBF2F1D44 */
#define C8C 0x1.f838b8p+0f  /* 0x3FFC1C5C */
#define C90 0x1.5e3a88p-1f  /* 0x3F2F1D44 */
#define C94 0x1.f838b8p+0f  /* 0x3FFC1C5C */
#define C98 -0x1.491b76p+0f /* 0xBFA48DBB */
#define C9C 0x1.bb67aep+0f  /* 0x3FDDB3D7 */
#define CF0 0x1.00fa56p-1f  /* 0x3F007D2B */
#define CF4 -0x1.003e7p-2f  /* 0xBE801F38 */
#define CF8 -0x1.6ecf32p+2f /* 0xC0B76799 */
#define CFC 0x1.0907dcp-1f  /* 0x3F0483EE */
#define D00 -0x1.023582p-2f /* 0xBE811AC1 */
#define D04 -0x1.ea52b4p+0f /* 0xBFF5295A */
#define D08 0x1.1a76fap-1f  /* 0x3F0D3B7D */
#define D0C -0x1.06372ep-2f /* 0xBE831B97 */
#define D10 -0x1.27b1cap+0f /* 0xBF93D8E5 */
#define D14 0x1.3884aep-1f  /* 0x3F1C4257 */
#define D18 -0x1.0c6c68p-2f /* 0xBE863634 */
#define D1C -0x1.a9aa4cp-1f /* 0xBF54D526 */
#define D20 0x1.be5288p-1f  /* 0x3F5F2944 */
#define D24 -0x1.209c1ap-2f /* 0xBE904E0D */
#define D28 -0x1.153506p-1f /* 0xBF0A9A83 */
#define D2C 0x1.2edfb2p+0f  /* 0x3F976FD9 */
#define D30 -0x1.2f8952p-2f /* 0xBE97C4A9 */
#define D34 -0x1.dc74eap-2f /* 0xBEEE3A75 */
#define D38 0x1.ee8dd4p+0f  /* 0x3FF746EA */
#define D3C -0x1.42ae52p-2f /* 0xBEA15729 */
#define D40 -0x1.a486a6p-2f /* 0xBED24353 */
#define D44 0x1.6f28a8p+2f  /* 0x40B79454 */
#define D48 -0x1.5b3936p-2f /* 0xBEAD9C9B */
#define D4C -0x1.7aed8cp-2f /* 0xBEBD76C6 */
#define D50 0x1.6a09e6p-1f  /* 0x3F3504F3 */
#define D54 -0x1.1517a8p-1f /* 0xBF0A8BD4 */
#define D58 -0x1.4e7aeap+0f /* 0xBFA73D75 */

/* Step 2 for one half: x is xr or xr + 1, and the lines of the half are x[0], x[2], ..., x[16] */
static void imdct9(const f32 *x, f32 *t) {
    f32 a, b, c, two, k;

    two = x[0] + x[0];
    k = two + x[12];
    a = x[4] * C50;
    b = x[8] * C54;
    c = x[16] * C58;
    t[0] = a + b + c + k;
    a = x[4] * C5C;
    b = x[8] * C60;
    c = x[16] * C64;
    t[2] = a + b + c + k;
    a = x[4] * C68;
    b = x[8] * C6C;
    c = x[16] * C70;
    t[3] = a + b + c + k;
    two = two + x[4];
    two = two - x[8];
    two = two - x[12];
    two = two - x[12];
    two = two - x[16];
    t[1] = two;
    t[4] = x[0] - x[4] + x[8] - x[12] + x[16];

    k = x[6] * C74;
    a = x[2] * C78;
    b = x[10] * C7C;
    c = x[14] * C80;
    t[5] = a + b + c + k;
    k = -k;
    a = x[2] * C84;
    b = x[10] * C88;
    c = x[14] * C8C;
    t[6] = a + b + c + k;
    a = x[2] * C90;
    b = x[10] * C94;
    c = x[14] * C98;
    t[7] = a + b + c + k;
    t[8] = (x[2] - x[10] - x[14]) * C9C;
}

/* Step 3 for one pair: sum[lo] and sum[hi] from p + q and the product (r + s) * k0 (or with differences) */
static void butterfly(f32 *sum, s32 lo, s32 hi, f32 p, f32 r, f32 k0, f32 k1, f32 k2) {
    f32 d = r * k0;

    sum[lo] = (p + d) * k1;
    sum[hi] = (p - d) * k2;
}

void mp3_imdctLong(f32 *xr, s32 sb, f32 *out, f32 *overlap, f32 *window) {
    f32 tmp[18];
    f32 sum[18];
    s32 i;

    for (i = 17; i >= 1; i--) {
        xr[i] = xr[i - 1] + xr[i];
    }
    for (i = 17; i >= 3; i -= 2) {
        xr[i] = xr[i - 2] + xr[i];
    }

    imdct9(xr, tmp);
    imdct9(xr + 1, tmp + 9);

    butterfly(sum, 0, 17, tmp[0] + tmp[5], tmp[9] + tmp[14], CF0, CF4, CF8);
    butterfly(sum, 1, 16, tmp[1] + tmp[8], tmp[10] + tmp[17], CFC, D00, D04);
    butterfly(sum, 2, 15, tmp[2] + tmp[6], tmp[11] + tmp[15], D08, D0C, D10);
    butterfly(sum, 3, 14, tmp[3] + tmp[7], tmp[12] + tmp[16], D14, D18, D1C);
    butterfly(sum, 5, 12, tmp[3] - tmp[7], tmp[12] - tmp[16], D20, D24, D28);
    butterfly(sum, 6, 11, tmp[2] - tmp[6], tmp[11] - tmp[15], D2C, D30, D34);
    butterfly(sum, 7, 10, tmp[1] - tmp[8], tmp[10] - tmp[17], D38, D3C, D40);
    butterfly(sum, 8, 9, tmp[0] - tmp[5], tmp[9] - tmp[14], D44, D48, D4C);
    {
        f32 d = tmp[13] * D50;

        sum[4] = (tmp[4] + d) * D54;
        sum[13] = (tmp[4] - d) * D58;
    }

    for (i = 0; i < 18; i++) {
        f32 v = i < 9 ? -sum[9 + i] : sum[26 - i];

        if ((sb & 1) && (i & 1)) {
            out[i] = -v * window[i] - overlap[i];
        } else {
            out[i] = v * window[i] + overlap[i];
        }
    }
    for (i = 0; i < 18; i += 2) {
        f32 a = sum[i < 9 ? 8 - i : i - 9] * window[18 + i];
        f32 b = sum[i < 8 ? 7 - i : i - 8] * window[19 + i];

        overlap[i] = a;
        overlap[i + 1] = b;
    }
}
