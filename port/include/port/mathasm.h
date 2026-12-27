/* The port's C equivalents of the game's hand-written maths routines (port/src/platform/mathasm.c). */
#ifndef PORT_MATHASM_H
#define PORT_MATHASM_H

#include <ultra64.h>

typedef f32 MtxF[4][4];
void guMtxIdentF(float mf[4][4]);
void guMtxF2L(float mf[4][4], Mtx *m);
void math_mtxIdentity(Mtx *m);
void math_mtxTranslateF(MtxF mtx, f32 x, f32 y, f32 z);
void math_mtxScaleF(MtxF mtx, f32 x, f32 y, f32 z);
void math_mtxMulF(MtxF a, MtxF b, MtxF out);
void math_transformPoint(MtxF mtx, f32 x, f32 y, f32 z, f32 *outX, f32 *outY, f32 *outZ);
void math_transformPointW(MtxF mtx, f32 x, f32 y, f32 z, f32 *outX, f32 *outY, f32 *outZ, f32 *outW);
f32 math_dot3(f32 *a, f32 *b);
f32 math_length3(f32 *v);
void math_cross3(f32 *a, f32 *b, f32 *out);
s32 math_distance2D(s32 x1, s32 y1, s32 x2, s32 y2);
f32 math_sin(f32 x);
f32 math_cos(f32 x);
void math_mtxRotateRPY(Mtx *m, f32 rx, f32 ry, f32 rz);
void math_mtxTranslate(Mtx *m, f32 x, f32 y, f32 z);
void math_mtxFToLInPlace(void *mtx, s32 count);
void math_mtxRotateRPYF(MtxF mtx, f32 rx, f32 ry, f32 rz);
void math_mtxRotScaleF(MtxF mtx, f32 rx, f32 ry, f32 rz, f32 sx, f32 sy, f32 sz);
s32 math_triCubeOverlap(f32 hx, f32 hy, f32 hz, const f32 *v);

#endif
