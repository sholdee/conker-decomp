# Packages

A package is what a player downloads: one .exe for Windows, one AppImage for Linux. This page is for a person who makes
one. You do not need a package to play from source. [Play](playing.md) explains the options, the settings, the save, the
logs and [how the program finds the ROM](playing.md#how-the-native-launcher-finds-the-rom).

The scripts of `port/package` run on Linux. They need your US ROM and the extracted files (`make extract`, see [the
README of the repository](../../README.md#building)), because they make sure that no package holds data of the game. The
programs hold compiled code of the game, so read the licence notes in [THIRD_PARTY.md](../../THIRD_PARTY.md) before you
give a package to somebody.

## The Windows package

Build the programs, then make the package and test it. Run this on the host, from the repository root:

```sh
port/rt64/build-windows.sh && port/front/build.sh --windows
port/launcher/sdl/build.sh --windows
port/toolchain/windows/run.sh port/package/maps.sh
port/package/windows.py --rom baserom.us.z64 --extracted assets
flock port/build/wine.lock port/toolchain/windows/run.sh port/package/wine_test.py \
  port/build/package/Sloprano64-1.1.5.exe
```

`windows.py` builds the two game programs itself, as [release
programs](#release-programs-without-the-rom-tables-adr-0025), which takes several minutes. It makes and checks the
folder `port/build/package/Sloprano64/`, and then [the single .exe](#the-single-exe) from it. The text at the top of the
script lists each check. The most important ones stop the script if:

- the folder and the list `windows-files.tsv` differ, or a program is older than its sources,
- a file holds a path of the computer that built it, or data of the game,
- a game program is not a release program,
- a program holds the time of its link. Without it, two builds of one commit give the same bytes,
- the package holds a file of Python or `SDL2.dll`.

`windows.py --rom ROM --extracted DIR --check FOLDER_OR_EXE` builds nothing and only checks a package of this commit.
For a release, the checkout must have no changes, and the package must be the last one that this checkout made. A record
has its commit and the SHA-256 of each file: `port/build/cmake-clang-release-64-rt/package-files.txt` for the .exe, and
`port/build/release/package-files.txt` for the AppImage.

`maps.sh` writes the link maps of three programs. A map belongs only to the program with the SHA-256 beside it, so run
it again after each build. The maps also show if a program holds the math functions of SDL. Then the package needs
`licenses/SDL2-libm-Sun.txt`, and otherwise it must not have it.

### Release or test package

`release.ini` holds the version and the copyright holder of the package. `release` is `true` for a release and `false`
for a test package. A release also needs the line `release_version` with the same version. Only a maintainer changes
both.

| | Release | Test package |
|---|---|---|
| Name | `Sloprano64-1.1.5.exe` | `Sloprano64-1.1.5-test.COMMIT.exe` |
| Source of the programs | The public tag `vVERSION` | The commit in `version.txt` |
| Changes in the checkout | Not allowed | Allowed |
| Rows of the [allow-list](#the-allow-list) | Only `owner` | `owner` and `test` |
| Row Record sessions at first | Off | On |
| Line in `NOTICE.txt` that names a test package | No | Yes |

### The Wine test

`wine_test.py EXE [--keep FOLDER]` starts the .exe in two folders with unusual names. It records and replays a session,
tests the save, a damaged save, the row Record sessions, a start without RT64 and a crash of the launcher. A scripted
controller takes the place of the player: `SLOPRANO64_TEST` names the script
(`port/launcher/play/include/launcher/play_script.h`). Players never set this variable.

Wine is not Windows. It opens no window in the container. Test on Windows that the windows open, that RT64 starts, how
antivirus programs and SmartScreen react, and that a runtime folder in use cannot be renamed.

## The Linux package

```sh
port/package/release/build.sh
port/package/linux/launcher.sh
port/package/linux/runtime.sh
port/package/appimage.py --rom baserom.us.z64 --extracted assets
```

The first script builds the game programs, RT64 and the presenter in `port/build/release`. It takes
`--rom ROM --extracted DIR` if the files have other places. The second one builds the native launcher. The third one
builds the AppImage runtime, the part that opens the file. `appimage.py` makes the AppImage in `port/build/package`.
`appimage-files.tsv` names each file in it, and the text at the top of the script lists the checks. `--check APPDIR`
checks a folder without a build, as for Windows.

The script also writes an archive with the source of the runtime, because the runtime contains libfuse (LGPL 2.1). If
you give somebody the AppImage, give them this archive too. `appimage.py --check-source APPIMAGE` makes sure that the
two belong together.

This command starts the AppImage on Ubuntu 22.04, Debian 12 and Fedora 44 in containers:

```sh
port/package/appimage_test.py APPIMAGE --rom baserom.us.z64 --work DIR
```

DIR must be on the same file system as the ROM, because the script makes a hard link to it.

## The texts for the players

`package/README.txt` is the text for the players of the Windows package, and `package/README-linux.txt` the text for
those of the AppImage. Many sections are the same in both. `tests/test_playerdocs.py` compares the options, menu rows,
default controls, folders and the crash report with the code. If it fails after a change of the code, change both texts.
`NOTICE.txt` and `linux/NOTICE.txt` name the license of each part.

## The single .exe

The .exe is the start program `package/starter/starter.c` with all files of the package folder inside it, not
compressed. `single_exe.py` makes it. At each start, it does this:

1. It checks the SHA-256 of the files inside it. If the .exe is damaged, a window says so, and it ends with status 1.
2. It unpacks the files into `%LOCALAPPDATA%\Sloprano64\runtime\VERSION-HASH`, if a complete folder with this name is
   not there. Then it removes older folders of this kind that no start uses.
3. It starts the native launcher `sloprano64.exe` in that folder with the options of the player. `SLOPRANO64_FOLDER`
   holds the folder of the .exe, where the launcher looks for the ROM. The .exe ends with the status of the launcher.

`--console` shows the text of the game in a console. `--licenses` opens the folder of the licenses. The errors of the
start program itself go to a window and to `logs\starter-DATE-TIME-PID.txt`. The comment at the top of `starter.c` has
the format of the files and the locks. The program needs Windows 10 version 1903 or later.

Its tests run under Wine with a program in place of the launcher. They cover damaged files, several starts at once and
the removal of old folders:

```sh
port/toolchain/windows/run.sh cmake -S port/package/starter -B port/build/starter -G Ninja
flock port/build/wine.lock port/toolchain/windows/run.sh ctest --test-dir port/build/starter --output-on-failure
```

## The allow-list

The package check searches each program for runs of 63 bytes or more that equal bytes of the ROM (`romequal.py`).
`known-tables.tsv` lists the runs that it accepts, with the variable and the source file of each. It has no rows today:
the release programs load such data from the ROM, and the builds leave out the parts of their libraries that matched. So
the inspector of RT64, a tool for developers, opens a texture pack only as an unpacked folder.

If the script finds a new run after a change of the code or of a library, find its cause:

```sh
port/toolchain/windows/run.sh port/package/maps.sh
port/package/tables.py --rom baserom.us.z64 --extracted assets
```

`tables.py` writes the new list (`--out FILE` for another place) after it made all of it. Read it before you commit it.
These rules apply:

- A new row has the mark `test`, which only a test package accepts. A maintainer can change it to `owner`, for a
  release.
- An owner row is possible only for a chance match in a file that the build makes without the ROM. It names one file,
  all places of the run in that file (offsets in hexadecimal), and the proof. A release accepts the run only at these
  places. If a library moves the run, a maintainer updates them. Two owner rows for the same run and file stop every
  reader.
- A row names a program without its folder, so two programs with the same name stop the check. A program that newly
  holds the run of an owner row gets a `test` row of its own.
- `tables.py` stops if the old list is missing or empty, or if the new list would lose an owner row.
- Each commit that changes the list needs the line `Allow-List-Approval: REASON` in the last paragraph of its message.
  The reason has three different words or more, each with two letters or more. `package/allowcheck.py`, a step of
  `port/ci.sh`, checks each commit since [the base commit](testing.md#run-the-checks), and it fails in a clone with only
  a part of the history. The older form `Owner-Ruling: N` names a decision in a separate list in place of the reason.

## Before you publish a package

The release programs differ from the programs that the tests of the build use. So test the programs that the packages
hold. Take `strict/conker`, `rt64/game/conker-play` and `rt64/libconker-gpu.so` from `port/build/release`, and
`program/conker.exe` and `program/conker-play.exe` from the Windows package folder. The steps 2 to 4 need [the
recordings of the maintainers](testing.md).

1. Start each game program with your ROM and `PORT_ROM_TABLES_EXIT=1`. It must print "0 runs differ" and end with status
   0.
2. Replay the 14 segments with the Linux `conker` ([a strict software replay](testing.md#a-strict-software-replay)).
   Every STATE must be exact.
3. Replay them with `conker.exe` under Wine, with the trap for stale picture memory on ([question
   70](questions.md#question-70)). Every STATE must be exact, and each output must equal the one of Linux, byte for
   byte.
4. Run `port/tools/rt64gate.py w3 b1 brt` with the Linux `conker-play` and its `libconker-gpu.so` in place of the built
   ones.
5. Run the search for game data of a release (`windows.check_game_data` with `release=True`) on the package folder. It
   must pass and use every place of the owner rows.

## Release programs without the ROM tables (ADR 0025)

The C files of the game hold tables that equal bytes of the ROM. A release must not hold them. So the CMake option
`PORT_ROM_TABLES` (off by default) builds a 64-bit game program that can load them from the ROM of the player at its
start. After the link, `package/romtables.py` sets the tables to zero and writes a map of their places. [ADR
0025](adr/0025-rom-equal-runs-from-the-rom.md) has the design. The package scripts do all of this themselves with
`package/romrelease.py --rom ROM --extracted DIR --game-elf CONKER --game-map MAP BUILT OUT`. `--logs DIR` keeps the
output and the reports, and `--sources` only makes sure that the ROM and the extracted files are complete. To do it by
hand for the Linux `conker`:

```sh
B=port/build/cmake-clang-release-64-rt
port/toolchain/run.sh cmake -S port -B $B -G Ninja -DCMAKE_C_COMPILER=clang -DCMAKE_BUILD_TYPE=Release \
  -DPORT_64BIT=ON -DPORT_ROM_TABLES=ON
port/toolchain/run.sh cmake --build $B --target conker
python3 port/package/romtables.py --rom baserom.us.z64 --extracted assets $B/conker --out $B/conker-release \
  --game-elf $B/conker --game-map $B/conker.map
python3 port/package/romtables.py --rom baserom.us.z64 --extracted assets $B/conker-release --search \
  --game-elf $B/conker --game-map $B/conker.map
```

Run the tool on the host. It needs GNU `objdump`, about 2 GB of memory and about 4 minutes for a program. The search
takes less than a minute. These options and rules matter if you change the code:

- Every program, also `conker-play` and the Windows ones, needs the Linux `conker` of the same commit with the option
  and its map (`--game-elf`, `--game-map`). A Windows program also needs its own map: `--map conker.map` or
  `--map conker-play.map`.
- Use a build folder of its own. The programs of the tests always have the option off. Keep a release `conker-play` in a
  folder of `port/build/rt64`, because it looks for `libconker-gpu.so` in the folder above its own.
- `--search` changes nothing. It fails if it finds a run of 31 bytes or more outside the tables of the inflate, or a
  text or a variable that the tool would take. The search does not find a run with fewer than four different byte values
  in each of its windows, for example zeros or a table of small flags. Such a run stays in the program.
- `--check` makes a check program: the bytes stay, and with `PORT_ROM_TABLES_EXIT=1` it compares each table that it
  loads with its own bytes. `--report FILE`, `--scan-report FILE` and `--variables-report FILE` write what the tool did
  and why.
- Code that runs before the loader ends sees the zeros. `package/romrefs.py` finds this code and keeps each byte that it
  reads. So the loader (`src/data/romtables.c`) and its `main` (`src/data/romtables_main.c`) call only the C library,
  the inflate, their own stop and, on Windows, `host_mapFixed`. If you add a call or an initializer that the scan cannot
  follow, the tool stops. Only after a review, add it to `REVIEWED` in `romrefs.py`, with the reason.
- The tool stops in every case that it does not know, for example a table in code or in a section that the system reads
  first, or a program that can move in memory. It also stops if a source differs from the ROM. The texts at the top of
  `romtables.py`, `romrefs.py`, `romvars.py` and `romrelease.py` list these cases.
- The tool can miss that an extracted file is not there: the search then misses the same runs, and both pass. Only
  `romrelease.py` compares the whole extract with the US ROM. So run `romrelease.py --rom ROM --extracted DIR --sources`
  before you use the tool by hand.
- If the ROM is wrong or the program is not at its address, the loader stops before the game starts, with a message and
  status 2.

`romrelease.py` gives a program its name only after it passed all checks, so a refused program never stands where a
package takes it. The CTest `romtables_check` runs the loaders of a tree with the option, if `CONKER_PORT_ROM` and
`CONKER_PORT_EXTRACTED` are set. `tests/test_romtables.py` tests the tool without a ROM.
