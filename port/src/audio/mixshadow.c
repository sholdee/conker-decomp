/* The shadow mix (port/include/port/mixshadow.h).
 *
 * For each audio task while a volume is below 100:
 *  1. Tag: mixtags.c gives each voice's envelope state a kind (Music, Effects, Speech).
 *  2. Run: a second PortAudioMixer, with its own DMEM, runs each command one step before the game's mixer. First it
 *     copies into its own image of the 8 MiB of RAM the 8-byte granules that the command reads or writes, except the
 *     granules that the shadow holds. Before an envelope command it scales the voice's input (DMEM 0x500, 368 bytes) by
 *     the volume of its kind, runs the command, and puts the input back. MP3 blocks decode into a private copy of the
 *     block. Commands that read the objects above the 8 MiB (the stream's filter table and decode ring) read them in
 *     place, as the game's mixer does.
 *  3. Keep: after the game's mixer ran the same command, each granule that the command wrote and whose shadow bytes
 *     differ from game RAM is held (reverb delay lines, bus filter states, output buffers). At the next task a held
 *     granule that the CPU wrote since then takes the CPU's bytes again.
 *  4. Play: at the end of each task the shadow keeps its bytes of the task's output (the frames' saves after
 *     A_INTERLEAVE) until the audio manager plays that buffer, two tasks later (audiomgr.c queues the buffer of the
 *     task before the last). osAiSetNextBuffer sends them to the live bridge, also after the shadow stopped.
 * Nothing here writes game RAM or the game's mixer. At 100/100/100 none of it runs.
 *
 * A volume change moves the gain over the next RAMP samples (no click), on the shadow's own sample clock: each block of
 * 184 samples (the synthesizer's frame, which ends with A_INTERLEAVE and the save of the output) moves it by 184, so
 * a ramp goes on across the blocks of a task and across tasks. When all three are back at 100 and their ramps ended,
 * the shadow's reverb and filter history still differ from the game's, which built up at the full volumes. So the
 * shadow runs on, and what the player hears moves from the shadow's output to the game's over FADE samples. Then the
 * shadow stops and drops what it holds, so a later volume below 100 starts from game RAM again, with the game's
 * history: that start needs no such move. A new volume during the move turns it back to the shadow's output within the
 * new ramp's RAMP samples, so the game's full-volume output is gone when the new volume holds. */
#include <ultra64.h>
#include "port/mixshadow.h"
#include "port/host.h"
#include "port/memory.h"
#include "audiomp3.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { GRANULES = PORT_RAM_SIZE / 8, INPUT = 0x500, INPUT_BYTES = 0x170, UNITY = 32768, BLOCK = 0x488 };
enum { FRAME = 184, RAMP = 4 * FRAME, STEREO_LEFT = 0x4e0 }; /* STEREO_LEFT: mp3player.c's dmemL, dmemR follows */
enum { FADE = 24 * FRAME }; /* the move back to the game's output: 4416 samples, 200 ms at the game's 22 kHz */
enum { OUTPUTS = 4, OUTPUT_BYTES = 0x4000, OUTPUT_AGE = 4 }; /* the kept outputs: count, size, and tasks they wait */

static struct {
    int configured;
    int check;           /* PORT_ORACLE_MIX: fixed volumes for a check run, and a failure stops the program */
    int force;           /* the check's ",force": run even at 100/100/100 */
    int fd;              /* PORT_LIVE_MIX_FD, or -1 */
    int target[3];       /* Q15 gains that the volumes ask for; UNITY is 100 */
    int from[3], to[3];  /* each kind's ramp: the gain moves from `from` to `to` over RAMP samples from start */
    unsigned long long start[3];
    unsigned long long clock; /* the shadow's sample time at the start of this task */
    int fadeFrom, fadeTo;     /* the share of the game's output in what the player hears, 0 to UNITY, moving from */
    unsigned long long fadeStart; /* fadeFrom to fadeTo over fadeLength samples from fadeStart */
    unsigned fadeLength;      /* FADE to the game's output, RAMP back to the shadow's */
    unsigned frame;      /* the frame of FRAME samples that this command belongs to, in this task */
    int afterInterleave; /* the last command was A_INTERLEAVE: a save of the task's output follows */
    unsigned outStart, outEnd;          /* this task's output range in RAM, or outEnd 0 */
    unsigned long long count;           /* every task, also those in which the shadow does not run */
    unsigned long long keptPlays;       /* buffers that played from a kept output */
    unsigned long long followed;        /* tasks in which the shadow only followed the voices */
    struct {
        unsigned start, size;           /* size 0: free */
        unsigned long long task;        /* the task that wrote it */
        unsigned char heard[OUTPUT_BYTES], game[OUTPUT_BYTES];
    } outputs[OUTPUTS];
    int on;              /* the shadow runs in this task */
    int failed;          /* a shadow command failed in play: off until the volumes return to 100 */
    int outFd, realFd;   /* PORT_ORACLE_MIX_OUT and PORT_ORACLE_MIX_REAL: the heard and the game's AI buffers */
    struct PortAudioMixer mixer;
    unsigned char *ram;  /* the shadow's image of RAM, valid in held granules and in this command's granules */
    unsigned char *snap; /* game RAM's bytes of each held granule at the end of the last task */
    unsigned char *held; /* one byte per granule: 1 if the shadow holds it */
    unsigned *list, listCount, listCap; /* the granules that may be held, each once */
    unsigned char *listed;               /* 1 for each granule in list */
    unsigned ranges[4][2], rangeCount;  /* this command's RAM ranges (offset, length) */
    unsigned char block[BLOCK];         /* the private copy of an MP3 block */
    unsigned char heard[0x40000];
    unsigned long long tasks, envelopes[MIX_KINDS], mp3Blocks, mp3Mismatch, cpuWrites, maxHeld, maxList, stereoLoads, frames;
} gMix = {.fd = -1, .outFd = -1, .realFd = -1};

static int gainOf(int percent) {
    return percent >= 100 ? UNITY : (percent * UNITY + 50) / 100;
}

int port_mixParse(const char *text, unsigned length, int volumes[3]) {
    unsigned i = 0;
    for (int k = 0; k < 3; k++) {
        int value = 0, digits = 0;
        if (k > 0) {
            if (i >= length || text[i] != ' ') return 0;
            i++;
        }
        unsigned first = i;
        while (i < length && text[i] >= '0' && text[i] <= '9' && digits < 3) value = value * 10 + (text[i++] - '0'), digits++;
        if (!digits || value > 100 || (digits > 1 && text[first] == '0')) return 0; /* no sign, no leading zero */
        volumes[k] = value;
    }
    return i == length;
}

static void setVolumes(const int volumes[3]) {
    for (int k = 0; k < 3; k++) gMix.target[k] = gainOf(volumes[k]);
}

static void configure(void) {
    const char *check = host_getenv("PORT_ORACLE_MIX"), *fd = host_getenv("PORT_LIVE_MIX_FD");
    gMix.configured = 1;
    for (int k = 0; k < 3; k++) gMix.target[k] = gMix.from[k] = gMix.to[k] = UNITY;
    if (check != NULL) {
        /* "MUSIC,EFFECTS,SPEECH" or "MUSIC,EFFECTS,SPEECH,force", in percent */
        char text[32];
        int volumes[3];
        size_t length = strlen(check);
        const char *force = strstr(check, ",force");
        if (force != NULL && force[6] == '\0') length = (size_t)(force - check);
        if (length >= sizeof(text)) port_fatal("PORT_ORACLE_MIX: expected MUSIC,EFFECTS,SPEECH[,force]");
        memcpy(text, check, length);
        for (size_t i = 0; i < length; i++) text[i] = text[i] == ',' ? ' ' : text[i];
        if (!port_mixParse(text, (unsigned)length, volumes))
            port_fatal("PORT_ORACLE_MIX: expected MUSIC,EFFECTS,SPEECH[,force], each 0 to 100");
        gMix.check = 1;
        gMix.force = force != NULL;
        setVolumes(volumes);
        const char *out = host_getenv("PORT_ORACLE_MIX_OUT"), *real = host_getenv("PORT_ORACLE_MIX_REAL");
        if (out != NULL && (gMix.outFd = host_fileOpen(out, 1)) < 0) port_fatal("shadow mix: cannot open %s", out);
        if (real != NULL && (gMix.realFd = host_fileOpen(real, 1)) < 0) port_fatal("shadow mix: cannot open %s", real);
    } else if (fd != NULL) {
        gMix.fd = (int)port_parseUnsigned(fd);
    }
}

/* Read the messages that wait on the volume channel. The last one that is three volumes counts. */
static void receive(void) {
    char text[32];
    int volumes[3], length;
    while ((length = host_liveMix(gMix.fd, text, sizeof(text))) > 0) {
        if (port_mixParse(text, (unsigned)length, volumes)) setVolumes(volumes);
        else port_log("shadow mix: ignored a volume message that is not three values from 0 to 100");
    }
    if (length < 0) gMix.fd = -1; /* the launcher is gone: the volumes stay */
}

/* The shadow's RAM image starts again from game RAM. The kept outputs and the kinds of the voices stay. */
static void clearHeld(void) {
    for (unsigned i = 0; i < gMix.listCount; i++) gMix.held[gMix.list[i]] = gMix.listed[gMix.list[i]] = 0;
    gMix.listCount = 0;
}

static int allocate(void) {
    if (gMix.ram != NULL) return 1;
    gMix.ram = malloc(PORT_RAM_SIZE);
    gMix.snap = malloc(PORT_RAM_SIZE);
    gMix.held = calloc(GRANULES, 1);
    gMix.listed = calloc(GRANULES, 1);
    if (gMix.ram != NULL && gMix.snap != NULL && gMix.held != NULL && gMix.listed != NULL) return 1;
    free(gMix.ram);
    free(gMix.snap);
    free(gMix.held);
    free(gMix.listed);
    gMix.ram = gMix.snap = gMix.held = gMix.listed = NULL;
    if (gMix.check) port_fatal("shadow mix: no memory");
    port_log("shadow mix: no memory, so the volumes of Music, Effects and Speech stay at 100");
    return 0;
}

/* A failure of the shadow in play turns it off and plays the game's own output. In a check it stops the program. */
static void fail(const char *what, unsigned w0, unsigned w1) {
    if (gMix.check) port_fatal("shadow mix: %s (%08x %08x)", what, w0, w1);
    port_log("shadow mix: %s (%08x %08x). Music, Effects and Speech play at 100 until all three return to 100",
             what, w0, w1);
    gMix.failed = 1;
    gMix.on = 0;
    /* The game's own output plays from here, at 100: the next ramp starts there, also in the very next task. */
    for (int k = 0; k < 3; k++) gMix.from[k] = gMix.to[k] = UNITY;
    clearHeld();
    for (int i = 0; i < OUTPUTS; i++) gMix.outputs[i].size = 0;
}

static int unity(const int *gains) {
    return gains[0] == UNITY && gains[1] == UNITY && gains[2] == UNITY;
}

/* The gain of kind k at sample time t (t is not before the ramp's start). */
static int gainAt(int k, unsigned long long t) {
    unsigned long long elapsed = t - gMix.start[k];
    if (elapsed >= RAMP) return gMix.to[k];
    return gMix.from[k] + (int)((long long)(gMix.to[k] - gMix.from[k]) * (long long)elapsed / RAMP);
}

/* The share of the game's output at sample time t (t is not before the move's start). */
static int fadeAt(unsigned long long t) {
    unsigned long long elapsed = t - gMix.fadeStart;
    if (elapsed >= gMix.fadeLength) return gMix.fadeTo;
    return gMix.fadeFrom + (int)((long long)(gMix.fadeTo - gMix.fadeFrom) * (long long)elapsed / gMix.fadeLength);
}

/* 1 if kind k is at unity for every sample from time t on. */
static int steady(int k, unsigned long long t) {
    return gMix.to[k] == UNITY && (gMix.from[k] == UNITY || t - gMix.start[k] >= RAMP);
}

/* A task in which the shadow does not run, while it may run later: the kinds of the voices, the starts of sounds
   and the clock go on, so that a voice stolen before the shadow starts keeps the kind of its old sound. Reads only.
   With no memory for the kinds nothing is lost yet: the next task asks again, and the shadow does not start without. */
static void follow(const void *list, unsigned count) {
    const Acmd *commands = list;
    unsigned frames = 0;
    (void)port_mixTagVoices(gMix.clock);
    for (unsigned i = 0; i < count; i++) {
        unsigned w0 = commands[i].words.w0, w1 = commands[i].words.w1, opcode = w0 >> 24;
        if ((opcode == 1 && (w1 >> 28 & 1)) || (opcode == 5 && (w1 >> 30 & 1))) port_mixVoiceStart(w0);
        if (opcode == 13 && i + 1 < count && commands[i + 1].words.w0 >> 24 == 6) frames++;
    }
    gMix.clock += (unsigned long long)(frames ? frames : 4) * FRAME;
    gMix.followed++;
}

int port_mixTaskStart(const struct PortAudioMixer *real, const void *ucode, unsigned ucodeSize, const void *list,
                      unsigned count) {
    int was = gMix.on;
    if (!gMix.configured) configure();
    gMix.count++;
    for (int i = 0; i < OUTPUTS; i++)
        if (gMix.outputs[i].size && gMix.count - gMix.outputs[i].task > OUTPUT_AGE) gMix.outputs[i].size = 0;
    if (gMix.fd >= 0) receive();
    if (gMix.failed && unity(gMix.target)) gMix.failed = 0;
    /* A new target starts a ramp from the gain of this moment. After a failure the gains wait at unity. */
    int quiet = 1;
    for (int k = 0; k < 3; k++) {
        int target = gMix.failed ? UNITY : gMix.target[k];
        if (target != gMix.to[k]) {
            gMix.from[k] = gMix.failed ? UNITY : gainAt(k, gMix.clock);
            gMix.to[k] = target;
            gMix.start[k] = gMix.clock;
        }
        quiet &= steady(k, gMix.clock);
    }
    /* After a quiet task the player's sound moves to the game's output. A new volume turns the move back, and the game's
       share reaches 0 when the new ramp ends. A later change keeps that end, which is before the end of its own ramp. */
    if (was && !gMix.failed && !gMix.force && (quiet ? UNITY : 0) != gMix.fadeTo) {
        gMix.fadeFrom = fadeAt(gMix.clock);
        gMix.fadeTo = quiet ? UNITY : 0;
        gMix.fadeStart = gMix.clock;
        gMix.fadeLength = quiet ? FADE : RAMP;
    }
    gMix.on = !gMix.failed && (gMix.force || !quiet || (was && fadeAt(gMix.clock) != UNITY));
    if (gMix.on && !allocate()) gMix.on = 0;
    if (!gMix.on) {
        if (was) clearHeld();
        if (gMix.fd >= 0 || gMix.check) follow(list, count); /* no channel: the shadow can never run */
        return 0;
    }
    if (!was) {
        /* Start from the game's mixer: the high half of DMEM and the filter vector carry over between tasks. */
        gMix.mixer = *real;
        clearHeld();
        gMix.fadeFrom = gMix.fadeTo = 0;
    }
    memcpy(gMix.mixer.dmem, ucode, ucodeSize);
    /* A held granule that the CPU wrote since the last task takes the CPU's bytes. */
    const unsigned char *game = port_hostPtr(PORT_RAM_BASE);
    unsigned kept = 0;
    for (unsigned i = 0; i < gMix.listCount; i++) {
        unsigned g = gMix.list[i];
        if (gMix.held[g] && memcmp(game + g * 8, gMix.snap + g * 8, 8) != 0) {
            gMix.held[g] = 0;
            gMix.cpuWrites++;
        }
        if (!gMix.held[g]) {
            gMix.listed[g] = 0;
            continue;
        }
        gMix.list[kept++] = g;
    }
    gMix.listCount = kept;
    /* Without the kinds, Speech alone would change its volume: play the game's own output instead. */
    if (!port_mixTagVoices(gMix.clock)) {
        fail("no memory for the kinds of the voices", (unsigned)gMix.count, 0);
        follow(list, count);
        return 0;
    }
    gMix.frame = 0;
    gMix.afterInterleave = 0;
    gMix.outStart = gMix.outEnd = 0;
    gMix.tasks++;
    return 1;
}

static unsigned dmemWord(unsigned at) {
    return (unsigned)gMix.mixer.dmem[at] << 16 | (unsigned)gMix.mixer.dmem[at + 1] << 8 | gMix.mixer.dmem[at + 2];
}

/* The RAM ranges, below PORT_RAM_SIZE, that a command reads or writes (audiomixer.c, and sp.c for the MP3 state). */
static void ranges(unsigned w0, unsigned w1) {
    unsigned op = w0 >> 24, n = 0, count;
    switch (op) {
    case 1: /* A_ADPCM: its state, and the loop history of A_SETLOOP */
        gMix.ranges[n][0] = w0 & 0xffffff & ~7u, gMix.ranges[n++][1] = 32;
        if (!(w1 >> 28 & 1) && (w1 >> 28 & 2)) gMix.ranges[n][0] = dmemWord(0xffd) & ~7u, gMix.ranges[n++][1] = 32;
        break;
    case 3: gMix.ranges[n][0] = w1 & 0xffffff & ~7u, gMix.ranges[n++][1] = 80; break;  /* envelope state */
    case 5: gMix.ranges[n][0] = w0 & 0xffffff & ~7u, gMix.ranges[n++][1] = 16; break;  /* resampler state */
    case 14: gMix.ranges[n][0] = w1 & 0xffffff & ~7u, gMix.ranges[n++][1] = 8; break;  /* pole filter state */
    case 4: case 6: case 11:
        count = op == 11 ? w0 & 0xffff : (w0 >> 12) & 0xfff;
        gMix.ranges[n][0] = w1 & 0xffffff & ~7u, gMix.ranges[n++][1] = (count + 7) & ~7u;
        break;
    case 7: gMix.ranges[n][0] = dmemWord(0xff5) & ~7u, gMix.ranges[n++][1] = 0x440; break; /* the MP3 state */
    default: break;
    }
    gMix.rangeCount = n;
}

static void prepare(unsigned start, unsigned length) {
    const unsigned char *game = port_hostPtr(PORT_RAM_BASE);
    if (start >= PORT_RAM_SIZE) return;
    if (length > PORT_RAM_SIZE - start) length = PORT_RAM_SIZE - start;
    for (unsigned g = start / 8; g < (start + length + 7) / 8; g++) {
        if (!gMix.held[g]) memcpy(gMix.ram + g * 8, game + g * 8, 8);
    }
}

static int settle(unsigned start, unsigned length) {
    const unsigned char *game = port_hostPtr(PORT_RAM_BASE);
    if (start >= PORT_RAM_SIZE) return 1;
    if (length > PORT_RAM_SIZE - start) length = PORT_RAM_SIZE - start;
    for (unsigned g = start / 8; g < (start + length + 7) / 8; g++) {
        int differs = memcmp(gMix.ram + g * 8, game + g * 8, 8) != 0;
        if (differs && !gMix.listed[g]) {
            if (gMix.listCount == gMix.listCap) {
                unsigned cap = gMix.listCap ? 2 * gMix.listCap : 4096;
                unsigned *list = realloc(gMix.list, cap * sizeof(*list));
                if (list == NULL) return 0;
                gMix.list = list;
                gMix.listCap = cap;
            }
            gMix.list[gMix.listCount++] = g;
            gMix.listed[g] = 1;
        }
        gMix.held[g] = (unsigned char)differs;
    }
    return 1;
}

/* Scale the samples of kind k that play from sample time t on. */
static void scale(unsigned char *samples, unsigned bytes, int k, unsigned long long t) {
    for (unsigned i = 0; i < bytes; i += 2) {
        int gain = gainAt(k, t + i / 2);
        int x = (int16_t)((unsigned)samples[i] << 8 | samples[i + 1]);
        int y = (int)(((long long)x * gain + 0x4000) >> 15);
        y = y < -32768 ? -32768 : y > 32767 ? 32767 : y;
        samples[i] = (unsigned char)((unsigned)y >> 8);
        samples[i + 1] = (unsigned char)y;
    }
}

/* The MP3 commands of sp.c's mp3Command, on the shadow: 8 names the state, 7 decodes a block into the private copy. */
static enum AudioResult mp3(const void *ucode, unsigned w0, unsigned w1) {
    unsigned char *dmem = gMix.mixer.dmem;
    if (w0 >> 24 == 8) {
        if ((w1 & 7) || w1 > PORT_RAM_SIZE - 0x440) return AUDIO_RANGE;
        dmem[0xff4] = 0, dmem[0xff5] = w1 >> 16, dmem[0xff6] = w1 >> 8, dmem[0xff7] = w1;
        return AUDIO_OK;
    }
    unsigned state = dmemWord(0xff5), end = port_audioRamEnd(w1), rotation = w0 & 0xffffff;
    if ((unsigned)(uintptr_t)ucode - PORT_RAM_BASE > PORT_RAM_SIZE - 0xb50 || (w1 & 7) || w1 > end ||
        end - w1 < BLOCK || (state & 7) || state > PORT_RAM_SIZE - 0x440 || rotation > 30 || (rotation & 1))
        return AUDIO_RANGE;
    memcpy(gMix.block, port_hostPtr(PORT_RAM_BASE + w1), BLOCK);
    port_audioMp3Block(dmem, ucode, gMix.ram + state, gMix.block, rotation);
    return AUDIO_OK;
}

void port_mixBefore(const void *ucode, unsigned w0, unsigned w1, unsigned nextOpcode) {
    unsigned opcode = w0 >> 24;
    unsigned char saved[INPUT_BYTES];
    int kind = -1;
    enum AudioResult result;
    if (!gMix.on) return;
    unsigned long long time = gMix.clock + (unsigned long long)gMix.frame * FRAME; /* this frame's first sample */
    /* The task's output: the saves after A_INTERLEAVE (n_alAudioFrame), one after the other. */
    if (opcode == 6 && gMix.afterInterleave && w1 < PORT_RAM_SIZE) {
        unsigned end = w1 + ((w0 >> 12) & 0xfff);
        if (gMix.outEnd == 0) gMix.outStart = w1;
        if (end > gMix.outEnd) gMix.outEnd = end;
    }
    gMix.afterInterleave = opcode == 13 && nextOpcode == 6;
    ranges(w0, w1);
    for (unsigned i = 0; i < gMix.rangeCount; i++) prepare(gMix.ranges[i][0], gMix.ranges[i][1]);
    /* The start of a sound: the ADPCM decoder or the resampler with A_INIT (a stolen voice's new sound). */
    if ((opcode == 1 && (w1 >> 28 & 1)) || (opcode == 5 && (w1 >> 30 & 1))) port_mixVoiceStart(w0);
    if (opcode == 3) {
        enum MixKind tag = port_mixKindOf(w1, time);
        gMix.envelopes[tag]++;
        if (tag != MIX_UNTAGGED && !steady((int)tag, time)) {
            kind = (int)tag;
            memcpy(saved, gMix.mixer.dmem + INPUT, INPUT_BYTES);
            scale(gMix.mixer.dmem + INPUT, INPUT_BYTES, kind, time);
        }
    }
    if (opcode == 7 || opcode == 8) {
        result = mp3(ucode, w0, w1);
    } else if ((opcode == 4 || opcode == 11) && w1 >= PORT_RAM_SIZE) {
        unsigned start = w1 & ~7u, end = port_audioRamEnd(w1);
        result = end <= start ? AUDIO_RANGE :
            port_audioCommand(&gMix.mixer, port_hostPtr(PORT_RAM_BASE + start), end - start, w0, w1 - start, nextOpcode);
        /* A stereo stream loads its decoded samples straight into the main bus, with no envelope command
           (mp3player.c). Scale them where they arrive: a load from the stream's decode ring. */
        unsigned ring, ringEnd;
        if (result == AUDIO_OK && opcode == 4 && port_mixStreamStereo() && port_mixStreamRing(&ring, &ringEnd) &&
            w1 >= ring && w1 < ringEnd && !steady(MIX_SPEECH, time)) {
            unsigned count = (((w0 >> 12) & 0xfff) + 7) & ~7u, to = (INPUT + (w0 & 0xfff)) & ~7u;
            /* The load's first sample in the block: the rest of a block after the end of the ring comes second. */
            unsigned dest = w0 & 0xfff, first = dest >= STEREO_LEFT ? (dest - STEREO_LEFT) % INPUT_BYTES / 2 : 0;
            if (count && to + count <= 0xfa0) scale(gMix.mixer.dmem + to, count, MIX_SPEECH, time + first);
            gMix.stereoLoads++;
        }
    } else {
        result = port_audioCommand(&gMix.mixer, gMix.ram, PORT_RAM_SIZE, w0, w1, nextOpcode);
    }
    if (kind >= 0) memcpy(gMix.mixer.dmem + INPUT, saved, INPUT_BYTES);
    if (result != AUDIO_OK) fail("a command failed", w0, w1);
    /* The synthesizer's frame ends with A_INTERLEAVE and the save of the output (n_alAudioFrame). */
    if (opcode == 13 && nextOpcode == 6) gMix.frame++;
}

void port_mixAfter(unsigned w0, unsigned w1) {
    if (!gMix.on) return;
    if (w0 >> 24 == 7) {
        gMix.mp3Blocks++;
        /* The last eight bytes of the block are the CPU's (audiomp3.h). */
        if (memcmp(gMix.block, port_hostPtr(PORT_RAM_BASE + w1), BLOCK - 8) != 0) gMix.mp3Mismatch++;
    }
    for (unsigned i = 0; i < gMix.rangeCount; i++) {
        if (!settle(gMix.ranges[i][0], gMix.ranges[i][1])) {
            fail("no memory for the held list", w0, w1);
            return;
        }
    }
}

void port_mixTaskEnd(void) {
    const unsigned char *game = port_hostPtr(PORT_RAM_BASE);
    unsigned live = 0;
    if (!gMix.on) return;
    unsigned long long first = gMix.clock; /* the time of the task's first sample */
    /* A task without frames still moves the clock by one task's worth, so that no ramp can stop. */
    gMix.clock += (unsigned long long)(gMix.frame ? gMix.frame : 4) * FRAME;
    gMix.frames += gMix.frame;
    for (unsigned i = 0; i < gMix.listCount; i++) {
        unsigned g = gMix.list[i];
        if (gMix.held[g]) {
            memcpy(gMix.snap + g * 8, game + g * 8, 8);
            live++;
        }
    }
    if (live > gMix.maxHeld) gMix.maxHeld = live;
    if (gMix.listCount > gMix.maxList) gMix.maxList = gMix.listCount;
    /* Keep what the player hears of this task's output until the audio manager plays it. */
    unsigned start = gMix.outStart, size = gMix.outEnd - gMix.outStart;
    if (gMix.outEnd == 0 || size > OUTPUT_BYTES || gMix.outEnd > PORT_RAM_SIZE) return;
    /* the slot of the same buffer, else a free slot, else the oldest output */
    int slot = -1, oldest = 0;
    for (int i = 0; i < OUTPUTS && slot < 0; i++)
        if (gMix.outputs[i].size && gMix.outputs[i].start == start) slot = i;
    for (int i = 0; i < OUTPUTS && slot < 0; i++)
        if (!gMix.outputs[i].size) slot = i;
    for (int i = 1; i < OUTPUTS; i++)
        if (gMix.outputs[i].task < gMix.outputs[oldest].task) oldest = i;
    if (slot < 0) slot = oldest;
    gMix.outputs[slot].start = start;
    gMix.outputs[slot].size = size;
    gMix.outputs[slot].task = gMix.count;
    memcpy(gMix.outputs[slot].game, game + start, size);
    for (unsigned i = 0; i < size; i++) {
        unsigned a = start + i;
        gMix.outputs[slot].heard[i] = gMix.held[a / 8] ? gMix.ram[a] : game[a];
    }
    /* During the move to the game's output, each sample (big-endian, four bytes a stereo frame in time order) takes
       its share of the game's sample. */
    for (unsigned i = 0; i + 1 < size; i += 2) {
        int share = fadeAt(first + i / 4);
        if (share == 0) continue;
        unsigned char *heard = gMix.outputs[slot].heard + i;
        int s = (int16_t)(heard[0] << 8 | heard[1]), r = (int16_t)(game[start + i] << 8 | game[start + i + 1]);
        int x = s + (int)((long long)(r - s) * share / UNITY);
        heard[0] = (unsigned char)((unsigned)x >> 8), heard[1] = (unsigned char)x;
    }
}

const void *port_mixHeard(const void *buf, unsigned size) {
    if (buf == NULL || size == 0 || size > sizeof(gMix.heard)) return buf;
    unsigned start = (unsigned)(uintptr_t)buf - PORT_RAM_BASE;
    const unsigned char *game = port_hostPtr(PORT_RAM_BASE);
    const void *heard = buf;
    int kept = 0;
    for (int i = 0; i < OUTPUTS && start < PORT_RAM_SIZE; i++) {
        /* the kept output of this buffer, if the game's bytes are still those of its task */
        if (gMix.outputs[i].size && gMix.outputs[i].start == start && size <= gMix.outputs[i].size &&
            size <= PORT_RAM_SIZE - start && !memcmp(game + start, gMix.outputs[i].game, size)) {
            heard = gMix.outputs[i].heard;
            gMix.outputs[i].size = 0; /* played */
            gMix.keptPlays++;
            kept = 1;
            break;
        }
    }
    if (!kept && gMix.ram != NULL && (gMix.on || gMix.force)) {
        for (unsigned i = 0; i < size; i++) {
            unsigned a = start + i, g = a / 8;
            /* a held granule, unless the CPU wrote it after the task */
            int shadow = a < PORT_RAM_SIZE && gMix.held[g] && !memcmp(game + g * 8, gMix.snap + g * 8, 8);
            gMix.heard[i] = shadow ? gMix.ram[a] : game[a];
        }
        heard = gMix.heard;
    }
    if (gMix.outFd >= 0) host_fileWrite(gMix.outFd, heard, size);
    if (gMix.realFd >= 0) host_fileWrite(gMix.realFd, buf, size);
    return heard;
}

void port_mixListStats(unsigned *entries, unsigned *granules) {
    unsigned char *seen = gMix.listCount ? calloc(GRANULES, 1) : NULL;
    *entries = gMix.listCount;
    *granules = 0;
    if (seen == NULL) return;
    for (unsigned i = 0; i < gMix.listCount; i++) {
        *granules += !seen[gMix.list[i]];
        seen[gMix.list[i]] = 1;
    }
    free(seen);
}

void port_mixReport(void) {
    unsigned long long steals, reuses, starts, deadlines;
    if (!gMix.check) return;
    port_mixTagCounts(&steals, &reuses, &starts, &deadlines);
    fprintf(stderr, "shadow mix: tasks=%llu envelopes music=%llu effects=%llu speech=%llu untagged=%llu "
            "mp3_blocks=%llu mp3_mismatch=%llu cpu_writes=%llu max_held_granules=%llu stereo_loads=%llu "
            "frames=%llu steals=%llu steal_starts=%llu steal_limits=%llu kept_plays=%llu followed=%llu reuses=%llu "
            "max_list=%llu\n",
            gMix.tasks, gMix.envelopes[MIX_MUSIC], gMix.envelopes[MIX_EFFECTS], gMix.envelopes[MIX_SPEECH],
            gMix.envelopes[MIX_UNTAGGED], gMix.mp3Blocks, gMix.mp3Mismatch, gMix.cpuWrites, gMix.maxHeld,
            gMix.stereoLoads, gMix.frames, steals, starts, deadlines, gMix.keptPlays, gMix.followed, reuses, gMix.maxList);
    fflush(stderr);
}
