# Conker PC port

The words of the PC port of the Conker decompilation. In measurements, "the N64" means the original game on the
reference emulator (mupen64plus 2.6.0 with cxd4 and serial angrylion). No result in these pages comes from a physical
console. A line that starts with "Avoid" gives words that these pages do not use for the term.

## Language

### Native port

A build of the decompiled C for a host computer, with host code in place of the N64 hardware and libultra.

Avoid: PC port (for the method), source port

### Static recompilation

A translation of the ROM's machine code into C, function by function, that keeps the N64 memory layout. This project
does not build one.

Avoid: recomp port, native port (some projects use that name for a recompilation)

### Matching build

The build of the tree that gives each ROM byte for byte. It stays a required check while the port exists.

### Oracle

The mechanical test that the port is faithful: under the same recorded input, the port's named game state equals the
reference build's state in the reference emulator at each logic frame.

Avoid: playtest, comparison (for this test)

### Strict software replay

A run of the native oracle build on a recording. The build uses the software renderer and the C mixer. It takes the
recorded inputs and device timing of the reference build, and it compares game state, reads, video fields, queued and
played audio and the final EEPROM with the recording.

### Gate

A check that a change must pass before it is merged. In the oracle pages it also means the test in the code that decides
whether a value is recorded.

### Recording names

Short names such as `cog`, `barnref`, `windy`, `bronto`, `hoverboard`, `seg11` to `seg14`, `b1`, `w2`, `w3` and `uga1`
are recordings that the replay checks use. For example, `seg11` to `seg14` are the last parts of a playthrough of the
story. The recordings are not in the repository, because they hold data of the game.
[The oracle page](oracle/README.md#record-a-controller-movie-on-linux) shows how to make your own.

### Segment N

Part N of the recorded playthrough of the story, which has 14 parts. Comments also write `segN`. A replay test runs each
segment alone, from the starting save of its recording.

### STATE N and Task N

STATE N is the STATE record number N of a recording. The oracle writes one STATE record for each logic frame. Task N is
the graphics task number N of a recording or a replay. In text about sound, it is the audio task number N. A task is
one list of commands that the game gives to the graphics or audio hardware.

### Development replay

A strict software replay with `PORT_ORACLE_DEVELOPMENT=1`. Draw modes that the rasterizer has not measured on the
reference still draw, and their graphics tasks and VI fields are marked. Everything else is compared as in a strict
replay. It is never a strict result.

Avoid: lenient replay, relaxed replay

### Free-play timing

The frame timing of the ordinary native game when a person plays it. Retraces come from the host clock, so the number of
game ticks in a frame can differ from the reference build's.

### Equivalence tool

The test of a C version of a hand-written routine (ADR 0008, `port/tools/equiv`). It runs the original routine from its
words in the port's own MIPS interpreter. It runs the C version on the same case. Then it compares every output bit for
bit.

Avoid: emulator, model (for the interpreter)

### Reference build

The game source built for the N64 with trace code, a level warp and the code-sum checks switched off. It is the build
that the oracle compares the port with, and it is not the matching build.

Avoid: original ROM, matching ROM (for this build)

### Heap refusal list

A file next to a recording that lists the `heap_alloc` calls that the N64 refused at its mode 1 threshold test
([Heap refusals](docs/questions.md#heap-refusals)). Each row names a call by its logic frame and its ordinal among the
main thread's mode 1 calls of that frame. Strict replay refuses exactly the listed calls. A strict reader accepts a
recording with failed heap allocations only with its list.

Avoid: heap failure list (a refusal at the threshold is not an out-of-memory failure)

### Recording

The file that a reference run writes: every value that can make two runs differ, in the order the game reads them, and
the state trace.

Avoid: replay, movie, trace (for the whole file)

### Shadow mix

A second audio mixer in the game process that plays the Music, Effects and Speech volumes (ADR 0022). It runs each audio
command on its own copy of the memory that the command uses, and never writes game memory. Only the live bridge sends
its output.

Avoid: volume mixer, second mixer (for this one)

### Stale read

A read of a local that the original code never writes. The N64 reads what an earlier call left on the stack. A measuring
core records the bytes in a STALE record of the recording, and strict replay gives them to the port. Free play gives a
fixed value for each site, or for site 19 one that follows the cycle type of the drawing. A STALE record also holds a
result that depends on the bits of a heap address, such as the rope byte of `camera_updateFocus`. Its free-play value is
fixed for each site.

Avoid: random value (the same input gives the same bytes)

### STALE site N

A numbered place in the game code that has a stale read. The number is in each STALE record. `src/replay/oraclevalue.h`
lists the sites with their free-play values, and [the oracle page](oracle/README.md#stale-stack-values) describes them.
The numbers 7 and 18 have no site.

### Route

A recipe for reaching a named outcome in the game. It fixes the build, starting state, connected controllers, input
timing and end condition. Running it on the reference build produces a recording.

### Earned save

A save that the game writes during a checked route. The reference build and the native port each produce the same save
and can resume play from their own copy.

### Logic frame

One step of the game's update loop. It is the point where the oracle compares state.

Avoid: frame (alone), VI, retrace

### Port edit

A change in `conker/src` or `conker/include` that exists only for the native port. Port edits are counted, and the count
has a limit.

Avoid: port hack, ifdef

### Original behavior

What the matching build does, original bugs included. It is the default of the port.

Avoid: vanilla

### Added feature

Behavior that the original does not have. It is off by default and has a switch.

Avoid: enhancement

### Asset archive

A file that a later version can write from the user's own ROM and read in place of it
([ADR 0004](docs/adr/0004-asset-archive-holds-original-form.md)). The port has none today: it reads the ROM file at each
start. The project never distributes one.

Avoid: asset pack, OTR

### ROM-equal run

A run of bytes in a compiled program that equals bytes of the ROM or of its unpacked files, found by the copy search of
`package/romequal.py`. A release program loads its runs from the user's ROM at start-up (ADR 0025).

Avoid: ROM table (a run can cover parts of several tables, or bytes that no table names)

### Release program

A game program built with `PORT_ROM_TABLES` and then changed by `package/romtables.py`, so that it holds no ROM-equal
run outside the allow list. It differs from the gated program of the same source and needs its own replays.

Avoid: release build (for the gated Release build type)
