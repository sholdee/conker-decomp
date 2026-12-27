/*
 * Two MP3 startups at one timing boundary (port/src/replay/oracle.c, loadAudioTiming and audioStartupBoundary;
 * port/oracle/README.md, "More than one MP3 startup at one boundary"). In seg11 the game starts two MP3 streams
 * before its next main-thread record. The sidecar then holds START, TABLES, START, TABLES for the same record, and
 * the replay takes them in that order.
 *
 *     test_oracle_mp3startups CASE
 *
 * The test builds oracle.c itself, with stubs for the rest of the program, and replays a small recording that it
 * writes: VALUE 2 in frame 0, then the STATE records of frames 0 and 1. The VALUE 2 read takes the first boundary
 * (work 0). Then the port starts MP3 streams through the wrapped mp3_playStream (START) and
 * port_oracleMp3TablesReady (TABLES). The stub port_replayAudioTo logs each target. CASE is:
 * - two: START 1, TABLES 2, START 2, TABLES 3 at the STATE record of frame 0. The port starts two streams, each
 *   with its tables. The run goes to 1, 2, 2 and 3, in this order.
 * - entries: START 1 and START 2 at that record, no TABLES. The port starts two streams that return before the
 *   tables are ready. The run goes to 1 and 2.
 * - order: the sidecar of "two", but the port starts the second stream before the first one's tables are ready.
 *   Stops: the second START is not the next boundary.
 * - tables: START, TABLES, TABLES at one record. The loader stops: a TABLES cannot follow a TABLES.
 * Each stop case runs in a child process. The parent requires that the child stops (port_fatal aborts) with the
 * expected message on its standard error. Prints "test_oracle_mp3startups: pass".
 */
#define _POSIX_C_SOURCE 200809L
#include "../src/replay/oracle.c"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
#include "nocore.h"

/* The log of port_replayAudioTo: "0, 1, 2, 2, 3". */
static char gLog[256];
static u32 gWork; /* the last target of port_replayAudioTo */

/* The rest of the program that oracle.c names. None of it runs in this test but the init, the read and the MP3
   startup hooks. */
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
/* The free-play wait after the bank release store (os.c), which a replay never calls. */
s32 gReleaseRawBanksPending;
void port_waitAudioDispatch(void) {
}
void port_replayAudioTo(u32 target) {
    size_t n = strlen(gLog);
    gWork = target;
    snprintf(gLog + n, sizeof(gLog) - n, "%s%u", n != 0 ? ", " : "", (unsigned)target);
}
void port_replayAudioPrefix(u32 dispatch) {
    (void)dispatch;
}
u32 port_replayedAudioWork(void) {
    return gWork;
}
int port_interruptsMasked(void) {
    return 0;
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
s32 port_soundIsPlayingBody(u16 handle) {
    (void)handle;
    return 0;
}
s32 port_soundIsLoopingBody(u16 handle) {
    (void)handle;
    return 0;
}
void port_soundStopBody(u16 handle) {
    (void)handle;
}
u16 port_soundStartVoiceBody(u16 handle, s32 sound, u16 volume, u8 pan, s16 cents, u8 mix, u8 bus) {
    (void)handle, (void)sound, (void)volume, (void)pan, (void)cents, (void)mix, (void)bus;
    return 0;
}
s32 __real_audio_getSeqState(u8 player) {
    (void)player;
    return 0;
}
/* src/replay/oracleseq.c: the state that a read gives in free play. These tests have no pending request. */
s32 port_seqStateSeen(u8 player, s32 state) {
    (void)player;
    return state;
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

static int writeTemp(char *path, const void *data, size_t bytes) {
    int fd = mkstemp(path);
    if (fd < 0 || write(fd, data, bytes) != (ssize_t)bytes || close(fd) != 0) {
        fprintf(stderr, "test_oracle_mp3startups: cannot write %s\n", path);
        return 1;
    }
    return 0;
}

static int runCase(const char *mode) {
    /* The markers at the STATE record of frame 0, in sidecar order: phase and work. */
    static const struct {
        const char *mode;
        u32 markers;
        u32 phase[4], work[4];
        const char *calls; /* the port's hooks: S = mp3_playStream, T = port_oracleMp3TablesReady */
        const char *log;
    } cases[] = {
        {"two", 4, {AUDIO_TIMING_START, AUDIO_TIMING_TABLES, AUDIO_TIMING_START, AUDIO_TIMING_TABLES}, {1, 2, 2, 3},
         "STST", "0, 1, 2, 2, 3"},
        {"entries", 2, {AUDIO_TIMING_START, AUDIO_TIMING_START}, {1, 2}, "SS", "0, 1, 2"},
        {"order", 4, {AUDIO_TIMING_START, AUDIO_TIMING_TABLES, AUDIO_TIMING_START, AUDIO_TIMING_TABLES}, {1, 2, 2, 3},
         "SS", ""},
        {"tables", 3, {AUDIO_TIMING_START, AUDIO_TIMING_TABLES, AUDIO_TIMING_TABLES}, {1, 2, 3}, "", ""},
    };
    u32 words[FIXED_WORDS + 32] = {0}, timing[3 + 2 * 7];
    u32 n = FIXED_WORDS, records = 0, at[3], crc, count = 0, i;
    char recordingPath[] = "/tmp/test_oracle_mp3startups_XXXXXX";
    char timingPath[] = "/tmp/test_oracle_mp3startups_XXXXXX";
    const char *call;
    int c = -1;

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        if (strcmp(mode, cases[i].mode) == 0) {
            c = (int)i;
        }
    }
    if (c < 0) {
        fprintf(stderr, "test_oracle_mp3startups: unknown case %s\n", mode);
        return 1;
    }

    /* The recording: VALUE 2 in frame 0, STATE 0, STATE 1, END. */
    at[0] = n, n += valueRecord(&words[n], 2, 0), records++;
    at[1] = n, n += stateRecord(&words[n], 0), records++;
    at[2] = n, n += stateRecord(&words[n], 1), records++;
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

    /* The timing: a normal boundary at each audio record, and the case's markers before the one of STATE 0. */
    timing[3 + 2 * count] = at[0], timing[4 + 2 * count] = 0, count++;
    for (i = 0; i < cases[c].markers; i++) {
        timing[3 + 2 * count] = at[1] | cases[c].phase[i], timing[4 + 2 * count] = cases[c].work[i], count++;
    }
    timing[3 + 2 * count] = at[1], timing[4 + 2 * count] = 4, count++;
    timing[3 + 2 * count] = at[2], timing[4 + 2 * count] = 5, count++;
    timing[0] = AUDIO_TIMING_MAGIC, timing[1] = crc, timing[2] = count;

    if (writeTemp(recordingPath, words, n * 4) || writeTemp(timingPath, timing, (3 + 2 * count) * 4)) {
        return 1;
    }
    setenv("PORT_ORACLE_REPLAY", recordingPath, 1);
    setenv("PORT_ORACLE_AUDIO_TIMING", timingPath, 1);
    unsetenv("PORT_ORACLE_AUDIO_CALLS");
    unsetenv("PORT_ORACLE_OUT");
    unsetenv("PORT_ORACLE_FRAMES");
    port_oracleInit();
    unlink(recordingPath);
    unlink(timingPath);
    if (!gActive || gAudioTimingCount != count) {
        fprintf(stderr, "test_oracle_mp3startups: case %s: the replay did not start\n", mode);
        return 1;
    }

    /* The VALUE 2 read takes the first boundary (work 0). Then the startups. */
    if (sound_isPlaying(1) != 0 || gAudioTimingNext != 1) {
        fprintf(stderr, "test_oracle_mp3startups: case %s: the VALUE 2 read: %s\n", mode, gLog);
        return 1;
    }
    for (call = cases[c].calls; *call != 0; call++) {
        if (*call == 'S') {
            __wrap_mp3_playStream(0, 0);
        } else {
            port_oracleMp3TablesReady();
        }
    }
    if (strcmp(gLog, cases[c].log) != 0 || gAudioTimingNext != 1 + cases[c].markers) {
        fprintf(stderr, "test_oracle_mp3startups: case %s: want \"%s\" and %u boundaries, got \"%s\" and %u\n", mode,
                cases[c].log, (unsigned)(1 + cases[c].markers), gLog, (unsigned)gAudioTimingNext);
        return 1;
    }
    return 0;
}

int main(int argc, char **argv) {
    static const char *const passes[] = {"two", "entries"};
    static const char *const stops[][2] = {
        {"order", "audio timing: missed boundary at word"},
        {"tables", "audio timing: invalid boundary 3"},
    };
    char out[4096];
    int pipeFds[2], status, failures = 0;
    unsigned i;
    if (argc > 1) {
        return runCase(argv[1]);
    }
    for (i = 0; i < sizeof(passes) / sizeof(passes[0]); i++) {
        pid_t child;
        fflush(NULL);
        if ((child = fork()) < 0) {
            return 1;
        }
        if (child == 0) {
            _exit(runCase(passes[i]) == 0 ? 0 : 3);
        }
        waitpid(child, &status, 0);
        if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
            fprintf(stderr, "test_oracle_mp3startups: case %s failed\n", passes[i]);
            failures++;
        }
    }
    for (i = 0; i < sizeof(stops) / sizeof(stops[0]); i++) {
        ssize_t got, total = 0;
        pid_t child;
        fflush(NULL);
        if (pipe(pipeFds) != 0 || (child = fork()) < 0) {
            return 1;
        }
        if (child == 0) {
            test_noCoreFile();
            dup2(pipeFds[1], 2);
            close(pipeFds[0]);
            _exit(runCase(stops[i][0]) == 0 ? 0 : 3);
        }
        close(pipeFds[1]);
        while ((got = read(pipeFds[0], out + total, sizeof(out) - 1 - (size_t)total)) > 0) {
            total += got;
        }
        close(pipeFds[0]);
        out[total] = 0;
        waitpid(child, &status, 0);
        if (!WIFSIGNALED(status) || strstr(out, stops[i][1]) == NULL) {
            fprintf(stderr, "test_oracle_mp3startups: case %s: want a stop with \"%s\", got:\n%s\n", stops[i][0],
                    stops[i][1], out);
            failures++;
        }
    }
    if (failures != 0) {
        return 1;
    }
    printf("test_oracle_mp3startups: pass\n");
    return 0;
}
