# How the build works

This page is for a person who changes the code. It explains the toolchain, the headers, how the game source compiles for
a computer, the 64-bit program and the Windows programs. [The README](../README.md#build-and-play-on-linux) has the
commands to build and play. [The package page](packaging.md) explains the files for players.

Run each command from the repository root. The builds write into `port/build/`, which Git ignores.

## The toolchain

`port/toolchain/run.sh COMMAND` runs a command in the container image `conker-port-tc`. `toolchain/Containerfile` makes
the image: Ubuntu 24.04 with GCC 13.3, Clang 18.1.3, CMake 3.28, Ninja 1.11 and git 2.43, and the 32-bit libraries. The
base image and the packages are pinned (a digest and one dated snapshot). `run.sh` builds the image once for each
version of the file. This first run needs the network, and later runs have none.

## The header overlay

The headers of the N64's SDK in `conker/include/2.0L` make `s32` and `u32` a `long`, which has 64 bits on a 64-bit
computer. The overlay gives the right types without a change of the SDK or the game source. `port/include` comes first
on the include path of the game, so a file there can replace any header of the game or the SDK.

`overlay.tsv` names each file under `include/`, what it replaces or adds, and the reason. `tools/porteditcheck.py` fails
if a file has no row, if a row has no file, or if the kind is wrong. The number of files that replace a header has the
limit `overlay_replaces` ([Checks](testing.md#checks)). Today there are two. (`include/port/` holds the port's own
headers, which no game file includes, and [layout headers](testing.md#layout-headers).)

- `include/PR/ultratypes.h` defines each type with its own width. The game builds with `-nostdinc`, so the file uses the
  types of the compiler, such as `__INT32_TYPE__`, in place of `<stdint.h>`. Compile-time asserts check the sizes and
  the size of a pointer: 4 bytes, or 8 with `PORT_64BIT`. The build also passes the file with `-include`, and it has the
  include guard of the SDK's file, so the SDK's copy is always skipped. `tests/test_overlay.c` tests it.
- `include/xstdio.h` replaces the private printf header of libultra, `conker/lib/ultralib/src/libc/xstdio.h`. It keeps
  the field `nchar` at 4 bytes, as the formatter of the game expects. With 8 bytes, `%02d` loses its zero at 64 bits.
  `tests/test_printf_zero.c` tests it with the real formatter.

## The census

```sh
port/toolchain/run.sh python3 port/tools/census.py
```

The census compiles every C file of the US game with GCC and Clang at 32 bits and with GCC at 64 bits (`--cc gcc64` runs
only this one). It links nothing. The files and flags come from `conker/Makefile` and `conker/ultralib.mk`. The language
is gnu89, and [ADR 0010](adr/0010-host-c-dialect.md) gives the reason for each switch. It writes
`build/census/<cc>/census.tsv`, with a row for each file, and `summary.json`, with the totals. A file with an error
still gives most of its warnings. `-O0` leaves out the warnings that need flow analysis.

[The warning limit](testing.md#warning-limit) compares the counts with `warnings_max.txt`, which holds the current
numbers. Four files do not compile, for two reasons:

- `levelsprites.c` and `tune.c` define an array of a type that is not complete at that point. IDO, the compiler of the
  original, accepts this, and C does not. The game program forces a header into these two files ([Options of a game
  file](testing.md#options-of-a-game-file)).
- `codeflags.c` and `n_resample.c` (libultra) hold a `GLOBAL_ASM` block of MIPS padding.

`nobuiltin.txt` lists the C library functions that the game defines itself. The compiler must not use its own form of
them (`-fno-builtin-NAME`). If the list does not match `conker/src`, the census fails. `sqrtf` stays a builtin.

## The game program

```sh
port/toolchain/run.sh cmake -S port -B port/build/dev -G Ninja -DCMAKE_C_COMPILER=clang -DCMAKE_BUILD_TYPE=Release
port/toolchain/run.sh cmake --build port/build/dev --target conker
port/toolchain/run.sh port/build/dev/conker /path/to/conker.us.z64
```

This builds and starts `conker`, a 32-bit program of the whole US game. `CONKER_ROM` can name the ROM too. At its start,
the program does these steps:

1. It maps the RAM of the N64 at its N64 address ([ADR 0012](adr/0012-game-ram-at-its-n64-address.md)).
2. It loads the ROM and converts its tables to the byte order of the computer. It converts each file of the game when
   the game unpacks it ([ADR 0013](adr/0013-converters-from-the-game-types.md)).
3. `port_fillStatics` (`src/data/fillstatics.c`) writes the addresses of some static variables. In 26 game files, a
   static variable holds an address in a 32-bit word, which a 64-bit build cannot link. So a port edit in each file
   writes 0 there, and both builds fill the words before any game code runs ([question 6](questions.md#question-6)).
4. It starts the game at `boot_entry`. Each game thread is a thread of the computer, and only one runs at a time.

These parts make the program:

- `tools/gamebuild.py` gives the files and the flags of the game to CMake, with the rules of the census. `replaced.tsv`
  lists the SDK files that the port replaces, and `gamebuild.tsv` the extra flags of a file, each with its reason.
- `src/` holds the platform layer, the C versions of assembly routines and the converters. `tools/equiv` compares each C
  version with the original routine, bit for bit (tests `equiv` and `equiv_replay`,
  [hasm-equiv.md](research/hasm-equiv.md)). In the Release builds of `port/ci.sh`, the test `equiv_deep` runs each
  changed spec with 20 times the cases. A change of the tool outside its folder `specs`, of `tests/equiv_runner.c`, of
  `CMakeLists.txt` or of a header outside `front/` and `launcher/` runs every spec.
- `tools/romdata.py` writes the table of the data that the program loads from the ROM. It needs no ROM.
  `stubs/romdata.txt` in the build folder lists each object with the source of its size. If the extracted files exist,
  the test `romdata_table_extract` compares the table with them.
- `tools/genstubs.py` writes a stub for each symbol that nothing defines. A function stub prints its name and stops. A
  data stub is an address without access. `stubs/stubs.txt` in the build folder lists them.
- `tools/gentypes.py` writes the layouts of the game's structs from the debug data of the compiler, and
  `src/data/typeconv.c` uses them to convert the bytes of a file.

A file without a converter rule gives wrong values later, with no error. Three variables help to find one:

- `PORT_TRACE_FILES=1` logs each unpacked file that no rule converted.
- `PORT_STRICT_FILES=1` stops there with a stack trace.
- `PORT_CHECK_RULES=1` unpacks every packed file at the start and applies its rule to a copy. A file that a rule refuses
  stops the program. It also prints how many of the packed files have a rule. On the US ROM, that is 2,182 of 2,240.

While a rule runs, a map marks each converted byte with the width of its value. A second conversion of the same value is
skipped, and one with another width stops the program.

In the Clang builds, each game file goes through `tools/idorewrite.py`. It changes the code between the front end and
the optimizer (the LLVM IR), and it stops the build at any form that it does not know. The GCC builds do not have it.
They are for warnings and unit tests only.

- *Float to unsigned.* IDO gives all ones for a value of -1 or less, and x86 keeps the low bits. So each such conversion
  becomes a call of `port_idoF2U` or `port_idoD2U` (`src/platform/idoconv.c`, [question 78](questions.md#question-78)).
  The count goes to `OBJECT.o.ido`.
- *Integer to pointer, 64-bit builds.* The game keeps addresses in 32-bit integers. The rewrite extends each one with
  zeros, so an address such as 0x80012345 stays below 4 GB. It accepts add, sub, mul, and, or, xor and shl by a constant
  over 32-bit values. The count goes to `OBJECT.o.zext`.
- *Arguments, 64-bit builds.* At a direct call, if the definition takes a pointer or if it is the size of `memcpy`, a
  32-bit argument goes with its top half 0. This is rule R2 below with H = 0. `tools/gamedefs.py` writes the table of
  the definitions. The count goes to `OBJECT.o.argzext`.

`PORT_WINDOW_H` is a CMake variable for a memory layout of macOS, which has no build yet ([ADR
0021](adr/0021-phase6-64bit-plan.md)). H is the address where the game's 4 GB of addresses start. With it, the tool runs
with `--high-pointers=H --defs=FILE` in place of `--zext-pointers`, and applies these rules. NULL and 0 stay as they are
in R1, R2 and R8. The counts go to `OBJECT.o.high`.

| Rule | What it does |
|---|---|
| R1 | Each integer-to-pointer conversion gives H plus the low 32 bits |
| R2 | At each indirect call, and at each direct call where the definition takes a pointer, a 32-bit argument goes as 64 bits with H on top |
| R3 | A pointer result of an indirect call keeps its 64 bits inside the image of the program (`port_imageStart` to `port_imageEnd`). Any other gets H plus its low 32 bits |
| R4 | An argument on the stack is widened only where the called function is known to take a pointer, so never at an indirect call. The number of arguments in registers is 6 on x86-64 and 8 on Apple arm64 |
| R5 | Calls with a prototype that disagrees with the definition are widened by R2 and counted apart |
| R8 | Each 32-bit argument in the variable part of a call goes as 64 bits with H on top, because the formatter reads `%s` as a pointer |

Except for R8, calls of the port's own functions do not change. If an object defines a function that the table does not
hold, the build stops.

## The 64-bit build

`PORT_64BIT` builds the 64-bit program for x86-64 ([ADR 0021](adr/0021-phase6-64bit-plan.md)). Give it a build folder of
its own. To include the tests with a ROM, set `CONKER_PORT_ROM` before you run CTest.

```sh
port/toolchain/run.sh cmake -S port -B port/build/cmake-clang-release64 -G Ninja -DCMAKE_C_COMPILER=clang \
  -DCMAKE_BUILD_TYPE=Release -DPORT_64BIT=ON
port/toolchain/run.sh cmake --build port/build/cmake-clang-release64
port/toolchain/run.sh ctest --test-dir port/build/cmake-clang-release64 --output-on-failure
```

The memory of the game stays at its N64 address in the low 4 GB. So a 32-bit word still holds each address that the game
stores. The code is linked at 0x60000000, within 2 GB of the data at 0x80800000. The Debug build has only the
undefined-behavior sanitizer, because the address sanitizer needs the low 4 GB for itself. The trap of stale picture
memory (`src/replay/stale.c`) decodes x86-64 instructions, also those of AVX-512.

Some unit tests can fail only at 64 bits, so the full tier of `port/ci.sh` also builds and tests this program, in
`port/build/cmake-clang-release-64`.

## The Windows build

You build the Windows programs on Linux, not on Windows. Their tests run under Wine. A pass under Wine is an early
warning and no proof that Windows works.

```sh
port/toolchain/windows/run.sh cmake -S port -B port/build/win-clang-release-64 -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=$PWD/port/toolchain/windows/x86_64-w64-mingw32.cmake -DCMAKE_BUILD_TYPE=Release -DPORT_64BIT=ON
port/toolchain/windows/run.sh cmake --build port/build/win-clang-release-64
port/toolchain/windows/wine-tests.sh port/build/win-clang-release-64 [REF_DIR FRAMES]
```

This builds the 64-bit `conker.exe` and runs its tests. With `REF_DIR` and `FRAMES`, the last command also replays a
recording under Wine. It waits until fewer than `PORT_GAME_CAP` games run ([RT64 play
replay](testing.md#rt64-play-replay)). `toolchain/windows/Containerfile` makes the image: llvm-mingw 20240619 (Clang
18.1.8) and Wine 9.0. To use another image, set `CONKER_PORT_WIN_IMAGE`.

The other Windows programs have scripts of their own:

- `port/front/build.sh --windows` builds the presenter, `port/build/front/windows/presenter.exe`, and `SDL2.dll` beside
  it, and runs the tests of `front/` under Wine. It checks the SHA-256 of the sources. If a file holds the path of your
  `port` folder or your home folder, the script deletes both files and fails. The presenter also works without a window:
  `--settings` prints the values that the launcher reads, `--set SECTION.KEY=VALUE` changes one, for example `rom.path`,
  and `--choose-rom` opens the file dialog.
- [The RT64 page](../rt64/README.md#windows-build) has the RT64 program, and [the package page](packaging.md) has the
  launcher and the .exe for players.

The Wine tests `liveaudio_helper` and `oschannel_pipes` test the Python launcher's helpers. They need a Windows
`python.exe`: configure with `-DPORT_WIN_PYTHON=PATH`. Without it or without `SDL2.dll`, CTest lists them as not run.

### Differences from Linux

- The launcher passes pipe handles as decimal numbers in the variables of the channels. The game opens each one once
  (`src/platform/host_win32.c`). The launcher keeps the starting save open and lets nobody write it. A message of the
  sound has a rate of four bytes (little-endian) and one buffer of big-endian stereo samples. If the pipe is full, the
  game drops the whole message. The Wine tests `livechannels` and `liveaudio` test this without a ROM.
- Windows has no separate RT64 presenter. If `PORT_LIVE_RDP_FD`, `PORT_RT64_REPLAY_FD` or `PORT_RT64_COMPARE_FD` is set,
  the game stops with a message.
- SDL has HIDAPI off, so the launcher reads controllers through XInput only.
- Windows programs have no linker scripts. `tools/coffsyms.py` turns the assignments of the scripts into symbols for a
  second link, gives the sections of the layout headers their names, and checks the layout. The whole image is linked at
  0x80800000 (`PORT_IMAGE_BASE` in `CMakeLists.txt`), and Windows must not move it.
- The trap of stale picture memory (`src/replay/staletrap_win32.c`) uses VirtualProtect and a vectored exception
  handler. The test `stale` starts itself again, because Windows has no fork.
- The manifest (`src/platform/win32.manifest`) lets the game open files in folders with letters of any language. It
  needs Windows 10 version 1903 or later.

Each game thread runs on a stack in the range at 0x40000000, as on Linux. The reason: the game takes a word below
0x10000000 as the number of an asset, and `flamethrower_drawJet` stores the address of a local variable in such a word.
Windows puts its own stacks below 0x10000000. So these rules hold (`createGameThread` and `threadMain` in
`src/platform/host_win32.c`):

- The thread that creates a game thread takes 8 MB and 260 KB from the range before it calls CreateThread. The new
  thread starts on the stack of Windows, sets the bounds of the new stack in the TEB, and moves onto it. It leaves the
  stack with a `ret`, as the shadow stack of Windows (CET) needs.
- The range has no lock, because only one thread takes memory from it at a time. The main thread does so for thread 0.
  After that, only the game thread that the scheduler lets run does so.
- Each thread makes the guard page of its own stack before it moves onto that stack. All game stacks are in one mapping.
  When a thread that runs in this mapping makes a guard page higher in it, Windows moves the stack limit of that thread
  to this page. Wine does not do this. Run `host_stack` on real Windows after a change of this code.
- The lowest page has no access, and Windows reports an overflow in the 256 KB above it. A frame handler at the base of
  the stack calls the filter for unhandled exceptions, so a fault still stops by name.
- There is no other way to run. If the program cannot map the range at its address, or if the stack of a game thread is
  below 0x10000000 or above 4 GB, it stops by name. The test `host_stack` checks this under Wine.
