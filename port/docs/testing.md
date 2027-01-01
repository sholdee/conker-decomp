# Test the port

The port is compared with the original game that runs on a reference emulator. In this page, "the N64" and "the
original" in a measurement mean that. A recording of the original holds each controller input and, for each logic frame,
a list of the game's values (a STATE record). The port replays the input, and each value must be equal. The
[glossary](../GLOSSARY.md) has the terms. [The oracle page](../oracle/README.md) tells how to make a recording.

| Check | Needs |
|---|---|
| [`port/ci.sh`](#run-the-checks): builds, unit tests and source checks | podman and a base branch in Git |
| `port/ci.sh` with `CONKER_PORT_ROM`: also a search for bytes of the ROM in `port/`, and the settings replay | The same and your US ROM. The replay also needs a recording of the attract mode |
| The [attract check](../oracle/README.md#check-headless-us-attract-mode) | Your US ROM and a recording of the attract mode |
| [RT64 play replay](#rt64-play-replay) and [the picture check](#picture-check-32-against-64-bits) | Your US ROM, and recordings and a script that only the maintainers have |

The recordings hold data of the game, so the repository does not have them. You can record the attract mode, or [your
own play](../oracle/README.md#record-a-controller-movie-on-linux), from your ROM, and replay it with [a strict software
replay](#a-strict-software-replay). Only the maintainers have the recordings of the whole game: one playthrough in 14
parts (segments).

Version 1.1.5 passed 61 of the 62 entries of the game's chapter list. The replay of the other entry (chapter 2, row 1)
stops at STATE 6,561 of 7,530, because of a known limit of the replay format. On the original, a sound ended between a
test of the game code and the action after it. The recording does not hold this order. In a debugger, the port ran with
the order of the original, and all 7,530 STATE records were equal. So the game code is right there.

## Run the checks

Run this from the repository root:

```sh
port/ci.sh
```

It starts itself again in the toolchain container and runs these steps:

1. It builds the port with GCC and Clang, in Debug (with sanitizers) and Release, and the 64-bit Clang Release tree, and
   runs their tests. The two 32-bit Release builds also run the changed equivalence specs with more cases
   ([hasm-equiv.md](research/hasm-equiv.md)). `--equiv-deep-all` runs every spec, about 3 minutes more in each build.
   Use it for a change of the compiler options.
2. It builds the native launcher and runs its tests. One rule for them: the native launcher writes the files of a
   recorded session byte for byte as Python play does.
3. It runs the unit tests of the check scripts (`port/tests`) and of the oracle tools (`port/oracle`).
4. It runs the source checks of [Checks](#checks) and [the check of the front end](#the-front-end).

The script prints a table. If a step fails, it ends with a status other than 0. The log of each step is in
`port/build/ci/`. A run can use about 12 GB of memory, so only one runs at a time on a computer. A second one prints a
message and waits (`port/toolchain/cilock.sh`). To run one command in the container, use `port/toolchain/run.sh COMMAND`
from inside the repository.

### The base commit

Some checks compare your change with the commit that it starts from. In a clone of this repository, that is the merge
base with `origin/master`, or the commit before it if you changed nothing. `PORT_BASE_REF=BRANCH` names another branch.
`tools/portbase.py` has the rules. A clone with `--depth 1` has too little history, so these checks fail.

### With your ROM

`CONKER_PORT_ROM` also compares `port/` with the bytes of your ROM, and `CONKER_PORT_EXTRACTED` with the files that
`make extract` writes:

```sh
CONKER_PORT_ROM=baserom.us.z64 CONKER_PORT_EXTRACTED=assets port/ci.sh
```

With the ROM and [an attract recording](../oracle/README.md#check-headless-us-attract-mode), the step
`settings-isolation` (`oracle/check_settings.py`) replays the recording three times. The first replay has empty home
folders. The second one has a settings file in which every value differs from its default, and the third one has invalid
settings. All three outputs must match the recording and each other. The recording is in
`build/oracle-fixtures/attract-v5` at the repository root, or in the folder `CONKER_PORT_ATTRACT`. Without it, the step
says SKIP.

### The front end

`tools/frontcheck.py` makes sure that the game never reads the settings, the menu or an unknown environment variable
([ADR 0022](adr/0022-front-end.md)). It catches mistakes, not a person who tries to get around it. It reads the sources,
the build commands and the code after macro expansion, so each build needs its `compile_commands.json`.
`python3 port/tools/frontcheck.py --partial` runs without a build. It can miss text that macros join, and today it also
reports four variables of files that the full check does not read. In the builds that the full check reads,
`conker` can read only the variables in the list `GAME_ENV` of the script.
`conker-play` has a few more, for example `PORT_LIVE_DOT`. Call a function whose name
ends in `getenv` with the name as a literal text. Only `host_getenv` can pass a name on. Do not use `environ`. Before
you add a name, make sure that it cannot bring data of the menu or the settings into the game.

## The quick tier

`port/ci.sh --quick` is for the time before a pull request. Of the builds, it does only Clang Release and the native
launcher, with their tests. The table shows the other builds as SKIP. The other steps run as in the full tier, and the
argument-order check reads only this build. A change needs a pass of the full `port/ci.sh` on the merge result before it
merges.

## Checks

Several checks count something and compare the count with a limit file. A row is `KEY LIMIT` or `KEY LIMIT pending=N`.
The pending number is the part of the limit that a merged raise gave and that no change used yet. `tools/ratchet.py` has
these rules:

- In every row, the count plus the pending number must equal the limit. A count above the limit of the base commit
  fails.
- If a change adds k sites, it lowers the pending number by k. It is never below 0.
- If a change removes k sites, it lowers the limit by k and keeps the pending number.
- A raise adds the same number to the limit and to the pending number. It is a change of the limit files only, with the
  reason, and it merges first. The change that adds the sites comes after it.
- The port-edit check also counts the sites and the `replaces` rows of `overlay.tsv` at the base commit. Room there that
  no raise gave fails.

Two changes that use the same pending number change the same row, so git shows a conflict. The second one merges the
main branch again and counts again. Each tool below has its details at the top of its file.

### Argument order

`tools/argorder.py`, with `tools/argorder_sites.tsv`. C does not fix the order in which a call computes its arguments.
At 155 sites of the game, this order decides which random value goes where. Each site must draw in the order of the
original compiler (IDO) in the Clang builds. So a new version of Clang that changes the order fails. GCC has another
order, and `--builds gcc-debug gcc-release` shows it.

### Conversions from float to unsigned

`tools/idoconvcheck.py`, with `idoconv.txt`. [`tools/idorewrite.py`](building.md#the-game-program) rewrites these
conversions in the Clang builds. The number of rewritten places must equal `ido_conversions`. If a change of the game
source adds or removes one, run the tool with `--write` and commit the file as a change of its own. A 64-bit tree has
the counts `pointer_zexts` and `call_arg_zexts`, and a tree of `PORT_WINDOW_H` the keys `window_*`. The CTest
`pointer_zexts` checks a 64-bit tree. The tests `idoconv`, `high_pointers` and `tests/test_idorewrite.py` test the
rewrite itself.

### Warning limit

`tools/warnlimit.py`, with `warnings_max.txt`. [The census](building.md#the-census) compiles the game with GCC and Clang
at 32 bits and with GCC at 64 bits. Each compiler has a limit for each class of warning and for the files that fail,
apart for `game` and `libultra`. A warning counts once for each place (file, line, class and message). The file also
holds the versions of the compilers and the flags of the census. If they differ, the check fails, so a new `-Wno-...`
cannot hide warnings. A change of the flags is a change of its own and cannot touch `conker/`. After a change that
lowers a count, run `tools/warnlimit.py --write` and commit the file.

The check does not run a census of the base commit. Two changes that lower the same row can merge without a conflict and
leave room. So `port/ci.sh` must run on the merge result.

The port's own code has no warnings, because `-Werror` stops the build.

### Narrow returns

`tools/narrowretcheck.py`. On the N64, a function that returns a char or a short sets the whole register, and a caller
through a pointer to an `int` function reads all of it. On x86, Clang sets only the low bits. So the check fails on each
function that returns a char, a short or `_Bool` and that the game stores in a function pointer with a wider integer
result. Repair it with a cleanup in the decompilation that gives the same ROM, or with a port edit that declares the
function `s32` ([question 67](questions.md#question-67)). The check reads the Clang census. It cannot see a cast to the
pointer type or a difference between two files.

### Port edits

`tools/porteditcheck.py`, with `portedits_max.txt`. A port edit is a change in the game source (`conker/src`,
`conker/include`, `conker/lib`) that exists only for the port. Its only form is `#ifdef NATIVE_PORT` or
`#ifndef NATIVE_PORT` on one line, an optional `#else`, and `#endif`. A comment that starts with `port:` and gives a
reason is on the opening line or the line just above. Any other use of `NATIVE_PORT` fails.
`python3 port/tools/porteditcheck.py --list` shows each site with its row.

Two rows of the limit file count port edits. `port_edits` counts the edits that keep the original behavior, and
`phase6_edits` those of the 64-bit work (phase 6 of the port). To put a new site into the second row, start the comment
on the opening line with `port: phase 6`, for example
`#ifdef NATIVE_PORT /* port: phase 6, four-byte slot (question 7) */`. The comments inside such a site and directly
above it can name only the questions 7, 32, 33, 34, 49, 51, 52, 53, 54 and 81 (`PHASE6_QUESTIONS`, in forms such as
`question #7`, `questions 32, 33 & 34` and `Q34`). They cannot hold the word `STALE`. [The page of the
questions](questions.md) says what each one allows. A block object that is used after its block counts in `port_edits`,
and its comment starts with `port: block object used after its block` ([Block
objects](questions.md#block-objects-used-after-their-block)).

An existing site keeps the row that it has at the base commit. The script finds a site again by its file and its
original text, without regard to spaces. After a move or a new file name, it finds the site by the text alone. If the
original text changes, the site counts as a new one. You can remove the row `phase6_edits` only if its count and limit
are zero at the base commit.

In a site, `#elif`, `#undef`, `#include` and a pragma fail. A `#define` fails too, except to redefine a macro ([question
45](questions.md#question-45)) with these rules:

- The site stands where the base file defines the macro, and its other side is that definition, unchanged, with the same
  parameters.
- The file has no other definition of the macro, no other site redefines it, and no conditional of the game source tests
  it.
- The new text holds no `_Pragma`, `__pragma`, `asm`, `__attribute__`, `#` or `##`.

The output lists every use of such a macro, also through other macros. It does not find a use that token pasting makes.

The check takes all port edits out of the game source, before and after your change, and compares the two. A difference
is a change of the decompilation, and it passes only in two cases:

- The change touches nothing in `port/`, and each port edit stays as it is, between the same lines.
- A commit has the line `Decompilation-Change: REASON` in the last paragraph of its message. The reason has three
  different words or more, each with two letters or more.

Nine files outside `port/` read port edits and guard the match of the ROMs (`SITE_READERS`). A change of one of them
always needs such a line. Some text fails in every case, because the build of the ROM cannot prove it: a new or changed
conditional on a name that only another compiler knows (for example `PORT_64BIT` or `__GNUC__`), a new `#pragma` other
than `GLOBAL_ASM`, and a symbolic link.

If the original writes past an object, a port edit can give the next variable the same effect ([question
43](questions.md#question-43)). If it reads past an object, a port edit can give the value that the N64 reads, after a
probe of the reference measured it ([question 50](questions.md#question-50)).

The same tool checks `overlay.tsv` and its limit `overlay_replaces` ([The header
overlay](building.md#the-header-overlay)).

### Layout headers

`tools/porteditcheck.py`, with the row `layout_headers`. A layout header is a file under `port/include` that a
`-include` flag of `gamebuild.tsv` forces into a game file, to set the order of its variables in memory ([question
47](questions.md#question-47)). These are its rules:

- It only declares variables of that game file again. Without its attributes, each declaration must equal a file-scope
  declaration of the file, token for token. A definition of one variable can also stand without its initializer: for
  `const BloodProfile gBloodProfiles[2] = { ... }`, the header holds `const BloodProfile gBloodProfiles[2]`.
- The declaration must be in a branch that the port compiles. The check knows only `VERSION` (`VERSION_US`) and
  `NATIVE_PORT`. If a condition names another macro, no branch of it counts.
- The only attributes are `used`, `section` and `aligned`.
- The only directive is `#include` of a game or SDK header. `#define`, `_Pragma`, `asm`, `typedef`, `{`, `=` and a
  declaration of a function fail.
- A section name is one text that matches `port_[a-z0-9_]+`. A linker script of the build (a `target_link_options` call
  of `port/CMakeLists.txt`) must place it, as `*(NAME)`, in an output section that matches `.port_[a-z0-9_]+`. That
  section has no type but `NOLOAD` and holds only input patterns, and no other pattern of the scripts matches the name.
- The row `*` cannot force a layout header, and `-imacros` fails.

### Options of a game file

`tools/porteditcheck.py`, `GAMEBUILD_ALLOWED`. Each option of `gamebuild.tsv` must have one of these forms:
`-DGLOBAL_ASM(...)=` on the row `*`, `-include port/...` for a layout header, `-include conker/music.h` for `tune.c`,
and `-include conker/sprite.h` for `levelsprites.c`. The last two are there because each file defines an array before
its header completes the type, which IDO accepts and C does not. Every other option fails. A new form needs a review by
a maintainer.

### No game data

`tools/gamedatacheck.py`, with `gamedata_allow.tsv`. The check reads the files under `port/` that git tracks or does not
ignore. These fail:

- a ROM, an archive, an object file, an asset or another binary file, except the project's own icon,
- a file of more than 512 KiB,
- more than 1,024 byte tokens in the data lines of a file. A byte token is a number, a char literal, an escape such as
  `\x41`, or a pair of hex digits. A data line holds only such tokens and separators,
- more than 1,024 characters of hex or base64 in a file.

A few test tables have limits of their own in the script. Two of them also have a limit for their numbers of 256 or more
(`FILE_WORD_LIMITS`). With a ROM, the check also finds each copied run of 63 bytes or more, in the raw file and in the
text, numbers, hex and base64 that it decodes, in both byte orders. It cannot find shorter runs, changed data, or data
that the ROM stores compressed (except with `--extracted DIR`). The allow-list is empty, and a new row needs a review by
a maintainer.

### Allow-list of the packages

`package/allowcheck.py`. Each commit that changes `package/known-tables.tsv` needs the line
`Allow-List-Approval: REASON`. [The package page](packaging.md#the-allow-list) explains the list.

### RT64 play replay

This check and the next one are for the maintainers. Both need recordings of the whole game and a script in their
folder. Without them, they stop with a message that starts with "missing".

The tool replays the recordings in RT64 play and compares each STATE, and also each picture with the one of the software
renderer. For a change of RT64 play, the three short segments (w3, b1 and brt) must pass, and all 14 before a release.
The computer needs Vulkan and X11 on `:0`. Run `port/rt64/build.sh` first.

```sh
export CONKER_GATE_REFS_ROOT=/path/to/recordings
export CONKER_GATE_JOBS=/path/to/jobs.txt
python3 -B port/tools/rt64gate.py short --out port/build/gate-short

python3 -B port/tools/rt64gate.py short --pipe --out port/build/gate-short-pipe
python3 -B port/tools/rt64gate.py all -j 2 --out port/build/gate-all
```

- The jobs file has a line for each segment: its name, the folder of its recording and the number of STATE records. You
  can give names such as `w3 b1` in place of `short`. `--jobs FILE` and `--refs-root DIR` replace the two variables.
- `--inproc`, the default, runs RT64 inside `conker-play`. `--pipe` uses the 32-bit Clang Release `conker-rt64` and the
  separate `conker-live`, and compares no pictures. [Frame comparison](../rt64/README.md#frame-comparison) compares both
  paths.
- `-j` is the number of segments at a time (default 1). The tool starts a game only if fewer than `PORT_GAME_CAP` games
  run (1 to 16, default 4). It counts processes with names that start with `conker`, `c32` or `c64`, except
  `conker-live` and `conker-gbi-probe`. It waits for up to two hours for each segment, or `--wait-timeout SECONDS`. With
  0 it fails at once.
- The output folder must be new or empty. `summary` has the result, and each segment has its logs.

A run passes only if all of this is true. The last three rules are for `--inproc` only:

- The cases of `conker-gbi-probe` pass, with none skipped (`probe.log`).
- The game ends with status 0, and every STATE is exact. Only w3, b1 and brt can have exactly 200 more records in the
  recording.
- RT64 reports at least one task and one picture, and no error. A stop of the software renderer counts, but does not
  fail the run.
- With `--pipe`, the separate presenter also ends with status 0. It writes `rt64.log` and shows every video field, so
  its number of pictures can differ from the number of tasks.
- The number of tasks, shown pictures and compared pictures is equal. `frames.tsv` has a whole row for each, with the
  frame and task numbers from 0 in order. Row 0 is the boot picture, before task 1. A picture that the video interface
  blanks has no comparison and fails.
- `grids.bin` has a whole record of the tiles for each picture whose highest score is 12 or more. The highest score in
  the record is the one in `frames.tsv`.
- No picture is over the limit, except those in [the known list](../tools/rt64gate-known.tsv). The score of a tile (8 ×
  8 pixels) is the largest difference of its mean red, green or blue. A picture is over if three or more tiles with 32
  or more touch at their edges, or if one tile has 64 or more. It is also over if RT64 drew black where the score is 32
  or more, or if the picture is missing after the first task. A known picture that is no longer over is only reported.

`python3 -B port/tests/test_rt64gate.py` tests the tool without a graphics card, also in `port/ci.sh`.

### Picture check, 32 against 64 bits

The STATE records do not compare pictures. So this check plays the same recording with the 32-bit and the 64-bit program
and compares every picture of the software renderer. Run the short form (w3, b1 and brt, 13,786 pictures) for each
change of game code. It takes about 5 to 7 minutes with 2 games at a time. `all` runs all 14 segments.

```sh
export CONKER_GATE_REFS_ROOT=/path/to/recordings
export CONKER_GATE_JOBS=/path/to/jobs.txt
python3 -B port/tools/piccompare.py run short -j 6 --out port/build/pic-short
python3 -B port/tools/piccompare.py compare port/build/pic-short/w3/32 port/build/pic-short/w3/64
```

- The check needs both Clang Release trees of the full tier (`port/build/cmake-clang-release` and
  `port/build/cmake-clang-release-64`), and links `conker` again in both. It stops if a tracked file has changes, if
  `port/` or `conker/` has untracked files, or if a tree belongs to another source folder. The quick tier does not build
  the 64-bit tree.
- `PORT_PICTURE_HASH=FILE` writes a hash of both framebuffers after each graphics task
  (`port/src/replay/picturehash.h`). It needs `PORT_PICTURE=1`. It does not hash the depth buffer, whose edges hold old
  bytes of the heap.
- While `PORT_PICTURE_HASH` is on, the port sets one byte to 0 at both widths (`src/replay/picturefixed.c`). The
  original reads this byte, `bobPhase` of the player marker, from memory that nobody wrote. So the picture can differ
  from the N64 where this light bulb shows. The option is a test tool, and play never sets it. A new byte needs a proof
  and a review by a maintainer.
- `-j` (default 2) and `PORT_GAME_CAP` work as above, with 20 seconds between two starts. `--wait-file FILE` names a
  file that holds back new games while it exists, and `--no-wait-file` turns it off. If one replay fails, no other one
  starts.
- The output folder must be new. Each segment has `SEG/32` and `SEG/64` with `hash.bin`, `game.log.gz` and `run.json`.
  `summary` has the result.

A picture differs at a task if a framebuffer has another hash at the two widths and changed in this task in at least one
run. PASS needs all of this:

- Both games ended with status 0 and match their recording. The logs and the hash files are whole.
- Every record has a screen size and both framebuffers, and a run has at least one different hash for each 4 tasks.
- Both runs have the same commit, build commit, recording and tasks.
- No task stops at one width with another reason than at the other.
- Every picture that differs is in [the known list](../tools/piccompare-known.tsv). A row reaches at most 2 tasks past
  the pictures that differ in it, and those have no gap over 3 tasks.

The known list holds the pictures that differ because the original reads memory past a block or memory that it never
wrote. A row names the segment, the recording (the start of its SHA-256), the tasks and the group of the cause. A new
recording starts with no rows.

This check does not prove that a picture is right: a fault at both widths stays hidden. It does not see RT64.
`python3 -B -m unittest discover -s port/tests -p test_piccompare.py` tests the tool, and the CTests `picturehash`,
`picturefixed` and `picturefixed_on` test the option.

## Variables of the launcher and for debugging

These variables name other programs or folders for the launchers:

| Variable | Meaning |
|---|---|
| `CONKER_NATIVE`, `CONKER_PLAY` | The game program of N64 mode, and of RT64 play |
| `CONKER_NATIVE_RT64`, `CONKER_RT64` | With `--pipe`: the game program, and the program `conker-live` |
| `CONKER_SESSIONS`, `CONKER_TEXTURE_PACKS` | The folder of the recordings, and of the texture packs |

The game program reads the variables below. `port/tools/play` removes each inherited variable that starts with `PORT_`,
so give them to the game program itself. In a replay (`PORT_ORACLE_REPLAY`), the game ignores `PORT_REALTIME` and every
variable that starts with `PORT_LIVE_`.

Variables for a person:

| Variable | Meaning |
|---|---|
| `CONKER_ROM` | The ROM, in place of the first argument |
| `CONKER_LATE_PAD=0` | Turns the [later read of the controllers](controls.md#controller-timing) off |
| `CONKER_FULL_PICTURE` | `1`: the software renderer also draws the color where only the depth counts. `0` is for a test (`src/picture/need_only.h`) |
| `PORT_PICTURE=1`, `PORT_AUDIO_MIXER=1` | Turns the software renderer, and the sound mixer, on |
| `PORT_RASTER_THREADS` | The number of threads of the software renderer. The pictures are the same for every number |
| `PORT_REALTIME=1` | The game runs at the speed of a clock. Without it, it runs as fast as it can |
| `PORT_HEAPCHECK=1` | Walks the heap of the game at each call of the system library, and stops at the first broken link |
| `PORT_DUMP=FILE` | Writes the memory at the stop, for [the value check](#the-value-check). Not on Windows |
| `PORT_TRACE_FILES`, `PORT_STRICT_FILES`, `PORT_CHECK_RULES` | See [The game program](building.md#the-game-program) |
| `PORT_PICTURE_HASH=FILE` | See [the picture check](#picture-check-32-against-64-bits) |

Variables of a replay ([the oracle page](../oracle/README.md) has the formats):

| Variable | Meaning |
|---|---|
| `PORT_ORACLE_REPLAY`, `PORT_ORACLE_OUT` | The recording to replay, and the file for the output |
| `PORT_ORACLE_FRAMES` | The number of STATE records to replay |
| `PORT_ORACLE_FINAL_VI`, `PORT_ORACLE_FINAL_GFX` | With `PORT_ORACLE_AV_OUT`: how many video fields to replay after the last record, and how many graphics tasks in all must be complete at the end |
| `PORT_ORACLE_EEPROM`, `PORT_ORACLE_EEPROM_OUT` | The starting save, and a new file for the final save |
| `PORT_ORACLE_AUDIO_TIMING`, `PORT_ORACLE_AUDIO_CALLS`, `PORT_ORACLE_HEAP_REFUSALS` | The measured timing of the sound, its calls, and the requests that the heap of the original refused |
| `PORT_ORACLE_AV_OUT`, `PORT_ORACLE_AV_PLAYED` | The folder for the pictures and the sound of a replay. With the second one, also the memory of each sound buffer when it plays |
| `PORT_ORACLE_MIX`, `PORT_ORACLE_MIX_OUT`, `PORT_ORACLE_MIX_REAL` | A check of the second mixer (`src/audio/mixshadow.c`) |
| `PORT_ORACLE_DEVELOPMENT` | See [Development replay](replay.md#development-replay) |

Variables that the launcher sets. A name that ends in `_FD` holds the number of a channel:

| Variable | Meaning |
|---|---|
| `PORT_LIVE_PAD_FD`, `PORT_LIVE_PADS`, `PORT_LIVE_PAKS` | The channel of the controllers, and the ports with a controller and with a Rumble Pak ([controls](controls.md#rules-for-a-change-of-the-code)) |
| `PORT_LIVE_LOOK`, `PORT_LIVE_DOT` | The modern controls that are on, and the aiming dot |
| `PORT_LIVE_CAMERA_TURNS` | With it, the game sends one byte before each read: the players whose camera C left and C right turn now (`src/platform/cameraturn.h`) |
| `PORT_LIVE_AUDIO_FD`, `PORT_LIVE_VIDEO_FD` | The channels of the sound and of the software picture |
| `PORT_LIVE_MIX_FD` | The volumes of Music, Effects and Speech |
| `PORT_LIVE_EEPROM`, `PORT_LIVE_SAVE_FD` | The starting save (2,048 bytes), and the channel on which the game sends each block of 8 bytes that it saves. Only the launcher writes the save file |
| `PORT_LIVE_MOVIE`, `PORT_LIVE_MOVIE_VERSION` | The game sends its state at each read, and behaves as [this version](replay.md#movie-versions) |
| `PORT_LIVE_STATE` | Prints the controller, the level and the place of player 1. `--trace` sets it |
| `PORT_LIVE_QUIT_FD` | Windows: the launcher sends `quit` to end play |
| `CONKER_MONITOR_FILE` | The file with [the last monitor](playing.md#the-monitor), only in ordinary play with the native launcher |
| `CONKER_SHARP_TEXT`, `CONKER_SHARP_TEXT_ROM` | The row [Sharper text](playing.md#sharper-text), and the ROM that RT64 reads the font from |
| `PORT_STALL_FD` | Linux: the file `stalls.log` of a recorded session. The launcher, the game and the renderer write a line for each wait of 50 ms or more (100 ms for the state, 150 ms for the renderer), and for each field with major page faults. The file stops at about 1 MB |
| `PORT_LIVE_RDP_FD`, `PORT_RT64_REPLAY_FD`, `PORT_RT64_COMPARE_FD`, `PORT_RT64_COMPARE_PLAY`, `CONKER_LIVE_COMPARE` | The separate RT64 presenter and the comparisons ([the RT64 page](../rt64/README.md#frame-comparison)). `tools/rt64compare.py run --play` sets `PORT_RT64_COMPARE_PLAY` |

## The uninitialized-read scan

`port/tools/uninitscan.py` finds reads of memory that the game did not write in the same call. Run it on the host after
you change the C version of a routine or a port edit, and report new sites. `port/ci.sh` does not run it. It needs the
ROM at `baserom.us.z64` and an attract recording at `build/oracle/attract.orc`
(`port/oracle/record.sh attract --frames 2400`). The first run builds an image with Valgrind and needs the network.

```sh
python3 port/tools/uninitscan.py --frames --static
```

- It builds the game in `port/build/uninit-gcc` (`--cc clang` for Clang) and replays the recording under Valgrind. For
  each site, it gives the function, the line, the call stacks and the variable that made the value.
- `--frames` adds the first logic frame of each site. `--static` adds the warnings of GCC and Clang on the lines that
  the replay runs.
- `--opt O2` builds with optimization. The bytes that nobody wrote choose the path, and each build has other bytes. So
  run all four: GCC and Clang, each with `O0` and `O2`.
- The report is `port/build/uninitscan/CC-OPT/report.txt`, for example `gcc-O0`. A run takes about one to two minutes on
  a fast computer.

Valgrind reports a value that nobody wrote only where it chooses a branch, forms an address or goes to the system. The
scan also writes a dump of the memory at the end (`PORT_DUMP`). There, Valgrind reports only the first such byte of each
block. The scan does not find old bytes in the game's RAM, because Valgrind takes all RAM as written. For a read past an
object, use the address sanitizer of the Debug builds. For a read of an old stack frame of the N64, only a probe in the
reference emulator helps (`tools/hasmtrace`, [question 50](questions.md#question-50)).

## The value check

`port/tools/valuecheck.py` shows that a converter rule ([The game program](building.md#the-game-program)) gives the
values of the N64. It compares named objects in the memory of the port with a dump of the RAM of the original, field by
field. Both dumps hold data of the game: keep them under `build/` and never commit them.

```sh
ORARUN_ARGS="--dump 240:/out/r240.bin" port/oracle/record.sh attract --frames 260    # the original's RAM at frame 240
PORT_DUMP=build/port.pdmp port/toolchain/run.sh port/build/dev/conker baserom.us.z64  # the port's memory at its stop
python3 port/tools/valuecheck.py --types port/build/dev/types/dwarf.txt \
    --ref-ram build/oracle/runs/attract/r240.bin --ref-elf build/oracle/build/tree/conker/build/conker.us.elf \
    --port-dump build/port.pdmp --port-elf port/build/dev/conker port/tools/valuecheck_pilot.tsv
```

At both points, the listed objects must be loaded and not changed since. The list has a line for each object with its
type (`types/dwarf.txt` of the build) or a layout. A line `events:LAYOUT` walks the event lists of an animation table as
the game does, so it covers only the events that the game can read. A line `heap` compares the bounds and block headers
of the heap. The heap of the reference build starts 0x470 bytes later, so the tool compares a heap address by its place
in its own heap ([ADR 0012](adr/0012-game-ram-at-its-n64-address.md)). `tests/test_valuecheck.py` tests the tool.

## A strict software replay

A strict software replay runs a recording of the original in the game program and compares every value:

```sh
env PORT_PICTURE=1 PORT_ORACLE_REPLAY=REFERENCE.orc PORT_ORACLE_AUDIO_TIMING=TIMING.bin PORT_ORACLE_FRAMES=N \
    PORT_ORACLE_EEPROM=START.eep PORT_ORACLE_OUT=build/replay.orc port/build/cmake-clang-release/conker baserom.us.z64
python3 port/tools/orccompare.py REFERENCE.orc build/replay.orc
```

`orccompare.py` reports the first difference. These rules apply:

- `PORT_PICTURE=1` is necessary, because the state of the game can depend on the picture: the camera reads a row of the
  depth buffer.
- For a recording that starts from a save, `PORT_ORACLE_EEPROM` names the final save (2,048 bytes) of the recording
  before it. The replay does not change this file. If a block that the game reads differs from the recording, the replay
  stops by name at that read.
- Where the game reads a local variable that it never writes, a port edit takes the old bytes from the recording ([Stale
  stack values](../oracle/README.md#stale-stack-values)). A recording without them stops by name.
