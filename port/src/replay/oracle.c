/*
 * The port side of the oracle (port/oracle/README.md). Set PORT_ORACLE_REPLAY to a recording and
 * PORT_ORACLE_OUT to the file to write.
 *
 * The sync point. The main thread receives from gGameMesgQueue at the top of game_processMessage, and only
 * there, so the receive after a pass that handled message 1 is the point right after the recorder's
 * dyn_orSync. The platform sees it in osRecvMesg (port_beforeRecv) without an edit of mainloop.c. There the
 * port writes a STATE record with the values of the state list (port_stateRead, which port/tools/genstate.py
 * writes from state.us.tsv). Flag bit 0 says whether game_updateFrameTiming ran. The port cannot see the call,
 * so it uses a change of gTotalTicks, which that function advances.
 *
 * Replay. The main thread's PADS records give the controller reads (port_oraclePads, from
 * osContGetReadData) in order. Each message type that the main thread receives is compared with the next MSG
 * record. The first difference is logged. While they agree, the main thread gets the record's gFrameTicks.
 *
 * VALUE records. The port runs the code that computes the results of VALUE sources 1 to 5 and 10 to 12, so it
 * compares each of its reads with the recording's next read of these sources (port/src/replay/oraclevalue.c): same
 * source and value, in the same order, and the same count in each logic frame. The link wraps the functions of
 * sources 1, 4, 10, 11 and 12 (-Wl,--wrap in CMakeLists.txt). For sources 2, 3 and 5, dynamicsound.c calls the
 * functions itself, so three port edits there rename the bodies, and this file defines the functions.
 * A difference stops the run with a line that names the logic frame, the read and both values
 * (port/oracle/README.md, "VALUE records in the port").
 *
 * STALE records. Where the original reads a local that its code never writes, a counted port edit calls
 * port_staleBytes. In replay it gives the bytes of the recording's next STALE record (port/oracle/README.md,
 * "Stale stack values").
 *
 * Heap refusals. Two counted port edits of heap_alloc call port_heapRefuses at its mode 1 threshold test and
 * port_heapExhausted where its free-list search finds no block. In replay the first refuses exactly the calls of
 * the reference's heap refusal list (PORT_ORACLE_HEAP_REFUSALS, port/src/replay/heaprefusal.h) and lets every other call
 * go on, and the second stops the run by name (port/oracle/README.md, "Heap refusals").
 * Without a list, a call that the game's threshold rule refuses stops the run by name.
 *
 * The output is a recording of format version 2, mode 1 (the output of a replay; mode 2 for a development
 * replay, devreplay.h): the header, the type codes, the STATE and STALE records and END. The port writes it when
 * it stops: at a trap stub, a fatal error, or after PORT_ORACLE_FRAMES logic frames. port/tools/orccompare.py
 * reports the first difference with the recording.
 */
#include "avout.h"
#include "devreplay.h"
#include <limits.h>
#include <ultra64.h>
#include <n_libaudio.h>

#include "port/host.h"
#include "port/oracle.h"
#include "oraclevalue.h"
#include "heaprefusal.h"
#include "audiocalls.h"
#include "conker/audio.h"
#include "port/romdata.h"
#include "port/os.h"
#include "port/mixshadow.h"

extern OSMesgQueue gGameMesgQueue;
extern s32 gTotalTicks;
extern s32 gFrameTicks;
extern const unsigned port_stateCount;
extern const unsigned port_stateCrc;
extern const unsigned char port_stateTypes[];
void port_stateRead(u32 *values, u32 *masks);
extern u32 port_stateValues[], port_stateMasks[];

#define FIXED_WORDS 48
#define MAIN_THREAD 3
enum { K_MSG = 1, K_PADS = 2, K_STATE = 6, K_VALUE = 7, K_DATA = 8, K_STALE = 11, K_END = 255 };
enum { H_MAGIC, H_VERSION, H_HEADER_WORDS, H_STATUS, H_GAME_VERSION, H_SCENARIO, H_LEVEL, H_SPAWN,
       H_FRAMES_REQUESTED, H_FRAMES_RUN, H_INPUT_CRC, H_STATE_CRC, H_STATE_COUNT, H_RECORD_COUNT, H_BODY_WORDS,
       H_DROPS = 17, H_MODE = 31, H_REPLAY_OF_CRC = 32, H_HEAP_ALLOC_FAILURES = 36, H_SOUND_ALLOC_FAILURES = 37 };

/* host_fileRead returns a signed byte count. Keep every transfer representable. */
#define MAX_FILE_WORDS ((u32)INT_MAX / (u32)sizeof(u32))
static u32 *gIn; /* host storage, outside the program image (ADR 0012) */
static u32 gInWords, gInCrc;
static u32 *gOut;
static u32 gOutWords, gOutRecords, gOutCapacity;
static int gActive, gDone;
static const char *gOutPath;
static u32 gPadsAt, gMsgAt; /* the next main-thread PADS and MSG records of the recording (word index) */
static u32 gBootPadsAt;     /* the first main-thread PADS record: its error bytes give the boot answer */
static u32 gEepromAt, gEepromReads; /* the next EEPROM DATA record (word index, 0: none) and the reads checked */
static u32 gStates, gFramesMax;
static int gHaveMsg, gMsgDiffer;
static s16 gLastType;
static s32 gLastTotalTicks;
static OracleValues gValues;
static u32 gValueReads; /* the compared reads, all equal */
static OracleStale gStale;
static u32 gStaleReads; /* the stale reads that the recording gave */
static HeapRefusals gHeapRefusals; /* the reference's heap refusal list (empty without PORT_ORACLE_HEAP_REFUSALS) */
static u32 *gHeapRefusalList;

/* A541 holds (oracle word index, audio frame count) pairs. A542 adds the pre-queue AI length in
 * bytes and the expected number of samples for each audio dispatch. */
#define AUDIO_TIMING_MAGIC 0x31343541u
#define AUDIO_TIMING_INPUT_MAGIC 0x32343541u
#define AUDIO_TIMING_START 0x80000000u
#define AUDIO_TIMING_TABLES 0x40000000u
#define AUDIO_TIMING_FIRST_CLIENT 0xC0000000u
#define AUDIO_TIMING_POSITION 0x3FFFFFFFu
enum { AUDIO_TIMING_HEADER = 3 };
static u32 *gAudioTiming; /* boundary pairs followed by optional AI input pairs */
static u32 gAudioTimingCount, gAudioTimingNext;

/* ACP1 records completed synth dispatches at main-thread calls and partial dispatches at STATE. ACP2 also
   records them at the sequencer calls, ACP3 at the sound_stop calls too, ACP4 at the stores of
   gReleaseRawBanksPending too, ACP5 at the masked sections of the sound player too, and ACP6 at each return of 1
   from sound_isPlaying too (audiocalls.h). */
static AudioCall *gAudioCallRecords;
static AudioCalls gAudioCalls;

static void loadAudioCalls(const char *path) {
    u32 header[3];
    u8 extra;
    char why[160];
    int fd = host_fileOpen(path, 0);
    if (gAudioTimingCount == 0 || fd < 0 || host_fileRead(fd, header, sizeof(header)) != sizeof(header) ||
        (header[0] != ACALL_MAGIC1 && header[0] != ACALL_MAGIC2 && header[0] != ACALL_MAGIC3 &&
         header[0] != ACALL_MAGIC4 && header[0] != ACALL_MAGIC5 && header[0] != ACALL_MAGIC6) ||
        header[1] != gInCrc || header[2] == 0 ||
        header[2] > gInWords || header[2] > MAX_FILE_WORDS / 4) {
        port_fatal("audio calls: invalid header or missing audio timing");
    }
    u32 bytes = header[2] * sizeof(AudioCall);
    gAudioCallRecords = host_bufAlloc(bytes);
    if (host_fileRead(fd, gAudioCallRecords, bytes) != (int)bytes || host_fileRead(fd, &extra, 1) != 0) {
        port_fatal("audio calls: incomplete recording");
    }
    host_fileClose(fd);
    if (acall_init(&gAudioCalls, header[0], gAudioCallRecords, header[2], gFramesMax,
                   gAudioTiming[2 * gAudioTimingCount - 1], why, sizeof(why))) {
        port_fatal("%s", why);
    }
}

static void beforeAudioCall(unsigned kind, unsigned argument) {
    const AudioCall *call;
    char why[160];
    if (gAudioCalls.calls == NULL || osGetThreadId(NULL) != MAIN_THREAD) {
        return;
    }
    if (acall_take(&gAudioCalls, kind, gStates, argument, &call, why, sizeof(why))) {
        port_fatal("%s", why);
    }
    port_replayAudioTo(call->dispatch);
}

int port_replayActive(void) {
    return gActive;
}

/* A sequencer call (port/src/replay/oracleseq.c). An ACP1 file does not pin them. */
void port_beforeSequencerCall(unsigned number, unsigned player) {
    if (gAudioCalls.sequencer) {
        beforeAudioCall(CALL_SEQUENCER, number << 8 | (player & 0xFF));
    }
}

void __real_music_startLevelMusic(void);
void __wrap_music_startLevelMusic(void);
void __wrap_music_startLevelMusic(void) {
    beforeAudioCall(CALL_LEVEL_MUSIC, 0);
    __real_music_startLevelMusic();
}

void __real_audio_setOutputMode(u8 mode);
void __wrap_audio_setOutputMode(u8 mode);
void __wrap_audio_setOutputMode(u8 mode) {
    beforeAudioCall(CALL_OUTPUT_MODE, mode);
    __real_audio_setOutputMode(mode);
}

SndState *__real_audio_playSound(ALBank *, s16, u16, u8, f32, u8, u8, SndState **);
SndState *__wrap_audio_playSound(ALBank *, s16, u16, u8, f32, u8, u8, SndState **);
SndState *__wrap_audio_playSound(ALBank *bank, s16 id, u16 volume, u8 pan, f32 pitch, u8 mix, u8 bus, SndState **owner) {
    beforeAudioCall(CALL_PLAY_SOUND, (u16)id);
    return __real_audio_playSound(bank, id, volume, pan, pitch, mix, bus, owner);
}

/* sound_stop tests the voice pointer of the handle's slot, and the audio thread clears it when the voice ends. So
   the call is pinned before that test, as audio_playSound is. dynamicsound.c calls sound_stop itself,
   and a link wrap sees only the calls from other files. So a port edit there names the original body
   port_soundStopBody, and this definition sees every call. An ACP1 or ACP2 file does not pin it. */
void port_soundStopBody(u16 handle);
void sound_stop(u16 handle);
void sound_stop(u16 handle) {
    if (gAudioCalls.soundStop) {
        beforeAudioCall(CALL_SOUND_STOP, handle);
    }
    port_soundStopBody(handle);
}

/* game_loadLevel sets gReleaseRawBanksPending, and the audio thread reads it at the start of its next dispatch.
   Then it releases every raw sound bank that no voice uses. So the voices that end before the store decide which
   banks stay loaded. On the N64 the level load runs one or more dispatches before the store. So the store is pinned
   as an audio call. A port edit in levelstart.c calls this right before the store. An ACP1, ACP2 or
   ACP3 file does not pin it. */
void port_beforeReleaseRawBanks(void) {
    if (gAudioCalls.releaseBanks) {
        beforeAudioCall(CALL_RELEASE_BANKS, 0);
    }
}

/* Free play: the release of raw banks needs a dispatch of its own before the new level's sounds. In free play the
   level load takes no virtual time, so the first dispatch after it ran audio_releaseRawBanks (which moves every
   unreferenced raw bank to the release list, where no fetch can take it until the next dispatch frees it) and then
   the new level's first sounds and music in the same dispatch. With every record loaded or released, audio_fetchBank
   then found no record. On the N64 the load runs dispatches at its retraces, and no strict
   replay measured there fetches in the dispatch of a release. A port edit in levelstart.c calls this right
   after the store. The main thread waits until the audio thread has read the flag (port_waitAudioDispatch, os.c).
   In replay it does nothing: the audio calls give the dispatch counts. */
void port_afterReleaseRawBanks(void) {
    extern s32 gReleaseRawBanksPending;
    unsigned i;
    if (gActive) {
        return;
    }
    for (i = 0; i < 2 && gReleaseRawBanksPending != 0; i++) {
        port_waitAudioDispatch();
    }
}

/* The masked sections of the sound player. On the N64 the audio thread can preempt the main thread
   between a pinned call (audio_playSound, sound_stop) and the masked section that it reaches later, so the section
   can come after one more dispatch than the call. So each sound-state allocation, each
   main-thread post to the sound player's queue and each loop of posts under one mask is pinned as an audio call. A
   port edit in audio_allocSoundState, n_alEvtqPostEvent, audio_stopSoundsWithFlags and audio_setSoundGroupVolume
   calls these right before the section. An ACP1 to ACP4 file does not pin them. */
/* A section inside an outer masked section has the count of the outer mask, because no dispatch can run under it.
   audio_stopSoundsWithFlags and audio_setSoundGroupVolume mask their whole loop of posts, and their outer section is
   pinned too (kind 10), so the port is at that count before the loop. If a post in some other masked section still
   needed a dispatch, the replay would run it inside the section. The run stops by name instead. */
static void beforeSoundSection(unsigned kind, unsigned argument) {
    const AudioCall *call = acall_peek(&gAudioCalls);
    if (osGetThreadId(NULL) == MAIN_THREAD && port_interruptsMasked() && call != NULL && call->kind == kind &&
        call->frame == gStates && call->argument == argument && call->dispatch > port_replayedAudioWork()) {
        char what[64];
        if (kind == CALL_SOUND_ALLOC) {
            port_format(what, sizeof(what), "audio_allocSoundState (sound 0x%x)", argument);
        } else if (kind == CALL_SOUND_POST) {
            port_format(what, sizeof(what), "the sound player post of event 0x%x", argument);
        } else {
            port_format(what, sizeof(what), "the sound player loop 0x%08x", argument);
        }
        port_fatal("audio calls: %s in frame %u needs dispatch %u inside a masked section (the replay is at %u)",
                   what, gStates, call->dispatch, port_replayedAudioWork());
    }
    beforeAudioCall(kind, argument);
}

/* audio_stopSoundsWithFlags (number 1, value the flags) and audio_setSoundGroupVolume (number 2, value the group << 16
   | the volume) mask their whole loop. A port edit in each calls this before the outer mask. */
void port_beforeSoundLoop(unsigned number, unsigned value) {
    if (gAudioCalls.soundQueue) {
        beforeSoundSection(CALL_SOUND_LOOP, number << 24 | value);
    }
}

void port_beforeSoundAlloc(s16 sound) {
    if (gAudioCalls.soundQueue) {
        beforeSoundSection(CALL_SOUND_ALLOC, (u16)sound);
    }
}

/* n_sndplayer.c keeps its player static. Its queue is that of the synth client whose handler is the sound
   player's. */
ALMicroTime _n_sndpVoiceHandler(void *node);
static int soundPlayerQueue(const ALEventQueue *evtq) {
    for (ALPlayer *client = n_syn != NULL ? n_syn->head : NULL; client != NULL; client = client->next) {
        if (client->handler == _n_sndpVoiceHandler) {
            return evtq == &((N_ALSndPlayer *)client->clientData)->evtq;
        }
    }
    return 0;
}

void port_beforeEvtqPost(void *evtq, void *event, s32 flags) {
    (void)flags; /* the original has no unmasked post on this queue: its packer stops on one */
    if (gAudioCalls.soundQueue && soundPlayerQueue(evtq)) {
        beforeSoundSection(CALL_SOUND_POST, (u16)((N_ALEvent *)event)->type);
    }
}

static u32 crc32(const u32 *words, u32 n) {
    const u8 *p = (const u8 *)words; /* the file's bytes: the host is little-endian, as the file */
    u32 c = 0xFFFFFFFFu, i;
    int k;
    for (i = 0; i < n * 4; i++) {
        c ^= p[i];
        for (k = 0; k < 8; k++) {
            c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1)));
        }
    }
    return ~c;
}

/* Record length including its header. */
static u32 recordWords(u32 at) {
    return 1 + ((gIn[at] >> 8) & 0xFFFF);
}

/* The word index of the next record of `kind` on the main thread at or after `at`, or 0 when there is none. */
static u32 nextRecord(u32 at, u32 kind) {
    while (at < gInWords) {
        u32 h = gIn[at];
        if ((h & 0xFF) == kind && (h >> 24) == MAIN_THREAD) {
            return at;
        }
        at += recordWords(at);
    }
    return 0;
}

/* The next main-thread DATA record of an EEPROM block read (source 0x10 | block << 8) at or after `at`, or 0. */
static u32 nextEepromRead(u32 at) {
    while ((at = nextRecord(at, K_DATA)) != 0 && (gIn[at + 1] & 0xFF) != 0x10) {
        at += recordWords(at);
    }
    return at;
}

static int isAudioRecord(u32 at) {
    u32 header = gIn[at], kind = header & 0xFF, length = recordWords(at);
    return header >> 24 == MAIN_THREAD &&
           ((kind == K_MSG && length == 3) ||
            (kind == K_STATE && length == 4 + port_stateCount + (port_stateCount + 31) / 32) ||
            (kind == K_VALUE && length == 3 && ovalue_compared(gIn[at + 1])));
}

static u32 nextAudioRecord(u32 at) {
    while (at < gInWords && !isAudioRecord(at)) {
        at += recordWords(at);
    }
    return at;
}

static void loadAudioTiming(const char *path, u32 first) {
    u32 header[AUDIO_TIMING_HEADER], count, inputs = 0;
    u32 at, i, record, firstAudio, bytes, previous = 0, previousWork = 0;
    u32 states = 0, endStateAt = 0;
    u8 extra;
    int fd = host_fileOpen(path, 0);
    if (fd < 0) {
        port_fatal("audio timing: cannot open %s", path);
    }
    if (host_fileRead(fd, header, sizeof(header)) != sizeof(header) || header[1] != gInCrc ||
        (header[0] != AUDIO_TIMING_MAGIC && header[0] != AUDIO_TIMING_INPUT_MAGIC)) {
        port_fatal("audio timing: invalid timing sidecar for this recording");
    }
    if (header[0] == AUDIO_TIMING_INPUT_MAGIC &&
        (host_fileRead(fd, &inputs, sizeof(inputs)) != sizeof(inputs) || inputs == 0)) {
        port_fatal("audio timing: invalid AI input count");
    }

    if (gIn[H_MODE] != 0 || gIn[H_GAME_VERSION] != 0) {
        port_fatal("audio timing: reference must be an original US recording");
    }
    for (at = first; at < gInWords; at += recordWords(at)) {
        if (isAudioRecord(at)) {
            if ((gIn[at] & 0xFF) == K_STATE) {
                states++;
                if (gFramesMax == 0 || states == gFramesMax) {
                    endStateAt = at;
                }
            }
        }
    }

    /* A normal boundary can have any number of MP3 startup markers before it. So the count has no bound from the
       boundaries, only from the size of the recording. The loop below checks each marker. */
    count = header[2];
    if (count == 0 || count > gInWords || inputs > gInWords ||
        count > MAX_FILE_WORDS / 2 || inputs > MAX_FILE_WORDS / 2 - count) {
        port_fatal("audio timing: impossible sidecar counts for this recording");
    }
    bytes = (count + inputs) * 2 * sizeof(u32);
    gAudioTiming = host_bufAlloc(bytes);
    if (host_fileRead(fd, gAudioTiming, bytes) != (int)bytes || host_fileRead(fd, &extra, 1) != 0) {
        port_fatal("audio timing: sidecar size does not match its counts");
    }
    host_fileClose(fd);

    firstAudio = nextAudioRecord(first);
    record = firstAudio;
    while (record < gInWords && record < (gAudioTiming[0] & AUDIO_TIMING_POSITION)) {
        record = nextAudioRecord(record + recordWords(record));
    }
    for (i = 0; i < count; i++) {
        u32 position = gAudioTiming[2 * i];
        u32 phase = position & ~AUDIO_TIMING_POSITION;
        u32 work = gAudioTiming[2 * i + 1];
        int boot = phase == AUDIO_TIMING_FIRST_CLIENT && i == 0 && inputs != 0 && record == firstAudio;
        /* At one record the phase goes down: FIRST_CLIENT, START, TABLES, then the normal boundary. A START can
           also follow a START or a TABLES there: the game started another MP3 stream before its next record. */
        int restart = phase == AUDIO_TIMING_START && ((previous & ~AUDIO_TIMING_POSITION) == AUDIO_TIMING_START ||
                                                      (previous & ~AUDIO_TIMING_POSITION) == AUDIO_TIMING_TABLES);
        if (record == gInWords || record != (position & AUDIO_TIMING_POSITION) ||
            (phase != 0 && phase != AUDIO_TIMING_START && phase != AUDIO_TIMING_TABLES && !boot) ||
            (record == (previous & AUDIO_TIMING_POSITION) && position >= previous && !restart) ||
            (i == 0 && !boot && (phase != 0 || work != 0)) || (i == count - 1 && phase != 0) ||
            work < previousWork || work > gInWords) {
            port_fatal("audio timing: invalid boundary %u", i);
        }
        previous = position;
        previousWork = work;
        if (phase == 0) {
            record = nextAudioRecord(record + recordWords(record));
        }
    }
    /* With timing enabled, an omitted frame limit requests the whole recording. */
    if (gFramesMax == 0) {
        gFramesMax = states;
    }
    if (endStateAt == 0 || previous != endStateAt) {
        port_fatal("audio timing: sidecar does not end at the requested %u STATE records", gFramesMax);
    }
    if (inputs != 0) {
        const u32 *dispatch = gAudioTiming + count * 2;
        if (previousWork != inputs) {
            port_fatal("audio timing: expected %u AI inputs, got %u", previousWork, inputs);
        }
        for (i = 0; i < inputs; i++) {
            if (dispatch[2 * i] % 4 != 0 || dispatch[2 * i + 1] == 0) {
                port_fatal("audio timing: invalid AI input %u", i);
            }
        }
        port_setReplayAudioInputs(dispatch, inputs);
    }
    gAudioTimingCount = count;
}

static void audioBoundary(u32 at, u32 phase) {
    u32 next, target;
    if (gAudioTimingNext == gAudioTimingCount) {
        return;
    }
    next = gAudioTiming[gAudioTimingNext * 2];
    if (phase == 0 && at < (next & AUDIO_TIMING_POSITION)) {
        return;
    }
    if (next != (at | phase)) {
        port_fatal("audio timing: missed boundary at word %u in frame %u", next & AUDIO_TIMING_POSITION, gStates);
    }
    target = gAudioTiming[gAudioTimingNext * 2 + 1];
    port_replayAudioTo(target);
    if (++gAudioTimingNext == gAudioTimingCount) {
        port_endReplayAudio();
    }
}

unsigned port_oracleFrameCount(void) {
    return (unsigned)gStates;
}

/* listed: PORT_ORACLE_HEAP_REFUSALS is set. Then the recording's heap_alloc failures do not make it incomplete, and
   loadHeapRefusals checks that the list names exactly them. */
static void validateRecording(u32 first, int listed) {
    u32 recordCount = 0;
    int sawEnd = 0;
    if (gIn[H_STATUS] != 0 || gIn[H_DROPS] != 0 ||
        (gIn[H_HEAP_ALLOC_FAILURES] != 0 && !listed) || gIn[H_SOUND_ALLOC_FAILURES] != 0) {
        port_fatal("oracle: reference recording is incomplete");
    }
    for (u32 at = first; at < gInWords; at += recordWords(at)) {
        u32 kind = gIn[at] & 0xFF;
        u32 words = recordWords(at);
        if (words > gInWords - at || (kind == K_MSG && words != 3) || (kind == K_PADS && words != 6) ||
            (kind == K_DATA && (words < 4 || words != 4 + (gIn[at + 3] + 3) / 4)) ||
            (kind == K_STALE && (words < 3 || words != 3 + (gIn[at + 2] + 3) / 4 || gIn[at] >> 24 != MAIN_THREAD))) {
            port_fatal("oracle: invalid record at word %u", at);
        }
        recordCount++;
        if (kind == K_END) {
            if (words != 3 || at + words != gInWords || gIn[at + 1] != gIn[H_FRAMES_RUN] ||
                gIn[at + 2] != gIn[H_STATUS] || (gIn[H_MODE] == 0 && gIn[at] >> 24 != 0)) {
                port_fatal("oracle: invalid END record at word %u", at);
            }
            sawEnd = 1;
        }
    }
    if (!sawEnd) {
        port_fatal("oracle: recording is missing its final END record");
    }
    if (recordCount != gIn[H_RECORD_COUNT]) {
        port_fatal("oracle: recording record count does not match its header");
    }
}

static void loadHeapRefusals(const char *path, u32 first) {
    char why[200];
    u8 extra;
    int fd = host_fileOpen(path, 0);
    u32 header[HREFUSE_HEADER_WORDS], words, bytes;
    if (fd < 0 || host_fileRead(fd, header, sizeof(header)) != sizeof(header)) {
        port_fatal("heap refusals: cannot read %s", path);
    }
    if (header[2] > (MAX_FILE_WORDS - HREFUSE_HEADER_WORDS) / HREFUSE_ROW_WORDS) {
        port_fatal("heap refusals: %s: invalid row count", path);
    }
    words = HREFUSE_HEADER_WORDS + header[2] * HREFUSE_ROW_WORDS;
    bytes = words * sizeof(u32);
    gHeapRefusalList = host_bufAlloc(bytes);
    for (u32 i = 0; i < HREFUSE_HEADER_WORDS; i++) {
        gHeapRefusalList[i] = header[i];
    }
    bytes -= sizeof(header);
    if (host_fileRead(fd, gHeapRefusalList + HREFUSE_HEADER_WORDS, bytes) != (int)bytes ||
        host_fileRead(fd, &extra, 1) != 0) {
        port_fatal("heap refusals: %s does not hold %u rows", path, (unsigned)header[2]);
    }
    host_fileClose(fd);
    if (hrefuse_check(gHeapRefusalList, words, gIn, gInWords, first, why, sizeof(why))) {
        port_fatal("%s", why);
    }
    hrefuse_init(&gHeapRefusals, gHeapRefusalList + HREFUSE_HEADER_WORDS, header[2], 1);
    port_log("oracle: %u heap refusals from %s", (unsigned)header[2], path);
}

/* The mode 1 threshold test of heap_alloc (a counted port edit). own: the game's rule refuses the call (its largest
   free block is under 0x7800 bytes). Without a replay the game's rule holds. In replay the call is refused only if
   the reference's list names it. With a list, the list decides in both directions: an unlisted call that own
   refuses goes on, and the end of the run prints how many did. Without a list, a call
   that own refuses stops the run by name. A listed call with other fields and a call off
   the main thread stop the run by name. size is the requested size, before heap_alloc
   rounds it. The decision is hrefuse_decide (port/src/replay/heaprefusal.c). */
int port_heapRefuses(s32 size, s32 tag, s32 align, s32 fromEnd, s32 own) {
    char why[320];
    int replaying = gActive && !gDone;
    int r = hrefuse_decide(&gHeapRefusals, replaying, replaying ? (int)osGetThreadId(NULL) : MAIN_THREAD,
                           MAIN_THREAD, gStates, (u32)size, (u32)tag, (u32)align, (u32)fromEnd, own != 0, why,
                           sizeof(why));
    if (r < 0) {
        port_fatal("%s", why);
    }
#ifdef HREFUSE_WIDE
    /* The 64-bit rule logs both sizes of each refused listed call. */
    if (replaying && r == 1) {
        port_log("heap: listed refusal at frame %u call %u: the reference refused size 0x%X, the port asks for 0x%X",
                 gHeapRefusals.frame, gHeapRefusals.ordinal - 1, gHeapRefusals.listedSize, gHeapRefusals.portSize);
    }
#endif
    return r;
}

/* The free-list search of heap_alloc found no block (a counted port edit; mode 0 trapped before). Without a replay
   heap_alloc returns NULL, as on the N64. In replay the run stops by name (hrefuse_exhausted). */
void port_heapExhausted(s32 size, s32 tag, s32 align, s32 fromEnd, s32 mode) {
    char why[200];
    if (hrefuse_exhausted(gActive && !gDone, gStates, (u32)size, (u32)tag, (u32)align, (u32)fromEnd, (u32)mode, why,
                          sizeof(why))) {
        port_fatal("%s", why);
    }
}

void port_oracleInit(void) {
    const char *in = host_getenv("PORT_ORACLE_REPLAY"), *frames = host_getenv("PORT_ORACLE_FRAMES");
    const char *timing = host_getenv("PORT_ORACLE_AUDIO_TIMING");
    int fd;
    u32 header[FIXED_WORDS], bytes, first;
    u8 extra;
    port_devInit();
    gFramesMax = frames != NULL ? (u32)port_parseUnsigned(frames) : 0;
    if (in == NULL) {
        if (host_getenv("PORT_ORACLE_AV_OUT") != NULL) {
            port_log("oracle: PORT_ORACLE_AV_OUT requires PORT_ORACLE_REPLAY");
            host_exit(2);
        }
        return;
    }
    gOutPath = host_getenv("PORT_ORACLE_OUT");
    fd = host_fileOpen(in, 0);
    if (fd < 0) {
        port_fatal("oracle: cannot open %s", in);
    }
    if (host_fileRead(fd, header, sizeof(header)) != sizeof(header) ||
        header[H_MAGIC] != 0x3143524Fu || header[H_VERSION] != 2) {
        port_fatal("oracle: %s is not a recording of format version 2", in);
    }
    if (header[H_STATE_COUNT] != port_stateCount || header[H_STATE_CRC] != port_stateCrc) {
        port_fatal("oracle: %s was made with another state list (CRC 0x%08X, the port's is 0x%08X)", in,
                   (unsigned)header[H_STATE_CRC], port_stateCrc);
    }
    first = FIXED_WORDS + port_stateCount;
    if (header[H_HEADER_WORDS] != first || header[H_BODY_WORDS] > MAX_FILE_WORDS - first) {
        port_fatal("oracle: invalid recording size in %s", in);
    }
    gInWords = first + header[H_BODY_WORDS];
    bytes = gInWords * sizeof(*gIn);
    gIn = host_bufAlloc(bytes);
    for (u32 i = 0; i < FIXED_WORDS; i++) {
        gIn[i] = header[i];
    }
    bytes -= sizeof(header);
    if (host_fileRead(fd, gIn + FIXED_WORDS, bytes) != (int)bytes || host_fileRead(fd, &extra, 1) != 0) {
        port_fatal("oracle: %s does not match its declared recording size", in);
    }
    host_fileClose(fd);
    const char *refusals = host_getenv("PORT_ORACLE_HEAP_REFUSALS");
    validateRecording(first, refusals != NULL);
    hrefuse_init(&gHeapRefusals, NULL, 0, 0);
    if (refusals != NULL) {
        loadHeapRefusals(refusals, first);
    }
    gInCrc = crc32(gIn, gInWords);
    if (timing != NULL) {
        loadAudioTiming(timing, first);
    }
    const char *calls = host_getenv("PORT_ORACLE_AUDIO_CALLS");
    if (calls != NULL) {
        loadAudioCalls(calls);
    }
    gPadsAt = nextRecord(first, K_PADS);
    gBootPadsAt = gPadsAt;
    gMsgAt = nextRecord(first, K_MSG);
    gEepromAt = nextEepromRead(first);
    gEepromReads = 0;
    ovalue_init(&gValues, gIn, gInWords, first);
    ostale_init(&gStale, gIn, gInWords, first);
    gActive = 1;
    port_avOpen();
    port_log("oracle: replaying %s (%u words)", in, (unsigned)gInWords);
}

int port_oraclePads(OSContPad *data) {
    int i;
    if (!gActive) {
        return 0;
    }
    if (gPadsAt == 0) {
        port_oracleFinish("the recording has no more PADS records");
        return 0;
    }
    for (i = 0; i < MAXCONTROLLERS; i++) {
        u32 w = gIn[gPadsAt + 1 + i];
        data[i].button = (u16)(w >> 16);
        data[i].stick_x = (s8)(w >> 8);
        data[i].stick_y = (s8)w;
        data[i].errno = (u8)(gIn[gPadsAt + 5] >> (8 * i));
    }
    gPadsAt = nextRecord(gPadsAt + 1 + ((gIn[gPadsAt] >> 8) & 0xFFFF), K_PADS);
    return 1;
}

int port_oracleBootPads(u8 *errors) {
    int i;
    if (!gActive || gBootPadsAt == 0) {
        return 0;
    }
    for (i = 0; i < MAXCONTROLLERS; i++) {
        errors[i] = (u8)(gIn[gBootPadsAt + 5] >> (8 * i));
    }
    return 1;
}

/* The recording holds each block that the original read, with the bytes it got. So a missing or wrong starting
   EEPROM (PORT_ORACLE_EEPROM) stops at its first read, by name, and not as a game difference later. */
void port_oracleEepromRead(unsigned block, const u8 *data) {
    u32 at = gEepromAt, i;
    if (!gActive || gDone) {
        return;
    }
    if (at == 0) {
        port_fatal("oracle: EEPROM read %u (block %u): the recording has no more EEPROM reads", gEepromReads, block);
    }
    if (gIn[at + 1] != (0x10u | block << 8) || gIn[at + 2] != 0 || gIn[at + 3] != 8) {
        port_fatal("oracle: EEPROM read %u: the port reads block %u, and the recording block %u (result %u, %u bytes)",
                   gEepromReads, block, (unsigned)(gIn[at + 1] >> 8 & 0xFF), (unsigned)gIn[at + 2],
                   (unsigned)gIn[at + 3]);
    }
    for (i = 0; i < 8; i++) {
        unsigned want = gIn[at + 4 + i / 4] >> (24 - 8 * (i % 4)) & 0xFF;
        if (data[i] != want) {
            port_fatal("oracle: EEPROM read %u, block %u, byte %u: the port reads 0x%02X, and the recording 0x%02X "
                       "(is PORT_ORACLE_EEPROM the recording's starting EEPROM?)",
                       gEepromReads, block, i, data[i], want);
        }
    }
    gEepromReads++;
    gEepromAt = nextEepromRead(at + recordWords(at));
}

static void put(u32 w) {
    if (gOutWords == gOutCapacity) {
        if (gOutCapacity == MAX_FILE_WORDS) {
            port_fatal("oracle: the output is full");
        }
        if (gOutCapacity > MAX_FILE_WORDS / 2) {
            gOutCapacity = MAX_FILE_WORDS;
        } else {
            gOutCapacity = gOutCapacity ? 2 * gOutCapacity : 4096;
        }
        gOut = host_bufResize(gOut, gOutCapacity * sizeof(*gOut));
    }
    gOut[gOutWords++] = w;
}

static void record(u32 kind, u32 words) {
    put(kind | words << 8 | (u32)MAIN_THREAD << 24);
    gOutRecords++;
}

static void writeState(void) {
    u32 n = port_stateCount, masks = (n + 31) / 32, i;
    u32 *values = port_stateValues, *inval = port_stateMasks; /* sized by genstate.py from the list */
    port_stateRead(values, inval);
    record(K_STATE, 3 + n + masks);
    put(gStates);
    put(0); /* the rendered frame: an emulator count that the port does not have */
    put(gTotalTicks != gLastTotalTicks ? 1u : 0u);
    for (i = 0; i < n; i++) {
        put(values[i]);
    }
    for (i = 0; i < masks; i++) {
        put(inval[i]);
    }
    gLastTotalTicks = gTotalTicks;
    gStates++;
    port_avState();
    if (gFramesMax != 0 && gStates >= gFramesMax) {
        port_oracleFinish(NULL);
    }
}

/* The end of a logic frame: the recording must have no other compared VALUE read or STALE record in it, and the
   heap refusal list no other refused call. */
static void endValueFrame(void) {
    char why[256];
    if (ovalue_endFrame(&gValues, why, sizeof(why)) != 0 || ostale_endFrame(&gStale, why, sizeof(why)) != 0 ||
        hrefuse_endFrame(&gHeapRefusals, gStates, why, sizeof(why)) != 0) {
        port_fatal("%s", why);
    }
}

/* Site 20: model_allocActorQuadVtx raises it (port_actorQuadAnchorStore) for each pointer of views 1 to
   gScreenLayout that it gives to its spare area (on the N64 they land on gActorQuadAnchor): 1 when only view 1's store
   covers the anchor (x and y), 2 when view 2's covers z too. It only rises: a later match with fewer views does not
   uncover z, because on the N64 z keeps the earlier pointer half until the read. Only model_placeActorQuadAnchor
   clears it, after its STALE read (actorquad.c). */
unsigned char port_actorQuadAnchorUnset;

void port_actorQuadAnchorStore(unsigned view) {
    port_actorQuadAnchorUnset = ostale_quadAnchorCover(port_actorQuadAnchorUnset, view);
}

/* A read of a local that the original code never writes (port/oracle/README.md, "Stale stack
   values"), or of a result that depends on the bits of a heap address. The N64's bytes there
   follow from its stack or its heap layout, which no host code can give. In replay the bytes come from the
   recording's next STALE record, which must be of this logic frame, site and size; else the run stops by name. The
   output gets the same record, for orccompare.py. Without a recording (free play) each site has a fixed value
   (ostale_freePlay): 0 for the swarm template, whose steering timer is 0 at 8 of the 9 swarm spawns that the Barn
   to Cog Land recording measured, OSTALE_FREE_ROPE_BYTE for the rope byte of
   camera_updateFocus, TRUE (OSTALE_FREE_CAPPED_WORD) for the unset cappedByCeiling of camera_easeHeight, 0 for
   the unset pan of mp3_startTrackAt, OSTALE_FREE_DRIP_BYTES for the drip template of func_150B19E0,
   OSTALE_FREE_PROBE_TYPES for the wall probe of camera_collide, 0 for the unset sound field of a swarm actor
   (site 8, a heap field), 0 for the unset sound handle of a rope (site 9, a heap field), and 0 for the
   unset sound of a blood strip template (site 10), 0 for the unset soundTimer of a falling stream (site 11),
   OSTALE_FREE_SPAWN_TYPE for the unset type of actor_startSpawnCutscene (site 12), 0 for the unset
   afterBestDist of sound_computePathPanVolume (site 13), and OSTALE_FREE_SEQ34_PAN for the unset pan of
   music_updateSeq34 (site 14). Site 20, gActorQuadAnchor, keeps the anchor's own bytes and gets
   OSTALE_FREE_QUAD_ANCHOR only in the bytes that the N64's stores covered (ostale_freeQuadAnchor). Site 21, the
   unset soundHandle2 of effect_spawnActorBeam, gets 0. */
void port_staleBytes(unsigned site, unsigned char *bytes, unsigned size) {
    char why[256];
    u32 i;
    if (!gActive || gDone) {
        ostale_freePlay(site, bytes, size);
        if (site == 20 && size == 6) {
            ostale_freeQuadAnchor(bytes, port_actorQuadAnchorUnset);
        }
        return;
    }
    if (osGetThreadId(NULL) != MAIN_THREAD) {
        port_fatal("oracle: a stale read of %s (STALE %u) on thread %d: the recording has the main thread's only",
                   ostale_name(site), site, (int)osGetThreadId(NULL));
    }
    if (ostale_read(&gStale, site, bytes, size, why, sizeof(why)) != 0) {
        port_fatal("%s", why);
    }
    record(K_STALE, 2 + (size + 3) / 4);
    put(site);
    put(size);
    for (i = 0; i < size; i += 4) {
        u32 w = 0, k;
        for (k = 0; k < 4; k++) {
            w |= (u32)(i + k < size ? bytes[i + k] : 0) << (24 - 8 * k);
        }
        put(w);
    }
    gStaleReads++;
}

/* A read of a VALUE source on the main thread. A read on another thread has no record: the recorder's strict
   reader refuses a recording with one. */
static void readValue(u32 source, u32 value) {
    char why[256];
    if (!gActive || gDone || osGetThreadId(NULL) != MAIN_THREAD) {
        return;
    }
    if (ovalue_read(&gValues, source, value, why, sizeof(why)) != 0) {
        port_fatal("%s", why);
    }
    gValueReads++;
}

static void beforeValue(u32 source) {
    if (gAudioTimingNext != gAudioTimingCount && osGetThreadId(NULL) == MAIN_THREAD &&
        gValues.at < gValues.stateAt && gIn[gValues.at + 1] == source) {
        audioBoundary(gValues.at, 0);
    }
}

/* The functions of the compared VALUE sources, wrapped by the link. Each value is the function's result,
   zero-extended or sign-extended to 32 bits as the recorder's wrappers do (port/oracle/hooks.c). */
s32 __real_mp3_getPlayState(void);
s32 __real_sound_isSoundPlaying(u16 sound);
s32 __real_audio_getSeqState(u8 player);
u8 __real_audio_getChannelFade(u8 player, u8 chan);
s32 __real_func_10008B2C(u8 player);
s32 __wrap_mp3_getPlayState(void);
s32 __wrap_sound_isSoundPlaying(u16 sound);
s32 __wrap_audio_getSeqState(u8 player);
u8 __wrap_audio_getChannelFade(u8 player, u8 chan);
s32 __wrap_func_10008B2C(u8 player);
void __real_mp3_playStream(s32 rom, s32 size);
void __wrap_mp3_playStream(s32 rom, s32 size);

static void audioStartupBoundary(u32 phase) {
    if (gAudioTimingNext != 0 && gAudioTimingNext < gAudioTimingCount && osGetThreadId(NULL) == MAIN_THREAD) {
        u32 at = gValues.at < gValues.stateAt ? gValues.at : gValues.stateAt;
        if (gMsgAt != 0 && gMsgAt < at) {
            at = gMsgAt;
        }
        audioBoundary(at, phase);
    }
}

void __real_n_alSynAddSndPlayer(ALPlayer *player);
void __wrap_n_alSynAddSndPlayer(ALPlayer *player);

void __wrap_n_alSynAddSndPlayer(ALPlayer *player) {
    if (gAudioTimingNext == 0 && gAudioTimingCount != 0 &&
        (gAudioTiming[0] & ~AUDIO_TIMING_POSITION) == AUDIO_TIMING_FIRST_CLIENT) {
        audioBoundary(gAudioTiming[0] & AUDIO_TIMING_POSITION, AUDIO_TIMING_FIRST_CLIENT);
    }
    __real_n_alSynAddSndPlayer(player);
}

void __wrap_mp3_playStream(s32 rom, s32 size) {
    audioStartupBoundary(AUDIO_TIMING_START);
    __real_mp3_playStream(rom, size);
}

void port_oracleMp3TablesReady(void) {
    audioStartupBoundary(AUDIO_TIMING_TABLES);
}

s32 __wrap_mp3_getPlayState(void) {
    s32 r;
    beforeValue(1);
    r = __real_mp3_getPlayState();
    readValue(1, (u32)r);
    return r;
}

s32 __wrap_sound_isSoundPlaying(u16 sound) {
    s32 r;
    beforeValue(4);
    r = __real_sound_isSoundPlaying(sound);
    readValue(4, (u32)r);
    return r;
}

/* VALUE 2, 3 and 5. dynamicsound.c calls these functions itself, and a link wrap sees only the calls from other
   files. So three port edits there name the original bodies port_sound*Body, and these definitions see every call.
   */
s32 port_soundIsPlayingBody(u16 handle);
s32 port_soundIsLoopingBody(u16 handle);
u16 port_soundStartVoiceBody(u16 handle, s32 sound, u16 volume, u8 pan, s16 cents, u8 mix, u8 bus);
s32 sound_isPlaying(u16 handle);
s32 sound_isLooping(u16 handle);
u16 sound_startVoice(u16 handle, s32 sound, u16 volume, u8 pan, s16 cents, u8 mix, u8 bus);

/* A return of 1 from sound_isPlaying is pinned too, after the read. A caller such as sound_setVoiceParam
   then loads the voice pointer again, and the audio thread clears it when the voice ends. On the N64 a
   dispatch can run between the record and that load: in one recording the voice ended there and the N64
   posted nothing. The clock observer logs the count when the wrapper returns to the game, and the port
   runs the audio replay to it before it returns. An ACP1 to ACP5 file does not pin it. */
s32 sound_isPlaying(u16 handle) {
    s32 r;
    beforeValue(2);
    r = port_soundIsPlayingBody(handle);
    readValue(2, (u32)r);
    if (gAudioCalls.isPlaying && r == 1 && gActive && !gDone) {
        beforeAudioCall(CALL_IS_PLAYING, handle);
    }
    return r;
}

s32 sound_isLooping(u16 handle) {
    s32 r;
    beforeValue(3);
    r = port_soundIsLoopingBody(handle);
    readValue(3, (u32)r);
    return r;
}

/* The boundary of a VALUE 5 read. The recorder writes the record after the body of sound_startVoice, so the
   boundary's work W counts the dispatches that ended before the body returned. The body's pinned audio_playSound
   has its own count D (audio calls). Most often D == W, and the boundary runs before the body, as for the other
   sources: the body's three reads of audio_getSoundPlayState then see the dispatches that ended before the call.
   When a dispatch ended between the pinned call and the record (D < W), running to W first would pass the call's
   count, so the port runs to D before the body and to W after it (beforeValue(5) in sound_startVoice). The next
   audio call is the body's: a call after the record has a count of at least W. With ACP5, the body's
   first pinned call can be the post of its audio_stopSound (kind 9) or the allocation of its play (kind 8). */
static void beforeStartVoice(void) {
    if (gAudioTimingNext != gAudioTimingCount && gAudioCalls.calls != NULL && osGetThreadId(NULL) == MAIN_THREAD &&
        gValues.at < gValues.stateAt && gIn[gValues.at + 1] == 5 && gAudioTiming[gAudioTimingNext * 2] == gValues.at) {
        const AudioCall *call = acall_peek(&gAudioCalls);
        if (call != NULL &&
            (call->kind == CALL_PLAY_SOUND || call->kind == CALL_SOUND_POST || call->kind == CALL_SOUND_ALLOC) &&
            call->frame == gStates &&
            call->dispatch < gAudioTiming[gAudioTimingNext * 2 + 1]) {
            port_replayAudioTo(call->dispatch);
            return;
        }
    }
    beforeValue(5);
}

u16 sound_startVoice(u16 handle, s32 sound, u16 volume, u8 pan, s16 cents, u8 mix, u8 bus) {
    u16 r;
    beforeStartVoice();
    r = port_soundStartVoiceBody(handle, sound, volume, pan, cents, mix, bus);
    beforeValue(5); /* the rest of the boundary when beforeStartVoice ran only to the pinned call; else nothing */
    readValue(5, r);
    return r;
}

s32 __wrap_audio_getSeqState(u8 player) {
    s32 r;
    beforeValue(10);
    r = __real_audio_getSeqState(player);
    readValue(10, (u32)r);
    return port_seqStateSeen(player, r); /* free play only (src/replay/oracleseq.c) */
}

u8 __wrap_audio_getChannelFade(u8 player, u8 chan) {
    u8 r;
    beforeValue(11);
    r = __real_audio_getChannelFade(player, chan);
    readValue(11, r);
    return r;
}

s32 __wrap_func_10008B2C(u8 player) {
    s32 r;
    beforeValue(12);
    r = __real_func_10008B2C(player);
    readValue(12, (u32)r);
    return r;
}

void port_beforeRecv(OSMesgQueue *mq, s32 flag) {
    (void)flag;
    if (mq != &gGameMesgQueue) {
        return;
    }
    if (!gHaveMsg) {
        port_log("the main thread waits for its first message: game_mainLoop runs");
        gLastTotalTicks = gTotalTicks;
    } else if (gLastType == 1) {
        if (gActive) {
            audioBoundary(gValues.stateAt, 0);
            if (gAudioCalls.calls != NULL) {
                char why[160];
                if (acall_endFrame(&gAudioCalls, gStates, why, sizeof(why))) {
                    port_fatal("%s", why);
                }
                if (gAudioCalls.next < gAudioCalls.count) {
                    const AudioCall *call = &gAudioCalls.calls[gAudioCalls.next];
                    if (call->kind == DISPATCH_PREFIX && call->frame == gStates) {
                        port_replayAudioPrefix(call->dispatch);
                        gAudioCalls.next++;
                    }
                }
            }
            endValueFrame();
            writeState();
        } else if (gFramesMax != 0 && ++gStates == gFramesMax) {
            port_log("completed %u logic frames without a recording", gStates);
            host_exit(port_checkRomData() != 0);
        }
    }
}

void port_afterRecv(OSMesgQueue *mq, OSMesg msg) {
    if (mq != &gGameMesgQueue) {
        return;
    }
    gHaveMsg = 1;
    gLastType = *(s16 *)msg;
    if (gActive && !gMsgDiffer) {
        if (gMsgAt == 0 || gIn[gMsgAt + 1] != (u32)(s32)gLastType) {
            gMsgDiffer = 1;
            port_log("oracle: message %d of the main thread differs from the recording (%d)", gLastType,
                     gMsgAt == 0 ? -1 : (int)gIn[gMsgAt + 1]);
            if (gAudioTimingNext < gAudioTimingCount) {
                port_fatal("audio timing: message difference in frame %u", gStates);
            }
        } else {
            /* The scheduler thread writes gFrameTicks from its retrace count and then sends the message. The count
               is timing, so the port takes the value that the main thread saw in the reference. */
            gFrameTicks = (s32)gIn[gMsgAt + 2];
            audioBoundary(gMsgAt, 0);
            gMsgAt = nextRecord(gMsgAt + 3, K_MSG);
        }
    }
}

static void writeOutput(int fd, const void *data, unsigned bytes) {
    const u8 *p = data;
    while (bytes != 0) {
        int written = host_fileWrite(fd, p, bytes);
        if (written <= 0) {
            port_fatal("oracle: cannot finish writing %s", gOutPath);
        }
        bytes -= (unsigned)written;
        p += written;
    }
}

/* The save export of PORT_ORACLE_EEPROM_OUT, after the output is written: a failed export loses no STATE record. The
   export creates a new file and refuses any existing name (host_fileCreateNew), so it never writes over the output,
   the recording, the starting EEPROM or a link to one of them. The save compare then finds no file and fails. */
static void exportSave(void) {
    const char *path = host_getenv("PORT_ORACLE_EEPROM_OUT");
    if (path != NULL && port_eepromExport(path) != 0) {
        port_log("oracle: could not create the 2,048-byte EEPROM image %s (it must not exist yet)", path);
    }
}

void port_oracleFinish(const char *why) {
    u32 header[FIXED_WORDS], i, n = port_stateCount;
    u32 status = why == NULL ? 0 : 2;
    int fd;
    if (!gActive || gDone) {
        return;
    }
    port_mixReport(); /* PORT_ORACLE_MIX: the counts of the shadow mix (mixshadow.c) */
    if (why == NULL && gAudioTimingCount != 0 &&
        (gAudioTimingNext != gAudioTimingCount || gStates != gFramesMax)) {
        port_fatal("audio timing: replay ended after %u of %u STATE records with %u pending boundaries",
                   gStates, gFramesMax, gAudioTimingCount - gAudioTimingNext);
    }
    if (why == NULL && gAudioCalls.next != gAudioCalls.count) {
        port_fatal("audio calls: replay ended after %u of %u calls", gAudioCalls.next, gAudioCalls.count);
    }
    gDone = 1;
    if (why == NULL) {
        port_avClose();
    }
    record(K_END, 2);
    put(0);
    put(status);
    for (i = 0; i < FIXED_WORDS; i++) {
        header[i] = 0;
    }
    header[H_MAGIC] = 0x3143524Fu;
    header[H_VERSION] = 2;
    header[H_HEADER_WORDS] = FIXED_WORDS + n;
    header[H_STATUS] = status;
    for (i = H_GAME_VERSION; i <= H_FRAMES_REQUESTED; i++) {
        header[i] = gIn[i];
    }
    header[H_INPUT_CRC] = gIn[H_INPUT_CRC];
    header[H_STATE_CRC] = port_stateCrc;
    header[H_STATE_COUNT] = n;
    header[H_RECORD_COUNT] = gOutRecords;
    header[H_BODY_WORDS] = gOutWords;
    /* Mode 2: the output of a development replay. */
    header[H_MODE] = port_devReplay() ? 2 : 1;
    header[H_REPLAY_OF_CRC] = gInCrc;
    port_log("oracle: %u STATE records, %u equal VALUE reads%s%s%s", (unsigned)gStates, (unsigned)gValueReads,
             why != NULL ? "; stopped: " : "", why != NULL ? why : "",
             port_devReplay() ? " (development replay, not strict)" : "");
    if (gStaleReads != 0) {
        port_log("oracle: %u stale reads from the recording (STALE records)", (unsigned)gStaleReads);
    }
    if (gHeapRefusals.taken != 0) {
        port_log("oracle: %u heap_alloc calls refused from the heap refusal list", gHeapRefusals.taken);
    }
    if (gHeapRefusals.listed) {
        port_log("oracle: %u unlisted heap_alloc calls went on that the port's own rule refuses (the list decides)",
                 gHeapRefusals.overridden);
        for (u32 i = 0; i < gHeapRefusals.overridden && i < HREFUSE_KEPT; i++) {
            port_log("oracle:   unlisted call that went on: frame %u call %u size 0x%X", gHeapRefusals.kept[i][0],
                     gHeapRefusals.kept[i][1], gHeapRefusals.kept[i][2]);
        }
    }
    if (port_devReplay()) {
        char line[320];
        port_devSummary(port_devReplay(), line, sizeof line);
        port_log("development: %s", line);
    }
    if (gOutPath == NULL) {
        exportSave();
        if (why == NULL && gAudioTimingCount != 0) {
            host_exit(0);
        }
        return;
    }
    fd = host_fileOpen(gOutPath, 1);
    if (fd < 0) {
        port_fatal("oracle: cannot write %s", gOutPath);
    }
    writeOutput(fd, header, sizeof(header));
    for (i = 0; i < n; i += 256) { /* the type words, 256 at a time: the list can be any length */
        u32 types[256];
        u32 k, m = n - i < 256 ? n - i : 256;
        for (k = 0; k < m; k++) {
            types[k] = port_stateTypes[i + k];
        }
        writeOutput(fd, types, m * 4);
    }
    writeOutput(fd, gOut, gOutWords * 4);
    host_fileClose(fd);
    exportSave();
    if (why == NULL) {
        host_exit(0);
    }
}

void port_onStop(const char *why) {
    port_checkRomData();
    port_oracleFinish(why);
}
