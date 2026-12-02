#include <ultra64.h>
#include <math.h>
#include "conker/camera.h"
#include "conker/effect.h"
#include "conker/game.h"
#include "conker/gfx.h"
#include "conker/prop.h"
#include "conker/save.h"
#include "version.h"


/* Behaviour scratch state (WorldObject.touch) of the swinging object. */
typedef struct {
    /* 0x7C */ s32 secondHalf; // phase has passed pi
    /* 0x80 */ f32 phase;      // radians, 0 .. 2pi
} SwingWork;

/* Behaviour scratch state (WorldObject.touch) of the clock's minute hand; its param word is the time. */
typedef struct {
    /* 0x7C */ s32 chimesLeft;
    /* 0x80 */ s32 lastChimeSecond;
    /* 0x84 */ s32 synced; // time has been set from gSavedScore
} ClockWork;

#define SWING_WORK(obj) ((SwingWork *)&(obj)->touch)
#define CLOCK_WORK(obj) ((ClockWork *)&(obj)->touch)

void prop_levelUpdateRainOnly(s32 unused) {
    effect_updateRain(0);
}

/*
 * Clock update, run on the minute hand; the hour hand is the next object. Advances the time, sets both hands,
 * and chimes the hour on the hour (12 for 12:00) or once at each other quarter hour.
 */
void prop_updateClock(WorldObject *minuteHand) {
    s32 oldMinute;
    s32 minute;
    s32 second;
    f32 hourAngle;

    // The time (moveData.word) counts frames: 50 a second in EU, 60 in US (presumably for PAL's 50 Hz).
#if VERSION == VERSION_EU
    oldMinute = minuteHand->moveData.word / 3000 % 60;
#else
    oldMinute = minuteHand->moveData.word / 3600 % 60;
#endif
    if (!CLOCK_WORK(minuteHand)->synced && gSavedScore != 0) {
        CLOCK_WORK(minuteHand)->synced = 1;
        minuteHand->moveData.word = gSavedScore * 180 % (12 * 60 * 60);
        // matching: a separate statement (one expression mismatches)
#if VERSION == VERSION_EU
        minuteHand->moveData.word *= 50;
        oldMinute = minuteHand->moveData.word / 3000 % 60;
#else
        minuteHand->moveData.word *= 60;
        oldMinute = minuteHand->moveData.word / 3600 % 60;
#endif
    }
    if (oldMinute < 0) {
        oldMinute += 60;
    }
    minuteHand->moveData.word += gFrameTicks;
#if VERSION == VERSION_EU
    if (minuteHand->moveData.word >= 12 * 60 * 60 * 50) {
        minuteHand->moveData.word -= 12 * 60 * 60 * 50;
    }
    second = minuteHand->moveData.word / 50;
#else
    if (minuteHand->moveData.word >= 12 * 60 * 60 * 60) {
        minuteHand->moveData.word -= 12 * 60 * 60 * 60;
    }
    second = minuteHand->moveData.word / 60;
#endif
    minute = second / 60;
    hourAngle = (second / 300) * 2.5f;
    if (hourAngle > 360.0f) {
#if VERSION == VERSION_EU
        minuteHand->moveData.word -= 12 * 60 * 60 * 50;
#else
        minuteHand->moveData.word -= 12 * 60 * 60 * 60;
#endif
    }
    minute = minute % 60;
    if (minute < 0) {
        minute += 60;
    }
    if (oldMinute != minute && oldMinute / 15 != minute / 15) {
        if ((minute / 15 & 3) == 0) {
            CLOCK_WORK(minuteHand)->chimesLeft = hourAngle / 30.0f;
            if (CLOCK_WORK(minuteHand)->chimesLeft == 0) {
                CLOCK_WORK(minuteHand)->chimesLeft = 12;
            }
        } else {
            CLOCK_WORK(minuteHand)->chimesLeft = 1;
        }
        CLOCK_WORK(minuteHand)->lastChimeSecond = -1;
    }
    if (CLOCK_WORK(minuteHand)->chimesLeft != 0 && CLOCK_WORK(minuteHand)->lastChimeSecond != second) {
        CLOCK_WORK(minuteHand)->lastChimeSecond = second;
        CLOCK_WORK(minuteHand)->chimesLeft--;
        gfx_playObjectSound(minuteHand, 0x4CC, 0x7FFF, 200, 1000, 12);
    }
    minuteHand[0].spinZ = 5.0f;
    minuteHand[1].spinZ = 5.0f;
    minuteHand[0].v = -(minute * 6.0f);
    minuteHand[1].v = -hourAngle;
}

/* Swings obj->t (x rotation) by +-10 with a 2 second period, playing sound 0x4CA / 0x4CB at each end of the swing. */
void prop_swingClockPendulum(WorldObject *obj) {
    f32 rot;

#if VERSION == VERSION_EU
    SWING_WORK(obj)->phase += (3.1415927f * gFrameTicks) / 50.0f; /* the same period at PAL's 50 Hz, presumably */
#else
    SWING_WORK(obj)->phase += (3.1415927f * gFrameTicks) / 60.0f;
#endif
    rot = cosf(SWING_WORK(obj)->phase) * 10.0f;
    obj->spinX = obj->t - rot;
    obj->t = rot;
    if (SWING_WORK(obj)->secondHalf == 0) {
        if (3.1415927f <= SWING_WORK(obj)->phase) {
            SWING_WORK(obj)->secondHalf = 1;
            gfx_playObjectSound(obj, 0x4CA, 12000, 200, 1000, 4);
        }
    } else {
        if (6.2831855f <= SWING_WORK(obj)->phase) {
            SWING_WORK(obj)->phase -= 6.2831855f;
            SWING_WORK(obj)->secondHalf = 0;
            gfx_playObjectSound(obj, 0x4CB, 12000, 200, 1000, 4);
        }
    }
}

#if VERSION == VERSION_DEBUG
/*
 * Debug only: the menu camera's wobble D_debug_800612C0 (save_updateMenuCamera starts and stops it). In the debug
 * build these two functions end this file: its .rodata is one block of 0x20 bytes, clock's three literals and then
 * func_debug_151074E8's two (IDO pads each file's .rodata to 16 bytes, so in a file of their own they would start
 * 0x10 bytes after clock's).
 */

/* This file's .data in the debug build. */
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
