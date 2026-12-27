#include <ultra64.h>
#include "structs.h"
#include "version.h"

/*
 * This file's .bss. It is defined before the subsystem headers: IDO places a variable that an
 * extern declared earlier (conker/mp3.h) after the others.
 */
static MsgRing gMp3MessageRing;
static u8 gMp3MessageBuffer[64]; /* gMp3MessageRing's buffer */
s32 D_800427F0;           /* read and cleared by game/Face/ScriptedExpression/scriptedexpression.c */
u16 gMp3LastTrack;           /* the track last started */

#include "conker/game.h"
#include "conker/mp3.h"
#include "conker/rom.h"
#include "conker/sound.h"
#include "conker/text.h"

/*
 * Streamed-audio front end: a 64-byte message ring (gMp3MessageRing over gMp3MessageBuffer) that the stream
 * player logs into, and helpers that start, stop and query the stream (stream state as returned
 * by mp3_getPlayState: 0 = idle, 1 = running, 2 = paused, 5 = opening, 6 = paused while opening,
 * 7 = resuming).
 */

/*
 * Message callback registered with the stream player, called as (0, message, size).
 * Pushes the message onto the ring.
 */
void mp3_pushMessage(s32 unused, void *message, s32 size) {
    text_ringPush(&gMp3MessageRing, message, size);
}

/* Initialise the stream player from `heap` and hook its messages into the ring. */
void mp3_initStream(ALHeap *heap) {
    mp3_initVoice(heap);
    text_ringInit(&gMp3MessageRing, gMp3MessageBuffer, sizeof(gMp3MessageBuffer));
    mp3_setTagCallback(mp3_pushMessage);
}

/* When entering `levelId`, fade a running stream to silence and stop any other active one,
 * except when entering level 30 with gPrevLevel == 27. */
void mp3_stopForLevel(s32 levelId) {
    s32 state = mp3_getPlayState();

    if (levelId != 30 || gPrevLevel != 27) {
        if (state == 1) {
            mp3_setVolume(0, 11010);
            return;
        }
        if (state != 0) {
            mp3_stop();
        }
    }
}

/* Start streaming track `id` at `volume` and `pan` (64 = centre). */
void mp3_startTrack(s32 id, s32 volume, s32 pan) {
    s32 data;
    s32 size;

    size = 0;
    data = (s32)rom_findPath(&size, 2, 22, id);
    gMp3LastTrack = id;
    if (data != 0 && size != 0) {
        mp3_setVolume(volume, 0);
        mp3_setPan(pan, 1);
        if (id != 210) {
            mp3_setLowPass(10, 11000);
        } else {
            mp3_setLowPass(0, 0);
        }
        mp3_playStream(data, size);
    }
}

/* Pop the next logged message into `dst` (at most `dstSize` bytes). */
s32 mp3_popMessage(u8 *dst, s32 dstSize) {
    return text_ringPop(&gMp3MessageRing, dst, dstSize);
}

/*
 * Start track `id` as if played from `obj`'s position: full `volume` and centred when `obj` is
 * a camera, otherwise attenuated between `nearDistance` and `farDistance` and panned.
 */
s32 mp3_startTrackAt(u16 id, Actor *obj, s32 volume, s16 nearDistance, u16 farDistance) {
    s32 pan;
    s32 attenuatedVolume;
    s32 unused;

    if (obj->CameraPtr != 0) {
        mp3_startTrack(id, volume, 64);
    } else {
        sound_getPanVolumeAt(obj->xpos, obj->ypos, obj->zpos, volume, farDistance, nearDistance,
                      &pan, &attenuatedVolume, &unused);
        /* port: out of range, sound_getPanVolumeAt writes no pan and a volume of 0 (both callers pass 24000 or
           more, so 0 means exactly that case). The N64 then reads the stale word at 60($sp), a STALE read
           (question 69, site 4) */
#ifdef NATIVE_PORT
        if (attenuatedVolume == 0) {
            extern void port_staleBytes(unsigned site, unsigned char *bytes, unsigned size);
            unsigned char stale[4]; /* the N64 word at 60($sp) */

            port_staleBytes(4, stale, sizeof(stale));
            pan = (s32)((u32)stale[0] << 24 | (u32)stale[1] << 16 | (u32)stale[2] << 8 | stale[3]);
        }
#endif
        mp3_startTrack(id, attenuatedVolume, pan);
    }
    return 1;
}

#if VERSION == VERSION_DEBUG
void func_debug_15111680(s32 arg0) {
    func_debug_151F4CE4(arg0);
}
#endif

/* Returns 1 while the stream is running, paused or opening. */
s32 mp3_isPlaying(void) {
    s32 state = mp3_getPlayState();

#if VERSION >= VERSION_US
    if (state == 1 || state == 2 || state == 5) {
#else
    if (state == 1 || state == 2 || state == 4) {
#endif
        return 1;
    }
    return 0;
}
