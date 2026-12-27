/* Native version of Prop/WaveVertices/wavevertices.s. */
#include "shared.h"
#include "conker/anim.h"
#include "conker/collision.h"

static f32 waveCosine(u8 angle) {
    if (angle <= 64) {
        return gCosTable[angle];
    }
    if (angle <= 128) {
        return -gCosTable[128 - angle];
    }
    if (angle <= 192) {
        return -gCosTable[angle - 128];
    }
    return gCosTable[256 - angle];
}

/* The new Y of a vertex. The original adds the 32-bit height to the source Y and stores the low halfword. */
static s16 waveY(Vtx *src, s32 height) {
    return (s16)((u32)src->v.ob[1] + (u32)height);
}

/* The colour wave of mode 1: each channel is base + ((wave * scale) >> 10), stored as its low byte. The signed shift
   rounds negative offsets down. */
static void waveColors(Vtx *dst, const u8 *base, const u8 *scale, s32 colorWave) {
    for (int channel = 0; channel < 3; channel++) {
        dst->v.cn[channel] = (u8)(base[channel] + (MUL(colorWave, scale[channel]) >> 10));
    }
}

/* Mode 0: the height wave with the deformer's amplitude. The phase is read once and advanced by speed at the end. */
void prop_waveVertices(Vtx *dst, u16 count, WaveParams *params, s8 *phase, Vtx *src) {
    f32 amplitude = params->amplitude;
    u16 wavePhase = params->phase;

    for (u16 i = 0; i < count; i++) {
        f32 cosine = waveCosine((u8)(phase[i] - (wavePhase >> 4)));
        s32 height = cvtws(cosine * amplitude);
        dst[i].v.ob[1] = waveY(&src[i], height);
    }
    params->phase = (wavePhase + params->speed) & 0xFFF;
}

/* Mode 0 with a weight for each vertex in place of the amplitude. A vertex whose weight is not above 0 (or is a
   NaN) keeps the source Y and reads no cosine. The phase and weight pointers advance on every vertex. */
void prop_waveVerticesWeighted(Vtx *dst, u16 count, WaveParams *params, s8 *phase, f32 *weight, Vtx *src) {
    u16 wavePhase = params->phase;

    for (u16 i = 0; i < count; i++) {
        u8 angle = (u8)(phase[i] - (wavePhase >> 4));
        f32 w = weight[i];
        s32 height = 0;
        if (0.0f < w) {
            height = cvtws(waveCosine(angle) * w);
        }
        dst[i].v.ob[1] = waveY(&src[i], height);
    }
    params->phase = (wavePhase + params->speed) & 0xFFF;
}

void prop_waveVerticesMode1(Vtx *dst, u16 count, WaveParams *params, u8 *colors, s8 *phase, Vtx *src) {
    u16 wavePhase = params->phase;
    f32 amplitude = params->amplitude;
    u8 base[3] = { colors[0], colors[2], colors[4] };
    u8 scale[3] = { colors[1], colors[3], colors[5] };

    for (u16 i = 0; i < count; i++) {
        f32 cosine = waveCosine((u8)(phase[i] - (wavePhase >> 4)));
        s32 height = cvtws(cosine * amplitude);
        s32 colorWave = cvtws(cosine * 1024.0f);

        waveColors(&dst[i], base, scale, colorWave);
        dst[i].v.ob[1] = waveY(&src[i], height);
    }
    params->phase = (wavePhase + params->speed) & 0xFFF;
}

/* Mode 1 with a weight for each vertex in place of the amplitude. A vertex whose weight is not above 0 gets the
   base colours and the source Y. The original advances the phase and weight pointers only after a weight above 0,
   so every vertex after such a vertex reads the same phase and weight again (`next`). */
void prop_waveVerticesMode1Weighted(Vtx *dst, u16 count, WaveParams *params, u8 *colors, s8 *phase, f32 *weight,
                                    Vtx *src) {
    u16 wavePhase = params->phase;
    u8 base[3] = { colors[0], colors[2], colors[4] };
    u8 scale[3] = { colors[1], colors[3], colors[5] };
    u32 next = 0;

    for (u16 i = 0; i < count; i++) {
        u8 angle = (u8)(phase[next] - (wavePhase >> 4));
        f32 w = weight[next];
        s32 height = 0;
        if (0.0f < w) {
            f32 cosine = waveCosine(angle);
            s32 colorWave;
            height = cvtws(cosine * w);
            colorWave = cvtws(cosine * 1024.0f);
            next++;
            waveColors(&dst[i], base, scale, colorWave);
        } else {
            for (int channel = 0; channel < 3; channel++) {
                dst[i].v.cn[channel] = base[channel];
            }
        }
        dst[i].v.ob[1] = waveY(&src[i], height);
    }
    params->phase = (wavePhase + params->speed) & 0xFFF;
}

/* Mode 2: the weighted height wave, and colours from two more angles: b, from the cosine of the wave angle a less
   a quarter turn times 64, and the vertex's own angle c. Green is 127 cos(b); red and blue are 127 cos(b - 64) times
   cos(c - 64) and cos(c). The product cos(a) * 1024 is made and not used, as in the original. A vertex whose weight
   is not above 0 gets red 0, green 127, blue 0 and the source Y. As in mode 1, the phase and weight pointers advance
   only after a weight above 0; the angle pointer advances on every vertex. */
void prop_waveVerticesMode2Weighted(Vtx *dst, u16 count, WaveParams *params, u8 *angle, s8 *phase, f32 *weight,
                                    Vtx *src) {
    u16 wavePhase = params->phase;
    u32 next = 0;

    for (u16 i = 0; i < count; i++) {
        u8 a = (u8)(phase[next] - (wavePhase >> 4));
        f32 w = weight[next];
        s32 height = 0;
        if (0.0f < w) {
            f32 cosine = waveCosine(a);
            s32 b;
            f32 green, side, cosineC, red, blue;
            height = cvtws(cosine * w);
            keepInt(cvtws(cosine * 1024.0f));
            next++;
            b = cvtws(waveCosine((u8)(a - 64)) * 64.0f);
            green = waveCosine((u8)b) * 127.0f;
            side = waveCosine((u8)(b - 64)) * 127.0f;
            cosineC = waveCosine(angle[i]);
            red = side * waveCosine((u8)(angle[i] - 64));
            blue = side * cosineC;
            dst[i].v.cn[0] = (u8)cvtws(red);
            dst[i].v.cn[1] = (u8)cvtws(green);
            dst[i].v.cn[2] = (u8)cvtws(blue);
        } else {
            dst[i].v.cn[0] = 0;
            dst[i].v.cn[1] = 0x7F;
            dst[i].v.cn[2] = 0;
        }
        dst[i].v.ob[1] = waveY(&src[i], height);
    }
    params->phase = (wavePhase + params->speed) & 0xFFF;
}
