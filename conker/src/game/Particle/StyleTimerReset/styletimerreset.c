#include <ultra64.h>

#include "conker/particle.h"


void particle_resetStyleEmitterTimers(void) {
    u8 tmp = -1;
    gStyleEmitterTimers[0] = tmp;
    if (0) {} // matching: removing it changes the code
    gStyleEmitterTimers[1] = tmp;
    gStyleEmitterTimers[2] = tmp;
    gStyleEmitterTimers[3] = tmp;
}
