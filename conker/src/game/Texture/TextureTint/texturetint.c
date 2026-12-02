#include <ultra64.h>

/* This file's .bss, defined before the headers declare it (see init/Sched/SchedInit/schedinit.c): per camera slot, the tint
 * channels texture_updateTint steps and waves (set up by level_initTintWaves from the tables below). */
u16 gTintWavePhases[4][3]; // wave phase (12 bits after >> 4)
u8 gTintWaveSteps[4][3];  // wave phase step
u8 gTintWaveAmps[4][3];  // wave amplitude
u8 gTintLevels[4][3];  // current level
u8 gTintDefaultTargets[3];     // default target level
u8 gTintTargetOverrides[4][3];  // override target level ([0] != 0: use it for this frame)

#include "assetids.h"
#include "conker/boot.h"
#include "conker/camera.h"
#include "conker/collision.h"
#include "conker/game.h"
#include "conker/heap.h"
#include "conker/level.h"
#include "conker/math.h"
#include "conker/rom.h"
#include "conker/texture.h"
#include "conker/view.h"
#include "version.h"

/* Tint presets, chosen per level by level_initTintWaves: an entry's three indices pick the phase step,
 * amplitude and target level rows. */
const u8 gTintPresets[7][3] = {
    { 0, 0, 0 }, { 0, 1, 1 }, { 0, 2, 2 }, { 0, 3, 3 }, { 0, 4, 4 }, { 0, 5, 5 }, { 0, 6, 6 },
};
const u8 gTintPresetSteps[1][3] = {
    { 11, 23, 34 },
};
const u8 gTintPresetAmps[7][3] = {
    { 20, 40, 20 }, { 20, 20, 40 }, { 0, 16, 40 }, { 20, 20, 20 }, { 10, 10, 10 }, { 0, 0, 0 }, { 20, 20, 10 },
};
const u8 gTintPresetTargets[7][3] = {
    { 80, 127, 235 }, { 80, 235, 127 }, { 0, 71, 70 }, { 59, 102, 12 }, { 70, 85, 45 }, { 128, 128, 128 }, { 90, 67, 31 },
};

/* Steps slot's tint channels toward their targets and applies a math_cosBinAngle wave to the prim/env colors. */
void texture_updateTint(s32 slot) {
    f32 wave;
    s32 step;
    s32 target;
    s32 diff;
    s32 override;
    s32 cur;
    s32 amount;
    s32 i;

    if (camera_global_Cameras[slot].SpecialFlags & 1) {
        override = gTintTargetOverrides[slot][0];
        step = gFrameTicks * 2;

        for (i = 0; i < 3; i++) {
            cur = gTintLevels[slot][i];
            if (override) {
                target = gTintTargetOverrides[slot][i];
            } else {
                target = gTintDefaultTargets[i];
            }

            diff = target - cur;
            if (diff != 0) {
                amount = (diff < 0) ? -diff : diff;
                if (amount < step) {
                    cur = target;
                } else if (diff < 0) {
                    cur -= step;
                } else {
                    cur += step;
                }
                gTintLevels[slot][i] = cur;
            }

            wave = gTintWaveAmps[slot][i] * math_cosBinAngle(gTintWavePhases[slot][i] >> 4);
            amount = (s32)wave + cur - 127;
            if (amount >= 0) {
                gTintPrimColors[slot][i] += amount;
            } else {
                gTintEnvColors[slot][i] -= amount;
            }

            if (gTintPrimColors[slot][i] >= 128) {
                gTintPrimColors[slot][i] = 127;
            }
            if (gTintEnvColors[slot][i] >= 128) {
                gTintEnvColors[slot][i] = 127;
            }

            gTintWavePhases[slot][i] += gTintWaveSteps[slot][i];
            gTintWavePhases[slot][i] &= 0xFFF;
        }

        gTintTargetOverrides[slot][0] = 0;
    }
}

/* Emits the prim and env colors for slot's current tint. */
Gfx *texture_setTintColors(Gfx *gfx, s32 primAlpha, s32 envAlpha, s32 slot) {
    gDPSetPrimColor(gfx++, 0xF2, 0, gTintPrimColors[slot][0], gTintPrimColors[slot][1], gTintPrimColors[slot][2], primAlpha);
    gDPSetEnvColor(gfx++, gTintEnvColors[slot][0], gTintEnvColors[slot][1], gTintEnvColors[slot][2], envAlpha);
    return gfx;
}
