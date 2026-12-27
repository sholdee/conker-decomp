/*
 * The measured audio calls of the oracle (port/oracle/README.md, "Measured CPU audio work"). A record pins a
 * main-thread audio call to the number of audio dispatches that the original had completed before it. This
 * file walks the records and checks each call of the port against the next one. It has scalar types only, so
 * a test links it without the game.
 */
#ifndef PORT_AUDIOCALLS_H
#define PORT_AUDIOCALLS_H

/* ACP1 files pin the first three kinds and the dispatch prefixes. ACP2 files also pin the sequencer calls. ACP3
   files also pin each call of sound_stop, before its voice-pointer test. ACP4 files also pin each
   store of gReleaseRawBanksPending in game_loadLevel. Its argument is 0. ACP5 files also pin the
   masked sections of the sound player on the main thread: each sound-state allocation of
   audio_allocSoundState (argument: the sound index), each n_alEvtqPostEvent on the sound player's queue
   (argument: the event type) and the outer masked section of the loops that post: audio_stopSoundsWithFlags
   (argument: 1 << 24 | the flags) and audio_setSoundGroupVolume (argument: 2 << 24 | the group << 16 | the volume).
   ACP6 files also pin each main-thread return of 1 from sound_isPlaying, after its VALUE 2 record (argument: the
   handle). oracle.c gives the reason at sound_isPlaying. */
enum { ACALL_MAGIC1 = 0x31504341, ACALL_MAGIC2 = 0x32504341, ACALL_MAGIC3 = 0x33504341, ACALL_MAGIC4 = 0x34504341,
       ACALL_MAGIC5 = 0x35504341, ACALL_MAGIC6 = 0x36504341 };
enum { CALL_LEVEL_MUSIC = 1, CALL_OUTPUT_MODE, CALL_PLAY_SOUND, DISPATCH_PREFIX, CALL_SEQUENCER, CALL_SOUND_STOP,
       CALL_RELEASE_BANKS, CALL_SOUND_ALLOC, CALL_SOUND_POST, CALL_SOUND_LOOP, CALL_IS_PLAYING };
/* The sequencer calls (the music calls of seqplayer.c). A record's argument is number << 8 | player. The
   numbers are those of port/oracle/av-observer/clock.inc. */
enum { SEQ_CALL_COUNT = 21 };

typedef struct { unsigned kind, frame, argument, dispatch; } AudioCall;

typedef struct AudioCalls {
    const AudioCall *calls;
    unsigned count;
    unsigned next;      /* the next record */
    int sequencer;      /* 1 for an ACP2 to ACP6 file */
    int soundStop;      /* 1 for an ACP3 to ACP6 file: a record's argument is the handle */
    int releaseBanks;   /* 1 for an ACP4, ACP5 or ACP6 file */
    int soundQueue;     /* 1 for an ACP5 or ACP6 file */
    int isPlaying;      /* 1 for an ACP6 file */
} AudioCalls;

/* The name of sequencer call `number` (1 to SEQ_CALL_COUNT), or NULL. */
const char *acall_sequencerName(unsigned number);
/* Checks the records of a file with this magic. Returns 0, or writes the first bad record to why and
   returns 1. lastDispatch is the last dispatch of the audio timing. */
int acall_init(AudioCalls *c, unsigned magic, const AudioCall *calls, unsigned count, unsigned frames,
               unsigned lastDispatch, char *why, unsigned size);
/* One main-thread call of the port. Returns 0 and sets *call when it is the next record, with the same kind,
   frame and argument. Otherwise it writes the difference to why and returns 1. A sound_stop call or a bank
   release that no record of its frame has is an "extra call", and a recorded one that the port passes over in its
   frame is a "missing call". */
int acall_take(AudioCalls *c, unsigned kind, unsigned frame, unsigned argument, const AudioCall **call,
               char *why, unsigned size);
/* The next record, or NULL when none is left. It does not take it. */
const AudioCall *acall_peek(const AudioCalls *c);
/* The end of logic frame `frame`, before its dispatch prefix. Returns 0 when no record other than a
   prefix is left for the frame. Otherwise it writes the call that the port did not make ("missing call") and
   returns 1. */
int acall_endFrame(const AudioCalls *c, unsigned frame, char *why, unsigned size);

#endif
