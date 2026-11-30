#include <ultra64.h>
#include "conker/math.h"

#define PI 3.1415927410125732f


/* acos(x) in radians from the fixed-point table; x is clamped to [-1, 1]. */
f32 math_acosLookup(f32 x) {
    s16 fixed;

    if (x >= 1.0f) {
        fixed = 0x7FFF;
    } else if (x <= -1.0f) {
        fixed = -0x7FFF;
    } else {
        fixed = x * 32767.0f;
    }
    return math_acosFixed(fixed) * (PI / 65535);
}

/* asin(x) in radians from the fixed-point table; x is clamped to [-1, 1]. */
f32 math_asinLookup(f32 x) {
    s16 fixed;

    if (x >= 1.0f) {
        fixed = 0x7FFF;
    } else if (x <= -1.0f) {
        fixed = -0x7FFF;
    } else {
        fixed = x * 32767.0f;
    }
    return math_asinFixed(fixed) * (PI / 65535);
}
