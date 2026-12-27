/*
 * The C version of the hand-written mp3_imdctShort (conker/src/game/Audio/Mp3Decoder/mp3imdctshort.s; ADR 0008): the
 * inverse MDCT of the three short windows of one subband, with the overlap-add. The equivalence tool
 * (port/tools/equiv, spec mp3imdctshort.py) compares it with the original.
 *
 * The routine zeroes a frame of 52 floats: 16 for the products of one window (tmp), then 36 for the sum of the three
 * windows (buf). For each window w (in = xr + 6w), it:
 * 1. adds neighbours in place in xr (the original writes them back to xr),
 * 2. makes six values with the constants of its .rodata, then twelve products,
 * 3. adds the twelve products to buf[6 + 6w] up to buf[17 + 6w].
 * Then out = buf[0..17] + overlap, and overlap = buf[18..35]. For an odd subband, each odd element of out is
 * -buf - overlap (neg.s, then sub.s).
 *
 * The C keeps the order of every float operation, so the flags are the original's. One product is by 1.0
 * (`mul.s` by 0x3F800000). It changes no value, and a compiler may drop it. On the N64 it traps on a denormal or NaN
 * operand, as the next products do.
 */
#include <ultra64.h>
#include "structs.h"
#include "conker/mp3.h"

/* The words of the .rodata of mp3imdctshort.s, D_800B0D5C to D_800B0DB4 */
#define C5C 0x1.bb67aep-1f
#define C64 0x1.ee8dd4p+0f
#define C68 0x1.6a09e6p-1f
#define C6C 0x1.0907dcp-1f
#define C70 0x1.023582p-1f
#define C74 0x1.1517a8p-1f
#define C78 0x1.42ae52p-1f
#define C7C 0x1.a486a6p-1f
#define C80 0x1.4e7aeap+0f
#define C84 0x1.ea52b4p+1f
#define C88 -0x1.963268p-1f
#define C8C -0x1.37af94p-1f
#define C90 -0x1.d906bcp-1f
#define C94 -0x1.87de2ap-2f
#define C98 -0x1.fb9eaap-1f
#define C9C -0x1.0b5150p-3f
#define CA0 0x1.87de2ap-2f
#define CA4 0x1.37af94p-1f
#define CA8 -0x1.963268p-1f
#define CAC -0x1.d906bcp-1f
#define CB0 -0x1.fb9eaap-1f
#define CB4 0x1.0b5150p-3f

void mp3_imdctShort(f32 *xr, s32 sb, f32 *out, f32 *overlap) {
    f32 tmp[12];
    f32 buf[36];
    f32 *in = xr;
    s32 w, i;

    for (i = 0; i < 36; i++) {
        buf[i] = 0.0f;
    }
    for (w = 0; w < 3; w++, in += 6) {
        f32 a, b, c, *acc = buf + 6 + 6 * w;

        in[5] = in[5] + in[4];
        in[4] = in[4] + in[3];
        in[3] = in[3] + in[2];
        in[2] = in[2] + in[1];
        in[1] = in[1] + in[0];
        in[5] = in[5] + in[3];
        in[3] = in[3] + in[1];

        a = in[2] * C5C;
        b = in[0] + in[4] * 0.5f;
        tmp[1] = in[0] - in[4];
        tmp[0] = b + a;
        tmp[2] = b - a;
        a = in[3] * C5C; /* D_800B0D60 has the same word */
        b = in[1] + in[5] * 0.5f;
        tmp[4] = in[1] - in[5];
        tmp[5] = b + a;
        tmp[3] = b - a;
        tmp[3] = tmp[3] * C64;
        tmp[4] = tmp[4] * C68;
        tmp[5] = tmp[5] * C6C;

        a = tmp[0], b = tmp[5];
        tmp[0] = a + b;
        tmp[5] = a - b;
        a = tmp[1], b = tmp[4];
        tmp[1] = a + b;
        tmp[4] = a - b;
        a = tmp[2], b = tmp[3];
        tmp[2] = a + b;
        tmp[3] = a - b;

        tmp[0] = tmp[0] * C70;
        tmp[1] = tmp[1] * C74;
        tmp[2] = tmp[2] * C78;
        tmp[3] = tmp[3] * C7C;
        tmp[4] = tmp[4] * C80;
        tmp[5] = tmp[5] * C84;

        a = tmp[0];
        tmp[8] = a * C88;
        tmp[9] = a * C8C;
        a = tmp[1];
        tmp[7] = a * C90;
        tmp[10] = a * C94;
        a = tmp[2];
        tmp[6] = a * C98;
        tmp[11] = a * C9C;
        a = tmp[3] * 1.0f;
        b = tmp[4];
        c = tmp[5];
        tmp[0] = a;
        tmp[1] = b * CA0;
        tmp[2] = c * CA4;
        tmp[3] = c * CA8;
        tmp[4] = b * CAC;
        tmp[5] = a * CB0;
        tmp[0] = a * CB4;

        for (i = 0; i < 12; i++) {
            acc[i] = acc[i] + tmp[i];
        }
    }
    if (sb & 1) {
        for (i = 0; i < 18; i += 2) {
            out[i] = buf[i] + overlap[i];
            out[i + 1] = -buf[i + 1] - overlap[i + 1];
        }
    } else {
        for (i = 0; i < 18; i++) {
            out[i] = buf[i] + overlap[i];
        }
    }
    for (i = 0; i < 18; i++) {
        overlap[i] = buf[18 + i];
    }
}
