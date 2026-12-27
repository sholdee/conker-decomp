/* PARTICLE_RANDOM_FLIPS() as the port defines it (conker/include/effects.h). At each use of the macro, IDO draws
 * the T flip first and the S flip second (ADR 0019). A stub math_random returns a known sequence, so the test
 * sees which bit each draw sets. */
#include <stdio.h>
#include "conker/particle.h"

static u32 draws[2];
static int next;

u32 math_random(void) {
    return draws[next++];
}

static int check(u32 first, u32 second, s32 wanted, const char *form) {
    s32 flags;

    draws[0] = first;
    draws[1] = second;
    next = 0;
    if (form[0] == 'o') {
        flags = 0x100;
        flags |= PARTICLE_RANDOM_FLIPS();
    } else {
        /* the form of steam.c: the macro inside a longer | chain */
        flags = 0x100 | 2 | PARTICLE_RANDOM_FLIPS() | 0x200;
    }
    if (next != 2 || flags != wanted) {
        fprintf(stderr, "%s, draws %u then %u: flags 0x%x after %d draws, expected 0x%x after 2\n", form,
                (unsigned)first, (unsigned)second, (unsigned)flags, next, (unsigned)wanted);
        return 1;
    }
    return 0;
}

int main(void) {
    int failed = 0;

    /* the first draw is the T flip (0x80), the second the S flip (0x40) */
    failed |= check(1, 0, 0x100 | PARTICLE_FLIP_T, "or-assign");
    failed |= check(0, 1, 0x100 | PARTICLE_FLIP_S, "or-assign");
    failed |= check(1, 1, 0x100 | PARTICLE_FLIP_S | PARTICLE_FLIP_T, "or-assign");
    failed |= check(2, 2, 0x100, "or-assign");
    failed |= check(1, 0, 0x100 | 2 | PARTICLE_FLIP_T | 0x200, "chain");
    failed |= check(0, 1, 0x100 | 2 | PARTICLE_FLIP_S | 0x200, "chain");
    if (!failed) {
        printf("PARTICLE_RANDOM_FLIPS draws the T flip first\n");
    }
    return failed;
}
