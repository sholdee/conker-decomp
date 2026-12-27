/* The three tint handlers get a glow (DefParticleHead) and set its colour and one flag through a view. With the 32-bit
   offsets, the view writes the particle's other fields at 64 bits, and the glow keeps its colour. The 32-bit builds
   pass either way. */
#include <stdio.h>
#include <string.h>
#include "conker/effect.h"
#include "effects.h"
#include "conker/event.h"

#define RED 1
#define GREEN 2

static int run(const char *name, void (*handler)(TintedObject *, u8 *, u8), const u8 *colours) {
    int failed = 0;

    for (u8 state = 0; state < 4; state++) {
        DefParticleHead glow, wanted;

        memset(&glow, 0, sizeof(glow));
        glow.def.rgba[0] = 1, glow.def.rgba[1] = 2, glow.def.rgba[2] = 3, glow.def.rgba[3] = 4;
        glow.def.flags = colours[state] ? 0x10 : 0x12;
        memcpy(&wanted, &glow, sizeof(wanted));
        wanted.def.flags = 0x10;
        if (colours[state]) {
            wanted.def.flags = 0x12;
            wanted.def.rgba[0] = colours[state] == RED ? 0xFF : 0;
            wanted.def.rgba[1] = colours[state] == GREEN ? 0xFF : 0;
            wanted.def.rgba[2] = 0;
        }
        handler((TintedObject *)&glow, &state, MSG_SET_TINT);
        if (memcmp(&glow, &wanted, sizeof(glow)) != 0) {
            fprintf(stderr, "%s, state %d: colour %d %d %d flags 0x%X, expected %d %d %d flags 0x%X\n", name, state,
                    glow.def.rgba[0], glow.def.rgba[1], glow.def.rgba[2], (unsigned)glow.def.flags, wanted.def.rgba[0],
                    wanted.def.rgba[1], wanted.def.rgba[2], (unsigned)wanted.def.flags);
            failed = 1;
        }
    }
    return failed;
}

int main(void) {
    static const u8 redFrom1[4] = { 0, RED, RED, GREEN }, redFrom2[4] = { 0, 0, RED, GREEN }, greenOnly[4] = { 0, 0, 0, GREEN };
    int failed = run("red from 1", effect_handleTintMessageRedFrom1, redFrom1);

    failed |= run("red from 2", effect_handleTintMessageRedFrom2, redFrom2);
    failed |= run("green only", effect_handleTintMessageGreenOnly, greenOnly);
    return failed;
}
