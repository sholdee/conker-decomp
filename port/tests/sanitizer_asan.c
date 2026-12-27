/* A heap overflow on purpose: the test passes only if AddressSanitizer reports it. */
#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv) {
    volatile char *buffer = malloc(8);
    (void)argv;
    buffer[8 + (argc - 1)] = 1; /* one past the end */
    printf("not caught\n");
    free((void *)buffer);
    return 0;
}
