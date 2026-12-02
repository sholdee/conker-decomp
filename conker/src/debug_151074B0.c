#include <ultra64.h>
#include "version.h"
#include "structs.h"
#include "effects.h"
#include "conker/camera.h"
#include "conker/effect.h"
#include "conker/save.h"

#if VERSION == VERSION_DEBUG
/*
 * Only the debug build has this file: it lies between game/Prop/Clock/clock and init/Audio/SeqPlayer/seqplayer.
 * The menu camera's wobble D_debug_800612C0 (save_updateMenuCamera starts and stops it).
 */

/* This file's .data. */
CamWobble *D_debug_800612C0 = NULL;

/* Destroys the menu camera's wobble, if one runs. */
void func_debug_151074B0(void) {
    if (D_debug_800612C0 != NULL) {
        effect_destroyObject(D_debug_800612C0);
        D_debug_800612C0 = NULL;
    }
}

/* Starts the menu camera's wobble unless one runs: a slow (speed 0.4) roll wave of amplitude 50, for 500 frames
 * (no CAM_WOBBLE_TIMED flag: it runs until it is destroyed). */
void func_debug_151074E8(void) {
    if (D_debug_800612C0 == NULL) {
        CamWobbleDef def;

        def.flags = 0;
        def.updateFn = -1;
        def.scaleFn = -1;
        def.timer = 500;
        def.playerIndex = 0;
        def.amplitude[0] = 0.0f;
        def.amplitude[1] = 0.0f;
        def.amplitude[2] = 0.0f;
        def.amplitude[3] = 0.0f;
        def.amplitude[4] = 0.0f;
        def.amplitude[5] = 50.000004f;
        def.speed[0] = 0.0f;
        def.speed[1] = 0.0f;
        def.speed[2] = 0.0f;
        def.speed[3] = 0.0f;
        def.speed[4] = 0.0f;
        def.speed[5] = 0.4f;
        D_debug_800612C0 = camera_createWobble(&def, 0, 255, 1);
    }
}
#endif
