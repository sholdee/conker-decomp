/*
 * IDO's conversion of a float or a double to an unsigned integer.
 *
 * C leaves the conversion of a value outside the destination's range undefined, and the two compilers give
 * different results. IDO converts to an unsigned type with its own sequence. Example: us.elf 0x15082514 to
 * 0x1508259C (collision_applyRayHit, a u16 argument) for a float, and particle_updateSpiralFadeSound for a
 * double (cvt.w.d, the same steps):
 *
 *     ctc1 1,fcsr             round toward zero, all trap enables clear
 *     cvt.w.s x               invalid (flag bits V, Z, O, U: andi 0x78)?  -> step 3
 *     mfc1; bltz -> -1        a valid negative result gives all ones
 *  3: cvt.w.s (x - 2^31)      invalid again -> all ones; else the result | 0x80000000
 *
 * A destination of 8 or 16 bits then keeps the low bits (andi or a byte or halfword store). So a value of -1 or
 * less gives all ones, and a value between -1 and 0 gives 0. Clang and GCC on x86 truncate through a signed 32-bit
 * conversion instead, so x86 differs for every value of -2 or less, and for values out of the 32-bit range, the
 * infinities and NaN.
 *
 * Out of range, the result is the sequence as written. The VR4300 manual (table 8-2) gives the unmaskable
 * unimplemented-operation exception for an out-of-range cvt.w, so the console may trap there instead. The same
 * holds for a denormal or a quiet NaN input, because the sequence's ctc1 1 clears FS (port/tools/equiv/fpu.py).
 * The helper gives 0 for a denormal. None of this is measured. The seven recordings reach
 * no such value.
 */
#include "port/idoconv.h"

unsigned int port_idoF2U(float x) {
    /* cvt.w.s is valid for -2^31 <= x < 2^31: no float lies between -2^31 - 1 and -2^31 */
    if (x >= -2147483648.0f && x < 2147483648.0f) {
        int t = (int)x;
        return t < 0 ? 0xFFFFFFFFu : (unsigned int)t;
    }
    x -= 2147483648.0f;
    if (x >= -2147483648.0f && x < 2147483648.0f) {
        return (unsigned int)(int)x | 0x80000000u;
    }
    return 0xFFFFFFFFu;
}

unsigned int port_idoD2U(double x) {
    /* cvt.w.d is valid for -2^31 - 1 < x < 2^31 (it rounds toward zero) */
    if (x > -2147483649.0 && x < 2147483648.0) {
        int t = (int)x;
        return t < 0 ? 0xFFFFFFFFu : (unsigned int)t;
    }
    x -= 2147483648.0;
    if (x > -2147483649.0 && x < 2147483648.0) {
        return (unsigned int)(int)x | 0x80000000u;
    }
    return 0xFFFFFFFFu;
}
