#include <ultra64.h>

/* This file's .bss, defined before the subsystem headers: their externs would change the order. */
u8 gOutputSurround;
u8 gOutputMono;
u8 gOutputNarrowPan;
u8 gBusStereoReverbs[2]; /* per bus */
u8 gBusInvertFeeds[2]; /* per bus */
static u8 gBusReverbModes[2]; /* per bus: the mode last set */

#include "conker/audio.h"


/* Sets the output mode flags from `arg0`: 1 sets gOutputMono (n_alEnvmixerPull then centres every pan: mono),
 * 3 sets gOutputNarrowPan (it halves the pan range), 4 sets gOutputSurround (the surround code of the envelope
 * mixer); any other value clears all three (stereo). Then it sets both aux buses again for the new mode. */
void audio_setOutputMode(u8 arg0) {
    s32 i;

    gOutputSurround = 0;
    gOutputMono = 0;
    gOutputNarrowPan = 0;

    switch (arg0) {

        case 1:
            gOutputMono = 1;
            break;
        case 3:
            gOutputNarrowPan = 1;
            break;
        case 4:
            gOutputSurround = 1;
            break;
    }

    for(i = 0; i < 2; i++) {
        audio_setBusReverbMode(i, 0);
    }
}

/* Sets how aux bus `arg0` runs its reverb in mode `arg1` (0: the mode last set), from the output mode:
 * gBusStereoReverbs gives the bus a second delay line and gBusInvertFeeds inverts its feed (see libultra/audio/n_reverb.c). */
void audio_setBusReverbMode(s32 arg0, u32 arg1) {
    if (arg1 == 0) {
        arg1 = gBusReverbModes[arg0];
    }

    gBusStereoReverbs[arg0] = 0;
    gBusInvertFeeds[arg0] = 0;

    switch (arg1)
    {
        case 2:
            if (gOutputSurround != 0) {
                gBusInvertFeeds[arg0] = 1;
            }
            break;
        case 3:
            if (gOutputSurround != 0) {
                gBusStereoReverbs[arg0] = 1;
            }
            break;
        case 4:
            if (gOutputMono == 0) {
                gBusStereoReverbs[arg0] = 1;
            }
            break;
        case 5:
            if (gOutputMono == 0) {
                gBusStereoReverbs[arg0] = 1;
                gBusInvertFeeds[arg0] = 1;
            }
            break;
    }

    gBusReverbModes[arg0] = arg1;
}
