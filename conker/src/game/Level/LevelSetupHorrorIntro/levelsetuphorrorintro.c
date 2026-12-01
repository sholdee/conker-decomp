#include <ultra64.h>

#include "conker/camera.h"
#include "conker/effect.h"
#include "conker/level.h"
#include "conker/particle.h"
#include "conker/sound.h"
#include "version.h"


void level_setupHorrorIntro(void) {
    gZoneFlag = 0;
    particle_startCameraSpiralEmitter(camera_global_Cameras, 0, 0, 0xFF, 1);
    sound_addDynamicSound(108, -3580,  -546, -6129, 18000, 1111, 1100, sound_chirpCallback, 0, 0, 8, 0);
    sound_addDynamicSound(108, -2929, -1121, -2158, 18000, 1590, 1580, sound_chirpCallback, 0, 0, 8, 0);
    sound_addDynamicSound(108,   497, -1071, -2105, 18000, 2040, 2030, sound_chirpCallback, 0, 0, 8, 0);
#if VERSION >= VERSION_US
    sound_addDynamicSound(1567,   26,     0,     0, 12000, 2500, 1800, sound_stopWhenSilentCallback, 0, 0, 72, 0);
    sound_addDynamicSound(1567,   27,     0,     0,  8000, 2000, 1000, sound_stopWhenSilentCallback, 0, 0, 72, 0);
#else
    sound_addDynamicSound(1567,   26,     0,     0, 12000, 3000, 2000, sound_stopWhenSilentCallback, 0, 0, 64, 0);
    sound_addDynamicSound(1567,   27,     0,     0,  8000, 2000, 1000, sound_stopWhenSilentCallback, 0, 0, 64, 0);
#endif
}
