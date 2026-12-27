# The native launcher

The player packages have no Python: one native launcher serves Windows and Linux. This folder holds it. It is a CMake
project of its own, apart from the game build in `port/CMakeLists.txt`, so it changes no program of the game.

## The program and its roles

`play/main.cpp` builds the one program `sloprano64` (`sloprano64.exe`). The first word chooses its role:

- No marker: the start role (`start/`, the port of `port/package/start.py`). The Windows package's start program and
  a player start the launcher so. It finds the ROM, writes the start log and runs the same program in the play role.
- `--play-role`: the play role (`play/`, the port of `port/tools/play`).
- `--audio-helper`: the sound helper that the play role starts.

The play role is the class `Launcher` in `play/`. `play/launcher_impl.h` holds the class and what its files share:

| File | What it holds |
|---|---|
| `play.cpp` | The run of a session: the ROM check, the save, the recording, the end, and `main` |
| `launch.cpp` | The start and the end of the game and its helpers |
| `movie_loop.cpp` | The loop of play: one message of the game for each read of the controllers |
| `renderer_choice.cpp` | The programs of the package and the choice of the renderer |
| `graphics_choice.cpp` | The saved settings and the graphics that they choose |
| `session_folders.cpp` | The files and folders of a session |
| `session_report.cpp` | The message window and the notes for the crash report |
| `stalls.cpp` | `stalls.log` of a recorded session (Linux) |
| `play_texts.cpp` | Texts for the player and the classes of errors |
| `menu.cpp`, `options.cpp`, `script.cpp` | The menu, the options, and the test script |

The two markers are for the program itself and its tests. `play/tests/start_play.py` (ctest `start_play`) runs the
start role and the play role together with a fake game, on Linux and under Wine.

## The crash report

When the game stops by a fault, by name or by an error of its window, or the launcher itself
crashes, in a run with a player, the player gets `sloprano64-crash.txt` and one message window that names the file and
its folder. `include/launcher/crash.h` describes how the two roles share the work. In short: the start role decides
that a player is at the screen (none of its automatic options) and gives the play role a facts file in
`SLOPRANO64_STOP_FACTS`. The play role writes the session's folder there as soon as it exists, and at a stop the text
of its message window, which it then does not show. After the play role ends, the start role writes the report from
the facts, the exit status, `version.txt` and the last 200 lines of the output, and shows the one window. Without the
variable the play role behaves as Python play, so `play_compare` is unchanged. The start role's report is its own, so
`start_compare` takes it out of the native side of the launcher crash cases and checks it there.

The play role writes each version of the facts whole: a temporary file beside it, renamed over it, so a write that
fails part way keeps the facts before it. The start role offers `--recover` only if `movie::load_prefix` can read the
journal. A journal with no confirmed pad (a crash before the first one) is empty, and any other error makes it
unreadable; the report gives that error. The report and the window both take the recording's sentence from this
settled state: the play role sends its window's other paragraphs apart from its own recording sentence. If the start
log fails during play (a full disk, a file size limit), the start role keeps reading the output to the end of the
pipe, into the report's last lines only, because the game keeps the default action of SIGPIPE. The line whose log
write failed stays in the report too (it can be the fault line or a frame), but not on stdout, as with start.py. Then
the stop gets its report and its window, and the facts file goes. The report keeps 2,000 bytes of each line at most.
start_play tests a full disk at a chosen line with `play/tests/log_full_shim.cpp` (Linux, LD_PRELOAD).
A folder (or anything but a file) with the report's name or the older copy's name stays as it is, and the report goes
to the log folder. The report keeps every frame of a backtrace in each form that glibc writes:
`PROGRAM(SYMBOL+0x...)[0x...]`, `PROGRAM[0x...]` (not PIE) and `PROGRAM() [0x...]`.

The report goes beside the package: the folder that `SLOPRANO64_FOLDER` names (the folder of the single .exe, or of
the AppImage file, whose AppRun sets it), else the folder above the program folder. If that folder cannot take the
file, the report goes into the folder of the start logs. An AppImage that lies in a folder that the player can write
gets its report beside the AppImage file, never inside the read-only image. The previous report of a folder stays as
`sloprano64-crash-old.txt`. Runs with `--frames`, `--fast`, `--replay`, `--replay-last`, `--recover` or
`--stop-after-pads` write none. The game programs do not change: the report reads what they already write.

## The session core (`launcher_core`)

The static library `launcher_core` is C++17. Its parts:

- `launcher/sha.h`: SHA-1 and SHA-256, the port's own code, written from FIPS 180-4. No third-party licence
  applies. The launcher uses SHA-1 for the ROM check and SHA-256 for the digests of the session files.
- `launcher/json.h`: the canonical JSON of the session files, the bytes of Python's
  `json.dumps(value, sort_keys=True, separators=(",", ":"), allow_nan=False)`. A float is written as Python's
  `repr(float)`, and the reader accepts what `json.loads` accepts. The reader computes floats with exact integer
  arithmetic, because the libc++ of llvm-mingw has no floating-point `std::from_chars`, and `strtod` depends on
  the C locale. The header names the two limits of the reader.
- `launcher/movie.h`: the native movie and its journal, as `oracle/native_movie.py` and `tools/play` write and read
  them. It has `save_session`, `load_session`, `RecordJournal`, `journal_row`, `load_prefix`, the recovery receipt
  and `new_session`. The checks, their order and their error texts follow Python, the texts of OSError included.
  `RecordJournal` writes its rows from a thread of its own, through a queue of `JOURNAL_QUEUE_ROWS` (32) rows, so
  that a slow disk does not hold the game. The rows have the bytes of `native_movie.RecordJournal`, which writes each
  row before the game goes on. The header says what this promises at a signal, after a crash or a kill. When the
  recording of ordinary play cannot be written (a full disk), only the recording ends: play goes on with the same
  controllers, and after the game one window gives the reason and the `--recover` line. The recording also stops, or
  does not start and makes no file, when its disk has less than 1 MiB left, which stays for the player's save.
  `--record`, a replay and an automatic run (`--fast`, `--stop-after-pads`) end with the error.
- `launcher/session_signals.h`: the one owner of SIGTERM and SIGHUP for a session of play (Linux and the Mac), and on
  Windows of the console's close and of a logoff or a shutdown (a message to a hidden window). Play
  makes it before the player's save, the journal and the controllers, and it goes after the save closed. At a signal
  its thread ends play in one fixed order: the game gets no more pads (`signals::pad()`) and the thread waits for its
  answer to the last one, then the journal's waiting rows, then the save's last write, then the signal ends the
  launcher. A handler before it that returns (SDL's) gets the signal instead of the end, and play goes on. A signal
  that comes at the session's end still gets its steps and then its end or the handler before. SIGINT stays with
  `proc::Interrupts`.

## Texture packs of N64 emulators (`packs/`)

`packs/` converts an `.htc` pack once into an ordinary RT64 pack: a folder with `rt64.json` and DDS pictures.
`launcher/packs.h` describes the calls. `Converter` does the work while the game runs, for the pack that the player
chose in the menu.

- The names come from `port/textures/names.txt`, which is part of the program. A picture that belongs to no texture of
  the game is left out. The smaller sizes of a texture get the picture of the full size.
- The pack is unpacked as a stream, so 2.3 GB of pictures never lie in memory. Each picture counts with all the memory
  that the work on it needs, before it is read. Together that is at most 256 MiB. A picture that needs more is alone:
  the largest one, 8192 x 8192, needs about 660 MiB.
- Of two pictures with the same old name the first in the file counts.
- Pictures become BC7, a quarter of the bytes. A picture that BC7 would change too much (below 40 dB) stays RGBA. The
  sides become multiples of 4 by a small change of size. Clear pixels take the color of the visible pixels beside them,
  because a filter mixes both. Pictures of the scene get smaller levels, flat pictures do not.
- The work folder is `.NAME.part`. At the end it gets the name `NAME`, so a half pack never shows as a pack. After a
  stop, a crash or a full disk the next call goes on from the finished pictures. It knows them by name and size and does
  not read what is in them.
- A stop ends the work on the present pictures too. After an error in the pack itself the work folder goes at once.
  `clearUnfinished` deletes the work folders that no call goes on with. At the start of play it also deletes those of
  every pack that is not the chosen one, so a player who gives up keeps no hundreds of megabytes.
- The player can have files with such names. So the converter deletes a work folder only if it is a real folder, no
  link, with the converter's `state` file, and only if all in it is the converter's own. Everything else stays, and the
  player gets an error.
- One conversion at a time works in a folder of packs. The file `.lock` in it says so to another process.
- `Progress` counts the finished pictures, not the part of the file that was read.
- The pack is not trusted. Each error gives one sentence for the player, and no pack.
- The unpacker (RFC 1951 and 1952) and the BC7 encoder are the port's own code. No library is added.

`packs/tests/htc_tool.cpp` converts a pack from the command line. `packs/tests/test_htc.py` (ctest `htc_packs`) makes
small packs, good, stopped and damaged ones, and reads what the tool writes.

## Tests

- `sha`: the FIPS 180-4 known answers, and every split of the input into update calls.
- `crash`: the parts of the crash report: the texts of exit statuses, what the game's last lines say, the facts
  file, and the report's folder with its one older copy. `start_play` (below, in `play/`) tests the whole chain with
  real stops of the fake game.
- `core`: fixed answers from Python for float texts, canonical JSON and the game's state record.
- `journal`: `RecordJournal`'s queue on a slow disk (the boundaries after the first do not wait until the queue is full,
  close() writes every row, the file equals that of a fast disk), the space that `reserve` leaves, and, on Linux, a
  write error at the file size limit (its text, the rows in the file, `pad_count()`, and a later boundary fails too),
  also after a part of a row. Linux, each in a child process with a time limit, with the session's owner of the signals
  as play sets it up: SIGTERM to a handler before it that returns (as SDL's) does not stop the journal, and SIGHUP while
  close() writes 12 waiting rows ends the process only after all 12 are in the file. With the real player's save, whose
  last write comes up to 4 s after SIGHUP, the journal has every pad that a boundary confirmed before the end, also with
  the signal before and just after the save's connect(). The launcher dies by SIGKILL after a caught signal, on one CPU,
  so the signal thread has not run yet: the crash report's `settle()` keeps the incomplete recording, and its journal
  ends at the last confirmed pad. Without a pipe for the session's signal thread, the journal is synchronous: SIGHUP
  after 12 rows of 80 ms keeps all 12. 70000 signals on the session's own thread while it runs a step do not stop it
  (its pipe is full, and the handler does not wait). A counting SIGTERM handler, a session, `raise(SIGTERM)` and the
  session's end at once, 100 times: the handler before gets each signal. 3000 SIGTERM from another thread while sessions
  start and end again and again: the counting handler before gets each one once. On all systems: the device changes of
  version 6 keep their rows and their order through the queue (and on Linux through the synchronous journal after a
  signal).
- `journal_race` (Linux, where the compiler has ThreadSanitizer): SIGHUP again and again while the session and the
  journal start and close, SIGHUP while the player's save connects, and SIGHUP while it closes with a late rename (the
  signal must wait for the save's last write). ThreadSanitizer fails the test at a data race.
- `journal_sdl` (the builds with the static SDL only): the launcher's own `start_controllers` before the session, so
  SDL has its SIGTERM handler, then SIGTERM during a recording. SDL gets its quit, and the journal goes on and writes
  every row. Then play's order, the session before `start_controllers`: SDL leaves SIGTERM to the session, and
  SIGTERM ends the process after the journal's rows are written.
- `session_thread` (not on the Mac): the session's signal thread cannot start. The session then has failed, and
  SIGTERM goes to the handler before it or ends the process.
- `session_signals` (with `BUILD_TESTING`; Windows: with `PORT_WIN_PYTHON`): `play/tests/session_signals.py` sends
  SIGINT, SIGTERM and SIGHUP at each of 11 steps of the start and the end of ordinary play (the script line `signal-at
  STEP SIGNAL MS`), from before the player's save opens to after it closed, the rename of its last write included, and
  at four steps of play with `--no-record`. The journal has every confirmed pad, SIGTERM and SIGHUP end the launcher
  by the signal, and the player's save stays complete, with every block of the game once the game ended. term-overlap:
  the fake game sends SIGTERM while it plays on, each journal write waits 35 ms and each rename of the save 750 ms
  (the script line `save-stall MS`): the game gets no pad after the signal, the journal has a row for each pad that
  the game got, and the save has its blocks up to its last pad. term-no-record is the same with `--no-record` (poll
  mode). answer-row and answer-row-nosave send SIGTERM just after play saw the game's answer to pad 20 (`signal-at
  answer`), with the save and with `--record` only: the journal still has that row. One more case stalls each rename
  of the save for 20 s and sends SIGTERM when the game ended: Ctrl+C after the save's warning must end the wait. On
  Windows the signals are the close of the console and a logoff, in a Wine folder of its own
  (`play/tests/wine_window.py`), and the slow save has Ctrl+C alone. `start_play` has both signals for the whole
  chain, and a logoff on a slow disk. Real Windows also has a limit of about 5 s, which Wine does not have.
- The long tests are several ctest tests, which run beside each other: `play_compare_1` to `_4`, `journal_queue_1` and
  `_2`, `disk_full_1` to `_5` (`play/tests/parts.py`, the option `--part K/N`). Each case is in exactly one part, also
  a new one. `ctest -R play_compare` still runs them all, and the script without `--part` too. `journal_queue_short`
  measures a time, so it runs alone.
- `journal_queue` (with `BUILD_TESTING`): `play/tests/journal_queue.py` runs Python play and the native program with
  the fake game and the script line `journal-delay MS` (each journal write waits first). The game waits for no
  journal write until the queue is full, and every file equals the other side's and the fast disk's. The line
  `journal-hold` proves the queue's limit at any speed of the machine: a row is written only while the launcher waits
  for it, and the first boundary that waits must find 32 rows. A recording
  that ends early (the game dies, a window error, the window closes, the controller is unplugged, Ctrl+C) keeps every
  row: the test counts the pads that the game got and the pads in the journal. After SIGTERM (Linux) the journal has
  every confirmed pad. A launcher killed on a slow disk keeps all but at most 32 of its confirmed pads, which
  `--recover` replays.
- `disk_full` (Linux, with `BUILD_TESTING`): `play/tests/disk_full.py` runs both roles with the fake game and a disk
  that is full for the recording, the player's save or both (`disk_full_shim.cpp`, LD_PRELOAD), from the start, from a
  pad on or for a time. The game must get the same words for each pad as on a disk with space, also from three
  controllers. The test checks the one window, the status, the save, the journal and its `--recover`. The `quota-*`
  cases give the recording and the save one small disk with one or three free blocks from each step on: the save gets
  them, also at a signal. The recordings that the player asked for keep the error. `--wine` runs it with the Windows
  programs and the shim of a Linux tree.
- `play_look` (with `BUILD_TESTING`): `play/tests/look_play.py` runs the modern controls (`include/launcher/look.h`)
  with the fake game. Without the switches and in N64 mode, the game gets the
  bytes of play without them. With them, the test compares the stick, the mouse and the speeds that the game gets with
  the samples of movie version 8 and its journal, also after a controller goes and after a change in the menu. It also
  records and replays a session without a controller at the start.
- `python_hashes`, `python_floats`, `python_json`, `python_movie`, `python_recovery`, `python_session`:
  `tests/compare_python.py` runs the real Python code (play through `runpy`, and `native_movie.py`). It then runs
  `core_probe` on the same generated input and compares the bytes. All input comes from fixed seeds. The tests
  read and write no game file.
  - floats: 1,000,000 random f32 and double values, and about 73,000 chosen values (the switch to exponent form
    at 1e-4 and 1e16, negative zero, subnormals, powers of two, whole numbers, f32 values widened to double).
    Each must give Python's `repr` and must read back to the same bits. About 220,000 more texts are read
    only: halfway points between doubles, inputs of more than 800 digits, overflow and underflow.
  - movie: 48 recorded sessions must be identical in every file (`start.eep`, the journal, `final.eep` and
    `native-movie.json`). Sessions that the checks refuse, and `load_session` on changed movies, must get the
    same answer as in Python.
  - recovery: `load_prefix` on every truncation of four journals, and on damaged ones (with a BOM, a raw
    surrogate, repeated keys and more). Then a recovery writes
    `recovery.json` and the new movie, and the files must be identical.
  - session: the folder names of `new_session`, and its folder mode. Then the OSError texts of every errno from 1 to
    133, with names that need Python's `repr` (quotes, a backslash, controls, a surrogate). Then the real failures
    that play can meet (a file in the way, a parent that is a file, no access, a missing file). On Linux each text
    must be Python's, byte for byte. Under Wine the C runtime and the system have other texts, so the test checks
    the number and the names only.

With `-DBUILD_TESTING=OFF` the project needs no Python: it builds the library and the tests `sha`, `core` and
`crash` and `journal` only.

On Windows, `new_session` gives each session folder the owner-only DACL that Python 3.12.4 and later give
`os.mkdir(path, 0o700)`. Wine keeps no DACL: it maps one to the Unix mode. So under Wine the session test checks that
the folder has no entry for Everyone, where a folder made with no descriptor has one. Real Windows is the full check.

`port/ci.sh` builds the project with Clang Release in `port/build/cmake-launcher` and runs the tests (step
`launcher`). To run the tests in the container:

```sh
port/toolchain/run.sh bash -c 'cmake -S port/launcher -B port/build/cmake-launcher -G Ninja \
    -DCMAKE_CXX_COMPILER=clang++-18 -DCMAKE_BUILD_TYPE=Release &&
  cmake --build port/build/cmake-launcher -j 8 && ctest --test-dir port/build/cmake-launcher --output-on-failure'
```

For Windows, build with llvm-mingw and run the tests under Wine. Python runs on the build machine, and only the
probe runs under Wine (`CMAKE_CROSSCOMPILING_EMULATOR`). The commands:

```sh
cd port && flock build/wine.lock toolchain/windows/run.sh bash -c '
  export WINEDLLOVERRIDES="winedbg.exe=d;mscoree=;mshtml="
  cmake -S launcher -B build/win-launcher -G Ninja \
      -DCMAKE_TOOLCHAIN_FILE=$PWD/toolchain/windows/x86_64-w64-mingw32.cmake -DCMAKE_BUILD_TYPE=Release &&
  cmake --build build/win-launcher -j 6 && ctest --test-dir build/win-launcher --output-on-failure'
```
