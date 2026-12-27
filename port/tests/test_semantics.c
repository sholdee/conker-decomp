/*
 * The maths of the build agrees with the N64 (port/docs/adr/0010-host-c-dialect.md):
 * - floats round to single precision after each operation (SSE, not x87),
 * - no fused multiply-add,
 * - signed overflow wraps (-fwrapv),
 * - sqrtf is correctly rounded, as the MIPS sqrt.s instruction is.
 */
#include <limits.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

_Static_assert(__FLT_EVAL_METHOD__ == 0, "float maths in its own precision (-msse2 -mfpmath=sse)");

static int failures;

static void expect(int ok, const char *what) {
    if (!ok) {
        printf("FAIL: %s\n", what);
        failures++;
    }
}

static float from_bits(uint32_t bits) {
    float f;
    memcpy(&f, &bits, sizeof(f));
    return f;
}

int main(void) {
    volatile float big = 16777216.0f, one = 1.0f;
    volatile float a = 1.0f + 0x1p-23f, b = 1.0f - 0x1p-23f, c = -1.0f;
    volatile int max = INT_MAX;
    uint32_t state = 12345u;
    int i, wrong = 0;

    /* x87 keeps 2^24 + 1 in extended precision and gives 1; the N64 gives 0. */
    expect((big + one) - big == 0.0f, "(2^24 + 1) - 2^24 is 0");
    /* a * b + c is 2^-46 when fused; rounded after the multiply, it is 0. */
    expect(a * b + c == 0.0f, "a * b + c rounds after the multiply");
    expect(max + 1 == INT_MIN, "INT_MAX + 1 wraps to INT_MIN");

    /* sqrtf against a correctly rounded reference: the double square root of a float, rounded to float, is
       the correctly rounded float square root (53 >= 2 * 24 + 2 bits). */
    for (i = 0; i < 200000; i++) {
        float x;
        state = state * 1664525u + 1013904223u;
        x = from_bits(state & 0x7F7FFFFFu); /* positive and finite */
        if (sqrtf(x) != (float)sqrt((double)x)) {
            wrong++;
        }
    }
    expect(wrong == 0, "sqrtf is correctly rounded on 200000 samples");
    expect(sqrtf(0.0f) == 0.0f && sqrtf(4.0f) == 2.0f && isnan(sqrtf(-1.0f)), "sqrtf edge cases");

    if (failures == 0) {
        printf("semantics OK\n");
    }
    return failures != 0;
}
