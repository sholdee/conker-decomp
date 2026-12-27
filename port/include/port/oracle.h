/* The port side of the oracle (port/src/replay/oracle.c). It uses SDK types, so only port_game_abi files include it. */
#ifndef PORT_ORACLE_H
#define PORT_ORACLE_H

#include <ultra64.h>

/* Reads PORT_ORACLE_REPLAY, if it is set. */
void port_oracleInit(void);
/* In replay, fills data from the recording's next PADS record of the main thread and returns 1; else 0. */
int port_oraclePads(OSContPad *data);
/* In replay, copies the error byte of each port from the recording's first main-thread PADS record to errors[0..3] and
   returns 1; else 0. osContInit gives the game its boot answer from them (port/src/platform/cont.c). */
int port_oracleBootPads(u8 *errors);
/* Writes the 2,048-byte EEPROM to a new file at path (port/src/platform/cont.c, host_fileCreateNew). Returns 0, or -1 if the
   file cannot be created or written, also when anything already exists at path. The replay
   writes it when it finishes, after its PORT_ORACLE_OUT, to PORT_ORACLE_EEPROM_OUT if that is set, for the save compare
   (port/tools/savecompare.py). A failed export is logged and does not stop the run. */
int port_eepromExport(const char *path);
/* Writes PORT_ORACLE_OUT. why: 0 when the run reached PORT_ORACLE_FRAMES (then the program exits), else the
   reason it stopped. */
void port_oracleFinish(const char *why);
/* In replay, checks the 8 bytes of an EEPROM block read against the recording's next EEPROM DATA record
   (port/oracle/README.md, "The EEPROM"). Stops by name at the first difference. */
void port_oracleEepromRead(unsigned block, const u8 *data);
/* A read of `size` bytes at stale-read site `site` (port/oracle/orc.py, STALE_SITES): a local that the original code
   never writes, or a result that depends on the bits of a heap address. Fills bytes in
   N64 memory order: in replay from the recording's next STALE record, which must match; in free play the site's fixed
   bytes (ostale_freePlay). A counted port edit calls it with its own extern declaration. */
void port_staleBytes(unsigned site, unsigned char *bytes, unsigned size);
/* The mode 1 threshold test of heap_alloc. own: the game's rule refuses the call. Returns own without a
   replay. In replay returns 1 for a call of the reference's heap refusal list (PORT_ORACLE_HEAP_REFUSALS)
   and 0 for another call, also when own refuses it (the list decides; counted). A listed call with other
   fields, a call off the main thread, or, in a replay without a list, a call that own refuses stops the
   run by name (port/src/replay/heaprefusal.h). A counted port edit calls it with its own declaration. */
int port_heapRefuses(s32 size, s32 tag, s32 align, s32 fromEnd, s32 own);
/* heap_alloc's free-list search found no block. In replay it stops the run by name; else it returns. A counted port
   edit calls it with its own declaration. */
void port_heapExhausted(s32 size, s32 tag, s32 align, s32 fromEnd, s32 mode);
/* audio_fetchBank (audiomgr.c) found no free sound bank record and none to reuse. In replay it stops the run by name.
   In free play it returns, and the game tries that sound again later, as on the N64. The
   first call is logged (port/src/audio/bankrecord.c). A counted port edit calls it with its own declaration. */
void port_bankExhausted(u32 romRef);
/* After osRecvMesg took a message. */
void port_afterRecv(OSMesgQueue *mq, OSMesg msg);
/* 1 while a reference recording supplies the input (strict replay, PORT_ORACLE_REPLAY), 0 in free play. A native
   movie's replay is free play. */
int port_replayActive(void);
/* Free play: the native movie version whose behavior the game has (PORT_LIVE_MOVIE_VERSION). 0 without it. */
unsigned port_movieVersion(void);
/* Native movie version 6 (AUDIO_VERSION in port/oracle/native_movie.py) records the device byte that the game uses
   (port/src/platform/sp.c). port_liveDeviceMovie: 1 in a movie of that version or later. port_liveDeviceChanges: the AI
   buffer ordinals where the byte changed since the last call. port_liveDeviceAnswer: the launcher's answer at a pad
   read, the helper's byte (live) or the recording's changes. */
#define PORT_AUDIO_VERSION 6
/* The most device changes between two pad reads. cont.c sizes its buffers with the count that sp.c fills, and the
   readers refuse more (DEVICE_CHANGES_MAX in port/oracle/native_movie.py and in
   port/launcher/include/launcher/movie.h). */
#define PORT_DEVICE_CHANGES_MAX 4096
int port_liveDeviceMovie(void);
const u32 *port_liveDeviceChanges(unsigned *count);
void port_liveDeviceAnswer(int live, const u32 *changes, unsigned count);
/* Free play, version 3: the sequence player's state that the game reads. Until the audio thread has handled the
   main thread's last request that changes it, the state that the request makes (src/replay/oracleseq.c). */
s32 port_seqStateSeen(u8 player, s32 state);
/* Opt-in replay of audio work at main-thread oracle boundaries. */
void port_setReplayAudioInputs(const u32 *lengthAndSamples, u32 count);
void port_oracleMp3TablesReady(void);
void port_replayAudioTo(u32 target);
void port_replayAudioPrefix(u32 dispatch);
/* The audio dispatches that the replay has run, and whether the game masked the interrupts (osSetIntMask). */
u32 port_replayedAudioWork(void);
int port_interruptsMasked(void);
void port_endReplayAudio(void);
/* Pins sequencer call `number` (src/replay/audiocalls.h) of the main thread, when the audio calls are ACP2. */
void port_beforeSequencerCall(unsigned number, unsigned player);
/* Pins the store of gReleaseRawBanksPending in game_loadLevel, when the audio calls are ACP4. */
void port_beforeReleaseRawBanks(void);
/* Free play: after that store, waits until the audio thread has read the flag (port_waitAudioDispatch). */
void port_afterReleaseRawBanks(void);
/* Pin the masked sections of the sound player, when the audio calls are ACP5: a sound-state
   allocation of audio_allocSoundState, a main-thread post to the sound player's queue, and the outer masked section
   of audio_stopSoundsWithFlags (number 1, value the flags) and audio_setSoundGroupVolume (number 2, value the group
   << 16 | the volume). evtq and event are an ALEventQueue and an N_ALEvent (n_libaudio.h). */
void port_beforeSoundAlloc(s16 sound);
void port_beforeSoundLoop(unsigned number, unsigned value);
void port_beforeEvtqPost(void *evtq, void *event, s32 flags);

#endif
