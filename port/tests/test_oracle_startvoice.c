/*
 * The audio boundary of a VALUE 5 read (port/src/replay/oracle.c, beforeStartVoice and sound_startVoice;
 * port/oracle/README.md, "VALUE records in the port"). The recorder writes the VALUE 5 record after the body of
 * sound_startVoice, so the boundary's work W counts the dispatches that ended before the body returned. The body's
 * pinned audio_playSound has its own count D (audio calls). When D < W, the port runs to D before the body and to W
 * after it.
 *
 *     test_oracle_startvoice CASE
 *
 * The test builds oracle.c itself, with stubs for the rest of the program, and replays a small recording that it
 * writes, with its audio timing and audio calls. Logic frame 0 reads VALUE 2 (work 0) and VALUE 5 = 33 (work W = 6);
 * then come the STATE records of frames 0 and 1. The stub port_replayAudioTo logs each target with the place of the
 * run: before the body, in it (at the pinned call) or after it. CASE is the next audio call of the recording:
 * - split: the body's play_sound call, D = W - 1. Before the body the run goes to D, at the call to D, after the
 *   body to W.
 * - equal: the body's play_sound call, D == W. W before the body, W at the call, nothing after the body.
 * - kind: a level-music call of frame 0, D < W. The body makes no call. W before the body only.
 * - frame: a play_sound call of frame 1, D < W. The body makes no call. W before the body only.
 * - later: a play_sound call of frame 0, D = W + 1, that the body does not make (it returns early, and a later
 *   call of the frame takes the record). W before the body only.
 * - nocalls: no audio-calls file. The body calls audio_playSound, which pins nothing. W before the body only.
 * - stop: an ACP3 file with a sound_stop call of frame 0, D = W - 1. Before sound_startVoice, the
 *   port calls sound_stop: the run goes to D before the body of sound_stop. Then W before the body of
 *   sound_startVoice.
 * - release: an ACP4 file with a store of gReleaseRawBanksPending in frame 0, D = W - 1. Before
 *   sound_startVoice, the port's game_loadLevel calls port_beforeReleaseRawBanks: the run goes to D. Then W before
 *   the body of sound_startVoice.
 * - post: an ACP5 file with a sound player post (event 0x4000) of frame 0, D = W - 1. Before
 *   sound_startVoice, the port posts to another queue (not pinned) and to the sound player's queue: the run goes to
 *   D before the masked section. Then W before the body of sound_startVoice.
 * - bodypost: an ACP5 file with a sound player post (event 0x400) of frame 0, D = W - 1, that the body makes first,
 *   as the audio_stopSound of the body does (Bronto, frame 14,187). Before the body the run goes to D, at the post
 *   to D, after the body to W.
 * - masked: the same post inside an outer masked section (gMasked). The run stops by name and does not run the
 *   dispatch inside the section: the child aborts with "needs dispatch 5 inside a masked section".
 * - isplaying: an ACP6 file with a return of 1 from sound_isPlaying (handle 1) of frame 0, D = W - 1 (as
 *   in a recording of segment 14). The VALUE 2 read is 1: its boundary runs to 0, then the pin runs to D after the
 *   read. Then W before the body of sound_startVoice.
 * - isplaying5: the same read of 1 with an ACP5 file (a play_sound call of frame 1). The file has no such pin, so
 *   the read runs only its boundary, as before ACP6, and takes no call.
 * In the release case the port's game_loadLevel then calls port_afterReleaseRawBanks after the store: in replay it
 * does not wait (the stub port_waitAudioDispatch would log "wait").
 * Two checks run without a recording (free play): port_afterReleaseRawBanks waits for one
 * dispatch, in which the stub audio thread reads the flag, and goes on; if no dispatch reads it, the port waits
 * twice and goes on.
 * The native movie version of free play (port_movieVersion), each in a child process because the value is static:
 * without PORT_LIVE_MOVIE_VERSION it is 0, the behavior of the oldest movies; with it, its value (2 and 3).
 * In each case the read takes one timing boundary, and its value equals the record. Each case runs in a child
 * process, because the replay's state is static. Prints "test_oracle_startvoice: pass".
 */
#define _POSIX_C_SOURCE 200809L
#include "../src/replay/oracle.c"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
#include "nocore.h"

enum { W = 6, LAST_WORK = 8, SOUND = 7, VOICE = 33 };

/* The log of port_replayAudioTo: "before 5, in 5, after 6". */
static char gLog[256];
static const char *gPlace = "before";
static int gBodyPlays; /* 1 when the stub body calls audio_playSound */
static u32 gWork;      /* the last target of port_replayAudioTo */
static int gMasked;    /* port_interruptsMasked */
static int gBodyPosts; /* 1 when the stub body posts to the sound player's queue first */
static s32 gPlaying;   /* the result of the stub body of sound_isPlaying */
/* The synth with the sound player as its client, and another queue. */
static N_ALSynth synth;
static N_ALSndPlayer player;
static ALEventQueue other;

void port_replayAudioTo(u32 target) {
    size_t n = strlen(gLog);
    gWork = target;
    snprintf(gLog + n, sizeof(gLog) - n, "%s%s %u", n != 0 ? ", " : "", gPlace, (unsigned)target);
}

/* The body of sound_startVoice: its last statement is the pinned audio_playSound call. */
u16 port_soundStartVoiceBody(u16 handle, s32 sound, u16 volume, u8 pan, s16 cents, u8 mix, u8 bus) {
    (void)handle, (void)sound, (void)volume, (void)pan, (void)cents, (void)mix, (void)bus;
    gPlace = "in";
    if (gBodyPosts) {
        N_ALEvent stop;
        stop.type = 0x400;
        port_beforeEvtqPost(&player.evtq, &stop, 2);
    }
    if (gBodyPlays) {
        __wrap_audio_playSound(NULL, SOUND, 0, 0, 1.0f, 0, 0, NULL);
    }
    gPlace = "after";
    return VOICE;
}

s32 port_soundIsPlayingBody(u16 handle) {
    (void)handle;
    return gPlaying;
}

/* The flag of game_loadLevel, and the free-play wait for one audio dispatch (os.c). The stub logs "wait"; when
   gWaitReads is set, the dispatch reads the flag, as audio_updateBanks does. */
s32 gReleaseRawBanksPending;
static int gWaitReads;
void port_waitAudioDispatch(void) {
    size_t n = strlen(gLog);
    snprintf(gLog + n, sizeof(gLog) - n, "%swait", n != 0 ? ", " : "");
    if (gWaitReads) {
        gReleaseRawBanksPending = 0;
    }
}

/* The body of sound_stop: it logs that it ran. */
void port_soundStopBody(u16 handle) {
    size_t n = strlen(gLog);
    snprintf(gLog + n, sizeof(gLog) - n, "%sbody %#x", n != 0 ? ", " : "", (unsigned)handle);
}

/* The rest of the program that oracle.c names. None of it runs in this test but the init and the reads. */
s32 gTotalTicks, gFrameTicks;
OSMesgQueue gGameMesgQueue;
const unsigned port_stateCount = 0;
const unsigned port_stateCrc = 0x1234;
const unsigned char port_stateTypes[1];
u32 port_stateValues[1], port_stateMasks[1];
void port_stateRead(u32 *values, u32 *masks) {
    (void)values, (void)masks;
}
OSId osGetThreadId(OSThread *t) {
    (void)t;
    return MAIN_THREAD;
}
void port_avOpen(void) {
}
void port_avState(void) {
}
void port_avClose(void) {
}
void port_mixReport(void) { /* port/src/audio/mixshadow.c: the shadow mix's counts at the end of a replay */
}
int port_eepromExport(const char *path) { /* port/src/platform/cont.c: the save export of PORT_ORACLE_EEPROM_OUT */
    (void)path;
    return 0;
}
unsigned port_checkRomData(void) {
    return 0;
}
void port_setReplayAudioInputs(const u32 *lengthAndSamples, u32 count) {
    (void)lengthAndSamples, (void)count;
}
void port_replayAudioPrefix(u32 dispatch) {
    (void)dispatch;
}
u32 port_replayedAudioWork(void) {
    return gWork;
}
int port_interruptsMasked(void) {
    return gMasked;
}
N_ALSynth *n_syn;
ALMicroTime _n_sndpVoiceHandler(void *node) {
    (void)node;
    return 0;
}
void port_endReplayAudio(void) {
}
void __real_music_startLevelMusic(void) {
}
void __real_audio_setOutputMode(u8 mode) {
    (void)mode;
}
SndState *__real_audio_playSound(ALBank *bank, s16 id, u16 volume, u8 pan, f32 pitch, u8 mix, u8 bus,
                                 SndState **owner) {
    (void)bank, (void)id, (void)volume, (void)pan, (void)pitch, (void)mix, (void)bus, (void)owner;
    return NULL;
}
s32 __real_mp3_getPlayState(void) {
    return 0;
}
s32 __real_sound_isSoundPlaying(u16 sound) {
    (void)sound;
    return 0;
}
s32 port_soundIsLoopingBody(u16 handle) {
    (void)handle;
    return 0;
}
static s32 gSeqState, gSeenPlayer = -1, gSeenState = -1;
s32 __real_audio_getSeqState(u8 player) {
    (void)player;
    return gSeqState;
}
/* src/replay/oracleseq.c: the state that a read gives in free play. The stand-in notes its input and gives a value that
   only it makes, so seqStateCase can see that the game's read goes through it. */
s32 port_seqStateSeen(u8 player, s32 state) {
    gSeenPlayer = player, gSeenState = state;
    return state + 40;
}
u8 __real_audio_getChannelFade(u8 player, u8 chan) {
    (void)player, (void)chan;
    return 0;
}
s32 __real_func_10008B2C(u8 player) {
    (void)player;
    return 0;
}
void __real_mp3_playStream(s32 rom, s32 size) {
    (void)rom, (void)size;
}
void __real_n_alSynAddSndPlayer(ALPlayer *player) {
    (void)player;
}

static int writeTemp(char *path, const void *data, size_t bytes) {
    int fd = mkstemp(path);
    if (fd < 0 || write(fd, data, bytes) != (ssize_t)bytes || close(fd) != 0) {
        fprintf(stderr, "test_oracle_startvoice: cannot write %s\n", path);
        return 1;
    }
    return 0;
}

static u32 valueRecord(u32 *p, u32 source, u32 value) {
    p[0] = MAIN_THREAD << 24 | 2 << 8 | K_VALUE;
    p[1] = source;
    p[2] = value;
    return 3;
}

static u32 stateRecord(u32 *p, u32 frame) {
    p[0] = MAIN_THREAD << 24 | 3 << 8 | K_STATE;
    p[1] = frame;
    p[2] = 0;
    p[3] = 0;
    return 4;
}

static int runCase(const char *mode) {
    static const struct {
        const char *mode;
        AudioCall call;
        int bodyPlays;
        const char *log;
    } cases[] = {
        {"split", {CALL_PLAY_SOUND, 0, SOUND, W - 1}, 1, "before 5, in 5, after 6"},
        {"equal", {CALL_PLAY_SOUND, 0, SOUND, W}, 1, "before 6, in 6"},
        {"kind", {CALL_LEVEL_MUSIC, 0, 0, W - 1}, 0, "before 6"},
        {"frame", {CALL_PLAY_SOUND, 1, SOUND, W - 1}, 0, "before 6"},
        {"later", {CALL_PLAY_SOUND, 0, SOUND, W + 1}, 0, "before 6"},
        {"nocalls", {0, 0, 0, 0}, 1, "before 6"},
        {"stop", {CALL_SOUND_STOP, 0, 0x374, W - 1}, 0, "stop 5, body 0x374, before 6"},
        {"release", {CALL_RELEASE_BANKS, 0, 0, W - 1}, 0, "release 5, before 6"},
        {"post", {CALL_SOUND_POST, 0, 0x4000, W - 1}, 0, "post 5, before 6"},
        {"masked", {CALL_SOUND_POST, 0, 0x4000, W - 1}, 0, ""},
        {"bodypost", {CALL_SOUND_POST, 0, 0x400, W - 1}, 0, "before 5, in 5, after 6"},
        {"isplaying", {CALL_IS_PLAYING, 0, 1, W - 1}, 0, "before 6"},
        {"isplaying5", {CALL_PLAY_SOUND, 1, SOUND, W - 1}, 0, "before 6"},
    };
    N_ALEvent start;
    u32 words[FIXED_WORDS + 32] = {0}, timing[3 + 2 * 4], calls[3 + 4];
    u32 n = FIXED_WORDS, records = 0, at[4], reads, next, crc, i;
    char recordingPath[] = "/tmp/test_oracle_startvoice_XXXXXX";
    char timingPath[] = "/tmp/test_oracle_startvoice_XXXXXX";
    char callsPath[] = "/tmp/test_oracle_startvoice_XXXXXX";
    const char *problem = NULL;
    const char *firstRead;
    u16 voice;
    int c = -1;

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        if (strcmp(mode, cases[i].mode) == 0) {
            c = (int)i;
        }
    }
    if (c < 0) {
        fprintf(stderr, "test_oracle_startvoice: unknown case %s\n", mode);
        return 1;
    }
    gPlaying = strncmp(mode, "isplaying", 9) == 0;
    firstRead = strcmp(mode, "isplaying") == 0 ? "before 0, before 5" : "before 0";

    /* The recording: VALUE 2 and VALUE 5 in frame 0, STATE 0, STATE 1, END. */
    at[0] = n, n += valueRecord(&words[n], 2, (u32)gPlaying), records++;
    at[1] = n, n += valueRecord(&words[n], 5, VOICE), records++;
    at[2] = n, n += stateRecord(&words[n], 0), records++;
    at[3] = n, n += stateRecord(&words[n], 1), records++;
    words[n++] = 2 << 8 | K_END, words[n++] = 2, words[n++] = 0, records++;
    words[H_MAGIC] = 0x3143524Fu;
    words[H_VERSION] = 2;
    words[H_HEADER_WORDS] = FIXED_WORDS;
    words[H_FRAMES_RUN] = 2;
    words[H_STATE_CRC] = port_stateCrc;
    words[H_STATE_COUNT] = 0;
    words[H_RECORD_COUNT] = records;
    words[H_BODY_WORDS] = n - FIXED_WORDS;
    crc = crc32(words, n);

    /* The timing: a phase-0 boundary at each audio record. The VALUE 5 boundary has work W. */
    timing[0] = AUDIO_TIMING_MAGIC, timing[1] = crc, timing[2] = 4;
    timing[3] = at[0], timing[4] = 0;
    timing[5] = at[1], timing[6] = W;
    timing[7] = at[2], timing[8] = W;
    timing[9] = at[3], timing[10] = LAST_WORK;

    calls[0] = strcmp(mode, "isplaying5") == 0 ? ACALL_MAGIC5
             : cases[c].call.kind == CALL_IS_PLAYING ? ACALL_MAGIC6
             : cases[c].call.kind == CALL_SOUND_POST ? ACALL_MAGIC5
             : cases[c].call.kind == CALL_RELEASE_BANKS ? ACALL_MAGIC4
             : cases[c].call.kind == CALL_SOUND_STOP ? ACALL_MAGIC3 : ACALL_MAGIC1;
    calls[1] = crc, calls[2] = 1;
    calls[3] = cases[c].call.kind, calls[4] = cases[c].call.frame, calls[5] = cases[c].call.argument;
    calls[6] = cases[c].call.dispatch;

    if (writeTemp(recordingPath, words, n * 4) || writeTemp(timingPath, timing, sizeof(timing))) {
        return 1;
    }
    if (strcmp(mode, "nocalls") != 0) {
        if (writeTemp(callsPath, calls, sizeof(calls))) {
            return 1;
        }
        setenv("PORT_ORACLE_AUDIO_CALLS", callsPath, 1);
    } else {
        unsetenv("PORT_ORACLE_AUDIO_CALLS");
    }
    setenv("PORT_ORACLE_REPLAY", recordingPath, 1);
    setenv("PORT_ORACLE_AUDIO_TIMING", timingPath, 1);
    unsetenv("PORT_ORACLE_OUT");
    unsetenv("PORT_ORACLE_FRAMES");
    port_oracleInit();
    unlink(recordingPath);
    unlink(timingPath);
    if (strcmp(mode, "nocalls") != 0) {
        unlink(callsPath);
    }
    if (!gActive || gAudioTimingCount != 4 || (gAudioCalls.calls == NULL) != (strcmp(mode, "nocalls") == 0)) {
        fprintf(stderr, "test_oracle_startvoice: case %s: the replay did not start\n", mode);
        return 1;
    }

    /* The VALUE 2 read takes the first boundary (work 0). With ACP6, a read of 1 then runs to its pin. */
    if (sound_isPlaying(1) != gPlaying || strcmp(gLog, firstRead) != 0 || gAudioTimingNext != 1 ||
        gAudioCalls.next != (unsigned)(strcmp(mode, "isplaying") == 0)) {
        fprintf(stderr, "test_oracle_startvoice: case %s: the VALUE 2 read: %s\n", mode, gLog);
        return 1;
    }
    gLog[0] = 0;
    if (cases[c].call.kind == CALL_SOUND_STOP) {
        gPlace = "stop";
        sound_stop(0x374);
        gPlace = "before";
    }
    if (cases[c].call.kind == CALL_RELEASE_BANKS) {
        gPlace = "release";
        port_beforeReleaseRawBanks();
        gReleaseRawBanksPending = 1;
        port_afterReleaseRawBanks();
        gPlace = "before";
    }
    if (cases[c].call.kind == CALL_SOUND_POST) {
        player.node.handler = _n_sndpVoiceHandler;
        player.node.clientData = &player;
        synth.head = &player.node;
        n_syn = &synth;
        start.type = 0x4000;
        gMasked = strcmp(mode, "masked") == 0;
        gBodyPosts = strcmp(mode, "bodypost") == 0;
        if (!gBodyPosts) {
            gPlace = "post";
            port_beforeEvtqPost(&other, &start, 2);
            port_beforeEvtqPost(&player.evtq, &start, 2);
            gPlace = "before";
        }
    }
    gBodyPlays = cases[c].bodyPlays;
    reads = gValueReads;
    next = gAudioTimingNext;
    voice = sound_startVoice(1, 2, 3, 4, 5, 6, 7);

    if (strcmp(gLog, cases[c].log) != 0) {
        problem = "the run's targets";
    } else if (gAudioTimingNext != next + 1) {
        problem = "the timing boundaries taken";
    } else if (voice != VOICE || gValueReads != reads + 1) {
        problem = "the VALUE 5 read";
    } else if (gAudioCalls.calls != NULL &&
               gAudioCalls.next != (unsigned)cases[c].bodyPlays + (cases[c].call.kind == CALL_SOUND_STOP ||
                                                                    cases[c].call.kind == CALL_RELEASE_BANKS ||
                                                                    cases[c].call.kind == CALL_SOUND_POST ||
                                                                    cases[c].call.kind == CALL_IS_PLAYING)) {
        problem = "the audio calls taken";
    }
    if (problem != NULL) {
        fprintf(stderr,
                "test_oracle_startvoice: case %s: %s differ: want \"%s\", one boundary, one equal read; got \"%s\","
                " %u boundaries, %u reads, %u calls\n",
                mode, problem, cases[c].log, gLog, (unsigned)(gAudioTimingNext - next),
                (unsigned)(gValueReads - reads), gAudioCalls.next);
        return 1;
    }
    return 0;
}

/* Free play: no recording, so gActive is 0. reads: whether the dispatch reads the flag. */
static int freePlayCase(int reads, const char *want, s32 flag) {
    gLog[0] = 0;
    gWaitReads = reads;
    gReleaseRawBanksPending = 1;
    port_afterReleaseRawBanks();
    if (gActive || strcmp(gLog, want) != 0 || gReleaseRawBanksPending != flag) {
        fprintf(stderr, "test_oracle_startvoice: free play, %s: want \"%s\" and flag %d; got \"%s\" and flag %d\n",
                reads ? "the dispatch reads the flag" : "no dispatch reads the flag", want, (int)flag, gLog,
                (int)gReleaseRawBanksPending);
        return 1;
    }
    return 0;
}

/* The game's read of a sequence player's state (the audio_getSeqState wrapper) gives what port_seqStateSeen makes of
   the player's own state. */
static int seqStateCase(void) {
    s32 got;
    gSeqState = 2;
    got = __wrap_audio_getSeqState(1);
    if (got != 42 || gSeenPlayer != 1 || gSeenState != 2) {
        fprintf(stderr, "test_oracle_startvoice: state read: want 42 from player 1, state 2; got %d from %d, %d\n",
                (int)got, (int)gSeenPlayer, (int)gSeenState);
        return 1;
    }
    return 0;
}

/* PORT_LIVE_MOVIE_VERSION is value, or missing if value is NULL: port_movieVersion returns want. */
static int movieVersionCase(const char *value, unsigned want) {
    int status;
    pid_t child;
    fflush(NULL);
    if ((child = fork()) < 0) {
        return 1;
    }
    if (child == 0) {
        if (value != NULL) {
            setenv("PORT_LIVE_MOVIE_VERSION", value, 1);
        } else {
            unsetenv("PORT_LIVE_MOVIE_VERSION");
        }
        _exit(port_movieVersion() == want && port_movieVersion() == want ? 0 : 3);
    }
    waitpid(child, &status, 0);
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        fprintf(stderr, "test_oracle_startvoice: movie version %s: want %u\n", value ? value : "missing", want);
        return 1;
    }
    return 0;
}

int main(int argc, char **argv) {
    static const char *const names[] = {"split", "equal", "kind", "frame", "later", "nocalls", "stop", "release",
                                        "post", "bodypost", "isplaying", "isplaying5"};
    int status, failures = 0;
    unsigned i;
    if (argc > 1) {
        return runCase(argv[1]);
    }
    for (i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        pid_t child;
        fflush(NULL);
        if ((child = fork()) < 0) {
            return 1;
        }
        if (child == 0) {
            _exit(runCase(names[i]) == 0 ? 0 : 3);
        }
        waitpid(child, &status, 0);
        if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
            fprintf(stderr, "test_oracle_startvoice: case %s failed\n", names[i]);
            failures++;
        }
    }
    /* The masked case aborts with the name of the stop on stderr. */
    {
        int fds[2];
        char text[4096] = {0};
        size_t got = 0;
        ssize_t r;
        pid_t child;
        fflush(NULL);
        if (pipe(fds) != 0 || (child = fork()) < 0) {
            return 1;
        }
        if (child == 0) {
            test_noCoreFile();
            close(fds[0]);
            dup2(fds[1], 2);
            _exit(runCase("masked") == 0 ? 0 : 3);
        }
        close(fds[1]);
        while (got < sizeof(text) - 1 && (r = read(fds[0], text + got, sizeof(text) - 1 - got)) > 0) {
            got += (size_t)r;
        }
        close(fds[0]);
        waitpid(child, &status, 0);
        if (!WIFSIGNALED(status) ||
            strstr(text, "audio calls: the sound player post of event 0x4000 in frame 0 needs dispatch 5 inside a "
                         "masked section (the replay is at 0)") == NULL) {
            fprintf(stderr, "test_oracle_startvoice: case masked failed: %s\n", text);
            failures++;
        }
    }
    failures += freePlayCase(1, "wait", 0);
    failures += freePlayCase(0, "wait, wait", 1);
    failures += seqStateCase();
    failures += movieVersionCase(NULL, 0);
    failures += movieVersionCase("2", 2);
    failures += movieVersionCase("3", 3);
    if (failures != 0) {
        return 1;
    }
    printf("test_oracle_startvoice: pass\n");
    return 0;
}
