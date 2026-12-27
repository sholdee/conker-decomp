/* The shadow mix of the Music, Effects and Speech volumes (src/audio/mixshadow.c, src/audio/mixtags.c).
 *
 * Real audio tasks run through sp.c with a made-up synthesizer: two voices of a sequence player (Music), one of the
 * sound player (Effects), the stream (Speech) and one voice that no list holds (untagged). Each task has four frames
 * of 184 samples, as the game's, so a volume ramp must go on across the frames of a task. The volumes come on the
 * channel PORT_LIVE_MIX_FD, and each AI buffer goes through the live audio bridge (PORT_LIVE_AUDIO_FD), as in play.
 * A reference mixer runs the same commands with each voice's input scaled as the volumes ask, and the test compares
 * the bytes that the bridge sent with it. Linux only: the channels are socket pairs. */
#define _POSIX_C_SOURCE 200809L
#include <ultra64.h>
#include <n_libaudio.h>
#include "n_synthInternals.h"
#include "conker/mp3.h"
#include "port/audiomixer.h"
#include "port/host.h"
#include "port/memory.h"
#include "port/mixshadow.h"
#include "port/os.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

s32 osTvType;
StreamVoice gStreamVoice;
N_ALSynth *n_syn;
ALMicroTime _n_sndpVoiceHandler(void *node) {
    (void)node;
    return 0;
}

void port_pictureTask(const OSTask *task) {
    (void)task;
    port_fatal("audio task sent to graphics");
}
void port_postEvent(OSEvent event) {
    (void)event;
}

enum { VOICES = 5, BLOCKS = 4, FRAME = 184, INPUTS = 0x10000, STATES = 0x20000, RESAMPLER = 0x28000, AI = 0x30000 };
enum { BLOCK_BYTES = 736, AI_BYTES = BLOCKS * BLOCK_BYTES, RAMP = BLOCKS * FRAME, STEAL = 0x228 };
enum { MUSIC_VOICE, EFFECTS_VOICE, SPEECH_VOICE, UNTAGGED_VOICE, STOLEN_VOICE };
static unsigned char *const ram = (unsigned char *)(uintptr_t)(PORT_H + PORT_RAM_BASE);
static N_ALSynth synth;
static N_PVoice pvoices[4]; /* music, effects, free, and the voice that the test steals */
static N_ALVoice seqVoice, seqVoice2;
static struct SndState sounds[PORT_MIX_SOUND_STATES];
static N_ALSndPlayer player;
static int failures;
static int mixFd, audioFd;
/* The task's output buffer. The game has three, and the audio manager plays the buffer of the task before the last
   (audiomgr.c): with delayed, each step plays the buffer of the step before it, after its own task. */
static unsigned out = AI;
static int delayed;
static unsigned playOut;
static unsigned char playWant[AI_BYTES];
static const char *playWhat;

#define CHECK(cond, ...) do { if (!(cond)) { fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); failures++; } } while (0)

static void put16(unsigned char *p, int v) {
    p[0] = (unsigned char)((unsigned)v >> 8);
    p[1] = (unsigned char)v;
}

static unsigned stateOf(int voice) {
    return STATES + 0x100 * (unsigned)voice;
}

static unsigned inputOf(int voice, int block) {
    return INPUTS + 0x800 * (unsigned)voice + 0x180 * (unsigned)block;
}

/* The gain of a voice in one frame: it moves from `from` to `to` over the task (RAMP samples). */
struct Ramp {
    int from, to;
};

static int gainIn(struct Ramp ramp, int block, unsigned sample) {
    return ramp.from + (int)((long long)(ramp.to - ramp.from) * (block * FRAME + (int)sample) / RAMP);
}

static void scaleBy(unsigned char *samples, unsigned bytes, struct Ramp ramp, int block, unsigned first) {
    for (unsigned k = 0; k < bytes; k += 2) {
        int gain = gainIn(ramp, block, first + k / 2);
        int x = (int16_t)((unsigned)samples[k] << 8 | samples[k + 1]);
        int y = (int)(((long long)x * gain + 0x4000) >> 15);
        put16(samples + k, y < -32768 ? -32768 : y > 32767 ? 32767 : y);
    }
}

static void steadyRamps(struct Ramp ramps[VOICES][BLOCKS], const int from[VOICES], const int to[VOICES]) {
    for (int v = 0; v < VOICES; v++)
        for (int b = 0; b < BLOCKS; b++) ramps[v][b] = (struct Ramp){from[v], to[v]};
}

/* One task of four frames. Each frame clears the buses, then for each voice loads its input and runs its envelope,
   then interleaves and saves its part of the AI buffer. The stolen voice goes through a resampler, as the game's
   voices do; startBlock is the frame where its resampler starts a new sound (A_INIT), or -1. */
static unsigned buildList(unsigned words[][2], const int *present, int startBlock) {
    unsigned n = 0;
    for (int b = 0; b < BLOCKS; b++) {
        words[n][0] = 0x02000000 | 0x4e0, words[n++][1] = 0x5c0;
        for (int v = 0; v < VOICES; v++) {
            if (!present[v]) continue;
            if (v == STOLEN_VOICE) {
                words[n][0] = 0x04000000 | (0x170 << 12) | 0x170, words[n++][1] = inputOf(v, b);
                words[n][0] = 0x05000000 | RESAMPLER;
                words[n++][1] = (b == startBlock ? 1u << 30 : 0) | 0x8000u << 14 | 0x170u << 2;
            } else {
                words[n][0] = 0x04000000 | (0x170 << 12), words[n++][1] = inputOf(v, b);
            }
            words[n][0] = 0x03000000, words[n++][1] = stateOf(v);
        }
        words[n][0] = 0x0d000000, words[n++][1] = 0;
        words[n][0] = 0x06000000 | (BLOCK_BYTES << 12), words[n++][1] = out + BLOCK_BYTES * (unsigned)b;
    }
    return n;
}

static void runTask(unsigned words[][2], unsigned n, const unsigned char *ucode) {
    OSTask task = {0};
    task.t.type = M_AUDTASK;
    task.t.data_ptr = (u64 *)(void *)words;
    task.t.data_size = n * 8;
    task.t.ucode_data = (u64 *)(void *)ucode;
    task.t.ucode_data_size = 0x800;
    osSpTaskLoad(&task);
    osSpTaskStartGo(&task);
    port_rspFinish();
}

static Mp3Decoder *decoder;

/* The reference: the same list on a fresh mixer and a copy of RAM. Each voice's input is scaled by its ramp before
   its envelope, and each load from the stream's decode ring by the stream's ramp. */
static void reference(unsigned words[][2], unsigned n, const unsigned char *ucode, struct Ramp ramps[VOICES][BLOCKS],
                      struct Ramp stream, unsigned char result[AI_BYTES]) {
    static struct PortAudioMixer mixer;
    unsigned char *copy = malloc(PORT_RAM_SIZE);
    unsigned ring = (unsigned)(uintptr_t)decoder->outBuf - PORT_RAM_BASE;
    memcpy(copy, ram, PORT_RAM_SIZE);
    memset(&mixer, 0, sizeof(mixer));
    memcpy(mixer.dmem, ucode, 0x800);
    int voice = -1, block = 0;
    for (unsigned i = 0; i < n; i++) {
        unsigned w0 = words[i][0], w1 = words[i][1], next = i + 1 < n ? words[i + 1][0] >> 24 : 0xff;
        enum AudioResult result;
        if (w0 >> 24 == 4 && w1 >= INPUTS && w1 < STATES) voice = (int)((w1 - INPUTS) / 0x800);
        if (w0 >> 24 == 3 && voice >= 0) scaleBy(mixer.dmem + 0x500, 0x170, ramps[voice][block], block, 0);
        if (w0 >> 24 == 4 && w1 >= PORT_RAM_SIZE) {
            unsigned bytes = (w0 >> 12) & 0xfff, dest = w0 & 0xfff;
            result = port_audioCommand(&mixer, port_hostPtr(PORT_RAM_BASE + ring), sizeof(decoder->outBuf), w0,
                                       w1 - ring, next);
            scaleBy(mixer.dmem + 0x500 + dest, bytes, stream, block, (dest - 0x4e0) % 0x170 / 2);
        } else {
            result = port_audioCommand(&mixer, copy, PORT_RAM_SIZE, w0, w1, next);
        }
        if (result != AUDIO_OK) port_fatal("reference command %08x %08x failed", w0, w1);
        if (w0 >> 24 == 13 && next == 6) block++;
    }
    memcpy(result, copy + out, AI_BYTES);
    free(copy);
}

static int receivePacket(unsigned char out[AI_BYTES]);

/* The audio manager queues a buffer: the bridge must send what the reference heard for its task. */
static void play(const char *what, unsigned buffer, const unsigned char want[AI_BYTES]) {
    unsigned char heard[AI_BYTES];
    osAiSetNextBuffer(ram + buffer, AI_BYTES);
    CHECK(receivePacket(heard), "%s: the bridge sent no packet of %u bytes", what, AI_BYTES);
    for (unsigned i = 0; i < AI_BYTES; i++) {
        if (heard[i] != want[i]) {
            CHECK(0, "%s: the heard bytes differ from the reference, first in frame %u", what, i / BLOCK_BYTES);
            break;
        }
    }
}

/* One task through the game and the bridge, compared with the reference; the game's own output is that of all
   voices at 100. */
static void runAndCompare(const char *what, unsigned words[][2], unsigned n, const unsigned char *ucode,
                          struct Ramp ramps[VOICES][BLOCKS], struct Ramp stream) {
    unsigned char want[AI_BYTES], game[AI_BYTES], real[AI_BYTES];
    struct Ramp unity[VOICES][BLOCKS];
    const int one[VOICES] = {32768, 32768, 32768, 32768, 32768};
    reference(words, n, ucode, ramps, stream, want);
    steadyRamps(unity, one, one);
    reference(words, n, ucode, unity, (struct Ramp){32768, 32768}, real); /* before the task changes the states */
    runTask(words, n, ucode);
    memcpy(game, ram + out, AI_BYTES);
    if (delayed) {
        if (playWhat != NULL) play(playWhat, playOut, playWant);
        playWhat = what, playOut = out;
        memcpy(playWant, want, AI_BYTES);
    } else {
        play(what, out, want);
    }
    CHECK(!memcmp(game, real, AI_BYTES), "%s: the game's output changed", what);
}

static void stepRamps(const char *what, const int *present, struct Ramp ramps[VOICES][BLOCKS], int startBlock,
                      const unsigned char *ucode) {
    unsigned words[96][2], n = buildList(words, present, startBlock);
    runAndCompare(what, words, n, ucode, ramps, (struct Ramp){32768, 32768});
}

/* A task whose last saves make a piece of RAM differ from the game's, then equal (zeros), then differ again, three
   times: each held granule must stay in the shadow's list once. */
static void listOnce(const char *what, const int *present, const int from[VOICES], const int to[VOICES],
                     const unsigned char *ucode) {
    enum { SCRATCH = 0x34000, ZEROS = 0xa00, BYTES = 64 };
    struct Ramp ramps[VOICES][BLOCKS];
    unsigned words[128][2], n = buildList(words, present, -1), entries, granules;
    steadyRamps(ramps, from, to);
    words[n][0] = 0x02000000 | ZEROS, words[n++][1] = BYTES;
    for (int i = 0; i < 3; i++) {
        words[n][0] = 0x06000000 | (BYTES << 12), words[n++][1] = SCRATCH;
        words[n][0] = 0x06000000 | (BYTES << 12) | ZEROS, words[n++][1] = SCRATCH;
    }
    words[n][0] = 0x06000000 | (BYTES << 12), words[n++][1] = SCRATCH;
    runAndCompare(what, words, n, ucode, ramps, (struct Ramp){32768, 32768});
    port_mixListStats(&entries, &granules);
    CHECK(entries == granules, "%s: the list of held granules has %u entries for %u granules", what, entries,
          granules);
}

static void step(const char *what, const int *present, const int from[VOICES], const int to[VOICES],
                 const unsigned char *ucode) {
    struct Ramp ramps[VOICES][BLOCKS];
    steadyRamps(ramps, from, to);
    stepRamps(what, present, ramps, -1, ucode);
}

/* A stereo stream (mp3player.c): its decoded samples go from the decode ring, above the 8 MiB of RAM, straight into
   the left and right buses, with no envelope. The shadow scales them by the Speech volume where they arrive. In the
   second frame the left and the right part each come in two loads, as at the end of the ring. */
static void stereoStep(const char *what, int from, int to, const unsigned char *ucode) {
    unsigned ring = (unsigned)(uintptr_t)decoder->outBuf - PORT_RAM_BASE, words[40][2], n = 0;
    for (int b = 0; b < BLOCKS; b++) {
        unsigned at = (unsigned)(b % 3) * 0x170;
        words[n][0] = 0x02000000 | 0x4e0, words[n++][1] = 0x5c0; /* clear the left and right buses */
        for (unsigned side = 0; side < 2; side++) {
            unsigned dest = 0x4e0 + side * 0x170, source = ring + side * 0x488 + at; /* RIGHT is LEFT + 0x170 */
            if (b == 1) {
                words[n][0] = 0x04000000 | (0xc0 << 12) | dest, words[n++][1] = source;
                words[n][0] = 0x04000000 | (0xb0 << 12) | (dest + 0xc0), words[n++][1] = source + 0xc0;
            } else {
                words[n][0] = 0x04000000 | (0x170 << 12) | dest, words[n++][1] = source;
            }
        }
        words[n][0] = 0x0d000000, words[n++][1] = 0;
        words[n][0] = 0x06000000 | (BLOCK_BYTES << 12), words[n++][1] = out + BLOCK_BYTES * (unsigned)b;
    }
    struct Ramp unity[VOICES][BLOCKS];
    const int one[VOICES] = {32768, 32768, 32768, 32768, 32768};
    steadyRamps(unity, one, one);
    runAndCompare(what, words, n, ucode, unity, (struct Ramp){from, to});
}

/* The fourth voice moves between the synthesizer's lists: in pAllocList after the effects voice, or in pFreeList
   after the free voice. */
static void fourthVoiceAllocated(int allocated) {
    pvoices[1].node.next = allocated ? &pvoices[3].node : NULL;
    pvoices[2].node.next = allocated ? NULL : &pvoices[3].node;
    pvoices[3].node.next = NULL;
}

static void sendVolumes(const char *text) {
    if (send(mixFd, text, strlen(text), 0) != (ssize_t)strlen(text)) port_fatal("cannot send the volumes");
}

/* The move back to the game's output. The music voice plays a constant input into the buses, and an echo mixes 0.875
   of each bus's last frame back in, through a delay line in RAM, so that the mixer's history lasts. With Music at 0
   the shadow's echo dies down, while the game's stays at full volume. When Music returns to 100, the difference
   between what the player hears and the game's output must fade, not jump: no step between two samples may be more
   than 3/10 of the largest difference. The buffers play after the next task, as in the game. */
static void fadeAtTheStop(const unsigned char *gameUcode) {
    enum { LEVEL = 0x36000, LEFT_DELAY = 0x37000, RIGHT_DELAY = 0x37200, FADE_TASKS = 40, HALVES = 4 * FRAME * 2 };
    static unsigned char ucode[0x800];
    static int16_t heard[FADE_TASKS][HALVES], real[FADE_TASKS][HALVES];
    memcpy(ucode, gameUcode, sizeof(ucode));
    ucode[0x6a] = 0x7f, ucode[0x6b] = 0xff; /* A_MIXER's unity */
    for (unsigned i = 0; i < 0x170; i += 2) ram[LEVEL + i] = 0x03, ram[LEVEL + i + 1] = 0xe8; /* 1000 */
    memset(ram + LEFT_DELAY, 0, 0x400);
    const unsigned buffers[3] = {AI, AI + 0x1000, AI + 0x2000};
    unsigned previous = 0;
    for (int task = -16; task < FADE_TASKS; task++) {
        if (task == -16) sendVolumes("100 100 100"); /* the shadow stops, and the game's echo builds up */
        if (task == 0) sendVolumes("0 100 100");
        if (task == 16) sendVolumes("100 100 100");
        unsigned buffer = buffers[(task + 16) % 3], words[64][2], n = 0;
        for (unsigned b = 0; b < BLOCKS; b++) {
            words[n][0] = 0x02000000 | 0x4e0, words[n++][1] = 0x5c0;
            words[n][0] = 0x04000000 | (0x170 << 12), words[n++][1] = LEVEL;
            words[n][0] = 0x03000000, words[n++][1] = stateOf(MUSIC_VOICE);
            words[n][0] = 0x04000000 | (0x170 << 12) | 0x7c0, words[n++][1] = LEFT_DELAY;
            words[n][0] = 0x0c000000 | 0x7000, words[n++][1] = 0x7c0u << 16 | 0x4e0;
            words[n][0] = 0x04000000 | (0x170 << 12) | 0x7c0, words[n++][1] = RIGHT_DELAY;
            words[n][0] = 0x0c000000 | 0x7000, words[n++][1] = 0x7c0u << 16 | 0x650;
            words[n][0] = 0x06000000 | (0x170 << 12) | 0x4e0, words[n++][1] = LEFT_DELAY;
            words[n][0] = 0x06000000 | (0x170 << 12) | 0x650, words[n++][1] = RIGHT_DELAY;
            words[n][0] = 0x0d000000, words[n++][1] = 0;
            words[n][0] = 0x06000000 | (BLOCK_BYTES << 12), words[n++][1] = buffer + BLOCK_BYTES * b;
        }
        runTask(words, n, ucode);
        if (task >= 0)
            for (int i = 0; i < HALVES; i++)
                real[task][i] = (int16_t)(ram[buffer + 2 * i] << 8 | ram[buffer + 2 * i + 1]);
        if (task > 0) { /* the audio manager plays the buffer of the task before */
            unsigned char packet[AI_BYTES];
            osAiSetNextBuffer(ram + previous, AI_BYTES);
            CHECK(receivePacket(packet), "fade: the bridge sent no packet in task %d", task);
            for (int i = 0; i < HALVES; i++) heard[task - 1][i] = (int16_t)(packet[2 * i] << 8 | packet[2 * i + 1]);
        }
        previous = buffer;
    }
    int largest = 0, step = 0, at = 0;
    for (int task = 0; task + 1 < FADE_TASKS; task++) {
        for (int i = 0; i < HALVES; i++) {
            int d = heard[task][i] - real[task][i];
            int before = i >= 2 ? heard[task][i - 2] - real[task][i - 2] :
                         task > 0 ? heard[task - 1][HALVES + i - 2] - real[task - 1][HALVES + i - 2] : 0;
            if (abs(d) > largest) largest = abs(d);
            if (abs(d - before) > step) step = abs(d - before), at = task;
        }
    }
    fprintf(stderr, "fade: largest difference %d, largest step %d in task %d\n", largest, step, at);
    CHECK(largest > 1000, "fade: the shadow's echo did not differ from the game's (%d)", largest);
    CHECK(step * 10 <= largest * 3, "fade: the difference jumps by %d of %d in task %d", step, largest, at);
    for (int i = 0; i < HALVES; i++)
        CHECK(heard[FADE_TASKS - 2][i] == real[FADE_TASKS - 2][i], "fade: not back at the game's output");
    CHECK(port_mixHeard(ram + previous, AI_BYTES) == ram + previous, "fade: the shadow did not stop");
}

/* The linker sends every realloc of the test and the platform library here (--wrap, CMakeLists.txt). */
void *__real_realloc(void *old, size_t size);
void *__wrap_realloc(void *old, size_t size);
static int noRealloc; /* the small tables of the kinds fail, the list of held granules (16 KB and more) does not */
void *__wrap_realloc(void *old, size_t size) {
    return noRealloc && size < 4096 ? NULL : __real_realloc(old, size);
}

/* The volume channel ends: the messages that wait before the end still come, also after empty ones. */
static void readerAtTheEnd(void) {
    int pair[2];
    char text[32];
    if (socketpair(AF_UNIX, SOCK_SEQPACKET, 0, pair)) port_fatal("socketpair");
    CHECK(host_liveMix(pair[0], text, sizeof(text)) == 0, "an open channel with no message is not 0");
    for (int i = 0; i < 2; i++) send(pair[1], "", 0, 0);
    CHECK(host_liveMix(pair[0], text, sizeof(text)) == 0, "empty messages on an open channel are not skipped");
    for (int i = 0; i < 2; i++) send(pair[1], "", 0, 0);
    send(pair[1], "0 0 0", 5, 0);
    close(pair[1]);
    CHECK(host_liveMix(pair[0], text, sizeof(text)) == 5 && !memcmp(text, "0 0 0", 5),
          "the volumes after two empty messages were lost at the end of the channel");
    CHECK(host_liveMix(pair[0], text, sizeof(text)) == -1, "the end of the channel is not -1");
    close(pair[0]);
    /* Many empty messages before the volumes, then the end. */
    if (socketpair(AF_UNIX, SOCK_SEQPACKET, 0, pair)) port_fatal("socketpair");
    for (int i = 0; i < 70; i++) send(pair[1], "", 0, 0);
    send(pair[1], "1 2 3", 5, 0);
    close(pair[1]);
    CHECK(host_liveMix(pair[0], text, sizeof(text)) == 5 && !memcmp(text, "1 2 3", 5),
          "the volumes after 70 empty messages were lost at the end of the channel");
    CHECK(host_liveMix(pair[0], text, sizeof(text)) == -1, "the end of the channel after 70 empty messages is not -1");
    close(pair[0]);
    /* The sender ends only its own direction (shutdown, no hang-up): that is the end too. The alarm ends the test if
       the reader never returns. */
    if (socketpair(AF_UNIX, SOCK_SEQPACKET, 0, pair)) port_fatal("socketpair");
    send(pair[1], "4 5 6", 5, 0);
    shutdown(pair[1], SHUT_WR);
    alarm(20);
    CHECK(host_liveMix(pair[0], text, sizeof(text)) == 5 && !memcmp(text, "4 5 6", 5),
          "the volumes before the sender's shutdown were lost");
    CHECK(host_liveMix(pair[0], text, sizeof(text)) == -1, "the sender's shutdown is not the end of the channel");
    alarm(0);
    close(pair[0]);
    close(pair[1]);
}

/* The next packet of the live audio bridge: the rate, then the samples. */
static int receivePacket(unsigned char out[AI_BYTES]) {
    unsigned char packet[4 + AI_BYTES + 16];
    ssize_t n = recv(audioFd, packet, sizeof(packet), MSG_DONTWAIT);
    if (n != 4 + AI_BYTES) return 0;
    memcpy(out, packet + 4, AI_BYTES);
    return 1;
}

static int gainOf(int percent) {
    return percent >= 100 ? 32768 : (percent * 32768 + 50) / 100;
}

static void setup(unsigned char *ucode) {
    int pair[2];
    host_mapFixed(PORT_RAM_BASE, PORT_RAM_SIZE, 3, "mix test RAM");
    host_mapFixed(PORT_AI_REGS, 0x1000, 3, "the AI registers");
    srand(7);
    for (unsigned i = 0; i < 0x800; i++) ucode[i] = (unsigned char)(i * 13 + 5);
    for (int v = 0; v < VOICES; v++) {
        for (int b = 0; b < BLOCKS; b++)
            for (unsigned k = 0; k < 0x170; k += 2) put16(ram + inputOf(v, b) + k, (rand() % 20000) - 10000);
        unsigned char *state = ram + stateOf(v);
        for (unsigned lane = 0; lane < 16; lane++) put16(state + 2 * (lane % 8) + 32 * (lane / 8), 0x4000);
        put16(state + 0x40, 0x4000), put16(state + 0x46, 0x4000);         /* targets */
        put16(state + 0x4c, 0x3000 + 0x400 * v), put16(state + 0x4e, 0x2000); /* dry, wet */
    }
    /* The synthesizer: four voices in its lists. The untagged voice's state is in no list. */
    n_syn = &synth;
    synth.numPVoices = 4;
    synth.head = &player.node;
    player.node.handler = _n_sndpVoiceHandler;
    player.node.clientData = &player;
    player.sndState = sounds;
    pvoices[0].vvoice = &seqVoice;
    pvoices[1].vvoice = (N_ALVoice *)(void *)sounds[5].voice;
    pvoices[3].vvoice = &seqVoice2;
    pvoices[0].em_state = port_hostPtr(PORT_RAM_BASE + stateOf(MUSIC_VOICE));
    pvoices[1].em_state = port_hostPtr(PORT_RAM_BASE + stateOf(EFFECTS_VOICE));
    pvoices[2].em_state = port_hostPtr(PORT_RAM_BASE + 0x7000); /* free */
    pvoices[3].em_state = port_hostPtr(PORT_RAM_BASE + stateOf(STOLEN_VOICE));
    pvoices[3].rs_state = port_hostPtr(PORT_RAM_BASE + RESAMPLER);
    synth.pAllocList.next = &pvoices[0].node;
    pvoices[0].node.next = &pvoices[1].node;
    pvoices[1].node.next = &pvoices[3].node;
    synth.pFreeList.next = &pvoices[2].node;
    gStreamVoice.em_state = port_hostPtr(PORT_RAM_BASE + stateOf(SPEECH_VOICE));
    /* The stream's decoder is host memory outside the 8 MiB of RAM (host_alloc), as in the game. */
    decoder = host_alloc(sizeof(Mp3Decoder));
    if (decoder == NULL || (unsigned)(uintptr_t)decoder->outBuf - PORT_RAM_BASE < PORT_RAM_SIZE ||
        sizeof(decoder->outBuf) < 2 * 0x488)
        port_fatal("no decoder outside the RAM");
    for (unsigned k = 0; k < sizeof(decoder->outBuf); k += 2)
        put16(&decoder->outBuf[0][0] + k, (rand() % 20000) - 10000);
    if (socketpair(AF_UNIX, SOCK_SEQPACKET, 0, pair)) port_fatal("socketpair");
    mixFd = pair[0];
    char text[16];
    snprintf(text, sizeof(text), "%d", pair[1]);
    setenv("PORT_LIVE_MIX_FD", text, 1);
    if (socketpair(AF_UNIX, SOCK_SEQPACKET, 0, pair)) port_fatal("socketpair");
    audioFd = pair[0];
    snprintf(text, sizeof(text), "%d", pair[1]);
    setenv("PORT_LIVE_AUDIO_FD", text, 1);
    setenv("PORT_AUDIO_MIXER", "1", 1);
    unsetenv("PORT_ORACLE_REPLAY");
    unsetenv("PORT_ORACLE_AV_OUT");
    unsetenv("PORT_ORACLE_MIX");
    osAiSetFrequency(22050);
}

static void parse(void) {
    int v[3];
    CHECK(port_mixParse("50 30 0", 7, v) && v[0] == 50 && v[1] == 30 && v[2] == 0, "parse 50 30 0");
    CHECK(port_mixParse("100 100 100", 11, v), "parse 100 100 100");
    static const char *const bad[] = {"", "50 30", "50 30 0 1", "101 0 0", "-1 0 0", "50  30 0", "50 30 0\n", "a b c",
                                      "0050 0 0", " 50 30 0"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++)
        CHECK(!port_mixParse(bad[i], (unsigned)strlen(bad[i]), v), "parse accepted \"%s\"", bad[i]);
}

int main(void) {
    readerAtTheEnd();
    static unsigned char ucode[0x800];
    const int all[VOICES] = {1, 1, 1, 1, 1}, notFourth[VOICES] = {1, 1, 1, 1, 0};
    int from[VOICES], to[VOICES];
    parse();
    setup(ucode);

    /* No volume yet: the shadow does not run, and the bridge gets the game's buffer. */
    for (int v = 0; v < VOICES; v++) from[v] = to[v] = 32768;
    step("no volumes", all, from, to, ucode);
    CHECK(port_mixHeard(ram + AI, AI_BYTES) == ram + AI, "the shadow ran with no volumes");

    /* No memory for the kinds of the voices: no kind may change its volume alone. All play the game's own output until
       the three volumes return to 100. Then the next volumes work again. */
    synth.numPVoices = 5; /* more voices than before: the lists of the kinds grow */
    noRealloc = 1;
    sendVolumes("0 0 0");
    step("no memory for the kinds", all, from, to, ucode);
    CHECK(port_mixHeard(ram + AI, AI_BYTES) == ram + AI, "the shadow ran with no memory for the kinds");
    noRealloc = 0;
    step("memory again, the volumes still at 0", all, from, to, ucode);
    CHECK(port_mixHeard(ram + AI, AI_BYTES) == ram + AI, "the shadow ran before the volumes returned to 100");
    sendVolumes("100 100 100");
    step("back at 100 after no memory", all, from, to, ucode);
    /* The same with the volumes back at 100 in the very next task: the sound played at 100 all the time, so no ramp
       from silence starts. */
    synth.numPVoices = 6;
    noRealloc = 1;
    sendVolumes("0 0 0");
    step("no memory for the kinds again", all, from, to, ucode);
    noRealloc = 0;
    sendVolumes("100 100 100");
    step("back at 100 right after no memory", all, from, to, ucode);
    CHECK(port_mixHeard(ram + AI, AI_BYTES) == ram + AI, "the shadow ran with the volumes back at 100");

    /* Effects to 0: the gain moves over the four frames of one task, with no jump between frames. Then the effects
       voice is gone. The untagged voice stays at 100. */
    sendVolumes("100 0 100");
    to[EFFECTS_VOICE] = 0;
    step("effects ramp to 0", all, from, to, ucode);
    from[EFFECTS_VOICE] = 0;
    step("effects at 0", all, from, to, ucode);
    /* Effects back to 100, and to 0 again during the move to the game's output. The
       game's share must reach 0 by the end of the new ramp, so the effects that start after it are silent. */
    {
        const int none[VOICES] = {0, 0, 0, 0, 0}, effectsOnly[VOICES] = {0, 1, 0, 0, 0};
        sendVolumes("100 100 100");
        to[EFFECTS_VOICE] = 32768;
        step("effects ramp to 100", all, from, to, ucode);
        from[EFFECTS_VOICE] = 32768;
        for (int i = 0; i < 6; i++) step("the move to the game's output, before a mute", all, from, to, ucode);
        sendVolumes("100 0 100");
        to[EFFECTS_VOICE] = 0;
        step("effects ramp to 0 during the move", none, from, to, ucode);
        from[EFFECTS_VOICE] = 0;
        for (int i = 0; i < 6; i++) step("new effects after a mute during the move", effectsOnly, from, to, ucode);
        step("effects at 0 after a mute during the move", all, from, to, ucode);
    }
    {
        const int noEffects[VOICES] = {1, 0, 1, 1, 1};
        int unity[VOICES] = {32768, 32768, 32768, 32768, 32768};
        struct Ramp ramps[VOICES][BLOCKS];
        unsigned words[96][2], n = buildList(words, noEffects, -1);
        unsigned char without[AI_BYTES], heard[AI_BYTES];
        steadyRamps(ramps, unity, unity);
        reference(words, n, ucode, ramps, (struct Ramp){32768, 32768}, without);
        memcpy(heard, port_mixHeard(ram + AI, AI_BYTES), AI_BYTES);
        CHECK(!memcmp(heard, without, AI_BYTES), "effects at 0 is not the mix without the effects voice");
        /* A CPU write to a held granule wins over the shadow's bytes. */
        unsigned char saved[8];
        memcpy(saved, ram + AI + 64, 8);
        memset(ram + AI + 64, 0x5a, 8);
        const unsigned char *now = port_mixHeard(ram + AI, AI_BYTES);
        CHECK(!memcmp(now + 64, ram + AI + 64, 8), "the shadow's bytes hid a CPU write");
        memcpy(ram + AI + 64, saved, 8);
    }

    /* A released sound player voice keeps its kind while it ramps down. */
    pvoices[1].vvoice = NULL;
    step("released effects voice", all, from, to, ucode);
    pvoices[1].vvoice = (N_ALVoice *)(void *)sounds[5].voice;

    /* Music 50, Effects 30, Speech 0, with a message that is not three volumes in between (it changes nothing). */
    sendVolumes("50 30 0");
    sendVolumes("loud");
    to[MUSIC_VOICE] = to[STOLEN_VOICE] = gainOf(50), to[EFFECTS_VOICE] = gainOf(30), to[SPEECH_VOICE] = gainOf(0);
    step("ramp to 50 30 0", all, from, to, ucode);
    memcpy(from, to, sizeof(from));
    step("50 30 0", all, from, to, ucode);
    listOnce("a held piece of RAM that becomes equal and differs again", all, from, to, ucode);
    listOnce("the same in the next task", all, from, to, ucode);

    /* The sound player steals the music voice (n_synallocvoice.c): the new owner at once, but the old music plays on
       until the new sound starts, at the resampler's A_INIT in the third frame. */
    {
        struct Ramp ramps[VOICES][BLOCKS];
        const int music = gainOf(50), effects = gainOf(30);
        pvoices[3].vvoice = (N_ALVoice *)(void *)sounds[6].voice;
        pvoices[3].offset = STEAL;
        steadyRamps(ramps, from, to);
        for (int b = 0; b < BLOCKS; b++) ramps[STOLEN_VOICE][b] = b < 2 ? (struct Ramp){music, music}
                                                                         : (struct Ramp){effects, effects};
        stepRamps("stolen voice: the music until the new sound starts", all, ramps, 2, ucode);
        for (int b = 0; b < BLOCKS; b++) ramps[STOLEN_VOICE][b] = (struct Ramp){effects, effects};
        stepRamps("stolen voice: the new sound", all, ramps, -1, ucode);
        /* A steal back, by a sound with no start command (raw samples at unity pitch): the old kind ends at the latest
           736 + 552 samples after the start of the task in which the steal shows. */
        pvoices[3].vvoice = &seqVoice2;
        stepRamps("stolen back: the old sound plays in the first task", all, ramps, -1, ucode);
        ramps[STOLEN_VOICE][3] = (struct Ramp){music, music};
        stepRamps("stolen back: the limit in the fourth frame of the second task", all, ramps, -1, ucode);
        for (int b = 0; b < BLOCKS; b++) ramps[STOLEN_VOICE][b] = (struct Ramp){music, music};
        stepRamps("stolen back: the new sound", all, ramps, -1, ucode);
        /* A voice from the free list (offset 0) was silent: the new kind holds at once. */
        pvoices[3].offset = 0;
        fourthVoiceAllocated(0);
        step("the fourth voice is free", notFourth, from, to, ucode);
        fourthVoiceAllocated(1);
        pvoices[3].vvoice = (N_ALVoice *)(void *)sounds[6].voice;
        for (int b = 0; b < BLOCKS; b++) ramps[STOLEN_VOICE][b] = (struct Ramp){effects, effects};
        stepRamps("a free voice takes its new kind at once", all, ramps, -1, ucode);
        /* A voice that the sound player freed in this frame (pLameList) and a sequence player took again, with offset
           0 (n_synallocvoice.c): the old effect plays until it stops, and the new sound starts in the third frame. */
        pvoices[3].vvoice = &seqVoice2;
        for (int b = 0; b < BLOCKS; b++) ramps[STOLEN_VOICE][b] = b < 2 ? (struct Ramp){effects, effects}
                                                                         : (struct Ramp){music, music};
        stepRamps("a voice freed and taken again in one frame: the effect until the new sound starts", all, ramps, 2,
                  ucode);
        step("the music of the voice taken again", all, from, to, ucode);
    }

    /* A stereo stream: Speech moves from 0 to 40 over one task, then stays there. */
    gStreamVoice.decoder = decoder;
    gStreamVoice.stereo = 1;
    sendVolumes("50 30 40");
    stereoStep("stereo stream ramp to 40", 0, gainOf(40), ucode);
    stereoStep("stereo stream at 40", gainOf(40), gainOf(40), ucode);
    gStreamVoice.stereo = 0;
    sendVolumes("50 30 0");
    from[SPEECH_VOICE] = gainOf(40);
    to[SPEECH_VOICE] = 0;
    step("speech back to 0", all, from, to, ucode);
    from[SPEECH_VOICE] = 0;

    /* All three at 0, without the untagged voice: silence. */
    sendVolumes("0 0 0");
    to[MUSIC_VOICE] = to[STOLEN_VOICE] = to[EFFECTS_VOICE] = to[SPEECH_VOICE] = 0;
    const int tagged[VOICES] = {1, 1, 1, 0, 1}, notFourth0[VOICES] = {1, 1, 1, 0, 0};
    step("ramp to 0 0 0", tagged, from, to, ucode);
    memcpy(from, to, sizeof(from));
    /* The last kind of the fourth voice that the running shadow sees: Effects (a free voice, at once). */
    fourthVoiceAllocated(0);
    step("0 0 0, the fourth voice free", notFourth0, from, to, ucode);
    fourthVoiceAllocated(1);
    pvoices[3].vvoice = (N_ALVoice *)(void *)sounds[6].voice;
    step("0 0 0", tagged, from, to, ucode);
    {
        const unsigned char *heard = port_mixHeard(ram + AI, AI_BYTES);
        int silent = 1;
        for (unsigned i = 0; i < AI_BYTES; i++) silent &= heard[i] == 0;
        CHECK(silent, "0 0 0 is not silence");
    }

    /* Back to 100: one task moves the gain up, then the shadow runs on for the move to the game's output, and stops.
       Then the bridge gets the game's buffer again. The buffers rotate, and each plays after the next task ran, as in
       the game: the last buffer of the move plays after the shadow stopped. */
    sendVolumes("100 100 100");
    for (int v = 0; v < VOICES; v++) to[v] = 32768;
    delayed = 1;
    out = AI + 0x1000;
    step("ramp to 100", all, from, to, ucode);
    memcpy(from, to, sizeof(from));
    out = AI + 0x2000;
    /* While the shadow does not run, the fourth voice is free for a task, then plays music again. */
    fourthVoiceAllocated(0);
    out = AI + 0x3000;
    step("back at 100, the fourth voice free", notFourth, from, to, ucode);
    out = AI + 0x2000;
    fourthVoiceAllocated(1);
    pvoices[3].vvoice = &seqVoice2;
    step("back at 100", all, from, to, ucode);
    out = AI;
    step("still at 100", all, from, to, ucode);
    /* The shadow runs on while what the player hears moves to the game's output (here they are equal). */
    for (int i = 0; i < 5; i++) {
        out = AI + 0x1000 * (unsigned)((i + 1) % 3);
        step("the move to the game's output", all, from, to, ucode);
    }
    play(playWhat, playOut, playWant);
    delayed = 0;
    playWhat = NULL;
    CHECK(port_mixHeard(ram + AI, AI_BYTES) == ram + AI, "the shadow still runs at 100 100 100");

    /* The sound player steals that music voice in the task in which Effects goes to 0 and the shadow starts again,
       and an empty message comes before the volumes. The shadow followed the voices while it did not run. The old music plays at 100 until the new sound starts in the third
       frame, then the new sound ramps with Effects. */
    {
        struct Ramp ramps[VOICES][BLOCKS];
        pvoices[3].vvoice = (N_ALVoice *)(void *)sounds[6].voice;
        pvoices[3].offset = STEAL;
        sendVolumes("");
        sendVolumes("100 0 100");
        to[EFFECTS_VOICE] = 0;
        steadyRamps(ramps, from, to);
        for (int b = 0; b < BLOCKS; b++)
            ramps[STOLEN_VOICE][b] = b < 2 ? (struct Ramp){32768, 32768} : (struct Ramp){32768, 0};
        stepRamps("a steal as the shadow starts", all, ramps, 2, ucode);
        from[EFFECTS_VOICE] = from[STOLEN_VOICE] = to[STOLEN_VOICE] = 0;
    }

    fadeAtTheStop(ucode);
    /* Back to Effects at 0 for the next step: one task ramps it, and its buffer is not played. */
    sendVolumes("100 0 100");
    {
        unsigned words[96][2], n = buildList(words, all, -1);
        runTask(words, n, ucode);
    }

    /* The launcher closes the channel: the volumes stay, and play goes on. */
    close(mixFd);
    step("channel closed", all, from, to, ucode);

    if (failures) fprintf(stderr, "%d failures\n", failures);
    return failures != 0;
}
