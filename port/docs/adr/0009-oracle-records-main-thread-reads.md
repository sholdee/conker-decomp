---
status: accepted (2026-12-04)
---
# The oracle records the reads of game code as input, and compares main-thread state at the end of each main-loop pass

A recording holds every value that can make two runs of the reference build differ. It records each value at the place
where game code reads it. The values are:

- the messages that the main thread receives on `gGameMesgQueue`, with the `gFrameTicks` that it sees then,
- the pads of each poll,
- each `osGetCount` and `osGetTime` result of game code.

Another thread writes some values that the main thread reads. These are input too: the MP3 play state, the voice state,
the lip-sync tags, the music markers and the sequence-player state. The EEPROM probe, the write-timer poll and the
EEPROM blocks that the game reads are input too. Each value has the id of the reading thread and, for a call of
`osGetCount`, the site: the file, the function and the ordinal of the call. The scheduler, the timers and the SDK's own
reads are not recorded. So the port's platform layer can replace them and replay the recording at the same reads.

The state trace is read once per logic frame, after each pass of the loop in `game_mainLoop`. Its list holds only state
that the main thread writes. A port with a fixed thread order cannot copy the timing of another thread. So such a value
goes into the recorded input, not into the state list. The other choice was to record the scheduler's retrace events and
to emulate the scheduler in the port. That ties the port to the interrupt timing of the N64.

The claim is "same code, same recorded input, same state". A recording must be complete. The test: a replay of it in the
reference build under changed timing gives the same state records. `port/oracle/replay-test.sh` runs this test with the
emulator's `RandomizeInterrupt` on and with another CPU core.

## Consequences

The trace code is in the upper RAM (decision record 0011). Every hook calls it through a pointer in the upper RAM. A
state entry is a C expression in `port/oracle/state.us.tsv`, so the port can compile the same list. The port's oracle
build is made from the same patched copy of the tree as the reference build. So it enters a level through the same warp.

A recording belongs to one build of the reference and one emulator setting. The trace code moves the game code, and the
CPU cores count time differently. The header identifies the build: its commit, the CRC32 of its uncommitted changes and
the test ROM's CRC32. The tools refuse to compare recordings of two builds.

`gFrameTicks` is recorded at the message, not at each read. The scheduler can store the next value while the main thread
is in a frame. The recording counts these stores, and the replay test shows whether they matter. The heap is shared with
the audio thread. Block addresses can differ. A failed allocation is counted in the header, and the strict reader
refuses such a recording.
