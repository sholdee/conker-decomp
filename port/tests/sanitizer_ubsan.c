/* A shift past the width of int on purpose: the test passes only if UndefinedBehaviorSanitizer reports it.
   (Signed overflow is defined in this build: -fwrapv.) */
#include <stdio.h>

int main(int argc, char **argv) {
    volatile int shift = 31 + argc; /* argc is 1: a shift by 32 */
    int value = 1 << shift;
    (void)argv;
    printf("not caught: %d\n", value);
    return 0;
}
