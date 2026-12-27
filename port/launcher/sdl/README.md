# The launcher's controller and sound

The native launcher reads the controller and plays the sound itself, with SDL 2 linked statically. In the packages,
these parts take the place of the Python code of `port/tools/play`. They keep the same numbers, texts and protocol with
the game.

| Native | Python that it replaces |
| --- | --- |
| `input/pad.cpp`: `map_pad`, `live_word`, `Xbox`, `ReconnectingPad`, `HeldButtons` | `oracle/live_movie.py` (`map_pad`, `live_word`, `Xbox`, `ReconnectingPad`), `tools/front_control.py` (`MenuControl.held`, `_release`, `free_word`) |
| `input/sdl_pad.cpp`: the SDL calls, `controller_removed`, the controller hints | `live_movie.Xbox`, `tools/play` (`controller_removed`), `oschannel.prepare_environment` |
| `audio/audio.cpp`: `Player`, `StarvedSound`, `adjust_volume` | `tools/live_audio.py` (`Player`, `StarvedSound`, `adjust_volume`) |
| `audio/run.cpp`: the loops over the game's channel and the menu channel | `live_audio.play` (Linux), `live_audio.play_pipes` (Windows) |
| `audio/sdl_audio.cpp`: the SDL audio queue, `helper_main` | `live_audio.open_sdl`, the helper's `__main__` |

The parts in `input/pad.cpp`, `audio/audio.cpp` and `audio/run.cpp` have no SDL and are in `launcher_core`. The SDL
calls sit behind `PadApi` and `AudioDevice`. `launcher_sdl_input` and `launcher_sdl_audio` hold the SDL side. CMake
builds them only where it finds a static SDL 2 (`SDL2::SDL2-static`).

The sound is a process of its own: `helper_main` reads the game's channel on standard input and the menu channel named
by `CONKER_FRONT_FD`, as `live_audio.py` does. The launcher starts its own program in a helper role for it. On Windows
the process must end right after `helper_main` returns. The reason: the menu thread can still wait on its pipe (the same
rule as `live_audio.play_pipes`).

## Tests

| Test | What it compares | Where it runs |
| --- | --- | --- |
| `pad_python_equal` | `input/tests/cases.txt` through Python (`pad_reference.py`, written at build time) and through the native code. The cases: the map for every value of each axis, all 32,768 button sets and edge values in pairs. `Xbox` and `ReconnectingPad` over a scripted set of controllers (attach, detach, a failed open, a GUID that comes back at another index). The held-button mask. Every line must be equal. | ctest, every build with Python (also `port/ci.sh`, step launcher), and under Wine |
| `audio_python_equal` | `audio/tests/script.txt` through Python's `live_audio.Player` (`audio_reference.py`) and the native `Player`, both with a scripted SDL queue and clock. It compares every SDL call and its data (SHA-256), each "ahead" reply and its retry, and the 125 ms drop. It compares `starved` and `starved_ms`, with exact half-way cases (Python rounds half to even). It also covers the menu messages, bad messages, a closed game, failed SDL calls, and the volume of all 65,536 samples at six levels. | as above |
| `audio_reset` | Linux: the native helper with a fake device, when the game ends before it reads the helper's last answer (`ECONNRESET`). It takes the packets that wait and ends with status 0. A fault of the device still gives status 1. | ctest, Linux only |
| `sdl_pad_nodevice` | `input/tests/nodevice.txt` through the native code with the SDL that the launcher ships and no controller attached: SDL's start with the hints, the empty list, the open error and free play that waits. Its `expect` lines give the answers. | builds with SDL, Linux and under Wine |
| `sdl_pad_virtual` | `input/tests/virtual.txt` with SDL's virtual game controller through the native code: the buttons, the sticks, the triggers, a detach and a new attach. SDL builds the virtual joystick only with HIDAPI, so this test needs the test SDL `/opt/sdl2-virtual` of the image. With the shipped SDL it shows as not run. | `sdl/build.sh`, in the second tree `port/build/launcher-sdl-virtual` |
| `input/tests/sdl_pad_compare.py` | a script through Python's `Xbox` and `ReconnectingPad` with a shared SDL 2, and through `sdl_pad_test`. Every answer must be equal. | `sdl/build.sh`: `virtual.txt` with Ubuntu's SDL 2.30 against the test SDL, `nodevice.txt` with Ubuntu's SDL against the shipped SDL. `sdl/build.sh --windows` with `PORT_WIN_PYTHON`: `nodevice.txt` with SDL2.dll. |
| `audio/tests/helper_test.py` | `live_audio.py` and the native `audio_helper` through the launcher's own channels (`oschannel.socket_pair`). The cases: packet edges, drop and resume, a pause at the game's end, a bad command and a closed game at the reply. The last case checks that the same samples reach SDL's disk driver. | `sdl/build.sh` (Ubuntu's SDL for Python), `sdl/build.sh --windows` with `PORT_WIN_PYTHON` (SDL2.dll for Python) |

No test plays sound on a speaker: SDL's audio driver is `dummy` or `disk` in each of them.

## Building

`port/launcher/sdl/build.sh` builds Linux in the image of `sdl/Containerfile`. That image builds SDL 2.32.10 (the
release of the RT64 image and of SDL2.dll) with ALSA, PulseAudio, PipeWire and libudev. All of them, and X11 and
Wayland, are loaded at run time. The RT64 image's own SDL has only the disk, dummy and OSS audio drivers and no udev, so
the launcher cannot use it. HIDAPI stays off, as in the presenter, conker-gpu and SDL2.dll. The image pins its Ubuntu
24.04 base by digest, as `port/toolchain/Containerfile` does. Its apt packages are not pinned by version, as in
`port/rt64/Containerfile`, so a new build of the image can get newer packages.

`port/launcher/sdl/build.sh --windows` links `libSDL2.a` of `port/front/build.sh --windows`. It is the same build as the
SDL2.dll that the Python launcher uses. Its audio drivers are WASAPI, DirectSound and winmm. Its controller drivers are
XInput, DirectInput, Raw Input and WGI. The launcher keeps XInput only, through the same hints as Python.

## Licence notices for the static SDL

Read from `SDL2-2.32.10.tar.gz` (`LICENSE.txt`, `README-SDL.txt`, `src/video/yuv2rgb/LICENSE`, `src/libm`) and the
notice files of `port/rt64`.

- SDL itself is under the zlib licence. It asks for no notice in a program. Its restrictions are: do not
  misrepresent the origin, mark altered source as altered, and keep the notice in source distributions. We do not
  change SDL's source. The package keeps `licenses/SDL2.txt` (`port/rt64/LICENSE.SDL2`, equal to the tarball's
  `LICENSE.txt`) as for the presenter and conker-gpu.
- `README-SDL.txt` asks to ship that file with the SDL runtime. That is a request for the shared library, not a
  licence term. The ZIP does not ship it.
- yuv2rgb (`src/video/yuv2rgb`, BSD 3-clause) needs its copyright notice and conditions in the documentation of a
  binary distribution. The package has `licenses/SDL2-yuv2rgb.txt` already.
- `src/libm` (Sun Microsystems, 1993): "Permission to use, copy, modify, and distribute this software is freely
  granted, provided that this notice is preserved." It is not linked: SDL's math calls go to the C library on
  both systems (no `__ieee754_*` or `__kernel_*` symbol in the test programs).
- On Linux the static SDL with X11 and Wayland also compiles `src/video/x11/edid-parse.c`, `src/events/imKStoUCS.c`
  and the Wayland protocol code. `port/rt64` names them for conker-live in `LICENSE.SDL2-edid-parse`,
  `LICENSE.SDL2-imKStoUCS` and `LICENSE.SDL2-wayland-protocols`. The AppImage holds the three files.
- The start role (`port/launcher/start`) holds tables made from the Unicode Character Database 15.0.0
  (`src/unicode_tables.inc`), on both systems. The Windows package names them in `NOTICE.txt` with
  `licenses/Unicode.txt`. The AppImage holds the same file.

Measured on the test programs of this folder: SDL's
dynamic API table refers to every SDL function, so a static link takes in all of SDL, not only the parts that the
launcher calls. The yuv2rgb code is in the program on both systems. The Linux program also has the EDID parser,
the keysym table of imKStoUCS and the Wayland protocol interfaces. The Windows programs import no SDL2.dll.

The Windows package holds no SDL2.dll. `licenses/SDL2.txt` and `licenses/SDL2-yuv2rgb.txt` are in the package, because
the launcher, the presenter and conker-gpu link SDL.
