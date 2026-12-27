/* The live socket's pad word (port/include/port/os.h, port_livePad): the reserved word PORT_LIVE_PAD_ABSENT makes channel 0
   not answer (CONT_NO_RESPONSE_ERROR, no input), and every real word answers with its input. */
#include <ultra64.h>
#include "port/os.h"
#include <stdio.h>

static int check(u32 word, u16 button, s8 x, s8 y, u8 error) {
    OSContPad pad = {0x1234, 5, -6, 0};
    port_livePad(&pad, word);
    if (pad.button != button || pad.stick_x != x || pad.stick_y != y || pad.errno != error) {
        fprintf(stderr, "word %08x: button %04x stick %d,%d errno %u\n", (unsigned)word, pad.button, pad.stick_x,
                pad.stick_y, pad.errno);
        return 1;
    }
    return 0;
}

int main(void) {
    int failed = 0;
    OSContPad before = {0, 0, 0, CONT_NO_RESPONSE_ERROR};
    failed |= check(PORT_LIVE_PAD_ABSENT, 0, 0, 0, CONT_NO_RESPONSE_ERROR);
    failed |= check(0, 0, 0, 0, 0);
    failed |= check(0x8000B050u, 0x8000, -80, 80, 0);
    /* The largest real word: every button that a standard controller has, both sticks at -1. */
    failed |= check(0xFF3FFFFFu, 0xFF3F, -1, -1, 0);
    /* A real word after an absent read answers again (the game's padread.c then sets the pad's bit). */
    port_livePad(&before, 0x10000000u);
    if (before.errno != 0 || before.button != 0x1000) {
        fprintf(stderr, "a real word after an absent one did not answer\n");
        failed = 1;
    }
    if (!failed) {
        printf("live pad words: the absent word gives CONT_NO_RESPONSE_ERROR and no input, real words answer\n");
    }
    return failed;
}
