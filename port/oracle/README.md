# oracle: record the reference run

The oracle is the test that the native port is faithful (`port/GLOSSARY.md`, ADR 0002). It has two
sides. This directory is the reference side. It runs the reference build in the reference emulator and
writes a recording. Later, the port's oracle build replays the recording and compares its own state with it.
The claim is "same code, same recorded input, same state".

- The reference build is this tree's game source, built for the N64 with the hooks of this directory, the
  level warp of `tools/dyntrace` and the code-sum checks switched off. Its trace code runs from the upper
  RAM (see "The trace code"). It is not the matching build.
- The reference emulator is the mupen64plus 2.6.0 core of the `tools/dyntrace` image. On this page and in the comments
  of the port, "the N64" and "the original" mean the original game on this emulator. So "the N64 read 0 there" is a value
  that was measured in the emulator. No value comes from a physical console.
- A recording is the file of one reference run. It has every value that can make two runs differ, in the
  order the game reads them (the recorded input), and the state trace: at one sync point per logic frame,
  the values of a committed list of named state (`state.us.tsv`).

A recording must be complete. The test: a replay of it in the reference build under changed timing gives
the same state records. `replay-test.sh` runs this test (see "Replay").

## What it needs

Your US ROM at `baserom.us.z64`, the submodules, Podman or Docker, the toolchain image `conker` and the
emulator image `conker-emu-dyntrace` (`tools/dyntrace/Containerfile`). It also needs python3 on the host.

## How to run it

```sh
port/oracle/record.sh attract --frames 2400                    # the intro and the attract demo
port/oracle/record.sh L4 --input walk --frames 3000            # level 4 with the walk script
port/oracle/record.sh L4 --input walk --frames 3000 --repeat 2 # two runs, compared byte for byte
port/oracle/replay-test.sh L4 --input walk --frames 3000       # the completeness test
port/oracle/dump.py build/oracle/L4.orc | less                 # the recording as text
port/oracle/dump.py --diff build/oracle/L4.1.orc build/oracle/L4.2.orc
python3 port/oracle/test_orc.py                                # the unit tests (no ROM needed)
```

A normal scenario boots through the front end with a [route recipe](routes/README.md).

For diagnostics, use `attract` or `L<n>` (level n, `enum LevelId` in `conker/include/conker/game.h`), or
`L<n>s<m>` (spawn point m). `--input` takes the input scripts of `tools/dyntrace/inputs.tsv`. The build
(copy, extract, the US build, the trace code, the test ROM) takes about 5 minutes. One run of 3000 frames
takes about 15 seconds. `--help` lists the other options.

`record.sh` does these steps:

1. It copies the tracked files to `OUT/build/tree`, extracts the ROM there and builds the US ROM with the
   sha1 check on. `OUT/build/us.elf` is a copy of its ELF. `oracle.py stamp` writes the commit and the
   CRC32 of the uncommitted changes.
2. `oracle.py gen` reads the US ELF and writes the trace code (`trace.c`: the state list's declarations,
   `oracle.c`, `hooks.c`, a wrapper for each call site of `osGetCount` and `osGetTime`, the trampolines of
   the entry hooks and the level warp), the state table source (`state_tab.c`) and the patch plan
   (`gen.json`). See "The hooks".
3. The toolchain compiles `trace.c` and `state_tab.c` as a game file, with `-O2`. It links the trace code at
   its place in the upper RAM with the symbols of the US ELF (`trace.ld`). `state_tab.o` is not linked.
4. `oracle.py check` finds each root symbol of the state list in the ELF, makes the state table, runs the
   hook check (see "Call sites") and checks the trace code. It writes the files that the emulator front end
   loads to `OUT/build/load/`.
5. `oracle.py patch` writes the patch plan into the ELF, and the ROM steps of the build make the test ROM
   (`OUT/build/test.z64`). `oracle.py layout` runs the layout check (see "The layout check").
6. `orarun.py` writes the trace code and the state table into the upper RAM, runs the ROM in the emulator
   and drains the trace into `OUT/runs/<run>/stream.bin`.
7. `oracle.py pack` writes the recording `OUT/<run>.orc`. A run that did not complete writes
   `OUT/<run>.FAILED.orc`, and `record.sh` exits with 1.

With `--reuse`, `record.sh` compares the stamp of the test ROM in `OUT` with the tree now. If they are
equal, it keeps the test ROM.

Everything goes to `OUT` (default `build/oracle`, which git ignores). The ROM, the trees and the logs contain
game data. Recordings are never committed either.

### Record a controller movie on Linux

The controller movie launcher opens the original US game with cxd4, serial angrylion and SDL audio.
Connect the Xbox controller, then use a terminal in the repository. The launcher needs the US ROM
at `baserom.us.z64` and the pinned emulator under `build/live-movie/runtime/opt/m64p`. It also reads an
archive of verified recordings if there is one at `build/live-movie/reference`.

```sh
port/oracle/play-movie controllers
port/oracle/play-movie record --out build/live-movie/first
port/oracle/play-movie replay build/live-movie/first/movie.json --out build/live-movie/replay
port/oracle/play-movie compare build/live-movie/first build/live-movie/replay
```

Choose `--controller INDEX` when the list has more than one entry. For a multiplayer session, give
`--controller` once for each port, in port order: the first index is port 1, the second port 2, up to 4
(section "Controllers at boot"). Xbox A, B, Menu and the
direction pad serve as N64 A, B, Start and the direction pad. The left stick moves the N64 stick.
The left trigger is Z, the two bumpers are L and R, and the right stick operates C buttons.
Press Escape or Ctrl+C to save at the next rendered frame. If SDL reports that the selected
controller disconnected, the recorder sends neutral input until the next rendered frame with
game state and input in the capture, then stops and saves. The terminal and `run.json` report
the first disconnected physical poll, numbered from one, and the number of neutral replies. With more than one
controller, they also name the port, and every port with a controller replies neutral until the stop.
The movie contains the exact input sent to the emulator.

During ordinary movie recording and replay, the game can keep running while the picture
stays still. After 10 seconds without a rendered callback, the terminal reports the pause.
Leave the session open. It reports when rendering resumes. The watchdog allows 150 seconds
from the last observed callback for paced movies, and 60 seconds for unpaced oracle runs
and story observers. The low-level `orarun.py --stall SECONDS` option overrides the timeout.

If the render watchdog stops a physical controller recording, the run remains stalled. When
the recorder has a valid callback with game input and state, it saves the exact controller
polls through that callback in `recovery.movie.json`. Polls after the callback are excluded.
The launcher prints a replay command that writes to a fresh directory. A successful replay
produces the final EEPROM and receipt, so you can use that replay directory with
`record --from-session`.

Use a fresh output directory for each session. To continue from the game's saved progress, pass
the previous session directory.

```sh
port/oracle/play-movie record --from-session build/live-movie/first --out build/live-movie/second
```

The game boots with a private copy of the previous session's final EEPROM. Choose your saved
file in the game. The launcher checks the previous movie, capture, and final save against the
receipt. The new movie includes its starting EEPROM and the previous movie's digest. You can
replay it from `movie.json` alone or use the new session as the parent for another recording.
Omit `--from-session` for a blank EEPROM.

`movie.json` is a standalone controller input file. It contains the physical port, N64 button mask and signed
stick coordinates for each emulator request, including neutral responses for absent ports.
The file also records the ROM and reference identity, the starting EEPROM digest, the controller
layout, and the last rendered callback and poll count. A replay checks that it consumes every
poll in order and captures fresh game state. `reference.orc` contains the game-observed pad data
and state for comparison or for `PORT_ORACLE_REPLAY`. `movie-receipt.json` ties the movie to the
ORC and the final EEPROM. Add `--capture-av` with the pinned observer core to save original VI
surfaces, queued N64 stereo samples and the observer's event log. The SDL audio output goes to
the host audio device. Keep all of these files under ignored `build/` storage.

Use focused sessions for the current native replay. The native reader has a 32 MiB input limit and a 16 MiB state output
limit. A replay with native audio needs the measured timing files and audio comparison described below.

Use `--reference DIR` to select another verified archived reference and `--rom ROM` for the
retail ROM path. `--m64p DIR` selects the pinned Linux emulator bundle with the movie bridge.
Build the bridge against the bundle's `api/` headers with
`cc -shared -fPIC -I"$m64p/api" port/oracle/movie_input.c -o "$m64p/movie-input.so"`.
The host loader must also find the bundle's library dependencies, including SDL2 and the
release's `libminizip.so.1` and `libspeexdsp.so.1`. Use the same archive and runtime for replay.

### Replay a native RT64 recording on the original

Use a completed native session containing `native-movie.json`, `start.eep` and `final.eep`.
Set `native` to that directory. Choose new output directories under `build/`.
The session must start blank or from a verified session. A session of ordinary play that started from the player's
save has no verified parent, so this command refuses it.

```sh
native=build/native-barn
original=build/live-movie/barn-original
repeat=build/live-movie/barn-repeat
port/oracle/play-movie from-native "$native" --out "$original"
port/oracle/play-movie replay "$original/movie.json" --out "$repeat"
port/oracle/play-movie compare "$original" "$repeat"
```

The first command boots the original with the native starting save. It holds each input until
the original game reads its controller. The bridge stops at the first available rendered
callback after the recorded number of game reads. It checks every original input record
against the native samples, including the final count. Read numbers start at one.
`physical-input-epochs.tsv` lists the physical controller requests between game reads.

Read `native-comparison.json` in the original output directory. `first_pad_difference`
gives the first missing, extra or different game input. A null value means every input
matched through the stop. `first_nonunit_state_interval` identifies the first interval with
zero or multiple original logic states. `first_state_difference` compares the last available
original state before the next read with the native snapshot at that boundary.
`action_intervals` and `original_landmarks` show the positions, maps and menu states that the original reached.

The replay and compare commands check that the original reproduces its own portable movie,
trace endpoint and final save. A successful replay can still have a different result from the native run.
If the action, endpoint or final save differs, keep both sessions for diagnosis.
Continue the campaign from the last verified reference save.

## Record attract audio timing

The audio replay needs the queue length and sample count of each audio dispatch. Use an existing US attract
recording from `record.sh` with mode 2 and 2,400 rendered frames. Keep its `attract.orc`, `runs/attract`, and
`build` together. The tool checks the test ROM and trace CRCs and the guest instructions at the observation
points. To create a fresh reference in an unused path, run `port/oracle/record.sh --frames 2400 --out
build/oracle-attract attract`.

On x86-64 Linux, build the measuring image from the same local `conker-emu-dyntrace` image that recorded the
original. The build downloads the pinned core source for Mupen64Plus 2.6.0 and checks its SHA-256. The observer
reads guest registers and memory from the host. The image enables the signed DIV correction by default.
Pass `--build-arg SIGNED_DIV=0` to build the earlier audio observer configuration.

```sh
podman build --pull=never -t localhost/conker-emu-audio-observer:signed-div port/oracle/audio-observer
AUDIO_OBSERVER_IMAGE=localhost/conker-emu-audio-observer:signed-div \
    port/oracle/record-audio-timing.sh build/oracle-attract build/attract-audio
```

The last command runs stock, observer disabled, and two independent observed runs, one at a time. The runs
extend four rendered frames beyond the original so that a dispatch can bracket the last STATE. All four streams
must match byte for byte. Their prefix must match the whole original stream, including the records after the
last STATE. The two observer logs must also match. The tool writes `audio-timing.bin` in the new output directory
and leaves the original recording in place. Keep both directories under the ignored `build/` directory.

To regenerate the sidecar from captures that already exist, run the command below. The tool uses
`audiotiming.py` from boot through the actual STATE count in `attract.orc`. The first synth client joins after
one audio dispatch on the US attract recording. The port runs that dispatch before attaching the player,
so the synth starts counting samples at the same point. Set `PORT_ORACLE_AUDIO_TIMING`
to the sidecar when you replay this recording.

```sh
python3 -B port/oracle/capture_audio.py build/oracle-attract --captures build/attract-audio
```

For sample-accurate US audio, set `PORT_AUDIO_MIXER=1` and `PORT_ORACLE_AUDIO_CALLS` alongside
`PORT_ORACLE_AUDIO_TIMING`. Pack the calls from two independent CPU observer captures. Each capture directory
contains `stream.bin` and `events.tsv` from the same run. The packer checks the reference recording and
the two original measurement streams.

```sh
python3 port/oracle/audiocalls.py build/oracle-attract/attract.orc \
    build/attract-audio/audio-timing.bin build/attract-output/first build/attract-output/repeat \
    build/phase4/audio-calls.bin
```

The US attract capture contains 102 main-thread calls that set the output mode or start level music or a sound.
Ten logic frames end after the audio thread reads AI_LEN and before its synth dispatch finishes. The replay
executes the audio thread through its actual AI queue submission, pauses it before synthesis and resumes
it at the next measured dispatch boundary. Each accepted buffer contains the samples written by the native DSP.

The observer labels each AI_LEN read with the frame that the audio thread sees. A STATE commit opens a short
window, which ends when the main thread writes again. In this window the audio thread can still see the old
frame. This is the race of `audiotiming.py`. The packer keeps the label, so such a read becomes the prefix of the
old frame. One case needs more. A second dispatch can start in the same window, after the first dispatch ends.
Its read outpaces the work of the old frame, so its label cannot be right. Then the read takes the frame of its
stream position. Barn to Cog needed this once, at frame 37,507 (dispatch 43,264). The packer still refuses a read
that also outpaces the work of its position frame. It also refuses a read with a label that fits neither its
position nor the window.

### Sequencer calls

The audio timing places a dispatch only between two recorded reads. A main-thread music call between the
same two reads can run before or after that dispatch, and the port cannot tell which. On the first campaign
recording the game pauses at logic frame 5,822. The original ran a dispatch during the cutscene update, before
`music_pauseAll(1)`. The port ran it after the pause, so the music stayed paused one dispatch longer and the
later music markers came one logic frame late.

So the clock observer (`av-observer/clock.inc`) also logs the 21 music calls of `seqplayer.c` that change a
sequence player: play, stop, pause, volume, channel fades, mutes and masks, pans, effects, markers and a new
sequence. It skips calls from `seqplayer.c` itself, because the port's link wrap sees only calls from other
files (`src/replay/oracleseq.c`). Its log starts with the line `# calls sequencer`. From such captures `audiocalls.py`
writes an ACP2 file. The port then pins each of these calls to the original's count of completed dispatches,
as it pins `audio_playSound`. The packer rejects a sequencer call made inside a dispatch. An ACP1 file from an
older observer pins no sequencer call, so the attract files stay valid.

The replay stops with the names of the calls in three cases. The port makes a sequencer call that the file
does not have. The port makes the calls in another order. The port does not make a recorded call in its
frame. An example is "audio calls: expected
audio_setSeqVolume (player 0) in frame 7, got audio_pauseSeq (player 0) in frame 7"
(`tests/test_audiocalls.c`).

### sound_stop calls

`sound_stop` tests the voice pointer of the handle's slot, and the audio thread clears that pointer when the voice
ends. Like a music call, a `sound_stop` call between two recorded reads can come before or after a dispatch. The port
made some of them one dispatch early, so it posted a stop early or stopped a voice that had ended on the original.
On the Cog Land to Bronto Cavern recording the rounding of the sound player's `samplesLeft` then drifted, and a
voice ended one dispatch late. So these calls are pinned as audio calls.

The clock observer logs each `sound_stop` call at its second instruction (`0x100111CC`), before the voice-pointer
test, with the handle in `a0`. A site at a function's entry loses the first call (see the sequencer sites).
The log has the line `# calls sound_stop`, and `audiocalls.py` then writes an ACP3 file: the ACP2 calls and the
`sound_stop` calls (kind 6, argument the handle). The packer rejects a call made inside a dispatch. One port edit
names the body of `sound_stop` `port_soundStopBody`, so the oracle's `sound_stop` (`src/replay/oracle.c`) sees the calls
from `dynamicsound.c` too and runs the audio replay to the recorded count before the body. An ACP1 or ACP2 file
pins no `sound_stop` call. The replay stops by name on a call that the file does not have ("audio calls: extra call
sound_stop (handle 0x932a) in frame 1820 (the next record is ...)") and on a recorded call that the port does not
make ("missing call").

One more kind is pinned in the same way: the store of the bank release flag (next section).

### The bank release store

`game_loadLevel` (`levelstart.c`) sets `gReleaseRawBanksPending` to 1 on the main thread. The audio thread reads the
flag at the start of its next dispatch (`audio_updateBanks`). Then it releases every raw sound bank that no voice
uses. So the voices that end before the store decide which banks stay loaded. On the original, the level load runs
one or more dispatches before the store. The port ran none there, so it made the store at the last audio boundary
before it. Then a bank stayed loaded in the port only, a later eviction picked another bank, and a voice started
one dispatch late, after its bank's DMA. On Barn to Cog and on Cog Land to Bronto Cavern, a `sound_isPlaying` read
then differed. So the store is pinned as an audio call ([question 80](../docs/questions.md#question-80)).

The clock observer logs the store itself, `sw t4,-0x1c7c(at)` at `0x15007C60` in the game overlay. That PC is in
the middle of a compiled block, so the observer does not lose the first store. The row has `t4` (1) and `at`
(`0x80040000`) as its arguments. The log has the line `# calls release_banks`, and `audiocalls.py` then writes an
ACP4 file: the ACP3 calls and the stores (kind 7, argument 0). The packer rejects a row with other register values
(other code at that address), a store on another thread and a store inside a dispatch. One port edit in
`levelstart.c` calls `port_beforeReleaseRawBanks` (`src/replay/oracle.c`) right before the store, and it runs the audio
replay to the recorded count. An ACP1, ACP2 or ACP3 file pins no store, so the attract fixture `attract-v5` (ACP3)
stays valid. The replay stops by name on a store that the file does not have ("audio calls: extra call the bank
release of game_loadLevel in frame ...") and on a recorded store that the port does not make ("missing call").

Free play has no recorded counts. There the same port edit calls `port_afterReleaseRawBanks` right after the store, and
the main thread waits until the audio thread has read the flag (`port_waitAudioDispatch`, `src/platform/os.c`). In free
play the level load takes no virtual time. Without the wait, the first dispatch after the load moved every unreferenced
raw bank to the release list and then fetched the new level's first sounds and music in the same dispatch. A fetch
cannot take a record from the release list, so with all 50 records loaded or released, `audio_fetchBank` stopped by name
("no free bank record and none to reuse"). No measured strict replay fetches in the dispatch of a release. In replay the
call does nothing.

The port waits for at most two dispatches. Each wait ends after 8 retraces if no dispatch ends, so the main thread waits
for 16 retraces at most. A wait that ends this way logs "audio dispatch wait: no dispatch in 8 retraces, the main thread
goes on" (`src/platform/os.c`). The wait changes the timing of each level load in free play. So a native movie recorded
before this change does not replay: `--replay` stops at its first level load with "native state differs before pad N"
(`tools/play`).

Build the observer from `port/oracle` (the image tag is free):

```sh
podman build --pull=never -t localhost/conker-oracle-sequencer:clock -f port/oracle/av-observer/Containerfile port/oracle
```

### The start of a song over a running one

`audio_playSequence` stops the player's old song and then reads the player's state in a bounded loop until the song has
stopped. On the N64 the audio thread runs during the loop. In free play the main thread's work takes no virtual time, so
the loop ended at its bound with the state "playing". The `audio_playSeqIfStopped` call that follows then started
nothing, and the new song was lost. This happens when a new song takes a channel where a song still plays: when a
level load frees the tracks while their songs play, and also in the title menu (song 38 over song 34). For example,
the barn arena (level 16) after the fall from the barn had no music.

A second fault has the same root. The tune update of the next frame read a new song's player as still stopped, because
the audio thread had not yet handled the play request. It took the song for ended and freed its track. The song played
on, but the game no longer managed it: no ducking under dialogue, no fades. Before the repair this happened at each
free-play song start of a forced level change run (reads 1274, 1920 and 4704). With the N64's timing (the w2 strict
replay) the next read already saw the song playing, and the track stayed.

So in free play (`src/replay/oracleseq.c`):
- the wrapper of `audio_playSequence` stops a song that still runs and waits until the audio thread has stopped it
  (`stopOldSong`, `port_waitAudioDispatch`), for 30 dispatches at most. The N64's own loop also holds the main thread
  there until the song has stopped.
- after a play, stop or pause request that changes the player's state, a read of the state (`audio_getSeqState`)
  gives the state that the request makes until the audio thread has changed it, for 2 dispatches at most
  (`port_seqStateSeen`). The main thread does not wait for it. A first form waited for the next dispatch, and in real
  time each of those waits took one retrace (16.6 to 17.3 ms, 5 waits in a forced level change run).
- `audio_playSeqIfStopped` reads the state itself. Only if a pending pause, or a pending stop of a paused song, changes
  what the call does, the call first waits until the audio thread has handled the request (for 2 dispatches at most).
  The forced level change run does not meet this case.

This changes the free-play timing, so it comes with native movie version 3 ([Movie
versions](../docs/replay.md#movie-versions)): it acts only if `PORT_LIVE_MOVIE_VERSION` is 3 or more. The launcher gives
the current version to ordinary play and new recordings, and a movie's own version to its replay or recovery, so a movie
of version 1 or 2 replays as it was recorded. Nothing here acts in strict replay. In the w2 reference the old song had
already stopped when level 16 asked for song 16 (logic frame 49,318), so strict replay did not meet the first fault
there.

### The sound player's masked sections

The pinned `audio_playSound` count is the count at the call's entry. The call then allocates a sound state and posts the
start event (0x4000) to the sound player's queue. Each of these two steps runs with interrupts masked
(`osSetIntMask(1)`), but the audio thread can preempt the main thread between them. On Bronto, frame 32,507, the N64
entered the call before dispatch 43,132 and inserted the event after it. So the sound started one dispatch later than in
the port, and a `sound_isPlaying` read of STATE 32,513 differed. In frame 32,977, the allocation also came after the
dispatch and took a record that the dispatch had just freed. So every main-thread post to the sound player's queue and
every sound-state allocation is pinned ([question 85](../docs/questions.md#question-85)).

The clock observer logs four sites, each in the middle of a compiled block, after the `osSetIntMask(1)` of its
function returns. No dispatch can run between the mask and the site, so the row's count is exact:

- `0x1001C260` in `n_alEvtqPostEvent`, `lw t9,0(t8)`, only for the sound player's queue (`t8`). The row has the
  event type and the flags. The block starts at `0x1001C25C`, where the path without the mask joins, so the packer
  rejects a main-thread row whose flags do not have 2.
- `0x10017124` in `audio_allocSoundState`, `sw t6,36(sp)`. The row has `t6`, the record that the call takes, and
  the sound index.
- `0x1001761C` in `audio_stopSoundsWithFlags` and `0x1001779C` in `audio_setSoundGroupVolume`, `lui t6,0x8003`.
  These two functions mask their whole loop of posts, so the posts in the loop have the count of the outer mask.
  The row has the loop number (1 or 2) and the flags, or the group and the volume.

The log has the line `# calls sound_queue`, and `audiocalls.py` then writes an ACP5 file. It holds the ACP4 calls,
the allocations (kind 8, argument the sound index), the posts (kind 9, argument the event type) and the loops (kind
10, argument the loop number shifted left by 24, or the value). The records keep the 16-byte form of the other
kinds, and the magic tells the replay that the file has them. New kinds are used because the posts come from many
paths, and a post does not always belong to a pinned call. The packer leaves out the audio thread's rows. It
rejects a row of another thread, a main-thread post without the mask, an unknown loop value and a section inside a
dispatch.

Four port edits call the oracle before the masked section: `port_beforeSoundAlloc` in `audio_allocSoundState`,
`port_beforeEvtqPost` in `n_alEvtqPostEvent`, and `port_beforeSoundLoop` in `audio_stopSoundsWithFlags` and
`audio_setSoundGroupVolume` (`src/replay/oracle.c`). Each runs the audio replay to the recorded count. `n_sndplayer.c`
keeps its player static, so the oracle finds the queue through the synth client whose handler is
`_n_sndpVoiceHandler`. A post inside a loop is pinned too, with the count of the loop. If a post still needs one
more dispatch while interrupts are masked, the replay stops by name ("needs dispatch ... inside a masked section").
It does not run a dispatch inside a masked section. An ACP1 to ACP4 file pins no section, so the attract fixture
`attract-v5` (ACP3) stays valid. The replay stops by name on a section that the file does not have ("audio calls:
extra call the sound player post of event 0x400 in frame ...") and on a recorded one that the port does not make
("missing call audio_allocSoundState (sound 0x6e) in frame ...").

Two places on the main thread are not pinned:

- The sequence player queues (`n_csp*`, the music players). Their posts can have the same preemption race, but only
  the sequencer calls are pinned (kind 5, ACP2). If a replay stop shows the race, the same pins are allowed there.
- The `n_alEvtqNextEvent` call in `n_alSndpNew` (`n_sndplayer.c`), which `audio_init` (`seqplayer.c`) calls once.
  It takes the first event of the queue right after the pinned init post (event 0x20, frame 0). In every version it
  has no interrupt mask of its own.

### Returns of sound_isPlaying

`sound_setVoiceParam` (`dynamicsound.c`) first asks `sound_isPlaying` whether a sound still plays. Then it loads the
voice pointer of the sound's slot again, and posts the change to that voice. The audio thread sets the pointer to
NULL when the voice ends, and `audio_postSoundEvent` posts nothing to a NULL voice. The two loads are not under one
interrupt mask, so on the N64 a dispatch can run between them. The recording has a VALUE 2 record for the first load
and nothing for the second, so the port could not tell whether the dispatch came before or after the second load (the
limit of "Sequencer calls"). In seg14, logic frame 33,861, the voice ended in dispatch 51,198, which ran right after
the record of a read of 1. The N64 posted nothing. The port ran that dispatch at the next audio record, so its voice
still played, it posted, and the replay stopped with "extra call the sound player post of event 0x4".
So each return of 1 from `sound_isPlaying` is pinned.

The clock observer logs the return of the trace code's wrapper to the game: `jr ra` at `0x1041108C` in `orc_isPlaying`
(`build/trace.map` of the reference trace build). Both paths of the wrapper join there, after the
VALUE 2 record commits. The row has the value returned (`v0`) and the handle. The record writer masks interrupts from
`orc_open` to `orc_close`. If a retrace comes while the record is open, the dispatch runs when `orc_close` restores
the mask, so it runs before the site, and the row's count includes it. The log has the line `# calls is_playing`,
and `audiocalls.py` then writes an ACP6 file: the ACP5 calls and the returns of 1 (kind 11, argument the handle).

The site is in the trace code, not in game code, so another trace build can move it. So the packer pairs the rows, in
order, with the main-thread VALUE 2 records of the recording. The count must be equal, and each row must have its
record's frame and value. Its cursor must lie between the end of the record and the next main-thread record (other
threads can commit records in between). A site that loses a run, or a site of another build, stops the pack by name. The
packer also rejects a row of another thread and a row inside a dispatch. It writes only the returns of 1. A return of 0
is checked and left out.

The oracle's `sound_isPlaying` (`src/replay/oracle.c`) runs the audio replay to the recorded count after a compared read
of 1, before it returns to the game. No game file changes. An ACP1 to ACP5 file pins nothing new, so the gate references
(ACP5) and the attract fixture `attract-v5` (ACP3) replay as before. The replay stops by name on a return of 1 that the
file does not have ("audio calls: extra call sound_isPlaying (handle 0x0374) returning 1 in frame ...") and on a
recorded one that the port does not make ("missing call").

A small window stays: a dispatch can still start in the few game instructions between the return and the second load,
where interrupts are not masked. No recording has shown it.

### MP3 starts on the audio thread

The audio timing has a boundary at each MP3 startup: the entry of `mp3_playStream` and the moment its tables are
ready. Most starts run on the main thread, for example a level's music. A sequence can also start a stream itself,
with controller 0x1A (`audio_ctrlMp3Start` in `seqctrl.c`). That start runs on the audio thread, inside the synth
dispatch that plays the event. The observer logged it at the main thread's stream position. So the packer made a
startup boundary there, before the normal boundary of the same position. The replay runs that dispatch only at
the normal boundary, and the oracle passes over a startup off the main thread. So the frame ended with the startup
boundary still next, and the replay stopped with "audio timing: missed boundary". Barn to Cog first does this in
frame 83,617.

The audio observer now logs the running thread (`__osRunningThread->id`) in the value column of each startup row
and of the first synth client row. `capture_audio.py` gives each startup row a fifth word, the thread: 3 for the
main thread and 4 for the audio thread. A log of an older observer has 0 there. Then the dispatch bracket decides:
a startup between the call and the return of `n_alAudioFrame` is on the audio thread. A thread that disagrees
with the bracket stops the pack by name. `audiotiming.py` makes a boundary only for a main-thread startup.
A row with four words is a main-thread row. The port needs no change: it meets the start in the
dispatch that runs it.

### More than one MP3 startup at one boundary

The audio timing file is a list of pairs: a word and a work count. The low 30 bits of the word are the position of
a record in the recording. The two high bits are the phase: 3 for the first synth client, 2 for the entry of
`mp3_playStream` (START), 1 for the moment its tables are ready (TABLES), and 0 for the normal boundary of the
record. The markers of one record come before its normal boundary. Until seg11 the phase of each marker had to be
lower than the one before it at the same record. So a record could have only one START and one TABLES.

In seg11 the game starts two MP3 streams before its next main-thread record: at byte 35,370,088 of the observer's
stream, logic frame 21,915. Both runs of the observer measured entry, tables, return, then entry, tables, return again.
At the first entry 24,482 dispatches were complete, and at the other five rows 24,483. So the rule now has one
exception: a START can also follow a START or a TABLES of the same record. The file then holds START, TABLES, START,
TABLES and the normal boundary, in the order of the measurement. A START can follow a START when a startup returns
before its tables are ready. The magic, the header and the size of a pair do not change. A file without such a record
packs byte for byte as before, and the port reads it as before.

`audiotiming.py` (`check_boundary`) and the port (`loadAudioTiming` in `port/src/replay/oracle.c`) check the same rule.
The port takes the markers in the order of the file. The wrapped `mp3_playStream` takes the next START before the
body runs, and `port_oracleMp3TablesReady` takes the next TABLES when the tables are ready. Each one runs the audio
to the work of its marker. So the port replays the startups in the N64 order, and a startup in another order stops
with "audio timing: missed boundary". The port's old limit on the count of pairs (three for each record, plus one)
is gone. Now the count cannot pass the number of words in the recording. `port/tests/test_oracle_mp3startups.c`
replays the seg11 shape.

## Check headless US attract mode

Run `port/ci.sh` to build GCC and Clang in Debug and Release. Use the original attract recording, its
measured audio timing file, and the same US ROM that the recording used. From the repository root, run:

```sh
python3 -B port/oracle/check_attract.py build/oracle-attract/attract.orc \
    build/attract-audio/audio-timing.bin baserom.us.z64
```

The original runs for 2,400 rendered frames and produces 2,403 game logic frames. The check compares the state fields,
frame numbers, flags and invalid masks in every logic frame. Each build must also exit cleanly and report all 12,503
compared VALUE reads (sources 1, 2, 5 and 10: 3,388, 1,802, 97 and 7,216). The two Clang builds are the gate: the check
fails if either fails or is not built. The GCC builds run if they are built, and the check reports their results as
information only. GCC evaluates call arguments in another order than IDO, so its random effects can differ from the
reference ([ADR 0019](../docs/adr/0019-clang-for-replay-gates.md)). The recording, four output files and logs stay
together in a new directory under `build/`. The separate `romdata_boot` CI test runs without a recording.

From STALE site 6 on (`camera_collide`, "Stale stack values"), the attract check needs a recording with STALE records.
The camera probes the walls from logic frame 0, so the old fixture `build/oracle-fixtures/attract/` stops there. Use
`build/oracle-fixtures/attract-v2/`, with the same file names. Its `reference.orc` is the old one with 424 STALE records
of site 6, from one pass of the stale-value observer on the same test ROM. Without these records it is the old
recording, byte for byte. Its `audio-timing.bin` is packed again from the captures that pack the old timing byte for
byte. Every boundary, dispatch and AI input stays, and only the positions and the CRC change. The picture and sound
captures in `build/oracle-fixtures/hardware-final/` do not change. They come from a low-level emulator (cxd4 and serial
angrylion), not from an N64. The check packs the audio calls and the VI clock from them with the recording that it is
given.

From the compare of VALUE sources 2, 3 and 5 on, the attract check uses
`build/oracle-fixtures/attract-v3/`. The port reads its timing with a boundary at every compared VALUE read, so
it refuses the `attract-v2` timing. Its `reference.orc` is the `attract-v2` recording, byte for byte: one pass of
the observer with STALE site 8 gave the same 424 rows of site 6 and no row of site 8. Its
`audio-timing.bin` is packed again from the same captures. Every boundary of `attract-v2` stays, with its
phase and work, and 1,899 boundaries are added, one at each read of source 2 (1,802) and source 5 (97). The 3,055
dispatches and every AI input stay. 

From STALE site 9 on, the attract check uses `build/oracle-fixtures/attract-v4/`. One pass of the
observer with site 9 gave the same 424 rows and no row of site 9, so its two files are those of `attract-v3`, byte
for byte.

```sh
python3 -B port/oracle/check_attract.py build/oracle-fixtures/attract-v4/reference.orc \
    build/oracle-fixtures/attract-v4/audio-timing.bin baserom.us.z64 \
    [--output-reference build/oracle-fixtures/hardware-final]
```

From the `sound_stop` pin on, the fixture `build/oracle-fixtures/attract-v5/` has the files of
`attract-v4`, byte for byte, and `audio-calls.bin`: an ACP3 file packed from two clock captures of the attract run
with the `sound_stop` site. Without the sequencer and `sound_stop` records it is the ACP1 file that the check packs
from `hardware-final`, record for record. So the AV check of `attract-v5` pins the sequencer calls and the 5
`sound_stop` calls of the attract run too. Pass the file with `--audio-calls`:

```sh
python3 -B port/oracle/check_attract.py build/oracle-fixtures/attract-v5/reference.orc \
    build/oracle-fixtures/attract-v5/audio-timing.bin baserom.us.z64 \
    [--output-reference build/oracle-fixtures/hardware-final \
     --audio-calls build/oracle-fixtures/attract-v5/audio-calls.bin]
```

The check runs the builds in parallel. `--jobs N` sets the number of builds that run at a time. The default is the
number that fits in 8 GiB, at 1 GiB a build (`JOB_MEMORY_GIB` in the script). One build took at most 0.3 GiB on
2026-12-08, so the default runs all four builds at once, in about 1.2 GiB. If a later change makes a build need more
memory, measure it and raise `JOB_MEMORY_GIB`. Each build writes its own log, `<build>.log`. The script prints each
build's messages in the fixed order of the builds, so the output does not depend on which build ends first. The last
line is `attract check: PASS` or `attract check: FAIL`.

The full check must pass before a change merges. Run it after a full `port/ci.sh` on the same tree, headless and with
`--output-reference`. Before a pull request, run the quick tier: add `--quick`, headless and with `--output-reference`.
It checks Clang Release only, in about 30 seconds. It runs only if a file that changed since the base commit
(`port/tools/portbase.py`, or `--base`) can change a native run: the game source, `port/src`, `port/include`, the
oracle, CMake, the build's lists or the toolchain. For a change of documents, tests or tools only, it prints the reason
and passes. A quick check is not a merge gate, and its last line says QUICK. Each directory `build/attract-check-*` of
an A/V check holds about 7.5 GB. Delete it when you no longer need it.

The complete US recording contains 350 fields per STATE. The timing capture covers 17,824 boundaries
and 3,055 audio dispatches. Dispatch zero occurs before the first synth player joins. With the original
AI divider, a request for 22,020 Hz produces 22,018 Hz. This reproduces the music marker on both logic
frames 2100 and 2101 and the animation change for all three actors. An independent capture checked all
nine marker messages against the original.

## One build

A recording belongs to one build of the reference. The patches send calls through the trace code, and that
changes the emulator's timing. The trace code's own length changes its run time. So a change to the trace
code, the hooks or the state list gives other recorded input. The header identifies the build with four
fields:

- the commit that the test ROM was built from,
- the CRC32 of the uncommitted changes of that build (0 for a clean tree),
- the CRC32 of the test ROM,
- the CRC32 of the trace code. It is not in the test ROM, so the ROM's CRC32 does not cover it.

`dump.py --diff` and `dump.py --replay-check` refuse two files of different builds. `record.sh --replay`
refuses a recording of another test ROM or of other trace code.

## The emulator

The core takes a ROM's settings from `mupen64plus.ini`, by the MD5 of the ROM. The test ROM is not in the
file, so the core gives it the defaults: a 4K EEPROM. The retail ROM's entry says EEPROM 16K, 4 players
and rumble. `orarun.py` gives the core a data directory of its own for each run. It has links to the
image's files and a `mupen64plus.ini` that adds the test ROM with the keys of the retail entry. Nothing of
the emulator is committed. Then `orarun.py` reads the settings back from the core (`M64CMD_ROM_GET_SETTINGS`).
If the save type is not EEPROM 16K, it stops. The header has the save type, the core's `CountPerOp` and the
RDRAM size (8 MB).

The game's own probe shows the save type. In each recording the probe result (VALUE source 6) is 2, a 16K
EEPROM. So `cont_runEepromRequest` reads and writes the EEPROM as the original game does with its save chip.

## The recorded input

Each record has the id of the thread that made the read (`__osRunningThread->id`). The port runs the game
threads one at a time in a fixed order (ADR 0007). It replays each record on the same thread, at the same
call.

| Record | Where it is recorded | What the port replays |
| --- | --- | --- |
| MSG | `game_processMessage`, after `osRecvMesg` from `gGameMesgQueue` | the order of the messages (1: start a logic frame, 2: a graphics task is done), and `gFrameTicks` as the main thread sees it then |
| PADS | `cont_readPads`, after `osContGetReadData` | the four pads of the poll, with the error byte of each pad |
| COUNT | each `osGetCount()` call of game code | the value, at the same call site |
| TIME | each `osGetTime()` call of game code | the 64-bit value, at the same call site |
| VALUE | the reads of "Values that other threads write" | the value, at the same read |
| DATA | the reads that give bytes, with the call's result | the result and the bytes |

These records are not input. The port does not replay them:

| Record | Where it is recorded | What it is |
| --- | --- | --- |
| TICKS | `game_updateFrameTiming`, at its entry | the value that the logic frame uses, after the demo playback replaced it |
| TICKW | `sched_startGfxTask` (scheduler thread) | each value that the scheduler stores in `gFrameTicks`, and whether the main thread was in a logic frame then |
| STATE | the sync point | the state trace |

Notes:

- The scheduler thread writes `gFrameTicks` and then sends message 1. The MSG record has the value as
  the main thread receives it. The demo playback (`os_playDemoInput`) reads that value and then replaces
  it.
- The game reads the controllers through the SI. `osContGetReadData` writes only the error byte of a pad
  that does not answer, so the rest is old stack data. `cont_readPads` clears such a pad, and the PADS
  record writes 0 for it.
- The US game does not call `osContInit2`, the only game function that calls `osGetTime`. So no
  recording of this version has a TIME record. The kind stays in the format for the other versions.

## Values that other threads write

Every value that another thread writes and the main thread reads is recorded input (ADR 0002). Two searches
found them:

- `crossthread.py` reads the disassembly of the test ELF. It lists the globals that code of the audio or the
  scheduler thread stores to and main-thread code reads. It found 64 addresses.
- `replay-test.sh` finds the values that code reaches through a pointer, which the static search cannot see.
  A value that is not recorded makes the replay stop at the first read that differs. The sequence-player
  state was found this way.

Recorded at the read, or at the function that returns it to game code:

| Value | Written by | Recorded at | Source |
| --- | --- | --- | --- |
| messages of `gGameMesgQueue` and their `gFrameTicks` | scheduler | `game_processMessage` | MSG |
| the pads (`__osContPifRam`, the scheduler starts each read) | SI, scheduler | `cont_readPads` | PADS |
| the MP3 play state (`gStreamVoice.playState`) | audio (`mp3_pullFrame`) | `mp3_getPlayState`, which `mp3_isPlaying` and ten other callers use | VALUE 1 |
| the voice state: `gVoiceSlots[].voice`, which `audio_freeSoundState` clears, and the state of the voice | audio | the results of `sound_isPlaying`, `sound_isLooping`, `sound_isSoundPlaying` and `sound_startVoice` (the handle) | VALUE 2-5 |
| the lip-sync tags (`gMp3MessageRing`) | audio (`mp3_pushMessage`) | `mp3_popMessage`: the size and the bytes | DATA 8 |
| the music markers (`gMarkerQueues`) | audio (the sequence players) | the non-blocking `osRecvMesg` of `music_readMarkers` | DATA 9 |
| the sequence-player state, a channel's fade volume, the tempo | audio | `audio_getSeqState`, `audio_getChannelFade`, `func_10008B2C` | VALUE 10-12 |
| the EEPROM probe, the write timer, the EEPROM data | SI, timer interrupt | see "The EEPROM" | VALUE 6, 7, DATA 0x10 |

The sound functions run their own body and then record what it returns. A wrapper of init code can run
before `dyn_orInit` writes the entry words. So it tests a word first, and it counts a call that comes before
(the header's `unhooked_init_calls`, 0 in every run).

`gFrameTicks` has a coarser capture. The main thread reads it in many functions. A hook at each read would be a patch at
each read. The MSG record has the value at the receive. The
scheduler can store the next logic frame's value while the main thread is still in a logic frame. TICKW records these
stores, and the header counts them (`sched_inframe_writes`). The attract run had 1 and the L4 walk had 2. In
replay mode the scheduler's store does not reach the main thread, and both replays still give every record
again. So the coarser capture was equal for these runs. It is not a proof for every run.

The port gives the main thread the recorded `gFrameTicks` at each receive (`port/src/replay/oracle.c`). It does not undo
the scheduler's store, as the reference does. For the store to reach a pass of the main thread, the scheduler thread
must run in that pass. In the port, an event such as a retrace comes only at an idle time, with no game thread that can
run (`port/src/platform/os.c`). On 2026-12-05, a temporary probe in GCC Release replayed a fresh attract recording to
the port's stop (logic frames 0 to 445). `gFrameTicks` did not change in any pass of the main thread. Two events came in
a pass, both timers (logic frames 0 and 422), and no retrace came. The fresh recording had no store in a frame either
(`sched_inframe_writes` 0, against 1 in the older attract run above). So the store changes no STATE or VALUE result of
this recording. A later recording can have such a store. The port does not handle that case yet.

Found and not recorded, with the reason:

| Value | Why it is not input |
| --- | --- |
| the game heap (`gHeapFreeHead`, `gHeapLargestFreeSize` and the others) | the audio thread allocates from it (`audio_fetchBank`). The main thread's blocks can get other addresses. An address is not state, and the replays agree. The heap's numbers (the largest free size) change when the audio thread allocates, so they are not in the state list either. If an allocation fails, the result depends on timing. The header counts failed allocations (`heap_alloc_failures`), and the strict reader refuses a recording with one, unless the recording's heap refusal list names each failure ("Heap refusals") |
| `gObjectWalkDepth`, `gObjectWalkNext` | the scheduler thread draws the screen effects (`colourfb_drawScreenEffects` from `sched_finishGfxTask`). It pushes and pops the shared walk stack while the main thread waits, so the main thread sees the depth it left |
| the flag 4 of a screen effect | the same draw clears it. Only that draw reads it |
| `gCutsceneStates` | the scheduler only reads it |
| the message queues of the SI, the scheduler and the PI | blocking receives: the main thread waits for the message, whatever the timing |
| `audio_playSequence`'s wait for a player to stop | a bounded wait: the result is the same unless it times out. In free play it did time out, and the new song was lost, so the port waits before the call ("The start of a song over a running one") |
| the OS's thread queues, the interrupt mask, the timers, `gResetPending` | the SDK, or a reset only |
| `gDebugStatusCode` | only the fault debugger reads it |
| `n_syn`, `n_alGlobals` | `n_alClose` writes them, and the game never calls it |
| the sound-state free list | `audio_freeSoundState` (audio) puts a state back, and `audio_allocSoundState` (main) takes one. The main thread can get another state. A pointer is not state, and the replays agree. If the list is empty, the result depends on timing. The header counts this (`sound_alloc_failures`), as for the heap. No run had one |
| `gStreamVoice` low-pass, its play state and ramp length, `gMp3TablesLoaded`, the audio manager's own data | audio work only, or the audio thread writes them too: no main-thread value comes from them but through the recorded reads, and the replays agree. The stream's target volume and pan are written by the main thread only, and they are in the state list |
| `__osContLastCmd` | the SDK's last controller command. The scheduler's `osContStartReadData` writes it. The main thread's `cont_readPads` result is in PADS |
| static buffers of `_Printf`, `_Litob`, `sinf` and others | each call writes and reads its own data (the search's address-taken rule) |

## The EEPROM

The EEPROM is input too, and its start state belongs in the recording:

- VALUE 6: the result of `osEepromProbe` in `cont_runEepromRequest` (2: 16K).
- VALUE 7: the result of the non-blocking `osRecvMesg(&__osEepromTimerQ, NULL, 0)` in
  `save_pollEepromWrite(0)`. `cont_runEepromRequest` calls it in each logic frame, but it polls only while
  a timed write is pending. It says whether the 12 ms timer of the next block write expired. The hook is a
  `#define` of `osRecvMesg` in that function, so the blocking polls are recorded too.
- DATA `0x10 | block << 8`: each 8-byte block that the game reads (`func_151DD3A0`, the long read), with the
  result of `osEepromRead`.

Each run starts with an empty save directory, so the EEPROM starts blank (every byte 0xFF). The attract run read 82
blocks. A campaign recording starts from the save that its parent movie earned. The native replay loads that image from
`PORT_ORACLE_EEPROM` and compares each block that it reads with the recording's DATA record of that read
(`port_oracleEepromRead` in `port/src/replay/oracle.c`). The first difference stops the replay by name, so a missing or
wrong seed cannot pass as a game difference later.

When the replay finishes, the port writes its output and then its 2,048-byte EEPROM to the file that
`PORT_ORACLE_EEPROM_OUT` names, if it is set. The port creates that file new and refuses any name that exists already (a
file, a link or a folder), so the export never writes over another file. If the file cannot be created, the port logs a
line and keeps its output. `port/tools/savecompare.py PORT.eep REFERENCE.eep` compares it with the original's
`final.eep` and names the first byte that differs (exit status 0 equal, 1 different, 2 missing or wrong size). The port
takes its save after the last requested STATE record, and the original's `final.eep` is its save at the movie's last
rendered frame. So the compare needs a replay of every STATE record. A save write by the original after the last STATE
record has two possible results. If the port has not made that write, the compare reports a difference, although the
saves were equal at the last STATE record. If the port made the same write earlier, the compare passes, although the
saves differed at the last STATE record. A session that ends with idle input keeps that time free of save writes.

## Controllers at boot

The game counts its controllers once, at boot, from the answer of `osContInit` (`cont_init` in `padinit.c`). The
movie's `port_mask` is that answer: bit i is set for port i + 1. The movie input plugin (`movie_input.c`) marks exactly
these ports present before the game boots, and keeps them present for the whole session. A one-controller movie has
mask 1 (port 1). `play-movie record` with N `--controller` options writes mask 1, 3, 7 or 15 (ports 1 to N). The
recipe `controller-movie.json` carries the same mask, and its SHA-256 is in the ORC header.

Each PADS record has an error byte for each port: 0 for a port that answers and `CONT_NO_RESPONSE_ERROR` (0x08) for a
port that does not. After `pack`, and in `check_receipt`, `play-movie` checks that every main-thread PADS record has
the error bytes of the movie's mask (`check_boot_answer`). In a replay, the port's `osContInit` takes its answer from
the error bytes of the first main-thread PADS record (`port_oracleBootPads`): a standard controller with no pak for
error byte 0, no answer for 0x08. Any other byte stops the run by name. Without a replay, or with no PADS record, the
port answers port 1 only. Every one-controller reference has the error word 0x08080800, so its answer is port 1 only,
as before.

## Call sites

`oracle.py gen` finds the calls of `osGetCount` and `osGetTime` in the game segment's files (all of
`conker/src` but `init/` and `libultra/`). Macros count too (`RANDOM()` and `RANDOM_U16()` in
`areaparticles.c`, `RAND_UNIT()` in `randompoint.c`). Comments and strings do not. For each site it writes a wrapper
(`orc_cN` or `orc_tN`), which calls `orc_count` or `orc_time` of `hooks.c` with the site's code: the file's
index << 16 | the line. The calls of one function are its `jal` words of `osGetCount` (or `osGetTime`) in
address order, and the sites of that function in line order. If the numbers differ, `gen` fails.

The recording has a table of the call sites, the SITES record. A site is its file, its function and its
ordinal: the place of the call among the function's calls, in source order. The table stores the CRC32 of
the path, the CRC32 of the function's name, the ordinal and the build's code of the site. Each COUNT and TIME
record names its site by its index in the table. A replay gives the values in order and checks the site of
each read. At a wrong site it stops.

The hook check of `oracle.py check` reads the relocations of every object of the build. It fails on a `jal`
to `osGetCount` or `osGetTime` that the site table does not have, outside these objects:

- `libultra/`: the SDK itself (its timers, `osGetTime`, the VI manager, the pak id and `osContInit`'s
  wait).
- `init/Sched/SchedInit/schedinit.c`: the pre-NMI thread's wait after the reset button.

It also fails on a site of the table that the build does not have. The build has 96 call sites in 14
functions. The anti-tamper damage code of `effect_spawnHitSplash` has two of them: the test ROM keeps that code,
and the patched check never runs it.

## Replay

Replay mode is the completeness test. The front end pokes the mode, and `orarun.py --replay REC` writes the
main thread's input records of the recording into the upper RAM. In replay mode each hook gives the game the
recorded value in place of the real read:

- MSG: the message of the recorded type. A message of another type waits for its turn (up to 8). The main
  thread gets the recorded `gFrameTicks`, and the scheduler's store does not reach it.
- PADS, COUNT, TIME, VALUE and DATA: the recorded values. Each read checks the kind of the next record and
  its site or source.

The trace code writes the records again. `dump.py --replay-check` compares the replay's main-thread records
with the recording's: every STATE record, less the host's frame number, and every input record. At the
first difference it prints both records and the input before them. If the replay stopped, it prints the
input record where it stopped and why.

`replay-test.sh` records the scenario and replays it twice in the same test ROM: once with the core's
`RandomizeInterrupt` on, once with the cached interpreter (`R4300Emulator 1`). Without replay mode, either
change makes a run differ from the reference (see "Repeatability").

Results on this tree, with the list of 350 entries:

| Scenario | Main-thread records | Logic frames | RandomizeInterrupt on | Cached interpreter |
| --- | ---: | ---: | --- | --- |
| `attract --frames 2400` | 28167 | 2403 | pass | pass |
| `L4 --input walk --frames 3000` | 31333 | 3004 | pass | pass |
| `L47 --frames 1600` (476 COUNT records) | 17694 | 1604 | pass | pass |

The attract and L4 runs have no COUNT record. L47 is the run that tests the wrappers of `osGetCount`. No US run
can test the wrapper of `osGetTime` (see "The recorded input").

Before the sequence-player getters were hooked, both replays stopped near logic frame 990. The recording
read a music marker where the replay called `sound_isPlaying`: `music_freeStoppedTunes` had read another
state of a sequence player.

### What the replay test can see

The replay test sees a wrong input only through its effect on the state list or on the order of the
input. Two tests with one changed read of the MP3 play state (VALUE source 1) in a copy of the attract
recording show this:

| The changed read | Its effect | 46 entries | 350 entries |
| --- | --- | --- | --- |
| the first read after logic frame 440, 0 to 1 | none on the list: see below | pass | pass |
| the first read after logic frame 421, 0 to 1 | the cutscene skip calls `mp3_setVolume(0, 0x2B02)`: `gStreamVoice.targetVolume` is 0 until the next track starts | pass | fail at the next STATE record, in both variants |

The second read after logic frame 440 calls `face_processMessages`, which reads the lip-sync tags. Both lists
catch it, through the input order.

The first read is in `music_update` (`init/Audio/Tune/tune.c`): the record order of each frame matches it.
With 1 in place of 0, it calls `music_setDuck(14000, 0x200, kind12Mask ^ 0xFF)` in place of
`music_setDuck(0x8000, 0x800, 0xFF)`. These write the duck ramp of each channel's track, so the list now has
the duck ramp and the channel of the 12 tracks of `tuneArray`, the pool that `gChannelTunes` (a `static`)
points into. With these 48 entries the test still passes: every STATE record of the replay with the change
equals the recording, the duck ramps too. A measurement gave the reason. At that frame
`gMp3LastTrack` is 0, so the changed branch runs. Only channel 0 has a track (sequence 54), and the duck mask
leaves channel 0 out. Channels 1 and 2 have no track. So `music_setDuck` writes nothing, and the branch that
the change skips would leave the same values (32768 and 2048). This read has no effect on any state at this
frame. It is not a gap in the state list.

## VALUE records in the port

The port compares its own results with the recording's VALUE records. The port runs the audio thread's code too (ADR
0007). So most VALUE sources are results that the port computes, and the port compares them. A source that a device
gives is input. The port must replay it, not compare it.

| Source | Read | Kind | In the port |
| ---: | --- | --- | --- |
| 1 | `mp3_getPlayState` | result | compared |
| 2 | `sound_isPlaying` | result | compared |
| 3 | `sound_isLooping` | result | compared |
| 4 | `sound_isSoundPlaying` | result | compared |
| 5 | `sound_startVoice`, the handle | result | compared |
| 6 | `osEepromProbe` | input of the SI | not compared: the port must replay it |
| 7 | the EEPROM timer poll | input of the timer | not compared: the port must replay it |
| 10 | `audio_getSeqState` | result | compared |
| 11 | `audio_getChannelFade` | result | compared |
| 12 | `func_10008B2C`, the tempo | result | compared |

No VALUE source is a pointer or a host address. The handle of `sound_startVoice` is a number: the slot plus 16
times a count. So no source is left out for that reason. Sources 8, 9 and 0x10 are DATA records. The port compares
each EEPROM block with its DATA record of source 0x10 ("The EEPROM"). It does not read the records of the sources 8 and 9.

How the port sees a read:

- The link wraps the five functions of the compared sources (`-Wl,--wrap` in `port/CMakeLists.txt`). So the
  game source does not change.
- A link wrap sees only the calls from other files. None of the five functions has a caller in its own file
  (`mp3player.c`, `dynamicsound.c`, `seqplayer.c`). So the wrapper sees each read.
- `dynamicsound.c` calls `sound_isPlaying` 4 times, `sound_isLooping` 5 times and `sound_startVoice` 6 times itself. A
  link wrap does not see these calls, and Clang put the code of the first two into their callers. So each one has one
  counted port edit. Each edit renames the original body (`port_soundIsPlayingBody`, `port_soundIsLoopingBody`,
  `port_soundStartVoiceBody`), and `port/src/replay/oracle.c` defines the three functions: the audio boundary, the body,
  then the compare.
- The audio timing (`audiotiming.py`, `VALUE_SOURCES`) has a dispatch boundary at every compared read. So adding a
  source means packing every timing file again. Each boundary runs before the body, as for the other sources. The
  recorder writes the record after the body, so the boundary's work counts the dispatches that ended before the body
  returned. For `sound_startVoice` the boundary before the body gives its three reads of `audio_getSoundPlayState`,
  which choose the handle, the dispatches that ended before them. Its pinned `audio_playSound` call (audio calls) has a
  count of its own. If a dispatch ended between that call and the record, the call's count is lower than the boundary's.
  Then the port runs to the call's count before the body and to the boundary's count after it. With an ACP5 file, the
  body's first pinned call can also be the post of its `audio_stopSound` (kind 9) or the allocation of its play (kind
  8). The same rule uses that call's count (Bronto, logic frame 14,187: post 17,658, record 17,659). In the seven
  campaign references this happens once in 11,361 such calls (Cog Land to Bronto, logic frame 21,676: call 26,164,
  record 26,165). There a boundary before the body would pass the call's count, and the run would stop ("ran ... frames
  of audio before a target of ..."). The count comes from the captures. No replay has reached that frame yet. The test
  `port/tests/test_oracle_startvoice.c` runs this order on a small recording, with the cases where the port runs to the
  boundary before the body only. The timing cannot place a dispatch inside the body.
- Sources 6 and 7 come from the SI and the timer. The port's own EEPROM model gives them now. The section "The EEPROM"
  describes the check against the recording.

The compare (`port/src/replay/oraclevalue.c`, called by `port/src/replay/oracle.c`):

- The port walks the main thread's VALUE records of the compared sources. It skips all other records.
- At each read on the main thread, the next such record must have the same source and value. It must also be
  before the recording's next STATE record, in the same logic frame. A read on another thread is not compared,
  because the strict reader refuses a recording that has one.
- At each STATE record that the port writes, the recording must have no other compared read in that logic frame.
- At a difference, the run stops through `port_fatal` (exit status 134) and writes its output, as at any stop. The line
  gives the logic frame, the number of the read in that frame and both values. The logic frame is the index of the STATE
  record that ends it. A test with one changed record of a copy of the attract recording gives this line:
  `oracle: logic frame 300, read 3: the port reads audio_getSeqState (VALUE 10) = 0, the recording reads audio_getSeqState (VALUE 10) = 1`.
- At the end, the port logs the number of equal reads, for example `oracle: 424 STATE records, 1708 equal
  VALUE reads`.
- `port/tests/test_oraclevalue.c` tests the reader and the compare. An equal read passes. Another value,
  another source, a missing read and an extra read fail.

An early state of the port, measured on 2026-12-05 with the attract recording (2403 logic frames), shows what the
compare finds:

| Build | STATE records | Equal VALUE reads | Where it stops |
| --- | ---: | ---: | --- |
| GCC Release and Clang Release | 424 | 1708: all reads of frames 0 to 423 | a named check for a part that the port did not have yet |
| Clang Release without the `BANK_STATE` edit | 431 | 1748: all reads of frames 0 to 431 | the trap stub `shadow_projectLevelFaces` |

The compare does not find the fault of the second row, wrong lists of sound banks. Up to logic frame 431, the
recording has only sources 1, 5, 6 and 10. Each read of sources 1 and 10 is equal. A test build that also saw
the calls of source 5 in `dynamicsound.c` gave 16 in logic frame 430, as the recording does. Source 2 comes
first in logic frame 432, after the port's stop. So on this path, no VALUE record shows the wrong bank lists.
Sources 4, 11 and 12 are in no recording yet. Only the unit test covers them.

## Stale stack values

This is [question 69](../docs/questions.md#question-69). Some original routines read a local that their code never
writes. The N64 then reads stale stack bytes: what an earlier call left at that depth. No host code can give these
bytes, because the port's stack is the host's. Where the bytes vary between calls, the oracle records them as a
kind of VALUE read, the STALE record (kind 11). Strict replay takes them from the recording. Free play, with no
recording, uses a fixed value for each site (`ostale_freePlay`, `port/src/replay/oraclevalue.c`).

The record must not change what it measures. A hook in the test ROM would run code at the read, and that code's
stack use can change later stale bytes. The trace code already does this: at two swarm spawns of the Barn to Cog
Land recording (logic frames 3,297 and 19,391), the trace code itself wrote part of the template's bytes.
So the test ROM does not change at all. A separate pass on a measuring core reads the
bytes:

1. The stale-value observer (`stale-observer/`) is the pinned 2.6.0 core with the patches of `audio-observer/` and
   its own observer. It is a measuring tool only. At the PC of each site it reads the emulated RAM and registers
   and writes one row to `stale.tsv`: the site, the ring's committed write offset (`0x80400204`), the write
   cursor, the count of STATE records, the running thread, `$sp`, the saved `$ra` and the bytes in N64 memory
   order. It writes nothing to the emulated machine. At the PC where the routine reads the bytes, it checks
   them against the row of the same `$sp`.
2. The observer replays the same input as the recording. Its `stream.bin` must equal the recording's stream, byte
   for byte. That shows that the pass ran the same game.
3. `stale.py add RECORDING ROWS OUT` puts one STALE record in the recording for each row. The ring offset is the
   row's byte position in the stream, so the record goes just before the record that the game wrote next. The
   STATE records before it must be the row's count. A row inside a record, on another thread, with a failed check
   or with lost rows fails.
4. `stale.py check OLD NEW` proves that nothing else changed: NEW without its STALE records is OLD, byte for
   byte. So the STATE stream of the reference is the same before and after.
5. The audio timing and the audio calls (`audiotiming.py`, `audiocalls.py`) hold word positions and the CRC32 of
   the recording, so pack them again from the new recording and the same captures. The packers leave out the
   kinds that the host writes (`orc.HOST_KINDS`: SITES, STALE and END) when they compare the records with
   `stream.bin`.

The test ROM's replay (`replay-test.sh`) does not read STALE records: they are not in `orc.INPUT_KINDS`.

The sites:

| Site | Routine | Bytes | PC of the row | PC of the check |
| ---: | --- | --- | --- | --- |
| 1 | `swarm_createSwarm` (`swarmcentre.c`), its local `template` | `steer` (4 bytes at `192($sp)`), then `subX`, `subZ` and `subY` (3 bytes at `212($sp)`) | `0x151780B0`, after the store of `template.swarm`, once for each call that makes a swarm | `0x1517820C`, the copy of the template into each member |
| 2 | `camera_updateFocus` (`camera_camera.c`), its local `slow` | 1 byte: `slow`, the low byte of `(s32)ext->ropePtr \| ext->ladder` (`$v1`) | `0x151247FC`, the `andi` that keeps the low byte, only when `ext->ropePtr` (`$t7`) is not NULL: in each logic frame where the player rides a rope | none: the next instructions use `$v1` |
| 3 | `camera_easeHeight` (`heighteasing.c`), its local `cappedByCeiling` | 4 bytes: the word at `68($sp)` | `0x1512E3C0`, the `beqz t1` that tests the word (`lw t1,68(sp)` is in the delay slot before it). The routine reaches it only when `camera->Mode` bit 0x100 is clear. A row only when the routine did not write the local: `AvailableModes` bit 0x10 is set, or `CharPtr->floorY` is not below `CharPtr->ceilingY` | none: the next instruction uses `$t1` |
| 4 | `mp3_startTrackAt` (`mp3stream.c`), its local `pan` | 4 bytes: the word at `60($sp)` | `0x100127AC`, the return from `sound_getPanVolumeAt` on the path of an object that is not a camera. A row only when the volume (the word at `56($sp)`) is 0: then `sound_computePanVolume` did not write the pan | none: `lw a2,60(sp)` reads the word two instructions later, and nothing writes it between |
| 5 | `func_150B19E0` (`hoverupdates.c`), its local `BillboardTemplate particle` | 3 bytes: `subX`, `subZ` and `subY` (at `88($sp)`, +0x1C of the template at `60($sp)`) | `0x150B1BB4`, the first instruction of the block that spawns a drop: after the tests `actor->carried != 0` and `(u8)math_random() < 40`. The block has no other exit | `0x150B1D8C`, `jal effect_spawnBillboard`, which copies the template into the drop |
| 6 | `camera_collide` (`cameraocclusion.c`), its local `Actor probe` | 7 bytes: `character_type` and `drawtype` (at `120($sp)`), `inwater` (`289($sp)`) and the word `noshove` (`364($sp)`), at +0x04, +0x05, +0xAD and +0xF8 of the probe at `116($sp)` | `0x1512BEBC`, `jal collision_resolveActorWalls`: in each call of the camera's wall probe | `0x1512BEC4`, the return: the callees read the bytes and write none of them |
| 8 | `swarm_spawnRing` and `swarm_spawnScattered` (`swarmactor.c`), the field `sound` of a new swarm actor, a heap block | 2 bytes: the u16 at `actor + 0xEE` | `0x15175850` in `swarm_spawnRing`, the test `baseType != 10` on the path of the first actor, the actor in `$s0`, a row only when the word `baseType` at `224($sp)` is not 10. `0x1517504C` in `swarm_spawnScattered`, the first instruction after `effect_newObject` returned the actor (`$s1`) | none: no code writes the field before `swarm_updateFlight` reads it |
| 9 | `rope_create` (`swingrope.c`), the field `soundHandle` of a new rope, a heap block | 2 bytes: the u16 at `rope + 0x54` | `0x151ACC48`, the first instruction after `effect_newObject` returned the rope (`$v1`): once for each rope | `0x151AD868`, the read in `rope_update` (`lhu a0,84(s0)`, the rope in `$s0`), at the first read of each rope only: the creak then writes the field |
| 10 | `effect_spawnTaskPulse` (`actortasks.c`), `particle_attachBloodStrip` (`segmentburst.c`), `effect_attachBone8SegmentStrip` (`oscillator.c`) and `blood_attachMirroredStrips` (`bloodstrips.c`), their local `BloodStripDesc desc` | 2 bytes: `desc.sound` (+0x2C), at `96($sp)`, `72($sp)`, `88($sp)` and `72($sp)`. `blood_spawnStrip` copies it into the strip, and `blood_destroyStrip` and `blood_freeStrip` call `sound_stop` when it is not 0 | `0x151AA568`, `0x151938CC`, `0x150EA0D0` and `0x150C7130`, the first `jal blood_spawnStrip` of each routine: once for each call that reaches it | `0x151AA570`, `0x151938D4`, `0x150EA0D8` and `0x150C7138`, the return: `blood_spawnStrip` copies the field and writes no byte of `desc` |
| 11 | `effect_createFallingStream` (`fallingstream.c`), its local `StreamState state` | 1 byte: `soundTimer` (+0x114), at `348($sp)` of the state at `72($sp)` | `0x150DC538`, the `jal memcpy`, only when `effect_newEffectObj` gave an actor | `0x150DC540`, the return: `memcpy` reads the byte and writes no byte of the frame |
| 12 | `actor_startSpawnCutscene` (`killrespawn.c`), its local `type` | 4 bytes: the word at `56($sp)`, when `player_getSpawnPoint` did not write it | `0x1507E064`, the `lw v0,56(sp)` after the call, only when the call wrote no word at `56($sp)` (entries at the `jal` `0x1507E048` and at the three stores of `*outLinkFlag`, `0x1508519C`, `0x150851B0` and `0x150851BC`, note what the call wrote and write no row) | none: the row is taken at the load, and no instruction between the load and the first use of `$v0` (`bnez` at `0x1507E080`) writes `56($sp)` |
| 13 | `sound_computePathPanVolume` (`soundpan.c`), its local `afterBestDist` | 4 bytes: the word at `168($sp)`, the home of `$s4`, when the loop did not set it | `0x1000ADD8`, the `slt at,s3,s4` of the "outside" branch, after `jal math_dot3`, only when the loop ended with the best point last and never set the local (`stale_gate_path_after`, which runs the loop again from N64 RAM) | none: the row is taken at the read |
| 14 | `music_updateSeq34` (`tune.c`), its local `pan` | 4 bytes: the word at `72($sp)` | `0x1000C034`, the return of the first `jal sound_getPanVolumeAt`. A row only when the volume (the word at `76($sp)`) is 0: then `sound_computePanVolume` did not write the pan (`stale_gate_seq34_pan`) | none: `lw v1,72(sp)` at `0x1000C084` reads the word, and nothing writes it between |
| 15 | `particle_spawnFallingParticle` (`fallingparticle.c`) and `particle_spawnWakePuff` (`wakepuff.c`), their local `BillboardTemplate` | 3 bytes: `subX`, `subZ` and `subY` (+0x1C), at `116($sp)` and `92($sp)` | `0x151B994C` and `0x15174904`, the `jal effect_spawnBillboard` of each routine | `0x151B9954` and `0x1517490C`, the returns |
| 16 | `particle_updateActorEmitter` (`actoremitter.c`), its local `spawnFlag` | 1 byte at `174($sp)` | `0x1518DF14`, the `jalr t9` of the spawn callback, only when `$t9` is `particle_pickPaletteTexture` (`stale_gate_palette`): once for each call of that callback | none: the callee can OR bit 0 into the byte, so a check at the return would differ from the row |
| 17 | `particle_spawnAreaSprites` and `particle_spawnAreaLargeSprites` (`areaparticles.c`), the `flags` of their local `SteamWobble extra` | 1 byte at `165($sp)` and `157($sp)` | `0x1500CE08` and `0x1500E420`, the `jal memcpy` that copies `extra` into the particle, reached only when the particle was made: once for each particle | none: `memcpy` only reads the byte, and the return is also reached with no particle |
| 19 | `particle_drawFloorSprite` (`floorsprite.c`), its locals `othermodeH` and `othermodeL` | 8 bytes: the word at `132($sp)` (`othermodeH`), then the word at `128($sp)` (`othermodeL`) | `0x151721E8`, the `beq t0,v1` that skips the `switch`, only when `$t0` (the cached cycle) equals `$v1` (the new one) (`stale_gate_floor`). The "# G" word is the cycle | none: `lw t5,132(sp)` and `lw a2,128(sp)` load the words, and nothing writes them between |
| 20 | `model_placeActorQuadAnchor` (`actorquad.c`), the static `gActorQuadAnchor` at `0x800C3FC4` | 6 bytes: `x`, `y` and `z` at `$v0` (`0x800C3FC4`) | `0x15036690` (the snap branch's first store, before it) or `0x150367B8` (the ease branch's first read), only at the first call after a store of `model_allocActorQuadVtx` (`0x15004DAC`, `sw v0,0(s1)`) landed in the anchor (`stale_gate_quad_arm`, `stale_gate_quad`). The "# G" word is `gScreenLayout` | none: the row is at the use |
| 21 | `effect_spawnActorBeam` (`areaspray.c`), its local `ActorBeamState ext` | 2 bytes: `soundHandle2` (+0x56), at `298($sp)`. `memcpy` copies it into the particle, and `effect_releaseActorBeam` calls `sound_stop` when it is not 0 | `0x150FD314`, the `jal memcpy`, only when `particle_newQuadParticle` gave a particle: once for each beam | `0x150FD31C`, the return: `memcpy` reads the field and writes no byte of the frame |

In the port, each site is one counted port edit that calls `port_staleBytes(site, bytes, size)`
(`port/src/replay/oracle.c`). Site 20 has two counted edits: the store that marks the anchor unset and the read. In
replay, `port_staleBytes` takes the recording's next STALE record at each site. The record must be in the same logic
frame and have the same site and size. Otherwise the run stops by name, with the logic frame and both sites. A STALE
record that the port does not take by the end of its logic frame also stops the run. A recording without STALE records
stops at the first read. Its output gets the same records, and `orccompare.py` compares them. The walk is `ostale_read`
and `ostale_endFrame` of `port/src/replay/oraclevalue.c`, tested in `port/tests/test_oraclevalue.c`.

The free-play value of site 1 is 0. In the Barn to Cog Land recording the swarm template's steering timer is 0 at 8 of 9
spawns, and a timer of 0 only makes the member draw its first heading at once. The fractions vary and have no
better value. 

At frames 3,297 and 19,391 of that recording, the recorded bytes come partly from the trace code. An N64 can read other
bytes there. The comparison uses the reference's bytes.

Site 3 is `cappedByCeiling` of `camera_easeHeight`. The routine writes it only when `AvailableModes` bit 0x10 is
clear and the player's `floorY` is below its `ceilingY`. Otherwise it reads the word that an earlier call left at
`68($sp)`, and a word that is not 0 gives the height spring the gains 5 and 9 in place of `AccelA` and `AccelB`. The
gate of the observer's row and the gate of the port edit are the same test: `Mode` bit 0x100 clear (the observer's
PC is reached only then), and `AvailableModes & 0x10`, or not `floorY < ceilingY` (false when a value is NaN, as
`c.lt.s`). The observer reads the three fields from RAM at the row's PC. No call or store to them comes between the
routine's own test and the read. If the two gates still disagree, the replay stops by name: at a port read with no
record, or at a record that the port does not read by the end of its logic frame.

The record is the whole word, the bytes that `lw` reads, although only 0 against not 0 reaches the game. So the rows can
be checked against an independent read of the same word. The free-play value is TRUE (`OSTALE_FREE_CAPPED_WORD`, 1), the
value that the routine writes when the ceiling caps the height. In the Windy to Barn Boys recording every one of the
2,386 unset reads is not 0 (2,266 different words, logic frames 1,609 to 23,612), so the gains 5 and 9 are what the N64
gives there. All 2,386 come from `AvailableModes` bit 0x10. The case where the floor is not below the ceiling was not
seen.

Site 4 is `pan` of `mp3_startTrackAt`. It gives `sound_getPanVolumeAt` the address of `pan`, and
`sound_computePanVolume` writes the pan only when its gain is above 400. When the object is out of range, the volume is
0 and the N64 passes the word that an earlier call left at `60($sp)` to `mp3_startTrack`. Only `mp3_setPan` reads it: it
clamps the word to 0..127 as an `s32`, and the result is `gStreamVoice.targetPan`. The gate of the observer's row and of
the port edit is the same test, a volume of 0. Both callers pass a volume of 24000 or more, so a gain above 400 gives a
volume of at least 293. In the Barn to Cog Land recording (to rendered callback 30,000) the N64 read 3 unset words, at
STATE 8,202 (`0xBF673A91`), 11,634 (`0xBF2972F9`) and 12,814 (`0xBF1C3DF3`), out of 23 calls. Each word has the bits of
a negative `f32` that an earlier call left there, so the clamp gives 0. The port's host stack gave a code address there,
so its pan was 127. The free-play value is 0, the pan that the N64 gave at all 3 reads.

Site 5 is the drip template of `func_150B19E0` (`hoverupdates.c`), a carried actor that drips. When it spawns a
drop, it fills a local `BillboardTemplate` but never writes `subX`, `subZ` and `subY`, the fractions (1/256) of the
drop's x, z and y. `effect_spawnBillboard` copies all 0x38 bytes into the drop, and the drop moves in 24.8 fixed point
(`objectlist.c`). So the stale bytes at `88($sp)` decide in which frame the drop reaches the floor, and the splash
then draws random values. The observer's row is at the first instruction of the block that spawns the drop, and the
port edit is in the same block, so the gate is the same. The check at `jal effect_spawnBillboard` compares the bytes
again. In the Windy recording the N64 spawned 29 drops, from STATE 29,587 to 29,983, with
25 different values. In the Windy to Barn Boys recording (to rendered callback 30,000) it
spawned 78, from STATE 2,117 to 2,848, with 77 different values. The other five segment references have no drop.
The bytes look like the top bytes of a stale `f32`. The port's host stack gave
other bytes, and at STATE 29,931 of Windy a splash came one frame early. The free-play value is `44 96 89`, the value
of the most reads (4 of the 107). Also unwritten, and not recorded: `unk8` and `envR`, `envG` and `envB`.

Site 6 is the wall probe of `camera_collide` (`cameraocclusion.c`). The routine fills a stack `Actor probe` and gives it
to `collision_resolveActorWalls`, but never writes four fields that the wall code reads: `noshove` (bit 0x200 skips map
set 3), `drawtype` (5 makes the mid height 0), `inwater` and `character_type` (raptor, tank and poo ball change the
heights). On the N64 these are stale stack bytes, and they vary. The observer's row is at the call, and the port edit is
just before the call, so the gate is the same. The check at the return finds the same bytes, so no callee writes them.
The seven campaign references have 48,897 reads, with 904 different values. No read has `drawtype` 5 or the model of a
raptor, a tank or a poo ball. `noshove` has bit 0x200 in 118 reads, and `inwater` is not 0 in 24,351, which gives the
same heights. In the Barn to Cog Land recording, at STATE 26,592, the port's host stack gave `drawtype` 5, where the N64
had 0, so the camera's eye moved to another point. The free-play value is `80 0C 00 00 00 00 00` (`character_type` 0x80,
`drawtype` 0x0C, `inwater` and `noshove` 0), the value of the most reads (15,575 of the 48,897). It takes the usual
path: the heights are the height and half of it, and map set 3 is tested. The US attract recording also reaches this
site: 424 reads, from logic frame 0 to 1,009. They agree with a probe of the attract mode: `character_type` 0 or 0x44,
`drawtype` 0 or 0x84 to 0x87, `inwater` and `noshove` 0. The attract fixtures with these records are `attract-v2`,
`attract-v3` and `attract-v4` ("Check headless US attract mode").

Site 15 is the template of two more billboard spawners, the same bytes as site 5. `particle_spawnFallingParticle` and
`particle_spawnWakePuff` fill a stack `BillboardTemplate` and never write `subX`, `subZ` and `subY`. Each is one counted
port edit just before its `effect_spawnBillboard`, and free play gives `00 00 00`. The falling
particle row writes a "# G" word, its `kind` in the high half and `velY` in the low half. The bytes matter as follows:

- The falling particle moves in x, z and y, so the fractions decide in which frame it reaches the floor. A particle of
  `kind` 0 then calls `math_randomU8` (`gRandomState` is a STATE value) and can play a sound. The other kinds only die.
- The wake puff has `velX` and `velZ` 0 and `velY` 170 at each caller, so only `subY` moves it, by at most one unit of
  y. Callback 5 reads its size and alpha, not its position, so the bytes reach only the picture.

`particle_updatePuffQuad` (`puffquad.c`) also leaves the fractions of its template unset, but it has no row and no port
edit. All its velocities and `accelY` are 0, so the fractions never move the quad, and no code reads them.

`effect_sprayDebris` (`materialimpact.c`) is not a site: `bzero` clears its template first.

The observer pass over the ten campaign recordings and segments 11 to 14 found reads
in these recordings, all on thread 3 and inside the reference, with 0 mismatches and 0 unmatched (the puff quad
column is of the measuring row, which the committed observer no longer has):

| Recording | Falling particle (kinds) | Wake puff | Puff quad |
| --- | ---: | ---: | ---: |
| w2 | 10 (1) | 13 | 4 |
| Cog | 4,704 (1) | 40 | 0 |
| hoverboard | 662 (1, 3) | 24 | 0 |
| barnref | 108 (3) | 29 | 0 |
| bronto | 7,902 (1) | 10 | 1 |
| clubsolid | 1,646 (1) | 2 | 0 |
| b1 | 0 | 2 | 0 |
| w3 | 0 | 1 | 0 |
| seg11 | 0 | 16 | 0 |
| seg12 | 186 (3) | 0 | 0 |
| seg13 | 70 (1) | 0 | 0 |

windy, brt and seg14 have no read. In all: 15,288 falling particle reads, 137 wake puff reads and 5 puff quad reads. The
falling particle gives `15 1B 99` or `15 16 97` (the high bytes of code addresses in `particle_spawnFallingParticle` and
`effect_freeObject`) or 0. The wake puff gives `00 00 01` or 0, and the puff quad `80 0E 0B` or 0. No read has `kind` 0.
A diagnostic build that sets all three bytes to 0x80 in the three routines (never committed) replays bronto and Cog with
every STATE record exact and `orccompare.py` matching, so in these recordings the bytes reach only the pictures.

Site 16 is the `spawnFlag` of `particle_updateActorEmitter`. The routine passes its address to the spawn callback and
then passes its value as the `flip` of `particle_newQuadParticleWhite`, and never writes it. `particle_pickBlackTexture`
writes it (`*flip = 2`), but `particle_pickPaletteTexture` only ORs bit 0 into it, when `math_random() & 1`.
`particle_setQuadTexCoords` reads bits 0 and 1 of `flip` to mirror the texture of the quad. No other code reads `flip`,
so the byte reaches only the pictures. On the port the byte was host stack residue: in Cog it was often the top byte of
a host address that moves with ASLR, so runs of one binary gave two picture variants. The port edit takes one record
just before each call of the palette callback (`tmpl->spawnCb == 1`), the observer's row. The rows after the first in
one routine call carry that call's own ORs, as the N64 bytes do. Free play gives 0 before every palette callback, so in
free play the ORs do not carry from one particle to the next, as they do on the N64.

The observer pass over the ten campaign recordings and segments 11 to 14 found
reads in four recordings, all on thread 3 and inside the reference, with 0 mismatches and 0 unmatched:

| Recording | Reads | First read of a routine call | Its values |
| --- | ---: | ---: | --- |
| Cog | 482 | 322 | 0 |
| clubsolid | 620 | 415 | 0 (124), 0x87 (122), 0x09 (117), 0x0A (52) |
| bronto | 176 | 118 | 0 |
| hoverboard | 102 | 68 | 0 |

A diagnostic build (never committed) that sets the byte replays Cog (0x00 and 0xEB) and clubsolid (0xFF) with every
STATE record exact and `orccompare.py` matching.

Site 17 is the `flags` byte of the `SteamWobble extra` of `particle_spawnAreaSprites` and
`particle_spawnAreaLargeSprites`. Each routine fills `extra` on its stack and never
writes `kind`, `flags` and `pad1A`. `memcpy` copies the whole `extra` into each particle that
`particle_newSpriteParticleWithFloor` made. Both routines give the particle update function 23
(`particle_bobSteamParticle`), and `particle_wobbleSteamSize` reads bit 0 of `flags` (`WOBBLE_FLAG_FIXED_SIZE`) at each
update: with bit 0 set the particle keeps its spawn size. The size is read only by the draw, and `kind` and bit 1 of
`flags` are read only by `particle_steamFloorHit`, through update functions 33 and 35. So the byte reaches only the
pictures. On the port the byte was host stack residue that changed with the build: in Cog the plain builds read bit 0
clear at every spawn, and a build with `-ftrivial-auto-var-init=pattern` read it set, so the pictures differed from
frame 82,913. The port edit takes one record inside `if (obj != NULL)` just before each
`memcpy`, the observer's row, so each particle gets its own record. On the N64 every particle of one routine call gets
the same byte, because the loop never writes it. Free play gives 0, bit 0 clear: the size wobbles. `kind` and `pad1A`
stay host bytes in the particle, and no code reads them for these particles.

The measuring pass over the ten campaign recordings and segments 11 to 14 (2026-12-15, the same PCs
with the 4 bytes of the tail) found reads in four recordings, all on thread 3, with the saved `$ra` `0x15013D24` and
inside the reference, with 0 mismatches and 0 unmatched. A row does not name its PC, so the table tells the routines
apart by `$sp` (frame 288 or 280 below the same caller). The values change from call to call:

| Recording | Reads | `particle_spawnAreaSprites` | `particle_spawnAreaLargeSprites` | Bit 0 set |
| --- | ---: | --- | --- | ---: |
| Cog | 425 | 245: 0x62 | 180: 0x04, 0x28, 0x07, 0x31, 0x0F (36 each) | 108 |
| hoverboard | 340 | 196: 0x62 | 144: 0x0A, 0x26, 0x06, 0x35 (36 each) | 36 |
| barnref | 170 | 98: 0x62 | 72: 0x1A, 0x3F (36 each) | 36 |
| seg12 | 28 | 28 (probably: the `$sp` of the small sprites in the other three): 0x25, 0x12 (14 each, two calls in one frame) | none | 14 |

A diagnostic build (never committed) that forces the byte to 0x00 and to 0x01 replays Cog with every STATE record exact
and `orccompare.py` matching, in a plain build and in a pattern build.

Site 18 is not used. The measuring pass for site 19 also measured the `cycleType` byte of the `Sprite2DParams desc` of
`beam_showFadeSprite` and `sprite_showFadeSprite`, which the routines never write and which makes `sprite_drawSprite2D`
draw in two cycles when it is 2. The N64's byte is 0 at all 20 reads: one to five in each of the 14 recordings of the
story and one in the attract run, the throne room title card among them. So it is a counted constant edit of 0 in each
routine, as for site 7 (2026-12-16), with no record. A GCC play build had read the fade style there, so the title card
went two-cycle (group 1).

Site 19 is `othermodeH` and `othermodeL` of `particle_drawFloorSprite` (2026-12-16). The routine
writes them only in the `switch` under `cycle != newCycle`, and passes them to `math_gfxSetOtherMode` on every draw.
So when the cycle type is already current, they are the stale words at `132($sp)` and `128($sp)`. They go only to the
display list. A GCC play build read host bytes there in level 6. The port edit is the
`else` of the same test, the observer's gate. The N64's words follow the cycle: each measured read is the pair that
the `switch` writes for its own cycle. So free play is not one fixed value. The edit fills the 8 bytes with the
`switch` pair of the sprite's cycle before `port_staleBytes`, and `ostale_freePlay` keeps the caller's bytes for site
19. The pairs are `0x00000000 0x00504DD8` (cycle 1), `0x00000000 0x00504B50` (2), `0x00100000 0x0C184DD8` (3) and
`0x00100000 0x0C184B50` (4).

The measuring pass over the ten campaign recordings and segments 11 to 14: every stream and final EEPROM equal those of
the recording, 0 mismatches, 0 unmatched, every row on thread 3 at a record boundary. The rows of sites 1 to 17 equal
those of the site 17 pass. The attract run has no site 19 read, so `attract-v5` stays.

| Recording | Site 19 reads | Cycle ("# G") | Words (`othermodeH othermodeL`) |
| --- | ---: | --- | --- |
| hoverboard | 24,194 | 1 | `00000000 00504DD8` |
| seg12 | 5,729 | 3 | `00100000 0C184DD8` |
| w2 | 4,333 | 1 | `00000000 00504DD8` |
| windy | 1,431 | 1 | `00000000 00504DD8` |
| the other 10 | 0 | | |

Site 20 is `gActorQuadAnchor` of `actorquad.c`. `gActorQuadVtx` has one
entry, but `model_allocActorQuadVtx` stores a heap pointer for each view 1 to `gScreenLayout` past it. On the N64
view 1's store covers x and y of the anchor (`0x800C3FC4` to `0x800C3FC7`), view 2's covers z and its padding
(`0x800C3FC8` to `0x800C3FCB`), and view 3's lands on the file's own padding at `0x800C3FCC`. So the anchor holds
halves of heap pointers until `model_placeActorQuadAnchor` writes it. The port edit in `model_allocActorQuadVtx` keeps
the pointers in a spare area (no port memory is damaged, also at 64 bits) and raises `port_actorQuadAnchorUnset` to the
number of views whose store reaches the anchor (1 or 2). The first `model_placeActorQuadAnchor` after that takes the 6
bytes with `port_staleBytes(20, ...)` and then clears the flag. The flag only rises until that read
(`ostale_quadAnchorCover`): a 3- or 4-player match sets 2, and a later 2-player match does not lower it, because on the
N64 z keeps the first match's pointer half until the read. These are the site's two counted edits. The observer's
row is the routine's first use of the anchor: the snap branch's first store (before it overwrites the bytes) or the
ease branch's first read. The anchor reaches only vertex 0 of the quad, so only the display list.

Only the bytes that the N64 overwrites count as stale. Strict replay
takes all 6 bytes from the record. Free play starts from the anchor's own bytes and gives `OSTALE_FREE_QUAD_ANCHOR`
(0, 0, 0) only in the covered ones (`ostale_freeQuadAnchor`): x and y when `gScreenLayout` is 1 or more, and z only
when it is 2 or more.

The row PCs, statically (from `actorquad.c.o` of the US matching build):
the routine starts at `0x15036570` and has two address pairs of `.bss+4`, the anchor. Each computes `$v0` = anchor +
index * 6 just before the first access of its branch: `sh t9,0(v0)` at `+0x120` (`0x15036690`, the snap branch's
store of x) and `lh t2,0(v0)` at `+0x248` (`0x150367B8`, the ease branch's read of x).

The measuring pass over the first multiplayer recording, the pilot (two captures, byte-equal rows): stream and final
EEPROM equal those of the recording, 12,705 rows (11,307 of site 6 and 1,398 of site 14), 0 mismatches, 0 unmatched, and
the rows equal those of the pilot reference, which has only sites 6 and 14. A probe pass (rows not committed) saw one
store of
`model_allocActorQuadVtx` into the anchor (STATE 1,421), 16,143 calls of `model_drawActorQuad` for actor 0 and no call
of `model_placeActorQuadAnchor`: the pilot never places the quad, so it has no site 20 read and its reference stays. No
STATE record of the 14 campaign references has `gScreenLayout` above 0, so the site never arms there.

No reference reaches the read, so no measured row backs the site. The protection is the stop: a
recording with no site 20 record in the frame of a read makes `ostale_read` refuse it, and `port_staleBytes` then calls
`port_fatal`. So a recording that reaches the read without its record stops by name.

Site 21 is the unset `soundHandle2` of `effect_spawnActorBeam` (`areaspray.c`). The
routine fills a stack `ActorBeamState ext` and never writes `soundHandle2`. `memcpy` copies all of `ext` into the
particle, and `effect_releaseActorBeam` stops `soundHandle` and then `soundHandle2` when each is not 0. The port edit
takes the 2 bytes inside `if (particle != NULL)`, just before the `memcpy`: the place of the observer's row, so the gate
is the same. Free play gives 0: then the release makes no second `sound_stop` call. The other bytes that the routine
leaves unset in `ext` (the padding after `ownerId`, the two pads of `ground` and the tail) have no reader.

The only caller is script effect command 42 (`script_startEffect`). Only the multiplayer recording `mp-war-r9-3p`
reaches the read: two beams in frame 37,831 of the Beach match. The 14 reference recordings of the story and the first
multiplayer recording (the pilot) replay exactly with no beam particle. On the N64 the bytes are `00 FF`. In the same
frame, `mp_update` calls
`text_setColor(0xFF, 0xFF, 0xFF, 0xFF)` with `$sp` at that address, and `text_setColor` homes its `a0` there. That call
runs only while `gMpGame->gameType` is `TASK_B9`, so the value is not a constant. The second beam of the frame reads
what the first beam's frame left. Before the site, the 32-bit port read 0 and skipped the stop, and the 64-bit port read
host bytes (0x6012) and made an extra stop.

### Unset heap fields

This is [question 73](../docs/questions.md#question-73). Where game code reads a field of a heap block that no code
wrote, the field keeps the bytes of the block's earlier user. `heap_alloc` does not clear a block, and the port's
heap order is not the N64's, so the port has other bytes. The oracle records the N64's bytes as a STALE record, as
for stale stack values. The observer reads them through a base register (`base_reg` of `stale_observer.inc`), not
`$sp`. Free play uses 0.

Site 8 is the sound handle of a swarm actor. `swarm_spawnRing` gives the first actor a sound only when `baseType` is
10, and `swarm_spawnScattered` never writes the field. `swarm_updateFlight` calls `sound_isPlaying(actor->sound)`
when the field is not 0. In the Windy to Barn Boys recording, logic frame 4,812, the N64
read 0xDDDA there and the port read 0, so the N64 made one more VALUE 2 read. The value
0xDDDA is not a handle: the handles of that time are about 1,170. The site has two rows, one at each place, and two
port edits. Free play gives 0, so the actor makes no `sound_isPlaying` call. The number 7 is not used: the unset
`cycleType` of `particle_drawStyleParticle` had the same value at every probed read, so it is a constant port edit,
not a STALE site.

Site 9 is the sound handle of a rope. `rope_create` copies the 0x24 bytes of spawn data to +0x10 to +0x33 and never
writes `soundHandle` (+0x54). `rope_update` creaks when the rope swings hard: it calls `sound_isPlaying` when the field
is not 0, then starts the creak and keeps its handle in the field. In the Cog Land to Bronto Cavern recording, logic
frame 3,784, the N64 read 0xEF16 there and called `sound_isPlaying`, and the port read 0 and did not, so the N64 made
one more VALUE 2 read. The Barn to Cog Land recording has the same case at logic frame 27,169. The site has one row and
one port edit. Free play gives 0, so the first creak makes no `sound_isPlaying` call.

A heap site may have a check PC in another routine. Then `check_reg` of `stale_observer.inc` names the register
that holds the block there, and the check compares the bytes with the newest row of the same block, at the first
read after the row only. Site 9 has such a check at the read in `rope_update`.

Site 10 is the sound of a blood strip template. `effect_spawnTaskPulse` (`actortasks.c`) and `particle_attachBloodStrip`
(`segmentburst.c`) fill a stack `BloodStripDesc` and never write `desc.sound` (+0x2C). `blood_spawnStrip` copies the
whole desc into the strip, and `blood_destroyStrip` and `blood_freeStrip` call `sound_stop` with the field when it is
not 0. The other callers of `blood_spawnStrip` write the field, have a constant port edit, or are not reached in the
campaign recordings. One exception: segment 12 reaches `effect_spawnBloodStrips` from frame 76,440. The N64 read 0 at
all 10 reads there, so its port edit gives 0. In the seven campaign recordings of the first measurement, the N64 spawned
33 such strips. The field was 0 at 26 of them, and the other 7 held old stack bytes (0x0600 twice, 0x41A8 three times,
0x2200 and 0x800C), which the N64 then passed to `sound_stop`. The port held host stack bytes there and made
`sound_stop` calls that the N64 does not make. The site has four rows and four port edits, one in each routine, just
before its (first) call (the third and fourth routines are below). Free play gives 0, the value that
`beam_spawnBoneBloodStrip` and `level_spawnBloodStrip` write, so a strip has no sound to stop.

`effect_attachBone8SegmentStrip` (`oscillator.c`) is the third row of the site. A cutscene event (0x50,
`seqevents.c`) calls it, and its code never writes `desc.sound` either. Segment 12 is the first campaign recording that
reaches it: two calls, at STATE 21,922 and 22,100. A measuring observer read 0x1fff and then 0.
The N64 passed 0x1fff to `sound_stop` at frame 22,006, and the port passed its
own stack bytes (0x0005), so the replay stopped on the audio call. The value varies, so the routine is a row of the
site and has one port edit before its call. None of the other eleven campaign recordings reaches it.

`blood_attachMirroredStrips` (`bloodstrips.c`) is the fourth row of the site. It fills one `BloodStripDesc` for two
strips and never writes `desc.sound`. No store reaches the field between its two spawn calls, so one read serves both
strips, with one port edit before the first call. Two references reach the routine, each once: the Cog recording
(frame 75,957), where the N64 read 0, and chapter reference 2/4 (frame 3,332), where it read 0x800C and passed it to
`sound_stop` twice in frame 3,513. Before, the routine had a constant edit, `desc.sound = 0`, which is
wrong for 2/4. The other 15 reference recordings and the other 61 chapter references do not call the routine.

Site 11 is the sound timer of a falling stream. `effect_createFallingStream` (`fallingstream.c`) fills a stack
`StreamState` and never writes `soundTimer` (+0x114, a `u8`). The US build has no store to that byte. The routine
copies the whole state into the effect, and `effect_updateFallingStream` plays the stream's first splash sound
(`sound_play` of 440 to 449) when the timer runs out. So the first sound waits on a stale stack byte. In the Cog
Land to Bronto recording the N64 played it four logic frames after the stream appeared (STATE 54,177). The port,
with a host stack byte of 0, played it at once and stopped at the audio calls. The other
unwritten fields of the state are pad bytes that no code reads. The site has one row and one port edit, just before
the copy, on the path where `effect_newEffectObj` gave an actor. Free play gives 0, so a stream plays its first
sound at its first update.

Site 12 is the type of a spawn point. `actor_startSpawnCutscene` (`killrespawn.c`) passes its local `type` to
`player_getSpawnPoint` as `outLinkFlag`. The callee writes 0 or 1 there only for a spawn point with a link. For one
without, `type` keeps a stale stack word, and the routine starts the spawn cutscene only when it is 0 or 1. The word
varies: 0x93 at both unset reads of the Cog recording, 0x3EB1B6CD at all 7 of the hoverboard recording, and both values
twice in the Club Solid recording. Clang Debug read 0 from the host stack, started the cutscene at a Cog level load, and
stopped at the audio calls (STATE 38,315). The observer's row is at the read after the call, only when the call wrote no
word at `56($sp)`: entries at the call and at the callee's three stores note what it wrote. The port edit marks the same
case by setting `type` to 2 before the call, a value that the callee never writes. The site has one row and one port
edit. Free play gives 0x93 (`OSTALE_FREE_SPAWN_TYPE`), so no cutscene starts. The same unset flag in
`actor_resumeAtCheckpoint` held 0x15007C50 at all 12 of its unset reads (Cog, hoverboard and Club Solid), so it is a
constant-value edit, not a site.

Site 13 is the distance to the point after the nearest one, on a path sound's spawn path. `sound_computePathPanVolume`
(`soundpan.c`) finds the nearest point and sets `afterBestDist` only when a point is not nearer than the best point just
before it. When every point is nearer than all before it, the nearest point is the last one and the local stays unset.
If the listener then projects outside the last segment, the routine compares `beforeBestDist` with the unset word to
choose the segment before (best--) or after (best++); best++ reads the point after the path's last point. In the US
build the local is `$s4`, loaded from its home word at `168($sp)` before the loop, so the N64 reads that stale word. It
varies: 9,353 unset reads in the hoverboard recording (STATE 98,059 to 110,295) gave words from -2,147,213,688 to
55,315,430, and 25 of them chose best++. The other nine campaign recordings have none. Clang Release read host bytes,
chose best++ at STATE 98,059, played sound 0x61F that the N64 did not, and stopped at the audio calls. The observer's
gate runs the loop again from N64 RAM with the compiled code's 32-bit arithmetic and signed compare, and the port edit
runs the same loop in C, so the two agree on "never set". The site has one row and one port edit. Free play gives 0, so
the sound takes the segment before. For the three paths that the campaign recordings measured, the point after the last
point is inside the converted spawn path file in the port too, so best++ reads the N64's bytes there (no edit for those
paths, [question 77](../docs/questions.md#question-77)).

Site 14 is `pan` of `music_updateSeq34` (`tune.c`), the update of the front end's music. The routine gives
`sound_getPanVolumeAt` the address of `pan` three times. If the listener is out of range at the first call,
`sound_computePanVolume` writes a volume of 0 and does not write the pan. The routine then ORs the stale word, shifted
left by 8, into its state word (`tuneStatus`). Later frames compare the state with new values. The gate of the
observer's row and of the port edit is the same test, a volume of 0. The routine passes a volume of 0x7FFF, so a gain
above 400 gives a volume of at least 400. The two later calls write the pan or keep the same word, so one read covers
all three. Segment 11 reaches the site once: at STATE 135,314 the game enters the front end while the listener is still
the camera of the level before, 5,372 units away. The N64 read 0x0000000A there. The port read host stack bytes
(0x0824031A), so high bits stayed in the state. At STATE 135,316 the port then called `audio_setChannelsFade`, and the
N64 did not. Over segments 11 and 12 the word at `72($sp)` was 0x0000000A before all 1,065 first calls, but only that
one call reads it. So it is a STALE site, as sites 3 to 13 for an unset stack local, and not a constant edit. The store
that writes the word was not traced. The site has one row and one port edit, just after the first call. Free play gives
0x0000000A (`OSTALE_FREE_SEQ34_PAN`), the measured word.

### Values that depend on heap addresses

This is [question 71](../docs/questions.md#question-71). Where a game result depends on the bits of a heap address,
strict replay takes the N64's value from a STALE record, and free play uses a fixed value. The port's heap does not
give the N64's addresses: from logic frame 481 of Cog Land on, the audio thread frees blocks at another point of the
main thread's work, and first fit then places later blocks elsewhere. Parity of
the heap order waits for more such sites.

Sites 2 and 20 use it. Site 20, `gActorQuadAnchor` over the view pointers of `model_allocActorQuadVtx`, is described
with the stale stack values above ("Site 20 is `gActorQuadAnchor`").

Site 2 is the first. `camera_updateFocus` keeps `(s32)ext->ropePtr | ext->ladder` in the `u8` `slow`, and a `slow`
that is not 0 makes the camera follow the player at a quarter of the speed. So while the player rides a rope, the
camera slows only when the low byte of the rope's heap address is not 0. `rope_create` allocates the rope with an
alignment of 8 bytes, so the byte follows from the heap's layout. In Cog Land STATE 6,230 the N64's rope is at
`0x801A4800` (byte 0) and the port's at `0x80188280` (byte `0x80`).

The record holds `slow`, the value that the game uses, not the address. It is one byte that the observer reads at
the instruction that makes it, with no assumption about where the rope is. The port edit calls the hook only when
`ext->ropePtr` is not NULL, as the observer writes a row only then. When there is no rope, `slow` is
`ext->ladder`, which does not depend on an address. After the hook the port ors `ext->ladder` in again. The recorded
byte already holds those bits, so this changes nothing in replay, and in free play it keeps the ladder.

The free-play value of site 2 is `0x18`, a byte that is not 0: the camera slows on every rope. Only 0 against not
0 reaches the game. An observer pass over the Cog Land recording (to rendered callback 30,000)
found 10 rope rides, 1,638 reads. The N64's byte was not 0 in 7 rides (1,355 reads) and 0 in 3 (283 reads,
STATE 6,230 to 6,408 and 16,771 to 16,920, all at `0x801A4800`). So the slow camera is what a rope gives on the N64
in most rides. `0x18` is the byte of the most reads (870, two rides at `0x8019E418`). A heap address with 8-byte
alignment has a low byte of 0 once in 32 at random.

## Heap refusals

If the largest free
block is under 0x7800 bytes, `heap_alloc` refuses a mode 1 call. The heap's layout decides which calls cross that
limit. The port's layout is not the N64's, because the audio thread frees at other times. So the reference lists the
calls that the N64 refused. In replay the port refuses exactly those calls. The first recording with
such calls is segment 10 (hoverboard): 108 refused calls in logic frames 74,735 to 74,738, all mode 1 calls of the
main thread after a burst of effects.

The list is a file of its own next to the recording, `heap-refusals.bin` (`orc.py`, `HEAP_REFUSALS`). A row names a call
by two numbers. The first is its logic frame: the STATE records before it. The second is its ordinal among the main
thread's mode 1 calls of that frame, from 0. Each row also holds the requested size, the tag, the align class and
fromEnd, and two N64 return addresses for people. Three binding words tie the list to one recording: `frames_run`,
`pads_crc` (the CRC32 of the main thread's PADS records, the controller input) and `recipe_sha256`. The header word
`input_crc` is not one of them: it is 0 in every controller-movie recording.

- `heaprefusals.py make` writes the list from two logs of the heap observer and the
  recorded run. It refuses these cases:
  - a NULL result that is not a main-thread mode 1 refusal at the threshold
  - a row in logic frame 0, because the observer misses the first call of each hook
  - an R line (a result) without its A line (the call), except the first R line, in frame 0
  - two logs with other rows
  - a row count that is not the run's `heap_alloc_failures`. `heaprefusals.py show` prints a list.
- The strict reader (`orc.decode`, and `orc.read`) refuses a recording with `heap_alloc_failures`, unless it gets
  the list (`heap_refusals`). Then the row count must equal `heap_alloc_failures`. The binding words must be the
  recording's. Each row must be in a logic frame of the recording. A list that fails a check is refused, also
  with `allow_incomplete`. `sound_alloc_failures` still refuses. The reader does not look for the file by itself.
- `oracle.py pack --heap-refusals FILE` packs such a run. `audiotiming.py` and `audiocalls.py` take
  `--heap-refusals FILE`. With a list, the `heap_alloc_failures` of each timing capture must equal the recording's,
  because the capture ran the same refused calls. `port/tools/orccompare.py` takes `--heap-refusals FILE` after its two
  files, and `play-movie replay --heap-refusals FILE` passes the list to pack and keeps a copy in the new folder. The
  receipt then holds `heap_refusals_sha256`, and `check_receipt` reads that copy. Without a list each of them works as
  before.
- The port takes the list from `PORT_ORACLE_HEAP_REFUSALS` (`port/src/replay/heaprefusal.c`). Without it, a recording
  with `heap_alloc_failures` is incomplete, as before. Two counted port edits of `heap_alloc` call the port. At the mode
  1 threshold test, `port_heapRefuses` refuses a listed call whatever the port's heap holds. With a list, the list
  decides in both directions. If the port's own rule refuses an unlisted call, the call goes on all the same. The end of
  the run prints how many unlisted calls went on in that way. So a reader sees how often the list overrides the port.
  The reason: the refused calls are recorded input, so the port refuses exactly those calls. `port_heapRefuses` stops by
  name in these cases:
  - a listed call whose size, tag, align or fromEnd differ. The 64-bit build has its own size rule: its game structs
    hold 8-byte pointers, so a listed call can ask for more bytes than on the N64. There a listed call matches on its
    logic frame and ordinal when its size is at least the listed size (tag, align and fromEnd still equal), and the port
    logs both sizes of each refused listed call. The 32-bit rule is unchanged.
  - a mode 1 call off the main thread
  - the end of a frame whose listed call it did not reach (`hrefuse_endFrame`, before the STATE record of the frame)
- Where the free-list search of `heap_alloc` finds no block, `port_heapExhausted` stops the replay by name. Mode 0
  traps before it, as on the N64. A real out-of-memory result thus stops the replay, also with a list. Without a
  replay (free play) both hooks keep the game's own result. With a recording that has no list, the port refuses no
  call: a refusal by its own rule stops the run by name. Before, the game went on without the block.
- The decisions are pure functions in `port/src/replay/heaprefusal.c`, tested by `port/tests/test_heaprefusal.c`:
  `hrefuse_decide` (free play, the main-thread rule and the walk of the list, `hrefuse_call`), `hrefuse_endFrame`
  (the end of a frame) and `hrefuse_exhausted` (the free-list search). The end of a run with a list also prints the
  frame, ordinal and size of the first 8 unlisted calls that went on.
- Limit: a row names a call by its logic frame and its ordinal among the main thread's mode 1 calls of that frame.
  If the port makes the calls of a frame in another order, two calls with equal size, tag, align and fromEnd can
  change places. The port then refuses the wrong one of them and does not stop. Frame 74,735 of segment 10 is
  exposed: its 12 listed calls have only two sets of fields. The list format stays as it is for now.

## The sync point

The sync point is the body of the loop in `game_mainLoop` (`mainloop.c`):

```c
while (game_processMessage() != 0) {
    dyn_orSync();   /* inserted */
}
```

After each pass that handled message 1, `dyn_orSync` writes one STATE record. This is the end of a
logic frame. The reasons:

- Every logic frame passes here. A point in the draw branch of `game_processMessage` misses the frames
  where `game_updateFrame` returns 0, and the passes that run only the front end.
- The main thread did all the logic of the logic frame and sent its graphics task. Next it blocks on the
  message queue. So nothing of the logic frame is half done.
- The record is written on the main thread. The values are main-thread state, read without a lock.
- The port has the same function, so it can compare at the same point.

Message 2 (a graphics task is done) also changes state (`gPendingGfxTasks`, the flare depths). It gets no
STATE record of its own. Its effect shows in the next one. Flag bit 0 of a STATE record says whether
`game_updateFrameTiming` ran in the pass. In a pass during a level change it does not. At the sync point
`gLevelLoadState` is always 0, because the level load runs outside this loop.

## The state list

`state.us.tsv` is the committed list. It has 350 entries:

- the frame timing (with the frame-delta filter) and the 64-bit random state,
- the level, the level sequence, the front end (its timer, buttons and fades), the demo and the pause state,
- the main thread's priority,
- the counts and sizes of the level tables that the ROM table loads give,
- the script tasks, the seen-text bits and the flag lights,
- the cutscenes (states, times, skip fade), the text box, the MP3 stream's target volume, pan and track, and
  the duck ramp of the music tracks: the state that the MP3 play-state reads feed,
- controller 1 as the logic sees it,
- player 1's position, facing, anim and B-button context,
- the type, model, position, facing and anim of the other 25 actor slots,
- the camera's mode, eye and focus, and the number of actor slots in use.

Each line has 5 columns, separated by tabs:

| Column | Meaning |
| --- | --- |
| name | the name in the reader's output |
| type | `u8`, `s8`, `u16`, `s16`, `u32`, `s32` or `f32` |
| expression | a C expression, for example `movement_obj[0].xpos`, or a function of the trace code, for example `dyn_orLiveActors()` |
| guard | a pointer that must point into RDRAM before the expression is read, or `-`. The expression starts with it |
| declaration | the `extern` declaration of the root symbol, the `#include` of the game header that declares it, or `-` (the trace code declares it) |

The trace code reads the entries from a table in the upper RAM. `oracle.py gen` writes `state_tab.c`: for each entry,
the address of the expression (or of its guard), the offset after the guard and the size. The toolchain compiles it in
the context of the trace code, so the field offsets and sizes come from the game's own headers. `oracle.py check` adds
the addresses from the linked ELF and makes the table. If an entry's size is not its type's, it fails. `state_tab.c`
also assigns the address of each expression to a pointer of the entry's type. IDO warns (709) when the types differ, the
sign too (`u8` and `s8`), and `oracle.py check` then fails. The front end writes the table into the RAM before boot (see
"The trace code"). No address or offset is written by hand. A guard can be a pointer that is not in RAM, for example the
camera table in the front end. Then the value is 0, and the entry's bit is set in the invalid mask.

Rules for an entry:

- Only the main thread writes it. Otherwise the trace depends on thread timing. `gFrameTicks` breaks this
  rule, so the list has `gRawFrameTicks`, the main thread's copy.
- A value must be a number. A pointer value is different in the port.
- An entry needs a symbol in the ELF. A `static` of a game file has none in this build, so the ROM table
  cache (`gRomTableCache`), the allocator's last call (`gHeapLastAllocSize` and the others) and the seed of
  `math_rand` (`game/Math/Random/random.c`) are not in the list.

Not in the list, with the reason:

- the heap's numbers (`gHeapLargestFreeSize`): the audio thread allocates from the heap too
  (`crossthread.py` lists it). The header counts failed allocations instead.
- the scheduler's state (`gSchedRetraceCount`, the task queues): the scheduler thread writes it.
- the MP3 play state and the stream's ramp length: the audio thread writes them.
- pointers and ROM addresses: the port's are different.

### Choosing state

A state entry costs no game code (see "The trace code"), so the list can grow to the size of its table
(8192 entries). To find the state that an input feeds:

1. Copy a recording and change the input record (for example with `orc.read` and `orc.write`).
2. Replay the copy and the recording with the same timing, and give the front end `--dump FRAME:FILE`
   (`ORARUN_ARGS="--dump 460:/out/r460.bin" record.sh SCENARIO --replay COPY`). It writes the lower 4 MB of the
   emulated RAM at that rendered frame. The file holds game data: keep it in `build/` and never commit it.
3. Compare the two copies word for word and find the symbols in the linker map. A value that is not a pointer
   and that only the main thread writes goes into the list. Then run the replay test.

## The recording file

A recording is a sequence of 32-bit words, little-endian. It holds numbers only. `orc.py` reads and
writes it. A C reader needs `fread` and no library. The file has three parts: the fixed header (48
words), one type code per state entry, and the records.

The fixed header:

| Word | Field | Meaning |
| ---: | --- | --- |
| 0 | magic | `0x3143524F`, the bytes `ORC1` |
| 1 | version | the format version, 2 |
| 2 | header_words | 48 + the number of state entries |
| 3 | status | 0 complete, 1 ring overflow, 2 stalled, 3 emulator error (also: the overwrite check or the memory guard, see "The trace code"), 4 replay error |
| 4 | game_version | 0 US |
| 5 | scenario | 0 attract, 1 level, 2 normal boot |
| 6 | level | the level of the warp, or `0xFFFFFFFF` |
| 7 | spawn | the spawn point of the warp |
| 8 | frames_requested | `--frames` |
| 9 | frames_run | the rendered frame at which the recording ends |
| 10 | input_crc | CRC32 of the expanded `--input` items |
| 11 | state_crc | CRC32 of the lines of `state.us.tsv` (comments left out) |
| 12 | state_count | the number of state entries, N |
| 13 | record_count | the number of records |
| 14 | body_words | the number of words of the records |
| 15 | emu_mode | the core's `R4300Emulator`: 0 pure interpreter, 1 cached interpreter, 2 dynamic recompiler |
| 16 | randomize_interrupt | the core's `RandomizeInterrupt` |
| 17 | drops | the records that the game dropped because the ring was full |
| 18-22 | build_commit0-4 | the 20 bytes of the commit that the test ROM was built from, first byte in the high bits of word 18 |
| 23 | rom_crc | CRC32 of the test ROM |
| 24 | tree_diff_crc | CRC32 of the uncommitted changes of that build, 0 for a clean tree |
| 25 | save_type | the save type that the core gave the ROM: 1 EEPROM 16K |
| 26 | count_per_op | the core's `CountPerOp` for the ROM |
| 27 | rdram_bytes | the emulated RDRAM |
| 28 | site_count | the entries of the SITES table |
| 29 | sched_inframe_writes | the TICKW records with the in-frame flag |
| 30 | unhooked_init_calls | the init-code hooks that ran before `dyn_orInit` |
| 31 | mode | 0 a recording, 1 the output of a replay, 2 the output of a development replay ([Development replay](../docs/replay.md#development-replay)). Mode 2 is never a strict result |
| 32 | replay_of_crc | a replay: the CRC32 of the recording that it replayed |
| 33-34 | replay_error, replay_error_at | a replay: its first error and the input word of the error |
| 35 | code_crc | CRC32 of the trace code as it is in the RAM at the end of the run |
| 36 | heap_alloc_failures | the calls of `heap_alloc` that returned NULL, on any thread |
| 37 | sound_alloc_failures | the calls of `audio_allocSoundState` that returned NULL, on any thread |
| 38-45 | recipe_sha256_0–7 | normal boot recipe SHA-256, first byte in the high bits of word 38. Zero for attract and level |
| 46 | state_table_crc | normal boot CRC32 of the binary state table that the runner loaded. Zero for attract and level |
| 47 | capture_version | 1 for normal recordings checked against the capture-time stream and build metadata. Zero for legacy scenarios |

Words 35-37 were 0 in the first recordings of version 2. A reader that does not know them can ignore them, so
the version stays 2.

Then N words: the type code of each state entry, in the order of `state.us.tsv`. 1 `u8`, 2 `s8`,
3 `u16`, 4 `s16`, 5 `u32`, 6 `s32`, 7 `f32`.

Each record is one header word and its payload. The header word is
`kind | payload_words << 8 | thread_id << 24`.

| Kind | Name | Payload words |
| ---: | --- | --- |
| 1 | MSG | the message type, `gFrameTicks` |
| 2 | PADS | 4 words, one per channel: `button << 16 \| stick_x << 8 \| stick_y` (the stick bytes are signed). Then the 4 error bytes (channel 0 in bits 0-7) |
| 3 | TICKS | `gFrameTicks` |
| 4 | COUNT | the site's index in the SITES table, the value |
| 5 | TIME | the site's index, the high word, the low word |
| 6 | STATE | the logic frame index, the rendered frame, the flags (bit 0: `game_updateFrameTiming` ran), N values, `(N + 31) / 32` invalid masks |
| 7 | VALUE | the source, the value |
| 8 | DATA | the source, the call's result, the byte count, the bytes (first byte in the high bits) |
| 9 | TICKW | the value, then the in-frame flag (1: the main thread was in a logic frame) |
| 10 | SITES | 4 words per site: CRC32 of the path below `conker/src`, CRC32 of the function, the ordinal, the build's site code. The host writes it, as the first record |
| 11 | STALE | the site, the byte count, the bytes (first byte in the high bits): the bytes that a read of a never-written local got. The host writes it from the stale-value observer (see "Stale stack values") |
| 255 | END | the frames run, the status. The host writes it. It is always the last record |

The sources of VALUE and DATA are in `orc.SOURCES`. A STATE value is the entry's bytes, zero-extended to 32
bits. An `f32` is its bits. The rendered frame is the emulator's frame count. The port cannot make it. It is
there to relate a logic frame to the `--input` items.

The reader is strict. It fails on these errors:

- a bad magic or version,
- a `header_words`, `body_words`, `record_count` or `site_count` that the file does not match,
- an unknown state type code,
- a record of an unknown kind or of the wrong length,
- an input record (MSG, PADS, COUNT, TIME, VALUE, DATA) or a STALE record of a thread other than the main
  thread (3). The port replays the input on the main thread only, so such a read would not be replayed,
- an END that is missing, not last or with another status than the header,
- a site outside the table.
It also fails on a recording with a status other than 0, with drops or with a failed allocation. A failed
`heap_alloc` call that the recording's heap refusal list names does not count ("Heap refusals").
`dump.py --incomplete` reads such a file. It does not read a file with one of the errors above.

Size: about 1.6 KB per logic frame. A STATE record of 350 entries is 1460 bytes, and VALUE and DATA records
are most of the rest. A run of 3000 logic frames gives about 5 MB.

## The hooks

The test ROM is the US build with some words changed in place, at the same size. So every symbol, segment,
`.data`, `.bss` and the heap keep their US addresses (see "The layout check"). `hooks.tsv` lists the hooks.
Each is one of two forms:

- `call`: each `jal` of a callee in a function calls a wrapper of `hooks.c` instead. The wrapper makes the
  original call and gives the result to the trace code. For example `cont_readPads` calls `orc_readPads`,
  which calls `osContGetReadData` and then `dyn_orPads`.
- `entry`: the first two words of a function become `j wrapper` and a `nop`. The wrapper calls
  `orc_tr_NAME`, a trampoline in the trace code's `.rodata`: the two moved words, then a jump to the
  function's third word. `gen` fails if a moved word is a jump or a branch, or if the function branches to
  its first two words.

`oracle.py gen` adds a `call` for each call site of `osGetCount` and `osGetTime` in game code (see "Call
sites"). It also plans the two changes of `tools/dyntrace` at the same size. The seven anti-tamper checks
(`tools/dyntrace/levelpatch.py`, `TAMPER_SUMS`) are a `lui` and an `ori` of the sum, then a `beq`, `bne`,
`beql` or `bnel`. The branch gets `$zero` for both registers, which gives the outcome of a correct sum. The
level warp changes entry 3 of `gFrontEndStateHandlers` to `dyn_menuPagesHook` (`tools/dyntrace/warp.c`, in
the trace code). Each planned word holds its US value, or `gen` fails. In all, 139 words change.

Three hooks have a new place, with the same effect as the old `#define` and probe forms:

- `game_processMessage`: its `osRecvMesg` calls `orc_gameRecv`. The wrapper makes the two stores that
  follow the receive (`D_8002AC60`, `D_8002AC64`) and then calls `dyn_orMsg`. They are constant stores, and
  the game makes them again.
- `sched_startGfxTask`: the store of `gFrameTicks` is between `osSpTaskStartGo` and `osSendMesg`, in the
  same block. Nothing else there touches `gFrameTicks`. Phase 0 is after `osSpTaskStartGo`, phase 1 before
  `osSendMesg`.
- `heap_alloc` and `audio_allocSoundState`: the wrapper counts a NULL result. `heap_alloc` returns NULL only
  in its two failure paths, where the old counters were.

## The trace code

The trace code (`oracle.c` and `hooks.c`) is not in the ROM. The toolchain compiles it on its own, as a game
file with `-O2`. `ld` links it with the symbols of the US ELF (`trace.ld`, `ld -R`). It runs at 0x10410000.
The boot code maps 0x10000000 with one TLB entry of two 4 MB pages (`init/Boot/Paging/pagesetup.s`:
PageMask 0x7FE000, EntryLo1 0x1001F), so 0x10400000 is the physical 0x400000, the upper RAM at 0x80400000.
A `jal` of the init, game or debugger code reaches 0x10410000, and the trace code can `jal` back.

- The front end writes the trace code and the state table once, before the first instruction: at the
  core's message "Starting R4300 emulator", which comes after the power-on clears the RDRAM. Init code
  calls the wrappers before the first VI, so the boot cheat codes (`F1`, at the first VI) are too late. The
  emulator does not model the instruction cache, so no cache flush is needed. The trace code has no static
  with a value (`oracle.py check` fails on a `.data` section), and `dyn_orInit` clears the statics.
- The overwrite check. At each frame and at the end of the run, the front end compares the RAM with
  the trace code and the state table that it wrote. In replay mode, at the end, it also compares the replay
  input. If one differs, the run stops with status 3 and the error. The header's `code_crc` is the CRC32 of
  the trace code as it is in the RAM at the end, and `oracle.py pack` fails if it is not the CRC32 of the
  built code. A test: `ORARUN_ARGS=--poke 0x80410100=0x1234 record.sh attract` writes over one word of the
  code at each VI, and the run stops with status 3.
- The memory guard. The oracle uses the upper RAM: the header at 0x80400200-0x8040027F, the trace code,
  its statics and the state table at 0x80410000-0x8042FFFF, the replay input at 0x80430000-0x806FFFFF and
  the ring at 0x80780000-0x807FFFFF. The game must stay below 0x80400000. In US it does, because the boot
  clears stop there and `gExpansionPak` is always 0. With `gExpansionPak` set, `heap_initMemoryLayout` puts
  the heap's end and the RDP output buffer at 0x807F5000. So at each frame and at the end, the front end
  stops the run with status 3 if `gExpansionPak` is set or if `gHeapEnd`, `gRdpOutputBufferEnd` or
  `gDecompressWork` is above 0x80400000 (`oracle.py`, `GUARD_SYMBOLS`).

ADR 0011 records the decision.

## The layout check

The reference must test the US game, so it must have the US memory layout. Before this design, the hooks
made the init code 0x460 bytes longer, and the heap started 0x470 bytes after the US heap. That is not a
multiple of the 64-byte alignment class of `heap_alloc`, so the alignment gaps and the first-fit choices
differed. The game code grew by 0xD10 bytes and the debugger code by 0x40 bytes too. Of the 13776 symbols
that the two builds defined, 8149 were not at their US address.

Now `record.sh` checks the layout at each build:

1. The US build runs with the sha1 check on, so `us.elf` is the US build.
2. `oracle.py patch` and `oracle.py layout` compare the test build's ELF with `us.elf`. Every symbol that
   both define must have the same address (13944 symbols), the sections and the program headers must be
   the same, and the only changed words in loaded sections must be the words of the patch plan, with their
   planned values.
3. `oracle.py layout` compares the test ROM with your US ROM. It may differ only in the compressed game
   segment (game code and data, in a slot of fixed size), the header's checksum and the patched words of the
   init and debugger code, at their places in the ROM.
4. `oracle.py check` fails if a trace code symbol is outside its place in the upper RAM.

A failure stops `record.sh`. `oracle.py layout --us-nm A --nm B` compares two `nm` lists. On the lists of
the old build it prints "8149 of 13776 symbols are not at their US address" and exits with 1. `test_orc.py`
tests the comparison.

## Limits of the trace code

- The places in the upper RAM (`oracle.c` lists them): the trace code at 0x80410000-0x8041BFFF, its
  statics at 0x8041C000-0x8041FFFF and the state table at 0x80420000-0x8042FFFF (8192 entries). The
  front end loads only to these places. `oracle.py check` fails when a part does not fit.
- The trace buffer. The records go to a ring of 512 KB at `0x80780000`, after the tables of
  `runtime.c`. The header of the ring is at `0x80400200`, after the mailbox of `tools/fidelity`. The game
  publishes its write offset at the end of each record, so a drain never reads half a record. `orarun.py`
  drains the ring in each frame callback, so a run of any length fits. The largest drain was about 8.5 KB,
  during the level load of L47. When a record does not fit, the game counts a drop and writes nothing more.
  The front end stops the run, the recording gets status 1, and `record.sh` exits with 1. To test this
  path, give `ORARUN_ARGS=--no-drain` to `record.sh`: the attract run then stops with status 1.
- The replay input is at `0x80430000` to `0x806FFFFF`: 2.8 MB. The L4 walk needs 343 KB.
- Interrupts are off while the game writes a record, so a thread that preempts the writer cannot mix
  words into it.
- `dyn_orInit` runs in `boot_runGame` after `game_clearBss`. It waits for the front end's mode poke. The
  core writes a cheat poke at a VI. The host does not move that point of emulated time, so the wait is the
  same in each run.

## Repeatability

Two runs of the same scenario give byte-identical recordings with these settings. This was tested on one
host with `attract --frames 2400` and `L4 --input walk --frames 3000`. `orarun.py` sets these settings:

- `RandomizeInterrupt` off. With it on, the PI and SI interrupts come at random times. Then two runs of
  L47 differ: first the `gFrameTicks` of a MSG record (3 and 2), then everything that follows from it.
- A fixed CPU core (`--emumode`, default 2, the dynamic recompiler). The cores count time differently. A
  run of L4 with the cached interpreter differs from one with the recompiler, first at the `gFrameTicks`
  of a MSG record during the warp.
- An empty save directory for each run, so the EEPROM starts blank.
- The save type and the other ROM settings of the retail ROM (see "The emulator").
- The front end drains in the frame callback and ends the recording there, at frame `--frames`. Nothing
  that the host's clock decides reaches the game. The runs are one after the other.

## Level entry for the port

A level scenario starts with the warp of `tools/dyntrace` (`warp.c`). The front end pokes the level into
the warp mailbox, and on its first menu frame the game's front end starts a one-player game there. The
port's oracle build is made from the same patched copy of the tree as the reference build: the warp and the
code-sum edits too. So the port enters a level the same way, and the warp's reads of the mailbox are part of
"same code". The port must give the mailbox the values of the recording's header (level, spawn point) from
the start of the run.

## Limits

- The recorder supports the US version. The multiplayer warp of `tools/dyntrace` is unused.
- `gFrameTicks` is captured at the message, not at each read (see "Values that other threads write").
- Some hooks did not run in the test scenarios: the EEPROM timer poll (source 7, no EEPROM write was
  pending), `sound_isLooping`, `sound_isSoundPlaying`, `audio_getChannelFade` and the tempo getter (sources
  3, 4, 11 and 12). They are in the build, but no replay tested them.
- The heap is shared with the audio thread. If an allocation fails, the result depends on timing. The
  header counts failed allocations, and the strict reader refuses such a recording. It does not record
  the result. The exception is a mode 1 refusal of `heap_alloc`, which a heap refusal list records ("Heap
  refusals").
- The thread id of the SDK's managers is 0 for both the PI and the VI manager. No record comes from them.

## Files

| File | What it does |
| --- | --- |
| `record.sh` | the driver: generate, build, run, pack, compare, replay |
| `replay-test.sh` | the completeness test: record, then replay under other timing |
| `oracle.py` | the host steps: `gen`, `stamp`, `check`, `patch`, `layout`, `pack` |
| `oracle.c` | the trace code, in the upper RAM (see "The trace code") |
| `hooks.c` | the wrappers that the patched words call (see "The hooks") |
| `trace.ld` | the link of the trace code at its place in the upper RAM |
| `hooks.tsv` | the hooks: the call sites and functions that call the wrappers |
| `state.us.tsv` | the state list |
| `orarun.py` | the emulator front end (in the `tools/dyntrace` image): loads the trace code, drains, `--dump` |
| `orc.py` | reads and writes the recording format |
| `dump.py` | prints a recording, the difference between two, or the replay check |
| `crossthread.py` | lists the globals that the audio or scheduler thread writes and main-thread code reads |
| `test_orc.py` | the unit tests of the format, the reader and the call-site scan |
| `stale-observer/` | the stale-value observer core (see "Stale stack values") |
| `stale.py` | adds the observer's rows to a recording as STALE records, removes them, and checks that nothing else changed |
| `test_stale.py` | the unit tests of `stale.py` and the STALE record |
| `heaprefusals.py` | makes a recording's heap refusal list from two heap observer logs, and prints a list (see "Heap refusals") |
| `test_heaprefusals.py` | the unit tests of the heap refusal list: its checks in the reader, pack, `orccompare.py`, the audio packers and the generator |

## Capture US attract picture and sound

Run this from the repository root with the same US recording directory used by
`record-audio-timing.sh`. It must contain the complete recording and its original
test ROM, ELF, trace code and raw stream. Build the fidelity image as described in
`tools/fidelity/README.md`. Build the measuring core and record the output locally.

```sh
podman build --layers -t localhost/conker-emu-output:signed-div \
    -f port/oracle/av-observer/Containerfile port/oracle
podman build --layers --build-arg GUEST_ROUNDING=0 -t localhost/conker-emu-stock-output \
    -f port/oracle/av-observer/Containerfile port/oracle
AV_OBSERVER_IMAGE=localhost/conker-emu-output:signed-div \
    port/oracle/record-output.sh build/oracle build/attract-output
```

The image for the recordings of the whole game uses the cached interpreter's handler for signed word DIV in the legacy
x86-64 recompiler. On a zero divisor, the old compiled path takes the quotient and remainder from stale host registers.
The interpreter sets the quotient to −1 for a nonnegative dividend or +1 for a negative dividend. It sets the remainder
to the dividend for sign-extended 32-bit operands with a zero divisor. The fallback applies to every signed word DIV.
The guest ROM and core mode stay the same.

For an ordinary capture, select this output image with `EMU_IMAGE` and leave the observer
environment variables unset. For a story capture, build the same image with
`--build-arg CLOCK_OBSERVER=story/observer.inc`. Record the immutable image ID with each set of receipts.
Use the image IDs in the matching receipt when you repeat an earlier comparison.

The output and story builds enable signed DIV when they enable guest rounding. Pass
`--build-arg SIGNED_DIV=0` to build the guest-rounding-only control. Pass
`--build-arg GUEST_ROUNDING=0` to build the stock-output control with both CPU changes disabled.
Use separate tags for the controls.

The low-level run uses cxd4 for the original audio and graphics microcode and angrylion-plus for the RDP. It uses one
rasterizer worker. In two runs with four workers, 58 visible fields differed although both game-state recordings were
identical. Two serial runs reproduced every field and sample. The script checks the stock low-level core, the measuring
core with capture disabled and two captures against the archived state recording. It compares the complete output from
the two captures.

The measuring core corrects a CPU rounding error in the old x86-64
recompiler. Its interpreted CTC1 instruction updated the saved guest mode while
leaving the x87 control word in its previous mode. The correction loads the new
mode before compiled guest code continues. For the same inputs to the game's
envelope-rate function, the corrected core and the cached interpreter both round
the reciprocal of 184 to float bits 0x3bb21643. The stock recompiler produced
0x3bb21642 with round-to-nearest selected in the guest. The stock-output control
preserves the 2.6.0 CPU behavior. Both controls give the same state, every pixel
and every DMA header. Their first sample difference is in AI buffer 571.

A video event is a VI retrace. A visible event contains the game's RGBA5551 surface
in RDRAM, before VI filtering. The game supplies the active surface height. Its US
VI origin points one scanline into the framebuffer. Black fields have no pixels.
Each accepted audio DMA carries its actual sample rate and signed 16-bit left and
right samples in guest byte order. The observer checks the queued bytes against the
spans the core reads for playback. An accepted buffer can extend past the last frame.

The 2,400-callback scenario contains 6,127 VI fields, including 12 black fields.
It accepts 3,052 audio buffers at 22,018 Hz, with 2,242,224 stereo sample pairs.
The capture also writes a CPU timing log. It records VI interrupts, audio register reads, display requests,
graphics completions and the store count when a VI interrupts the CPU's framebuffer clear. The log contains
timing and call arguments. Pixels and PCM are stored separately. The two timing logs must agree. The run
records the exact three container image IDs in `images.tsv`.
The gzip files stay under the ignored build directory. For the first differing
event, pixel or sample, run:

```sh
python3 port/oracle/avcapture.py --attract build/attract-output/first/output.gz \
    build/attract-output/repeat/output.gz
```

### Native picture and stereo comparison

After building the native configurations and recording the two low-level captures, run the full output check from the
repository root. As above, the Clang builds are the gate and the GCC results are information.

```sh
python3 -B port/oracle/check_attract.py build/oracle/attract.orc \
    build/attract-audio/audio-timing.bin baserom.us.z64 --output-reference build/attract-output
```

The runner enables the software graphics and audio tasks. The native capture records the game's mode, black and swap
calls, both surfaces after each graphics task, both sides of each CPU framebuffer clear, and each accepted DMA buffer.
It writes signed stereo samples exactly as the DSP stored them. The native journal and comparison file occupy about 2
GiB per build in the ignored output directory.

The timing input contains the VI interrupts relative to CPU calls, completed logic updates, and reads of AI length. The
native producer supplies the target addresses, picture data, DMA lengths and samples. The VI presents the previously
latched native framebuffer, then latches the game's next request. During a CPU clear, its measured store position
selects the already-written prefix and the remaining native bytes. An audio submission carries the native logic frame,
dispatch number, DAC rate and payload. The runner uses the measured CPU-read clock to place it between the corresponding
fields. An independent reference run using these same timing rules reproduces every original field, including the
interrupt during the clear at logic frame 422.

The US capture checks the 16-bit VI mode and a one-scanline offset in both fields. It compares the physical address of
each selected framebuffer and accepted AI buffer after resolving the native CPU alias.

The final VI at logic frame 2403 bounds the comparison. Exactly 2400 graphics tasks complete by that retrace. The
original completes its next graphics task after this last measured field. The runner requires a completed native display
list for each of the 2400 eligible tasks. It rejects a changed field or sample and an unmatched device event. The checks
of the states and reads also run for each build.

The first version with picture and sound passed the US attract comparison on December 6, 2026, on GCC and Clang in Debug
and Release. Each build matched 6,127 video fields and 3,052 audio buffers containing 2,242,224 stereo sample pairs. All
four builds also matched 2,403 logic states and 10,604 recorded reads.

## Campaign picture and sound

The campaign AV check compares the picture and sound of a strict campaign replay with a low-level reference (cxd4 and
serial angrylion) of its segment. Barn Boys was the first segment. It uses the attract method with three changes: the
counts and digests come from a counts file per segment, the VI clock can end inside a longer capture, and the reference
holds the played audio too (ADR 0015).

### Capture

The output observer (`av-observer/`) captures one movie in two ways. Both need `CONKER_AV_CLOCK`:

- `CONKER_AV_CAPTURE=FILE`: the VI fields and the accepted AI buffers (CAV1), as for attract.
- `CONKER_AI_TIMING=FILE` and `CONKER_AI_PLAYBACK=FILE` (with `CONKER_AV_CAPTURE=/dev/null`): the device timing
  (CPT1: each AI status poll of the audio thread, each submission, RSP audio task, consumed span and retirement,
  with the VI, logic frame, AI reads, dispatches and tasks at that time) and the played spans (CPS1: the bytes that
  the core supplied to its audio sink for each span, and at the last VI the range of each DMA that is still
  queued). `av-observer/playback.inc` commits these rows at each VI, so nothing after the last VI enters the files.

Make two captures of each kind. The two of a kind must be byte-identical, and their `events.tsv` must be equal to
each other. Each stream and final EEPROM must equal those of the movie.

### Reference

```sh
python3 -B port/oracle/campaign_av.py reference --refs REFS --frames N --av AV1 AV2 --played P1 P2 --out OUT
```

REFS is the segment's strict reference directory (`reference-prefix.orc`, `audio.bin`, `calls.bin`, `seed.eep`). N
is the number of STATE records that the strict replay replays. The VI clock (`viclock.py pack --logic-frames N`) ends
at the last VI field of logic frame N (when it is inside the capture, the check drains the native there: see
"Check"). OUT gets the
clock, the CAV1 events before that field (`output.gz`), the CPT1 and CPS1 files cut at the same field (`ai.tsv`,
`played.bin`), and `counts.json`. `playback.verify` checks the cut played spans against the cut accepted buffers and
the device timing, and the counts file records the played spans, pairs and digest, the pending ranges at the last
field, and the number of played pairs that differ from their queued value. A cut at a capture's own last field gives
the observer's files again, byte for byte (`test_campaign_av.py`). Keep OUT under `build/oracle-fixtures/`. Copy its
`counts.json` to `campaign/SEGMENT.json` to freeze the segment.

### Check

```sh
python3 -B port/oracle/check_campaign.py port/oracle/campaign/barn-boys.json OUT REFS baserom.us.z64
```

Each Clang build (ADR 0019) runs the strict replay of N STATE records with the picture, the mixer, the audio timing
and calls, a copy of the seed and the AV journal, then the fields of logic frame N. The check compares the STATE
records (a prefix recording has more STATE records than the replay; that is the only allowed difference) and the
count of equal VALUE reads. Then it clocks the journal (`viclock.run`) and gives three verdicts, one line each:
the VI fields (a completed display list for each graphics task, and `avcapture.compare`), the queued audio (every
accepted AI buffer) and the played audio (below), each with the counts and digests of the counts file. A stopped
picture task fails the VI verdict only.
The last line is `campaign AV check: PASS` or `FAIL`, with the end rule of the counts file.

The end inside a capture ([question 76](../docs/questions.md#question-76)). The last field of logic frame N is usually
inside the capture, and the original can complete a graphics task before it that the native has not run when its replay
ends (Barn Boys: task 1,727). So, after the final fields, the native drains at the cut (`port_drainGraphics` in
`port/src/platform/os.c`): the main thread waits while the event loop runs the other game threads, the RSP, the timers
and the retraces as it always does, until the journal has as many graphics completions as the clock has before its last
field (`PORT_ORACLE_FINAL_GFX`, `viclock.graphics_completions`). The game's scheduler starts a graphics task only at a
retrace or after an audio task, so the drain needs retraces, and a retrace also wakes the audio thread for dispatches
that the timing does not have. Nothing after the drained completion is compared: the main thread runs as soon as the
count is reached, the journal ends there, and the AI buffers of the drain come after the last field (`viclock.run`
checks it and does not compare them). The journal marks the start of a drain (`DRAIN`); a run that has the count at the
cut does not drain, and its journal has no `DRAIN`. The drain stops by name after 8 retraces ("AV drain"). The journal
holds no VI, so a completion keeps its place among the display operations. Free play, the strict replay and the attract
check never drain.

The shadow mix (ADR 0022). `PORT_ORACLE_MIX=MUSIC,EFFECTS,SPEECH` (percent, with `,force` to run the shadow also
at 100) turns on the shadow mix of the Music, Effects and Speech volumes in a strict replay. No check or gate sets it:
it is for the shadow's own evidence. `PORT_ORACLE_MIX_OUT` and `PORT_ORACLE_MIX_REAL` name files for the heard AI
buffers and the game's AI buffers. The recording, the AV journal and the save stay byte-identical with it, and the
replay prints a `shadow mix:` line with the counts of envelopes of each kind.

Played audio (ADR 0015). With `PORT_ORACLE_AV_PLAYED=1` (only this check sets it) the journal also has a row after
each native RSP audio task (`AUDIO_TASK`) and, for every AI buffer and audio output range that the task changed, its
bytes before and after (`AUDIO_WRITE`). `native_played.py` walks the reference's device timing (`ai.tsv`): for each span
that the original played, it takes the native buffer of the same ordinal and rolls the native memory of it to the
original's audio task count at that span, forward with the bytes after later writes or back with the bytes before
earlier ones (the native runs each audio task at once). It writes a native CPS1 file in the reference's form, with the
ranges still queued at the last field, and `playback.compare` compares it with the reference's `played.bin`. A write by
the CPU between two audio tasks counts as a write of the next task. The AI buffers that the native accepts in the drain
are not played, but its audio tasks are used like any other: a task that the native ran in the drain can be one that the
original ran before the last field (Barn Boys: task 2,565), and the check's drain line prints how many the drain ran.
The roll works like the one of an earlier check, which is not in the repository.

### Open

- The counts file names its end (`end`), and the check refuses a file with no end or another end. The verdict
  line prints it.
- Four segments end with their movie. A replay to the movie's end is not a check yet.
- Barn Boys has no overwrite of an accepted buffer (the original played what it queued), so its played comparison
  does not test the case of ADR 0015. `test_native_played.py` tests it in both directions.
- On Barn Boys the check also finds picture differences before the cut: one pixel in three fields in Clang Release, and
  a different picture from field 3,834 in Clang Debug (a fault of the game). The queued and played audio are equal in
  both builds.
