/*
 * The free-play sequencer wrappers of version 3 (port/src/replay/oracleseq.c): the song start over a running song
 * (stopOldSong), the state that a read sees after a request (port_seqStateSeen), and the settle of a resume.
 *
 * The test builds oracleseq.c itself. A model player changes its state only in an audio dispatch
 * (port_waitAudioDispatch), as the sequence player of n_csplayer.c does: each request (play, stop, pause) posts an
 * event, and the next dispatch handles the events in their order, each checked against the state at that time. A
 * stopping player stops STOPS_IN dispatches later. The model's audio_playSequence posts its
 * stop and keeps the state that it finds, as the game's loop does when it ends at its bound. "read" is the state
 * that the tune update of the next frame sees, before any dispatch; "waits" counts the dispatches that the main
 * thread waited for until then. Then three dispatches run, as later frames would. "after1" and "after2" are the
 * states seen after exactly one and two of them, and "later" is the state seen after the third; it must be the
 * player's own state. A request that the player handles shows its real state after one dispatch; a request that it
 * ignores shows the reported state after one dispatch and the player's own state after two (HANDLED_DISPATCHES).
 * - start: a song start (audio_playSequence, then audio_playSeqIfStopped) over a running, a paused or a stopped
 *   player. With version 3 or more the old song stops, the new one starts, and the read sees it playing. With version
 *   2, without a version and in strict replay nothing acts, and the new song is lost, as before the repair.
 * - endless: a player that never stops. The wait ends at its bound, and the game goes on.
 * - lost: a play request that the player ignores (no sequence). The read sees "playing" until the bound, then
 *   "stopped".
 * - stop, pause, play: the read sees the request's state, and nothing waits. Without a request (stop of a stopped
 *   player) the read sees the player's state.
 * - resume: a pause and audio_playSeqIfStopped before the next dispatch. With version 3 the resume waits for the
 *   pause and plays on. Version 2 keeps the old behavior: the resume sees "playing", starts nothing, and the song
 *   stays paused. stop, resume: the stop of a paused song, then a resume: it waits, sees "stopping" and starts
 *   nothing. play twice: the second play sees "playing" and does not wait.
 * - play, stop; pause, stop; play, pause: two requests before a dispatch. The read sees the state of the second.
 * - short song: a play, and the song ends in the dispatch that starts it. After that dispatch the read sees the
 *   player's own state ("stopping"), not the reported one.
 * - start over a play: a play, then a song start on the same player before a dispatch. stopOldSong waits at least one
 *   dispatch, so that the pending play is handled first, and then until the song stops. If the play was ignored, the
 *   one dispatch is enough, and the new song's play is the pending request.
 * Prints "test_sequence_start: pass".
 */
#include "../src/replay/oracleseq.c"

#include <stdio.h>

enum { PLAYER = 1, STOPS_IN = 2, PLAY_EVT = 0, PAUSE_EVT, STOPPING_EVT };

static int gReplay, gVersion, gState, gStopsIn, gStopping, gWaits, gPins, gStarted, gPlayable, gEndAt;
static int gQueue[16], gQueued;
static u32 gDispatches;

int port_replayActive(void) {
    return gReplay;
}
unsigned port_movieVersion(void) {
    return (unsigned)gVersion;
}
void port_beforeSequencerCall(unsigned number, unsigned player) {
    (void)number, (void)player;
    gPins++;
}
static void post(u8 player, int event) {
    if (player == PLAYER) {
        gQueue[gQueued++] = event;
    }
}
u32 port_audioDispatchOrdinal(void) {
    return gDispatches + 1;
}
/* The voice handler of n_csplayer.c: the events in their order, each checked against the state when it is handled. */
static void dispatch(void) {
    int i;
    gDispatches++;
    if (gState == AL_STOPPING && gStopping > 0 && --gStopping == 0) {
        gState = AL_STOPPED;
    }
    for (i = 0; i < gQueued; i++) {
        if (gQueue[i] == PLAY_EVT && gState != AL_PLAYING && gPlayable) {
            gState = AL_PLAYING;
        } else if (gQueue[i] == PAUSE_EVT && gState == AL_PLAYING) {
            gState = PAUSED;
        } else if (gQueue[i] == STOPPING_EVT && (gState == AL_PLAYING || gState == PAUSED)) {
            gState = AL_STOPPING;
            gStopping = gStopsIn;
        }
    }
    gQueued = 0;
    if (gDispatches == (u32)gEndAt && gState == AL_PLAYING) { /* the end of a short song */
        gState = AL_STOPPING;
        gStopping = gStopsIn;
    }
}
void port_waitAudioDispatch(void) {
    gWaits++;
    dispatch();
}
s32 __real_audio_getSeqState(u8 player) {
    return player == PLAYER ? gState : AL_STOPPED;
}
void __real_audio_stopSeq(u8 player) {
    post(player, STOPPING_EVT);
}
void __real_audio_pauseSeq(u8 player) {
    post(player, PAUSE_EVT);
}
s32 __real_audio_playSequence(u8 player, s32 sequence) {
    post(player, STOPPING_EVT);
    return player == PLAYER && sequence == 16 ? 0 : -1;
}
void __real_audio_playSeqIfStopped(u8 player) {
    if (player == PLAYER && (gState == AL_STOPPED || gState == PAUSED)) {
        post(player, PLAY_EVT);
        gStarted++;
    }
}

/* The other calls that oracleseq.c wraps. The test makes none of them. */
void __real_audio_setChannelNoteMesg(u8 a, s32 b, u8 c) { (void)a, (void)b, (void)c; }
void __real_audio_muteChannel(u8 a, s32 b) { (void)a, (void)b; }
void __real_audio_unmuteChannel(u8 a, s32 b) { (void)a, (void)b; }
void __real_audio_fadeChannelVolume(u8 a, u8 b, u8 c, s32 d) { (void)a, (void)b, (void)c, (void)d; }
void __real_func_100086FC(u8 a, u8 b, u8 c) { (void)a, (void)b, (void)c; }
void __real_audio_setChannelPan(u8 a, u8 b, u8 c) { (void)a, (void)b, (void)c; }
void __real_audio_fadeChannelsVolume(u8 a, s32 b, u8 c, s32 d) { (void)a, (void)b, (void)c, (void)d; }
void __real_audio_setChannelFade(u8 a, u8 b, u8 c) { (void)a, (void)b, (void)c; }
void __real_audio_setChannelsFade(u8 a, s32 b, u8 c) { (void)a, (void)b, (void)c; }
void __real_audio_setChannelsEnabled(u8 a, s32 b, s32 c) { (void)a, (void)b, (void)c; }
void __real_audio_setChannelMask(u8 a, s32 b, s32 c) { (void)a, (void)b, (void)c; }
void __real_audio_setChannelsFxBus(u8 a, s32 b, s32 c) { (void)a, (void)b, (void)c; }
void __real_audio_setSeqFxParam(u8 a, u8 b, u8 c, u8 d, s32 e) { (void)a, (void)b, (void)c, (void)d, (void)e; }
void __real_audio_setSeqFxMix(u8 a, f32 b, f32 c) { (void)a, (void)b, (void)c; }
void __real_audio_findSeqLoopMarkers(u8 a, u8 b, s32 c) { (void)a, (void)b, (void)c; }
void __real_audio_jumpToSeqMarker(u8 a, u8 b) { (void)a, (void)b; }
void __real_audio_setSeqVolume(u8 a, s32 b) { (void)a, (void)b; }

enum { START, STOP, PAUSE, PLAY, RESUME, STOP_RESUME, PLAY_TWICE, PLAY_STOP, PAUSE_STOP, PLAY_PAUSE, PLAY_SHORT,
       PLAY_START };

int main(void) {
    static const struct {
        const char *name;
        int action, replay, version, state, stopsIn, playable, pins, waits, started, read, after1, after2, later;
    } cases[] = {
        {"start, running", START, 0, 3, AL_PLAYING, STOPS_IN, 1, 2, 3, 1, AL_PLAYING, AL_PLAYING, AL_PLAYING,
         AL_PLAYING},
        {"start, running, version 4", START, 0, 4, AL_PLAYING, STOPS_IN, 1, 2, 3, 1, AL_PLAYING, AL_PLAYING,
         AL_PLAYING, AL_PLAYING},
        {"start, paused", START, 0, 3, PAUSED, STOPS_IN, 1, 2, 3, 1, AL_PLAYING, AL_PLAYING, AL_PLAYING, AL_PLAYING},
        {"start, stopped", START, 0, 3, AL_STOPPED, STOPS_IN, 1, 2, 0, 1, AL_PLAYING, AL_PLAYING, AL_PLAYING,
         AL_PLAYING},
        {"start, endless", START, 0, 3, AL_PLAYING, 0, 1, 2, STOP_DISPATCHES, 0, AL_STOPPING, AL_STOPPING,
         AL_STOPPING, AL_STOPPING},
        {"start, lost", START, 0, 3, AL_STOPPED, STOPS_IN, 0, 2, 0, 1, AL_PLAYING, AL_PLAYING, AL_STOPPED, AL_STOPPED},
        {"start, replay", START, 1, 3, AL_PLAYING, STOPS_IN, 1, 2, 0, 0, AL_PLAYING, AL_STOPPING, AL_STOPPING,
         AL_STOPPED},
        {"start, version 2", START, 0, 2, AL_PLAYING, STOPS_IN, 1, 2, 0, 0, AL_PLAYING, AL_STOPPING, AL_STOPPING,
         AL_STOPPED},
        {"start, no version", START, 0, 0, AL_PLAYING, STOPS_IN, 1, 2, 0, 0, AL_PLAYING, AL_STOPPING, AL_STOPPING,
         AL_STOPPED},
        {"stop", STOP, 0, 3, AL_PLAYING, STOPS_IN, 1, 1, 0, 0, AL_STOPPING, AL_STOPPING, AL_STOPPING, AL_STOPPED},
        {"stop, stopped", STOP, 0, 3, AL_STOPPED, STOPS_IN, 1, 1, 0, 0, AL_STOPPED, AL_STOPPED, AL_STOPPED, AL_STOPPED},
        {"stop, version 2", STOP, 0, 2, AL_PLAYING, STOPS_IN, 1, 1, 0, 0, AL_PLAYING, AL_STOPPING, AL_STOPPING,
         AL_STOPPED},
        {"pause", PAUSE, 0, 3, AL_PLAYING, STOPS_IN, 1, 1, 0, 0, PAUSED, PAUSED, PAUSED, PAUSED},
        {"play, paused", PLAY, 0, 3, PAUSED, STOPS_IN, 1, 1, 0, 1, AL_PLAYING, AL_PLAYING, AL_PLAYING, AL_PLAYING},
        {"resume", RESUME, 0, 3, AL_PLAYING, STOPS_IN, 1, 2, 1, 1, AL_PLAYING, AL_PLAYING, AL_PLAYING, AL_PLAYING},
        {"resume, version 2", RESUME, 0, 2, AL_PLAYING, STOPS_IN, 1, 2, 0, 0, AL_PLAYING, PAUSED, PAUSED, PAUSED},
        {"stop, resume", STOP_RESUME, 0, 3, PAUSED, STOPS_IN, 1, 2, 1, 0, AL_STOPPING, AL_STOPPING, AL_STOPPED,
         AL_STOPPED},
        {"play twice", PLAY_TWICE, 0, 3, AL_STOPPED, STOPS_IN, 1, 2, 0, 2, AL_PLAYING, AL_PLAYING, AL_PLAYING,
         AL_PLAYING},
        {"play, stop", PLAY_STOP, 0, 3, AL_STOPPED, STOPS_IN, 1, 2, 0, 1, AL_STOPPING, AL_STOPPING, AL_STOPPING,
         AL_STOPPED},
        {"pause, stop", PAUSE_STOP, 0, 3, AL_PLAYING, STOPS_IN, 1, 2, 0, 0, AL_STOPPING, AL_STOPPING, AL_STOPPING,
         AL_STOPPED},
        {"play, short song", PLAY_SHORT, 0, 3, AL_STOPPED, STOPS_IN, 1, 1, 0, 1, AL_PLAYING, AL_STOPPING, AL_STOPPING,
         AL_STOPPED},
        {"play, ignored", PLAY, 0, 3, AL_STOPPED, STOPS_IN, 0, 1, 0, 1, AL_PLAYING, AL_PLAYING, AL_STOPPED, AL_STOPPED},
        {"start over a play", PLAY_START, 0, 3, AL_STOPPED, STOPS_IN, 1, 3, 3, 2, AL_PLAYING, AL_PLAYING, AL_PLAYING,
         AL_PLAYING},
        {"start over an ignored play", PLAY_START, 0, 3, AL_STOPPED, STOPS_IN, 0, 3, 1, 2, AL_PLAYING, AL_PLAYING,
         AL_STOPPED,
         AL_STOPPED},
        {"play, pause", PLAY_PAUSE, 0, 3, AL_STOPPED, STOPS_IN, 1, 2, 0, 1, PAUSED, PAUSED, PAUSED, PAUSED},
    };
    unsigned i, k;
    int failures = 0;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        int read, after[2], waits, later, pins;
        gReplay = cases[i].replay, gVersion = cases[i].version, gState = cases[i].state;
        gStopsIn = cases[i].stopsIn, gPlayable = cases[i].playable, gQueued = 0;
        gWaits = gPins = gStarted = 0;
        gEndAt = cases[i].action == PLAY_SHORT ? (int)gDispatches + 1 : -1;
        gPending[PLAYER].before = -1;
        switch (cases[i].action) {
        case START:
            if (__wrap_audio_playSequence(PLAYER, 16) != 0) {
                failures++;
            }
            __wrap_audio_playSeqIfStopped(PLAYER);
            break;
        case STOP:
            __wrap_audio_stopSeq(PLAYER);
            break;
        case PAUSE:
            __wrap_audio_pauseSeq(PLAYER);
            break;
        case PLAY:
            __wrap_audio_playSeqIfStopped(PLAYER);
            break;
        case RESUME:
            __wrap_audio_pauseSeq(PLAYER);
            __wrap_audio_playSeqIfStopped(PLAYER);
            break;
        case STOP_RESUME:
            __wrap_audio_stopSeq(PLAYER);
            __wrap_audio_playSeqIfStopped(PLAYER);
            break;
        case PLAY_TWICE:
            __wrap_audio_playSeqIfStopped(PLAYER);
            __wrap_audio_playSeqIfStopped(PLAYER);
            break;
        case PLAY_STOP:
            __wrap_audio_playSeqIfStopped(PLAYER);
            __wrap_audio_stopSeq(PLAYER);
            break;
        case PAUSE_STOP:
            __wrap_audio_pauseSeq(PLAYER);
            __wrap_audio_stopSeq(PLAYER);
            break;
        case PLAY_PAUSE:
            __wrap_audio_playSeqIfStopped(PLAYER);
            __wrap_audio_pauseSeq(PLAYER);
            break;
        case PLAY_SHORT:
            __wrap_audio_playSeqIfStopped(PLAYER);
            break;
        case PLAY_START:
            __wrap_audio_playSeqIfStopped(PLAYER);
            if (__wrap_audio_playSequence(PLAYER, 16) != 0) {
                failures++;
            }
            __wrap_audio_playSeqIfStopped(PLAYER);
            break;
        }
        pins = gPins;
        read = port_seqStateSeen(PLAYER, __real_audio_getSeqState(PLAYER));
        waits = gWaits;
        for (k = 0; k < 2; k++) {
            dispatch();
            after[k] = port_seqStateSeen(PLAYER, __real_audio_getSeqState(PLAYER));
        }
        dispatch();
        later = port_seqStateSeen(PLAYER, __real_audio_getSeqState(PLAYER));
        if (pins != cases[i].pins || waits != cases[i].waits || gStarted != cases[i].started ||
            read != cases[i].read || after[0] != cases[i].after1 || after[1] != cases[i].after2 ||
            later != cases[i].later || later != gState) {
            fprintf(stderr,
                    "test_sequence_start: %s: want %d pins, %d waits, started %d, reads %d %d %d %d; "
                    "got %d, %d, %d, reads %d %d %d %d (player %d)\n",
                    cases[i].name, cases[i].pins, cases[i].waits, cases[i].started, cases[i].read, cases[i].after1,
                    cases[i].after2, cases[i].later, pins, waits, gStarted, read, after[0], after[1], later, gState);
            failures++;
        }
    }
    if (failures == 0) {
        puts("test_sequence_start: pass");
    }
    return failures != 0;
}
