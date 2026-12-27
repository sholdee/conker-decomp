/*
 * The sequencer calls of the oracle (src/replay/audiocalls.h). The link wraps the music calls of seqplayer.c, so the
 * game source does not change. A wrap sees only the calls from other files; the clock observer
 * (port/oracle/av-observer/clock.inc) skips the calls from seqplayer.c itself, so both sides count the same
 * calls. Each wrapper pins its call to the original's count of audio dispatches, then makes it.
 */
#include <ultra64.h>

#include "conker/audio.h"
#include "port/oracle.h"
#include "port/os.h"

/* Free play: the game asks a sequence player for a change (play, stop, pause) and reads the player's state later. The
   audio thread makes the change when it handles the request. On the N64 it runs at each retrace, in the middle of the
   main thread's work, so the game's next read of the state sees the change. In the port the main thread's work takes
   no virtual time, and that read could come first:
   - The tune update of the next frame read a new song as stopped, took it for ended and freed its track. The song
     played on, but the game no longer managed it: no ducking under dialogue, no fades, no stop at its end.
   - audio_playSequence stops the player's old song and then reads the state in a bounded loop until the song has
     stopped. The loop ended at its bound with the state "playing". The audio_playSeqIfStopped call that follows then
     started nothing, and the new song was lost. For example, the barn arena (level 16) after the fall from the barn
     had no music.
   So in free play the port keeps, for each player, the last request that changes the state (gPending): the state
   before it, the state that it makes, and the audio dispatch that handles it. Until the audio thread has changed the
   state, a read of the state (port_seqStateSeen, from the audio_getSeqState wrapper) gives the state that the request
   makes. The main thread does not wait for it: in real time a wait for the next dispatch takes up to a retrace. After
   HANDLED_DISPATCHES dispatches the audio thread has handled the request, and the read gives the player's own state.
   Two places wait, both bounded:
   - audio_playSequence stops the old song itself and waits until it has stopped (stopOldSong), as the N64's loop
     does, which holds the main thread there too.
   - audio_playSeqIfStopped reads the state itself. If a pending request changes what it does, it first waits until
     the audio thread has handled that request (settle). This happens only for a pause, or a stop of a paused song,
     followed by a resume before the next dispatch.
   This changes the free-play timing, so it comes with native movie version 3 (SONG_START_VERSION,
   port/oracle/native_movie.py): a movie of an older version replays without it. In strict replay the audio calls
   give the dispatch counts, and nothing here acts. */
enum { PLAYERS = 3, PAUSED = 3, SONG_START_VERSION = 3, HANDLED_DISPATCHES = 2, STOP_DISPATCHES = 30 };
s32 __real_audio_getSeqState(u8 player);
void __real_audio_stopSeq(u8 player);
static struct {
    s32 before, makes; /* before is -1 without a request */
    u32 dispatch;
} gPending[PLAYERS] = {{-1, 0, 0}, {-1, 0, 0}, {-1, 0, 0}};

static int freePlayActs(void) {
    return !port_replayActive() && port_movieVersion() >= SONG_START_VERSION;
}

s32 port_seqStateSeen(u8 player, s32 state) {
    if (player >= PLAYERS || gPending[player].before < 0) {
        return state;
    }
    if (freePlayActs() && state == gPending[player].before &&
        port_audioDispatchOrdinal() - gPending[player].dispatch < HANDLED_DISPATCHES) {
        return gPending[player].makes;
    }
    gPending[player].before = -1;
    return state;
}

/* The player's state, or -1 if nothing here acts. */
static s32 stateNow(u8 player) {
    return freePlayActs() && player < PLAYERS ? __real_audio_getSeqState(player) : -1;
}

/* After a request that makes the state makes if the game would read one of the states of mask (a bit each). */
static void requested(u8 player, s32 before, unsigned mask, s32 makes) {
    if (before >= 0 && (mask & 1u << port_seqStateSeen(player, before))) {
        gPending[player].before = before;
        gPending[player].makes = makes;
        gPending[player].dispatch = port_audioDispatchOrdinal();
    }
}

static int stoppedOrPaused(s32 state) {
    return state == AL_STOPPED || state == PAUSED;
}

static void settle(u8 player) {
    s32 state = stateNow(player), seen;
    unsigned i;
    if (state < 0 || (seen = port_seqStateSeen(player, state)) == AL_PLAYING ||
        stoppedOrPaused(seen) == stoppedOrPaused(state)) {
        return; /* the same call, or a second play that the audio thread ignores */
    }
    for (i = 0; i < HANDLED_DISPATCHES && port_seqStateSeen(player, state) != state; i++) {
        port_waitAudioDispatch();
        state = __real_audio_getSeqState(player);
    }
}

static void stopOldSong(u8 player) {
    s32 state = stateNow(player);
    unsigned i;
    if (state < 0 || port_seqStateSeen(player, state) == AL_STOPPED) {
        return;
    }
    __real_audio_stopSeq(player);
    /* At least one dispatch: it also handles a pending request. */
    for (i = 0; i < STOP_DISPATCHES && (i == 0 || __real_audio_getSeqState(player) != AL_STOPPED); i++) {
        port_waitAudioDispatch();
    }
    gPending[player].before = -1;
}

void __real_audio_playSeqIfStopped(u8 player);
void __wrap_audio_playSeqIfStopped(u8 player);
void __wrap_audio_playSeqIfStopped(u8 player) {
    s32 before;
    settle(player);
    before = stateNow(player);
    port_beforeSequencerCall(1, player);
    __real_audio_playSeqIfStopped(player);
    requested(player, before, 1u << AL_STOPPED | 1u << PAUSED, AL_PLAYING);
}

void __real_audio_setChannelNoteMesg(u8 player, s32 chan, u8 arg2);
void __wrap_audio_setChannelNoteMesg(u8 player, s32 chan, u8 arg2);
void __wrap_audio_setChannelNoteMesg(u8 player, s32 chan, u8 arg2) {
    port_beforeSequencerCall(2, player);
    __real_audio_setChannelNoteMesg(player, chan, arg2);
}

void __real_audio_muteChannel(u8 player, s32 chan);
void __wrap_audio_muteChannel(u8 player, s32 chan);
void __wrap_audio_muteChannel(u8 player, s32 chan) {
    port_beforeSequencerCall(3, player);
    __real_audio_muteChannel(player, chan);
}

void __real_audio_unmuteChannel(u8 player, s32 chan);
void __wrap_audio_unmuteChannel(u8 player, s32 chan);
void __wrap_audio_unmuteChannel(u8 player, s32 chan) {
    port_beforeSequencerCall(4, player);
    __real_audio_unmuteChannel(player, chan);
}

void __real_audio_fadeChannelVolume(u8 player, u8 chan, u8 volume, s32 time);
void __wrap_audio_fadeChannelVolume(u8 player, u8 chan, u8 volume, s32 time);
void __wrap_audio_fadeChannelVolume(u8 player, u8 chan, u8 volume, s32 time) {
    port_beforeSequencerCall(5, player);
    __real_audio_fadeChannelVolume(player, chan, volume, time);
}

void __real_func_100086FC(u8 player, u8 chan, u8 arg2);
void __wrap_func_100086FC(u8 player, u8 chan, u8 arg2);
void __wrap_func_100086FC(u8 player, u8 chan, u8 arg2) {
    port_beforeSequencerCall(6, player);
    __real_func_100086FC(player, chan, arg2);
}

void __real_audio_setChannelPan(u8 player, u8 chan, u8 pan);
void __wrap_audio_setChannelPan(u8 player, u8 chan, u8 pan);
void __wrap_audio_setChannelPan(u8 player, u8 chan, u8 pan) {
    port_beforeSequencerCall(7, player);
    __real_audio_setChannelPan(player, chan, pan);
}

void __real_audio_fadeChannelsVolume(u8 player, s32 mask, u8 volume, s32 time);
void __wrap_audio_fadeChannelsVolume(u8 player, s32 mask, u8 volume, s32 time);
void __wrap_audio_fadeChannelsVolume(u8 player, s32 mask, u8 volume, s32 time) {
    port_beforeSequencerCall(8, player);
    __real_audio_fadeChannelsVolume(player, mask, volume, time);
}

void __real_audio_setChannelFade(u8 player, u8 chan, u8 arg2);
void __wrap_audio_setChannelFade(u8 player, u8 chan, u8 arg2);
void __wrap_audio_setChannelFade(u8 player, u8 chan, u8 arg2) {
    port_beforeSequencerCall(9, player);
    __real_audio_setChannelFade(player, chan, arg2);
}

void __real_audio_setChannelsFade(u8 player, s32 mask, u8 arg2);
void __wrap_audio_setChannelsFade(u8 player, s32 mask, u8 arg2);
void __wrap_audio_setChannelsFade(u8 player, s32 mask, u8 arg2) {
    port_beforeSequencerCall(10, player);
    __real_audio_setChannelsFade(player, mask, arg2);
}

void __real_audio_setChannelsEnabled(u8 player, s32 mask, s32 enable);
void __wrap_audio_setChannelsEnabled(u8 player, s32 mask, s32 enable);
void __wrap_audio_setChannelsEnabled(u8 player, s32 mask, s32 enable) {
    port_beforeSequencerCall(11, player);
    __real_audio_setChannelsEnabled(player, mask, enable);
}

void __real_audio_setChannelMask(u8 player, s32 mask, s32 enable);
void __wrap_audio_setChannelMask(u8 player, s32 mask, s32 enable);
void __wrap_audio_setChannelMask(u8 player, s32 mask, s32 enable) {
    port_beforeSequencerCall(12, player);
    __real_audio_setChannelMask(player, mask, enable);
}

void __real_audio_setChannelsFxBus(u8 player, s32 mask, s32 arg2);
void __wrap_audio_setChannelsFxBus(u8 player, s32 mask, s32 arg2);
void __wrap_audio_setChannelsFxBus(u8 player, s32 mask, s32 arg2) {
    port_beforeSequencerCall(13, player);
    __real_audio_setChannelsFxBus(player, mask, arg2);
}

void __real_audio_setSeqFxParam(u8 player, u8 arg1, u8 arg2, u8 arg3, s32 arg4);
void __wrap_audio_setSeqFxParam(u8 player, u8 arg1, u8 arg2, u8 arg3, s32 arg4);
void __wrap_audio_setSeqFxParam(u8 player, u8 arg1, u8 arg2, u8 arg3, s32 arg4) {
    port_beforeSequencerCall(14, player);
    __real_audio_setSeqFxParam(player, arg1, arg2, arg3, arg4);
}

void __real_audio_setSeqFxMix(u8 player, f32 arg1, f32 arg2);
void __wrap_audio_setSeqFxMix(u8 player, f32 arg1, f32 arg2);
void __wrap_audio_setSeqFxMix(u8 player, f32 arg1, f32 arg2) {
    port_beforeSequencerCall(15, player);
    __real_audio_setSeqFxMix(player, arg1, arg2);
}

void __real_audio_findSeqLoopMarkers(u8 player, u8 count, s32 base);
void __wrap_audio_findSeqLoopMarkers(u8 player, u8 count, s32 base);
void __wrap_audio_findSeqLoopMarkers(u8 player, u8 count, s32 base) {
    port_beforeSequencerCall(16, player);
    __real_audio_findSeqLoopMarkers(player, count, base);
}

void __real_audio_jumpToSeqMarker(u8 player, u8 marker);
void __wrap_audio_jumpToSeqMarker(u8 player, u8 marker);
void __wrap_audio_jumpToSeqMarker(u8 player, u8 marker) {
    port_beforeSequencerCall(17, player);
    __real_audio_jumpToSeqMarker(player, marker);
}

s32 __real_audio_playSequence(u8 player, s32 sequence);
s32 __wrap_audio_playSequence(u8 player, s32 sequence);
s32 __wrap_audio_playSequence(u8 player, s32 sequence) {
    stopOldSong(player); /* free play only, where the pin below does nothing */
    port_beforeSequencerCall(18, player);
    return __real_audio_playSequence(player, sequence);
}

void __real_audio_setSeqVolume(u8 player, s32 vol);
void __wrap_audio_setSeqVolume(u8 player, s32 vol);
void __wrap_audio_setSeqVolume(u8 player, s32 vol) {
    port_beforeSequencerCall(19, player);
    __real_audio_setSeqVolume(player, vol);
}

void __wrap_audio_stopSeq(u8 player);
void __wrap_audio_stopSeq(u8 player) {
    s32 before = stateNow(player);
    port_beforeSequencerCall(20, player);
    __real_audio_stopSeq(player);
    requested(player, before, 1u << AL_PLAYING | 1u << PAUSED, AL_STOPPING);
}

void __real_audio_pauseSeq(u8 player);
void __wrap_audio_pauseSeq(u8 player);
void __wrap_audio_pauseSeq(u8 player) {
    s32 before = stateNow(player);
    port_beforeSequencerCall(21, player);
    __real_audio_pauseSeq(player);
    requested(player, before, 1u << AL_PLAYING, PAUSED);
}
