/* The port's C equivalents of conker/src/game/Math/Rand64/rand64.s (port/src/asm/rand64.c). */
#ifndef PORT_RAND64_H
#define PORT_RAND64_H

#include "PR/ultratypes.h"

extern u64 gRandomState;
extern const f32 gRandomFloatScale;
u32 math_random(void);
s32 math_randomU8(void);
f32 math_randomFloat(void);
void math_seedRandom(s32 seed);
s32 math_distance3D(s32 dx, s32 dy, s32 dz);

#endif
