/*
 * The strict replay checks each EEPROM block read against the recording's DATA record of that read
 * (port/src/replay/oracle.c, port_oracleEepromRead; port/oracle/README.md, "The EEPROM"). So a missing or wrong starting
 * EEPROM stops at its first read, by name, and not as a game difference many frames later.
 *
 *     test_oracle_eeprom CASE
 *
 * The test builds oracle.c itself, with stubs for the rest of the program, and replays a small recording that it
 * writes: two EEPROM reads, of block 0 (blank) and block 1 (0x01 to 0x08). CASE is the port's side:
 * - match: both reads equal the recording. Prints "test_oracle_eeprom: pass".
 * - blank: block 1 reads blank, as with no seed. Stops at read 1, byte 0.
 * - byte: byte 5 of block 1 differs, as with a wrong seed. Stops at read 1, byte 5.
 * - block: the second read is of block 2. Stops at read 1 with both block numbers.
 * - extra: a third read. Stops: the recording has no more EEPROM reads.
 * Each stop case runs in a child process. The parent requires that the child stops (port_fatal aborts) with the
 * expected message on its standard error.
 */
#define _POSIX_C_SOURCE 200809L
#include "../src/replay/oracle.c"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
#include "nocore.h"

/* The rest of the program that oracle.c names. None of it runs in this test but the init and the EEPROM check. */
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
    (void)target;
}
void port_replayAudioPrefix(u32 dispatch) {
    (void)dispatch;
}
u32 port_replayedAudioWork(void) {
    return 0;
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

static u32 eepromRead(u32 *p, unsigned block, u32 hi, u32 lo) {
    p[0] = MAIN_THREAD << 24 | 5 << 8 | K_DATA;
    p[1] = 0x10 | block << 8;
    p[2] = 0;
    p[3] = 8;
    p[4] = hi;
    p[5] = lo;
    return 6;
}

static int runCase(const char *mode) {
    static const u8 blank[8] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    u8 block1[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    u32 words[FIXED_WORDS + 32] = {0};
    u32 n = FIXED_WORDS, records = 0;
    char path[] = "/tmp/test_oracle_eeprom_XXXXXX";
    int fd;

    n += eepromRead(&words[n], 0, 0xFFFFFFFF, 0xFFFFFFFF), records++;
    n += eepromRead(&words[n], 1, 0x01020304, 0x05060708), records++;
    words[n++] = 2 << 8 | K_END, words[n++] = 0, words[n++] = 0, records++;
    words[H_MAGIC] = 0x3143524Fu;
    words[H_VERSION] = 2;
    words[H_HEADER_WORDS] = FIXED_WORDS;
    words[H_STATE_CRC] = port_stateCrc;
    words[H_STATE_COUNT] = 0;
    words[H_RECORD_COUNT] = records;
    words[H_BODY_WORDS] = n - FIXED_WORDS;
    fd = mkstemp(path);
    if (fd < 0 || write(fd, words, n * 4) != (ssize_t)(n * 4) || close(fd) != 0) {
        fprintf(stderr, "test_oracle_eeprom: cannot write %s\n", path);
        return 1;
    }
    setenv("PORT_ORACLE_REPLAY", path, 1);
    unsetenv("PORT_ORACLE_OUT");
    port_oracleInit();
    unlink(path);
    if (!gActive) {
        fprintf(stderr, "test_oracle_eeprom: the replay did not start\n");
        return 1;
    }
    port_oracleEepromRead(0, blank);
    if (strcmp(mode, "blank") == 0) {
        port_oracleEepromRead(1, blank);
    } else if (strcmp(mode, "byte") == 0) {
        block1[5] = 0;
        port_oracleEepromRead(1, block1);
    } else if (strcmp(mode, "block") == 0) {
        port_oracleEepromRead(2, block1);
    } else {
        port_oracleEepromRead(1, block1);
        if (strcmp(mode, "extra") == 0) {
            port_oracleEepromRead(2, blank);
        }
    }
    if (strcmp(mode, "match") != 0) {
        fprintf(stderr, "test_oracle_eeprom: case %s did not stop\n", mode);
        return 1;
    }
    return gEepromReads == 2 ? 0 : 1;
}

int main(int argc, char **argv) {
    static const char *const stops[][2] = {
        {"blank", "EEPROM read 1, block 1, byte 0: the port reads 0xFF, and the recording 0x01"},
        {"byte", "EEPROM read 1, block 1, byte 5: the port reads 0x00, and the recording 0x06"},
        {"block", "EEPROM read 1: the port reads block 2, and the recording block 1"},
        {"extra", "EEPROM read 2 (block 2): the recording has no more EEPROM reads"},
    };
    char out[4096];
    int pipeFds[2], status, failures = 0;
    unsigned i;
    if (argc > 1) {
        return runCase(argv[1]);
    }
    if (runCase("match") != 0) {
        fprintf(stderr, "test_oracle_eeprom: the matching reads did not pass\n");
        return 1;
    }
    gActive = 0;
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
            fprintf(stderr, "test_oracle_eeprom: case %s: want a stop with \"%s\", got:\n%s\n", stops[i][0],
                    stops[i][1], out);
            failures++;
        }
    }
    if (failures != 0) {
        return 1;
    }
    printf("test_oracle_eeprom: pass\n");
    return 0;
}
