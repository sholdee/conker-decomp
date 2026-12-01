#ifndef CONKER_MUSIC_H
#define CONKER_MUSIC_H

#include <ultra64.h>
#include "structs.h"
#include "version.h"

/*
 * Subsystem "music": prototypes of the non-static functions and declarations of the globals
 * that these files define, grouped by file in address order:
 *   init/Audio/Tune/tune.c
 *   game/Audio/LevelMusic/levelmusic.c
 *   game/Audio/LevelViewState/levelviewstate.c
 */

/* A volume that steps from current toward intended by rate per frame (music_stepVolume). */
struct VolumeRamp {
    u16 current;
    u16 intended;
    u16 rate;
};

/* One playing music sequence, from the pool tuneArray (init/Audio/Tune/tune.c).
 * original: struct tune (rom_debug_struct.c); all field names but eventTypes, eventMasks, channelVolumes
 * and VolumeRamp.rate are Rare's. */
struct MusicTrack {
    /* 0x00 */ s32 player;            /* index into gChannelTunes, -1 while not on a channel */
    /* 0x04 */ s32 seq_number;        /* sequence id; -1 marks a free pool entry (original: "seq number") */
    /* 0x08 */ s32 *eventTypes;       /* how each of the 16 event bits behaves (music_readMarkers) */
    /* 0x0C */ u16 *eventMasks;       /* event bits raised by a marker on each marker channel */
    /* 0x10 */ struct MusicTrack *syncTune;  /* track whose markers the sync masks refer to */
    /* 0x14 */ u8 syncTogether;
    /* 0x15 */ u8 internallyPaused;   /* 0 playing, 1 paused while silent, 2 paused on request */
    /* 0x18 */ s32 startSync;         /* marker bits to wait for before replacing the old track */
    /* 0x1C */ s32 volumeSlideSync;   /* marker bits to wait for before stepping the ramps */
    /* 0x20 */ s32 jumpSync;          /* marker bits to wait for before the pending jump */
    /* 0x24 */ s32 jumpPoint;         /* marker + 1 to jump to, 0 for none */
    /* 0x28 */ s32 jumpVolume;
    /* 0x2C */ s32 fullVolume;
    /* 0x30 */ s32 currentVolume;     /* volume last sent to the channel */
    /* 0x34 */ s32 tuneStatus;        /* private state word of the sequence's update callback */
    /* 0x38 */ s32 tuneOffChannels;   /* muted MIDI channels */
    /* 0x3C */ u8 channelVolumes[16];
    /* 0x4C */ struct VolumeRamp vol0;       /* fade */
    /* 0x52 */ struct VolumeRamp vol1;       /* crossfade */
    /* 0x58 */ struct VolumeRamp vol2;       /* duck */
    /* 0x60 */ struct MusicTrack *waitingTune; /* queued to take over this track's channel */
}; /* size 0x64 */
typedef struct MusicTrack MusicTrack;

/* init/Audio/Tune/tune.c */
extern MusicTrack tuneArray[12];
MusicTrack *music_findTune(s32 id);
MusicTrack *music_findTuneOrQueued(s32 id);
void music_clearSyncRefs(MusicTrack *track);
MusicTrack *music_allocTune(s32 id);
void music_queueTune(MusicTrack *track, MusicTrack *current);
s32 music_getPlayingIds(s32 *ids);
s32 music_updateSeq1(s32 state, u8 channel, s32 arg2, s32 arg3);
s32 music_updateSeq16(s32 state, s32 channel, s32 arg2, s32 arg3);
s32 music_updateSeq19(s32 state, u8 channel, f32 x, f32 y, f32 z);
s32 music_updateSeq77(u32 state, u8 channel, f32 x, f32 y, f32 z);
s32 music_updateSeq147(u32 state, u8 channel, f32 x, f32 y, f32 z);
s32 music_updateSeq20(s32 state, s32 channel, s32 arg2, s32 arg3);
s32 music_updateSeq25(s32 state, u8 channel, s32 arg2, s32 arg3);
s32 music_updateSeq33(s32 state, u8 channel, f32 x, f32 y, f32 z);
u32 music_updateSeq34(u32 state, u8 channel, f32 x, f32 y, f32 z);
s32 music_updateSeq35(s32 state, u8 channel, f32 x, f32 y, f32 z);
s32 music_updateSeq36(s32 state, u8 channel, f32 x, f32 y, f32 z);
s32 music_updateSeq62(s32 state, s32 channel, f32 x, f32 y, f32 z);
s32 music_updateSeq76(s32 state, s32 channel, s32 arg2, s32 arg3);
s32 music_updateSeq84(s32 state, s32 channel, s32 arg2, s32 arg3);
s32 music_updateSeq88(s32 state, u8 channel, f32 x, f32 y, f32 z);
void music_fadeFirstTwoChannels(s32 volume);
void music_setDuck(s32 target, s32 rate, s32 channelMask);
void music_updateChannelVolume(s32 channel);
s32 music_stepVolume(s32 current, s32 target, s32 rate);
s32 music_isSyncReached(u8 waitMask, MusicTrack *syncTo);
void music_readMarkers(s32 channel);
void music_updateChannel(s32 index, f32 x, f32 y, f32 z);
void music_update(f32 x, f32 y, f32 z);
void music_playTune(s32 newId, s32 oldId, s32 transition);
void music_stopTune(s32 id, s32 transition);
void music_freeStoppedTunes(void);
void music_setFade(s32 id, s32 volume, s32 frames);
void music_pauseTune(s32 id, s32 pause);
s32 music_isTuneActive(s32 id);
s32 func_1000E134(s32 id);
void func_1000E17C(void);
void music_pauseAll(s32 pause);
void music_setVolume(s32 id, s32 volume);
s32 music_fadeChannelVolume(s32 id, s32 percent, s32 channelMask, s32 frames);
s32 music_setChannelVolume(s32 id, s32 percent, s32 channelMask);
s32 music_jumpToMarker(s32 id, s32 marker, s32 waitMask, s32 syncId);
s32 func_1000E704(s32 id, s32 arg1, s32 arg2);
void func_1000E75C(s32 arg0);
/* (s32 *mode, s32 *value); declared without a prototype: game/Effects/Light/light.c passes 4 arguments */
s32 music_getEventState();
void music_postEvent(u32 event, s32 value);
void music_clearEvent(s32 event);
u8 music_getMarkers(s32 id);
void music_reset(void);
u16 func_1000EA94(s32 arg0);
extern s32 gMusicEventLevels[3][16];  /* per-channel music event level */
extern u8 gLastMarkerChannel;          /* channel of the last marker event */
extern OSMesgQueue gMarkerQueues[3];
extern OSMesg gMarkerQueueBufs[3][8]; /* message buffers of the gMarkerQueues queues */
extern u8 gMusicPaused;
extern s32 gMusicEventFlags;
extern s32 D_80041F08;
extern s32 D_80041F0C;

/* game/Audio/LevelMusic/levelmusic.c */
void music_init(void);
void func_15000090(void);
void music_startLevelMusic(void);

/* game/Audio/LevelViewState/levelviewstate.c */
/* (void); declared without a prototype: callers pass the level */
void music_initLevelViewState();

#if VERSION == VERSION_DEBUG
/* game/Audio/Mp3Player/mp3player.c (debug only): frees the MP3 decoder's tables in its state 3 (music_update
 * calls it outside LEVEL_W1_POO_BOSS) */
void func_debug_151F5C9C(void);
#endif

#endif
