/*
 * The SDK's RSP task calls and audio interface, for the host. Written from the libultra manual pages of
 * osSpTaskStart, osSpTaskYield and osAiSetNextBuffer. Run enabled audio and graphics tasks before
 * posting their hardware completion events. AI accepts completed audio buffers for capture.
 */
#include <ultra64.h>

#include "port/os.h"
#include "conker/mp3.h"
#include "audiomp3.h"
#include "avout.h"
#include "picture.h"
#include "picturehash.h"
#include "port/audiomixer.h"
#include "port/host.h"
#include "port/memory.h"
#include "port/mixshadow.h"
#include "port/oracle.h"
#include <string.h>
#include <stdint.h>
/* The SDK's IO_READ and IO_WRITE, with PORT_H (port/memory.h). */
#undef IO_READ
#undef IO_WRITE
#define IO_READ PORT_IO_READ
#define IO_WRITE PORT_IO_WRITE

/* The display-list walks of the game and of the port step 8 bytes per command, as the N64 does. A compiler that lays
   out bit-fields as MSVC does (the MinGW default) makes Gfx 16 bytes. */
_Static_assert(sizeof(Gfx) == 8, "Gfx must be 8 bytes: build with -mno-ms-bitfields on the MinGW target");
_Static_assert(sizeof(Vtx) == 16, "Vtx must be 16 bytes");

static OSTask *gTask;
u32 port_spNextRetrace, port_spTaskRetrace; /* the later controller read (port/include/port/os.h) */
int port_spTaskWanted, port_spIdleWanted;
u64 port_spIdleAt;

void osSpTaskLoad(OSTask *task) {
    gTask = task;
}

void osSpTaskStartGo(OSTask *task) {
    gTask = task;
    /* The RSP consumes the list and its mutable vertices when the game
       starts the task. The scheduler delivers the completion events later. */
    if (task->t.type == M_GFXTASK) {
        if (port_spTaskWanted) { /* the later controller read (cont.c) */
            port_spTaskRetrace = port_spNextRetrace;
            port_spTaskWanted = 0;
        }
        port_pictureTask(task);
        port_pictureHashTask(); /* PORT_PICTURE_HASH; nothing when it is not set */
    }
}

void osSpTaskYield(void) {
}

OSYieldResult osSpTaskYielded(OSTask *task) {
    (void)task;
    return 0;
}

int port_rspPending(void) {
    return gTask != NULL;
}

/* A few sound operands are linked game globals above the emulated 8 MiB.
   Limit each access to the specific object that the game passes to the DSP. */
extern StreamVoice gStreamVoice __attribute__((weak));

static unsigned audioRamEnd(unsigned address) {
    if (address < PORT_RAM_SIZE) return PORT_RAM_SIZE;
    if (&gStreamVoice == NULL) return 0;
    unsigned start = (unsigned)(uintptr_t)gStreamVoice.fccoef - PORT_RAM_BASE;
    if (address - start < sizeof(gStreamVoice.fccoef)) return start + sizeof(gStreamVoice.fccoef);
    if (gStreamVoice.decoder) {
        start = (unsigned)(uintptr_t)gStreamVoice.decoder->outBuf - PORT_RAM_BASE;
        if (address - start < sizeof(gStreamVoice.decoder->outBuf)) return start + sizeof(gStreamVoice.decoder->outBuf);
    }
    return 0;
}

unsigned port_audioRamEnd(unsigned address) {
    return audioRamEnd(address);
}

/* The overlay reads its entire 0xb50-byte data image. The game tells rspboot
   to copy only the first 0x800 bytes. The overlay table also needs to fit in game RAM. */
static enum AudioResult mp3Command(struct PortAudioMixer *mixer, const OSTask_t *task,
                                   unsigned w0, unsigned w1) {
    unsigned addr = w1;
    if (w0 >> 24 == 8) {
        if ((addr & 7) || addr > PORT_RAM_SIZE - 0x440) return AUDIO_RANGE;
        mixer->dmem[0xff4] = 0;
        mixer->dmem[0xff5] = addr >> 16;
        mixer->dmem[0xff6] = addr >> 8;
        mixer->dmem[0xff7] = addr;
        return AUDIO_OK;
    }
    unsigned state = (unsigned)mixer->dmem[0xff5] << 16 |
                     (unsigned)mixer->dmem[0xff6] << 8 | mixer->dmem[0xff7];
    unsigned end = audioRamEnd(addr);
    unsigned rotation = w0 & 0xffffff;
    if ((unsigned)(uintptr_t)task->ucode_data - PORT_RAM_BASE > PORT_RAM_SIZE - 0xb50 || (addr & 7) ||
        addr > end || end - addr < 0x488 || (state & 7) || state > PORT_RAM_SIZE - 0x440 ||
        rotation > 30 || (rotation & 1)) return AUDIO_RANGE;
    port_audioMp3Block(mixer->dmem, (const unsigned char *)task->ucode_data, (unsigned char *)port_hostPtr(PORT_RAM_BASE + state),
                       (unsigned char *)port_hostPtr(PORT_RAM_BASE + addr), rotation);
    return AUDIO_OK;
}

static void runAudioTask(const OSTask_t *task) {
    static struct PortAudioMixer mixer;
    static unsigned taskNumber;
    unsigned index, count = task->data_size / sizeof(Acmd);
    const Acmd *commands = (const Acmd *)task->data_ptr;
    const char *enabled = host_getenv("PORT_AUDIO_MIXER");
    if (!enabled || strcmp(enabled, "1")) return;
    if (task->ucode_data_size != 0x800 || task->ucode_data == NULL ||
        !commands || !count || task->data_size % sizeof(Acmd)) {
        port_fatal("audio mixer: invalid task %u (ucode data %u bytes, list %u bytes)",
                   taskNumber, (unsigned)task->ucode_data_size, (unsigned)task->data_size);
    }
    /* rspboot replaces the low half of DMEM at every task. */
    memcpy(mixer.dmem, task->ucode_data, task->ucode_data_size);
    /* The shadow mix of the Music, Effects and Speech volumes (mixshadow.c). It reads the game's
       data and writes only its own memory, so this mixer, game RAM and the game's output stay the same. */
    int shadow = port_mixTaskStart(&mixer, task->ucode_data, task->ucode_data_size, commands, count);
    for (index = 0; index < count; index++) {
        unsigned w0 = commands[index].words.w0, w1 = commands[index].words.w1;
        unsigned nextOpcode = index + 1 < count ? commands[index + 1].words.w0 >> 24 : 0xff;
        unsigned opcode = w0 >> 24;
        enum AudioResult result;
        /* mp3player.c masks its CPU-built coefficient pointer to 24 bits.
           Identify the stream's coefficient/state pair before restoring the
           high address bits of the native link. Other tables reside in RAM. */
        if (opcode == 11 && nextOpcode == 14 && &gStreamVoice != NULL) {
            unsigned table = (unsigned)(uintptr_t)gStreamVoice.fccoef - PORT_RAM_BASE;
            unsigned state = (unsigned)(uintptr_t)gStreamVoice.fstate - PORT_RAM_BASE;
            if (w1 == (table & 0xffffff) && commands[index+1].words.w1 == (state & 0xffffff)) w1 = table;
        }
        if (shadow) port_mixBefore(task->ucode_data, w0, w1, nextOpcode);
        if (opcode == 7 || opcode == 8) {
            result = mp3Command(&mixer, task, w0, w1);
        } else if ((opcode == 4 || opcode == 11) && w1 >= PORT_RAM_SIZE) {
            /* The native linker may put a CPU-owned table or MP3 ring above
               the RSP's address mask. Resolve the game pointer before DMA. */
            unsigned start = w1 & ~7u;
            unsigned end = audioRamEnd(w1);
            result = end <= start ? AUDIO_RANGE :
                port_audioCommand(&mixer, (unsigned char *)port_hostPtr(PORT_RAM_BASE + start), end - start,
                                  w0, w1 - start, nextOpcode);
        } else {
            result = port_audioCommand(&mixer, (unsigned char *)port_hostPtr(PORT_RAM_BASE), PORT_RAM_SIZE,
                                       w0, w1, nextOpcode);
        }
        if (result != AUDIO_OK) {
            const char *reason = result == AUDIO_OPCODE ? "unsupported opcode" :
                                 result == AUDIO_RANGE ? "operand out of range" :
                                 result == AUDIO_FILTER_MODE ? "unsupported pole filter mode" : "unaligned mixer vector";
            port_fatal("audio mixer: task %u command %u/%u: %s %u (%08x %08x)",
                       taskNumber, index, count, reason, w0 >> 24, w0, w1);
        }
        if (shadow) port_mixAfter(w0, w1);
    }
    if (shadow) port_mixTaskEnd();
    taskNumber++;
}

void port_rspFinish(void) {
    OSTask *task = gTask;
    gTask = NULL;
    if (task->t.type == M_AUDTASK) {
        runAudioTask(&task->t);
        if (port_avAudioTaskDone != NULL)
            port_avAudioTaskDone(); /* the AV check's played audio (avout.c) */
    }
    port_postEvent(OS_EVENT_SP);
    if (task->t.type == M_GFXTASK) {
        port_postEvent(OS_EVENT_DP);
    }
}

/* The AI clocks samples at the video clock divided by an integer. The sequencer
   uses the achieved rate to turn its event times into sample positions. */
static u32 aiSampleRate;
static int liveAudioFd = -1;
/* The AI length counts queued samples while the game has a live audio path: until native movie version 6, a live
   audio channel (PORT_LIVE_AUDIO_FD), and from version 6 the mixer (PORT_AUDIO_MIXER), with or without a channel. */
static int liveAudioPath;
static int liveDeviceAhead;
/* Queued stereo sample frames in units of 1/60 frame. Keep the fraction when the US
   VI clocks the DMA so repeated retraces do not round away the drift. */
static u32 liveQueued60;

/* Native movie version 6 (AUDIO_VERSION, port/oracle/native_movie.py) records the device byte that the game uses.
   The sound helper sends 1 when the host's device holds more than 50 ms and 0 when it holds less than 16.7 ms
   (port/tools/live_audio.py). The byte decides short audio frames (port_liveAiRetrace), so it changes the game.
   Each change that the game uses is the ordinal of its AI buffer (counted from 0 at boot). The game sends the
   changes since the last pad read after each movie state (port/src/platform/cont.c). The launcher's answer decides where the
   byte comes from until the next read: the helper (command 1, live play) or the changes of the recording (command 3,
   a replay). Until the first pad read the byte is 0, in a recording and in its replay. */
static int liveDeviceMovie = -1;   /* -1 not decided yet, 0 no, 1 a version 6 movie */
static int liveDeviceLive;         /* 1 after command 1: the helper's byte */
static int liveSocketAhead;        /* the helper's last byte */
static u32 liveAiBuffers;          /* the AI buffers since boot */
static u32 liveScript[PORT_DEVICE_CHANGES_MAX];
static unsigned liveScriptHead, liveScriptCount;
static u32 liveChanges[PORT_DEVICE_CHANGES_MAX];
static unsigned liveChangeCount;

int port_liveDeviceMovie(void) {
    if (liveDeviceMovie < 0)
        liveDeviceMovie = host_getenv("PORT_LIVE_MOVIE") != NULL && port_movieVersion() >= PORT_AUDIO_VERSION;
    return liveDeviceMovie;
}

const u32 *port_liveDeviceChanges(unsigned *count) {
    *count = liveChangeCount;
    liveChangeCount = 0;
    return liveChanges;
}

void port_liveDeviceAnswer(int live, const u32 *changes, unsigned count) {
    unsigned i;
    liveDeviceLive = live;
    if (count > PORT_DEVICE_CHANGES_MAX - liveScriptCount)
        port_fatal("movie device changes: more than %u waiting", PORT_DEVICE_CHANGES_MAX);
    for (i = 0; i < count; i++)
        liveScript[(liveScriptHead + liveScriptCount++) % PORT_DEVICE_CHANGES_MAX] = changes[i];
}

/* The byte that buffer `ordinal` uses. A change of the recording whose buffer is already past still applies, so that
   the changes that the game reports differ from the recording's and the launcher stops the replay. */
static int deviceByte(u32 ordinal) {
    int byte = liveDeviceAhead;
    if (!port_liveDeviceMovie())
        return liveSocketAhead;
    if (liveDeviceLive)
        byte = liveSocketAhead;
    else {
        while (liveScriptCount && liveScript[liveScriptHead] <= ordinal) {
            byte = !byte;
            liveScriptHead = (liveScriptHead + 1) % PORT_DEVICE_CHANGES_MAX;
            liveScriptCount--;
        }
    }
    if (byte != liveDeviceAhead) {
        if (liveChangeCount == PORT_DEVICE_CHANGES_MAX)
            port_fatal("movie device changes: more than %u between two pad reads", PORT_DEVICE_CHANGES_MAX);
        liveChanges[liveChangeCount++] = ordinal;
    }
    return byte;
}

void port_liveAiRetrace(void) {
    if (liveAudioPath) {
        liveQueued60 = liveQueued60 > aiSampleRate ? liveQueued60 - aiSampleRate : 0;
        u32 remaining = liveQueued60 / 60;
        /* At 249 remaining frames the US manager synthesizes a short buffer.
           Device backpressure uses the same correction as nominal AI drift. */
        if (liveDeviceAhead && remaining < 249)
            remaining = 249;
        IO_WRITE(AI_LEN_REG, remaining * 4);
    }
}

s32 osAiSetFrequency(u32 frequency) {
    u32 clock = VI_NTSC_CLOCK;
    u32 divisor, bitRate;
    if (frequency == 0) {
        return -1;
    }
    if (osTvType == OS_TV_PAL) {
        clock = VI_PAL_CLOCK;
    } else if (osTvType == OS_TV_MPAL) {
        clock = VI_MPAL_CLOCK;
    }
    divisor = (u32)((f32)clock / (f32)frequency + 0.5f);
    if (divisor < AI_MIN_DAC_RATE) {
        return -1;
    }
    bitRate = (u8)(divisor / 66);
    if (bitRate > AI_MAX_BIT_RATE) {
        bitRate = AI_MAX_BIT_RATE;
    }
    IO_WRITE(AI_DACRATE_REG, divisor - 1);
    IO_WRITE(AI_BITRATE_REG, bitRate - 1);
    IO_WRITE(AI_CONTROL_REG, AI_CONTROL_DMA_ON);
    const char *fd = host_getenv("PORT_LIVE_AUDIO_FD");
    const char *mixer = host_getenv("PORT_AUDIO_MIXER");
    liveAudioFd = fd ? (int)port_parseUnsigned(fd) : -1;
    liveAudioPath = liveAudioFd >= 0 ||
                    (port_movieVersion() >= PORT_AUDIO_VERSION && mixer != NULL && strcmp(mixer, "1") == 0);
    aiSampleRate = clock / divisor;
    return (s32)aiSampleRate;
}

s32 osAiSetNextBuffer(void *buf, u32 size) {
    /* What the player hears: the shadow mix's bytes of this buffer, or the buffer itself (mixshadow.c). */
    const void *heard = port_mixHeard(buf, size);
    if (liveAudioPath && buf && size && size <= 0x40000 && !(size & 3)) {
        /* AI holds a playing and a pending DMA; never accumulate more than
           two maximum-sized DMAs if the producer outruns the VI clock. */
        const u32 limit = 2 * (0x40000 / 4) * 60;
        liveQueued60 += (size / 4) * 60;
        if (liveQueued60 > limit) liveQueued60 = limit;
        IO_WRITE(AI_LEN_REG, (liveQueued60 / 60) * 4);
        if (liveAudioFd >= 0)
            liveSocketAhead = host_liveAudio(liveAudioFd, aiSampleRate, heard, size, liveSocketAhead);
        liveDeviceAhead = deviceByte(liveAiBuffers++);
    }
    return 0;
}

u32 osAiGetLength(void) {
    return liveAudioPath ? IO_READ(AI_LEN_REG) : 0;
}

u32 osAiGetStatus(void) {
    return 0;
}
