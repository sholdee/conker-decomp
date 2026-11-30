#include <ultra64.h>

/* This file's .bss, defined before the subsystem headers: their externs would change the order. */
u8 gOutputSurround;
u8 gOutputMono;
u8 gOutputNarrowPan;
u8 gBusStereoReverbs[2]; /* per bus */
u8 gBusInvertFeeds[2]; /* per bus */
static u8 gBusReverbModes[2]; /* per bus: the mode last set */

#include "conker/audio.h"


/* Sets the output mode flags from `mode`: 1 sets gOutputMono (n_alEnvmixerPull then centres every pan: mono),
 * 3 sets gOutputNarrowPan (it halves the pan range), 4 sets gOutputSurround (the surround code of the envelope
 * mixer); any other value clears all three (stereo). Then it sets both aux buses again for the new mode. */
void audio_setOutputMode(u8 mode) {
    s32 i;

    gOutputSurround = 0;
    gOutputMono = 0;
    gOutputNarrowPan = 0;

    switch (mode) {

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

/* Sets how aux bus `bus` runs its reverb in mode `mode` (0: the mode last set), from the output mode:
 * gBusStereoReverbs gives the bus a second delay line and gBusInvertFeeds inverts its feed (see libultra/audio/n_reverb.c). */
void audio_setBusReverbMode(s32 bus, u32 mode) {
    if (mode == 0) {
        mode = gBusReverbModes[bus];
    }

    gBusStereoReverbs[bus] = 0;
    gBusInvertFeeds[bus] = 0;

    switch (mode)
    {
        case 2:
            if (gOutputSurround != 0) {
                gBusInvertFeeds[bus] = 1;
            }
            break;
        case 3:
            if (gOutputSurround != 0) {
                gBusStereoReverbs[bus] = 1;
            }
            break;
        case 4:
            if (gOutputMono == 0) {
                gBusStereoReverbs[bus] = 1;
            }
            break;
        case 5:
            if (gOutputMono == 0) {
                gBusStereoReverbs[bus] = 1;
                gBusInvertFeeds[bus] = 1;
            }
            break;
    }

    gBusReverbModes[bus] = mode;
}
