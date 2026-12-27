# Conker native port

This folder holds a native port of the US version of *Conker's Bad Fur Day*. "Native" means that the decompiled C code
of the game is compiled for a computer. Host code takes the place of the N64 hardware and of the N64's system library
(libultra). The port is not an emulator, and it is not a translation of the machine code.

You need your own ROM of the US version. The repository holds no ROM, no assets and no text of the game. The program
reads them from your ROM.

The port has two ways to draw:

- RT64 play is the default. [RT64](https://github.com/rt64/rt64) draws the game on the graphics card with Vulkan, in the
  resolution of your window. It can draw extra pictures between those of the game (frame interpolation, on by default)
  and a wider view (off by default).
- N64 mode draws the original picture (292 × 216) on the CPU, at the speed of the original game. The checks of the port
  use this renderer.

[Glossary](GLOSSARY.md) · [Design decisions](docs/adr/) · [Contributing](CONTRIBUTING.md)

## State of the port

| System | State |
|---|---|
| Linux, x86-64 | You can build and play it from source. The package is an AppImage |
| Windows, x86-64 | The programs are built on Linux. You cannot build them on Windows. The package is one .exe |
| macOS | There is no build. [ADR 0021](docs/adr/0021-phase6-64bit-plan.md) has the notes about it |
| The EU version of the game | Not supported |

The original game running on a reference emulator is the measure for the port. Recordings of it are replayed on the
port, and the game's values must be equal in every logic frame (one step of the game). For version 1.1.3, these
recordings were equal from the first to the last logic frame:

- One playthrough of the story, from an empty save to the end credits, in 14 parts
- 61 of the 62 entries of the game's chapter list
- Two multiplayer sessions, with all seven groups of multiplayer games

The Linux programs passed at 32 and 64 bits. The Windows program passed the playthrough and the multiplayer sessions
under Wine. The replay of the missing chapter entry stops before its end. The recording format does not hold the exact
order of two sound events there. [The test page](docs/testing.md) explains this case, the method and its limits.

## What you need

- A 64-bit x86 Linux with [podman](https://podman.io/), Git, Python 3.11 or later, curl, tar and `flock`. The compilers
  are in container images that the scripts make. You do not install them.
- SDL 2 (`libSDL2-2.0.so.0`) for `port/tools/play`.
- For RT64 play, a graphics card with a Vulkan driver.
- For N64 mode, the 32-bit glibc, because `port/build/dev/conker` is a 32-bit program. On Ubuntu 24.04, the packages
  `libsdl2-2.0-0` and `libc6:i386` are enough for N64 mode.
- A controller that works as an Xbox controller. `port/tools/play` does not read the keyboard for the game. Only the
  launcher of the packages does.
- Your US ROM in the big-endian format (`.z64`): 67,108,864 bytes, with the SHA-1
  `4cbadd3c4e0729dec46af64ad018050eada4f47a`.

## Build and play on Linux

1. Clone the repository. The port does not need the submodules.

   ```sh
   git clone https://github.com/sholdee/conker-decomp.git
   cd conker-decomp
   ```

2. Make sure that your ROM is the right one:

   ```sh
   sha1sum /path/to/conker.us.z64
   ```

3. Build the game for N64 mode:

   ```sh
   port/toolchain/run.sh cmake -S port -B port/build/dev -G Ninja -DCMAKE_C_COMPILER=clang -DCMAKE_BUILD_TYPE=Release
   port/toolchain/run.sh cmake --build port/build/dev --target conker
   ```

4. Build the presenter. This program shows the window of N64 mode, and it reads and writes the settings for both modes:

   ```sh
   port/front/build.sh
   ```

5. Build RT64 and the game for RT64 play. If you only want N64 mode, leave this step out:

   ```sh
   port/rt64/build.sh
   ```

6. Play:

   ```sh
   port/tools/play --rom /path/to/conker.us.z64
   ```

The first run of a build script makes its container image, so it needs the network and takes much longer than later
runs. The steps 4 and 5 also download pinned sources (Dear ImGui, RT64 and the shader compiler DXC). On a computer with
32 CPU threads, and with the images already there, step 3 took 14 seconds, step 4 took 21 seconds and step 5 took 162
seconds with its 4 build jobs (`RT64_JOBS=N` sets another number). The build folders take about 460 MB.

The port does not need the extracted files of the decompilation. Only the packages and some checks read them. If you
want them, follow [Building](../README.md#building) in the README of the repository up to `make extract`.

### Play

- `port/tools/play --renderer software` starts N64 mode. RT64 play also changes to N64 mode, with a message, if it
  cannot start.
- The game starts in full screen. Add `--window` for a window.
- In RT64 play, Escape opens the menu with the settings. In N64 mode, Escape ends the game while it records. Add
  `--no-record` to get the menu there.
- F11 or Alt+Enter changes between full screen and a window.
- Your save is `~/.local/share/sloprano64/sloprano64-us.eep`. Add `--no-save` to start with an empty save and leave
  yours as it is.
- If a controller is connected at the start, `port/tools/play` records your input in `port/build/play-sessions`. Add
  `--no-record` to play without a recording.
- `port/tools/play --help` lists all options.

`port/tools/play` is the simple launcher for work on the port. The packages have a launcher of their own (`launcher/`).
Only that one has the keyboard, up to four controllers, rumble, changed buttons, the modern controls and texture packs.
[The package page](docs/packaging.md) tells how to build the packages.

These pages have the details:

- [Play](docs/playing.md): the options, the menu, the save and the texture packs
- [Controllers, keyboard and modern controls](docs/controls.md)
- [Record and replay](docs/replay.md)

## Build the Windows programs on Linux

The Windows programs are built with llvm-mingw in a container. Their tests run under Wine in the same container. This
builds the game for N64 mode and runs its tests:

```sh
port/toolchain/windows/run.sh cmake -S port -B port/build/win-clang-release-64 -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=$PWD/port/toolchain/windows/x86_64-w64-mingw32.cmake -DCMAKE_BUILD_TYPE=Release -DPORT_64BIT=ON
port/toolchain/windows/run.sh cmake --build port/build/win-clang-release-64
port/toolchain/windows/wine-tests.sh port/build/win-clang-release-64
```

[The build page](docs/building.md#the-windows-build) explains this build, and [the package page](docs/packaging.md)
tells how to make the .exe for players. The package scripts need your ROM and the extracted files.

## Test the port

This command builds the port with GCC and Clang and runs all checks that need no ROM. It needs about 12 GB of memory:

```sh
port/ci.sh
```

| Check | Needs a ROM | Needs recordings |
|---|---|---|
| `port/ci.sh`: builds, unit tests, source checks | No | No |
| `port/ci.sh` with `CONKER_PORT_ROM=FILE`: also a replay, and a search for bytes of the ROM in the source | Yes | Only for the settings replay: the attract mode |
| The attract check: the demo that plays when nobody touches the controls | Yes | The attract mode |
| The replays of the whole game | Yes | The whole game |

You can record the attract mode from your own ROM ([the oracle page](oracle/README.md)). The recordings of the whole
game hold data of the game, so the repository does not have them. [The test page](docs/testing.md) explains each check.

## Report a fault

Open an issue in this repository. Give these facts:

- The version of the package, or the commit that you built (`git rev-parse HEAD`)
- Your system, graphics card and driver
- RT64 play or N64 mode, and the options and menu rows that you changed
- The place in the game, what you did, and what you saw
- Whether the fault also comes in the other mode
- The text of the terminal. A package also writes `sloprano64-crash.txt` after a crash. Read it first: it holds folder
  paths, which can show your account name

Never attach a ROM, extracted files or a picture or sound that you took out of the ROM.

## Layout

| Path | What it holds |
|---|---|
| `CMakeLists.txt` | The build of the port's own code and tests: C11, `-Wall -Wextra -Wpedantic -Werror`, `-m32`, and the maths switches of ADR 0010. Debug adds the address and undefined-behavior sanitizers. `port_game_abi` adds `-malign-double` for code that sees game structs |
| `src/platform/` | The N64 SDK's calls and the host computer: start-up, threads, video, audio out, ROM reads, controllers and files, and the C forms of small SDK and maths routines |
| `src/data/` | The game's data: the ROM, byte order, start-up fills, and the linker scripts that place data at N64 addresses. `romtables*.c` is only in release programs (ADR 0025) |
| `src/audio/` | The software sound mixer, MP3, the volume mix and the sound bank stop |
| `src/picture/` | The software picture. `live_rdp.c` hands the display lists to RT64 and is in the programs of the strict replays too |
| `src/replay/` | The strict replay and its checks: the oracle, recorded values, stale memory, heap refusals, picture hashes and the output journal |
| `src/play/` | Code of the RT64 play programs and their tests only. A program of the strict replays compiles no file of this folder |
| `src/asm/` | The C versions of hand-written routines, one file for each `.s` file ([CONTRIBUTING.md](CONTRIBUTING.md)) |
| `include/` | The header overlay for the game source ([building.md](docs/building.md#the-header-overlay)), and the port's own headers in `include/port/` |
| `tests/` | The C tests of the toolchain and the overlay, and the unit tests of the check scripts (`test_*.py`) |
| `tools/` | The census (a compile of every game file with the warnings counted), the checks and `play` |
| `docs/` | The pages for play, build, tests and packages, the design decisions (`adr/`), [the questions](docs/questions.md) that the code cites, and measurements (`research/`) |
| `front/` | The presenter: the window of N64 mode, the menu and the settings file |
| `launcher/` | The native launcher of the packages |
| `oracle/` | The tools that record the original game on the reference emulator, and the comparison |
| `package/` | The packages for players |
| `rt64/` | The renderer of RT64 play: patches for RT64, and the code between the game and RT64 |
| `textures/names.txt` | The names that texture packs use for the textures of the US game. `tools/texnames/texnames.py` makes it and explains its columns. It holds only checksums and names |
| `toolchain/` | The container: `Containerfile` and `run.sh` |
| `warnings_max.txt`, `portedits_max.txt`, `gamedata_allow.tsv` | The limits and the allow-list of the checks |
| `overlay.tsv` | The manifest of the header overlay: each file under `include/`, what it replaces or adds, and why |
| `nobuiltin.txt` | The C library functions that the game defines itself, which the compiler must not fold |
| `build/` | All outputs. Git ignores it |

A new file of `src/` goes into the folder of its job. If only the RT64 play programs and their tests compile it, it goes
into `src/play/`. If `conker` compiles it too, it goes elsewhere. The test `strict_graphics` fails if the program
`conker` compiles a file of `src/play/`. Each file name is there once in all of `src/`, and no file is outside a folder
(`tests/test_src_folders.py`). A file includes a header of another folder of `src/` by its name alone, for example
`#include "stale.h"`.

## Licence

The port's own code has the [MIT licence](../LICENSE). This licence does not cover the game. *Conker's Bad Fur Day* is
the property of its owners, and this project is not affiliated with them.

The port uses these projects. Each keeps its own licence:

| Project | Use | Licence |
|---|---|---|
| [RT64](https://github.com/rt64/rt64) and its libraries | The renderer of RT64 play, with the changes in `rt64/patches` | MIT, and those of the libraries |
| [SDL 2](https://github.com/libsdl-org/SDL) | Windows, controllers and sound | zlib |
| [Dear ImGui](https://github.com/ocornut/imgui) | The menu | MIT |

[THIRD_PARTY.md](../THIRD_PARTY.md) has the full list, and `package/licenses` the texts that ship with the packages. The
changes of RT64 are local to this port. They are not proposed to the RT64 project.
