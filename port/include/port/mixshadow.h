/* The shadow mix: separate Music, Effects and Speech volumes (ADR 0022).
 *
 * A second mixer runs each audio command one step before the game's mixer, on its own DMEM and on its own copies of
 * the RAM that the command reads or writes. Before each voice's envelope command it scales the voice's input samples by
 * the volume of the voice's kind. The live bridge plays the shadow's copy of each AI buffer. The game's mixer
 * (audiomixer.c), game RAM and the game's own audio output do not change: the shadow reads game data and writes only
 * its own memory. At 100/100/100 it does not run.
 *
 * The volumes come from the launcher on the channel PORT_LIVE_MIX_FD, only in ordinary play. A strict replay hides
 * every PORT_LIVE_* name (host_getenv), so the shadow is off there. PORT_ORACLE_MIX is the check option that turns it
 * on in a strict replay, to prove that compared state does not change (it names it explicitly; check_attract.py and
 * the container drop an inherited PORT_ORACLE_* name). */
#ifndef PORT_MIXSHADOW_H
#define PORT_MIXSHADOW_H

#include "port/audiomixer.h"

enum MixKind { MIX_MUSIC, MIX_EFFECTS, MIX_SPEECH, MIX_UNTAGGED, MIX_KINDS };

/* sp.c, in each audio task. real is the game's mixer after rspboot's copy of the task's DMEM image (ucode,
   ucodeSize), and list is the task's count commands (Acmd), read only. The result is 1 if the shadow runs in this
   task; then sp.c calls port_mixBefore before and port_mixAfter after each command of the game's mixer, and
   port_mixTaskEnd after the last. */
int port_mixTaskStart(const struct PortAudioMixer *real, const void *ucode, unsigned ucodeSize, const void *list,
                      unsigned count);
void port_mixBefore(const void *ucode, unsigned w0, unsigned w1, unsigned nextOpcode);
void port_mixAfter(unsigned w0, unsigned w1);
void port_mixTaskEnd(void);
/* osAiSetNextBuffer: the bytes that the player hears for the AI buffer buf (size bytes). The shadow's bytes where it
   differs from game RAM, else buf itself. */
const void *port_mixHeard(const void *buf, unsigned size);
/* oracle.c, at the end of a strict replay with PORT_ORACLE_MIX: one line of counts on stderr. */
void port_mixReport(void);

/* sp.c: the end of the object above the 8 MiB of RAM that holds address (the stream's filter table or its decode
   ring), PORT_RAM_SIZE below it, or 0 if no such object holds it. */
unsigned port_audioRamEnd(unsigned address);

/* mixtags.c: the kinds of the voices. port_mixTagVoices reads the synthesizer's voice lists at the start of a task
   (game data, read only), also in the tasks in which the shadow does not run while a volume channel is open; clock
   is the shadow's sample time at the start of the task. It gives 0 if there is no memory for the kinds: then no voice
   has one, and the shadow must not run. port_mixVoiceStart takes the
   state word of each ADPCM or resampler command that has A_INIT: a stolen voice's new sound starts there.
   port_mixKindOf gives the kind of the voice whose envelope command names state (the 24-bit address word), for the
   block of samples that starts at time. port_mixStreamStereo is 1 while a stereo stream plays (no envelope command
   carries it). port_mixTagCounts: the steals seen, the voices freed and taken again in one frame, and how many of both
   ended at a start or at the time limit. */
/* Tests: the entries of the shadow's list of held granules, and how many different granules they name. */
void port_mixListStats(unsigned *entries, unsigned *granules);
int port_mixTagVoices(unsigned long long clock);
void port_mixVoiceStart(unsigned state);
enum MixKind port_mixKindOf(unsigned state, unsigned long long time);
void port_mixTagCounts(unsigned long long *steals, unsigned long long *reuses, unsigned long long *starts,
                       unsigned long long *deadlines);
int port_mixStreamStereo(void);
/* The range [*start, *end) of the stream's decode ring, as offsets from PORT_RAM_BASE, or 0 if no stream decoder. */
int port_mixStreamRing(unsigned *start, unsigned *end);
/* The sound player's number of sound records: soundConfig.maxStates of init/Audio/SeqPlayer/seqplayer.c. The test
   test_mixshadow_config.py reads that line and compares it with this value. */
#define PORT_MIX_SOUND_STATES 64

/* The message of the volume channel: three whole percentages, "MUSIC EFFECTS SPEECH" in decimal, each 0 to 100. 1 and
   the three values if the text is one, else 0. */
int port_mixParse(const char *text, unsigned length, int volumes[3]);

#endif
