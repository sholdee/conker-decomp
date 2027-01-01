# The RT64 renderer

Run this from the repository root on x86-64 Linux.

```sh
port/rt64/build.sh
```

What "the N64" shows on this page comes from the original game on the reference emulator
([glossary](../GLOSSARY.md)), or from the software renderer of the port. No result comes from a physical console.

The launcher starts `port/build/rt64/conker-play`, a 64-bit game that loads `libconker-gpu.so`. The game waits for the
SDL window and Vulkan before it reads input or writes a save. If startup fails, the launcher starts the software game in
N64 mode. After startup, failures end play. A computer whose only Vulkan driver is a software driver (such as lavapipe)
also starts in N64 mode, because RT64 is slow there and pictures miss parts of the ground. To run RT64 on such a driver
for a test, name it in `VK_DRIVER_FILES` or `VK_ICD_FILENAMES`. Comparisons accept every driver. Wine 9.0 does not give
`VK_DRIVER_FILES` of Linux to a Windows program. Under Wine, set it a second time inside Wine, in the registry key
`HKCU\Environment`. If RT64 stops with an error, the game prints `RT64 preview:` with the reason and ends with status 2.
It also sends `E` and the reason to the launcher on the ready channel (`CONKER_READY_FD`). With `--message-window`, the
launcher shows this reason in a window. This includes an error on one of RT64's own threads, a lost graphics device and
a failed Vulkan allocation. On Linux it also includes a library that calls `exit()`, as Xlib does when the desktop is
gone (`endAtExit` in `inproc.cpp`). A failed or old swap chain does not stop the game: RT64 makes a new one at the next
picture. By default the renderer keeps the original proportions and frame rate. It increases the resolution as the
window grows. Above 1x, RT64 draws real-time shadow maps at the play scale, at most 7x, and does the game's softening of
them again (see [the rule](../docs/rt64.md#the-soft-edge-of-the-shadow-map)). At 1x nothing changes.
The launcher starts in borderless fullscreen unless you use `--window` or saved another choice. F11 or Alt+Enter toggles
fullscreen. If SDL refuses the change, the game prints a warning and goes on in the same window. If SDL cannot open the
fullscreen window at the start, the game opens a normal window. Escape opens [the menu](../docs/playing.md#the-menu).
With `--record` and in the pipe presenter, Escape closes the window.

`live_menu.h` draws the menu on the video thread, over the last picture, while the launcher holds the game at a
controller read. It uses RT64's copy of ImGui. `../front/game_menu.cpp` holds the rest of the menu, which its test runs
without a GPU. The same draw hook draws the text of Show FPS (`show_fps.h`) as filled rectangles without ImGui. While
the menu is open, it draws no text. It runs on RT64's present thread and counts the pictures with RT64's own log of the
presents (`presentProfiler`), which holds only the pictures that the display took (`05-interpolation.patch`). At the end
of play, the line `RT64 show FPS: shown=N game=M` gives the totals of the time with the text and without the menu.

## Play settings

The launcher reads `frame_interpolation`, `frame_rate`, `frame_rate_match_display`, `widescreen`, `resolution`, `msaa`
and `supersampling` from the `[video]` section through `port/build/front/presenter --settings` (for the last two see
[Anti-aliasing](#anti-aliasing)). Build that program with `port/front/build.sh`. `frame_interpolation` defaults to
`true` (ADR 0023, step 7), `frame_rate` to 60, `frame_rate_match_display` to `false`, `widescreen` to `false`, and
`resolution` to `auto` (`1x` to `7x` start the game with `--resolution=N`). If the presenter is missing or fails, the
launcher uses the same defaults (`GRAPHICS`, `FRAME_RATE` and `MATCH_DISPLAY` in `port/tools/front_control.py`). The
game itself draws no in-between pictures without `--interpolation`, so a program that starts it directly gets the
original timing. It has no frame rate either: with `--interpolation` alone it shows every refresh. The options
`--interpolation`, `--frame-rate`, `--widescreen` and the `--no-` forms are
[stronger than the saved values](../docs/playing.md#frame-interpolation-and-widescreen). `best_model` (off by default)
starts the game with `--best-model`, and the launcher then does not record the session. With `--record`, `--replay` or
`--recover`, the launcher does not use it. The menu changes Frame interpolation, Widescreen and Best Conker model for
the next start. Frame rate and Match refresh rate change when the menu closes. The menu of N64 mode shows them as
disabled. At startup, widescreen uses the initial window size to widen the camera up to 16:9. This changes which objects
the game draws and updates, so it can affect gameplay. RT64 expands the image to that aspect and centers it at the
window's native resolution. The game never draws into the outer 2 of its 292 columns on each side. So the 288 columns
between them fill the window, also without widescreen, and the outer columns lie outside of it. At 16:9 the camera is
1.4 percent wider for this (292 / 288). Windows wider than 16:9 have black side bars. Resizing keeps
the same camera angle until the next start. Interpolation shows every k-th refresh of the display, with the k whose real
rate refresh / k lies nearest to the frame rate, among the real rates above 30 (`../front/frame_rate.h`). At an equal
distance the higher rate wins. The launcher passes the rate to the game as `--frame-rate=N` or `--frame-rate=display`,
only with `--interpolation`. A window that moves to another display gets the new k after one held picture. See the
[presentation](../docs/rt64.md#presentation) and the [tests](../docs/rt64.md#tests) of the wide picture.

To test the route, start `port/tools/play --rom PATH --interpolation --widescreen`. After Vulkan starts, the renderer
logs the selected options if interpolation or widescreen is on. With interpolation, it logs the frame rate and the
refresh step at the first picture, after each change of the display's refresh rate and after a change in the menu, for
example `RT64 frame rate: 60 fps. Every 4th refresh of this 240 Hz display.` At the end of play with interpolation, the
line `RT64 interpolation pictures: in-between=N endpoints=M seconds=S` counts the pictures that the renderer queued for
the display from the first to the last latch. The present thread can still skip an in-between picture that expired.
Recorded play uses interpolation, its frame rate and widescreen. A
[native movie](../docs/replay.md#widescreen-recordings) stores the widescreen aspect. Comparisons, the pipe and N64 mode
always keep interpolation and widescreen off, and use no frame rate. In the pipe or N64 mode, the launcher prints one
line that names each ignored option: widescreen if it is on, saved or from the command line, interpolation only for
`--interpolation`, and the frame rate only for `--frame-rate`. If Vulkan fails to start, the launcher keeps the saved
values for the next start.

`build.sh` sets `PORT_RT64_INPROC=ON` in its 64-bit build. Only `conker-play` accepts
the graphics arguments. The comparison program `conker-play-check` always passes zeros.
The `play_graphics` and `strict_graphics` tests run without a GPU in the Linux CI builds.

## Anti-aliasing

Two play settings, `msaa` and `supersampling` in `[video]`, control anti-aliasing. Both are off by default. The launcher
reads them through `presenter --settings` (`play_antialiasing` in `port/tools/front_control.py`, `chosen_antialiasing`
in `port/launcher/play/graphics_choice.cpp`) and passes `--msaa=N` (2, 4 or 8) and `--supersample=N` (2, 3 or 4) to
`conker-play` in RT64 play only, a replay included. `src/play/play_graphics.c` refuses any other form, as for the other
graphics options, and an oracle, pipe or comparison run gets none. `ConkerGraphics` carries both to the renderer
(`inproc.h`).

- Multisampling sets RT64's `antialiasing` before `Application::setup`. RT64 turns a count off when the color or depth
  format lacks it, and `RasterShader::generateMultisamplingPattern` draws one sample on a card without programmable
  sample locations. `conker/rt64_conker_antialias.h` finds the counts that remain, and the menu offers only those.
  The menu changes the count when it closes. `Conker::resampleTargets` (`conker/rt64_conker_rescale.h`)
  resolves each old picture, lets `Application::updateMultisampling` make the shaders for the new count, and draws each
  picture into a target of the same size with the new count. So the next picture finds its frame echo, and a CPU change
  of the shown picture finds its target. Depth starts again, as at a new scale. If the copies cannot be made, the old
  count stays. The separate targets of the in-between pictures start again at the next picture (`updateUserConfig`).
- Supersampling multiplies the play scale by the factor (`Conker::superScale` in `wide_present.h`, also in the
  widescreen scale and `Viewport::updateScale`) and sets `downsampleMultiplier`, so the present thread shrinks the
  picture with RT64's box filter before the VI. The product stays at most 32, and the window's scale gives way first.
  The shadow map keeps its limit of 7x. The box filter starts at column 0 of the target
  (`Conker::downsampleShift`): RT64's own start (`invMisalignX`) aligns its boxes to a 4:3 picture inside the wider
  target and moved the centered wide picture left, by 3.7 window pixels at 1600x1000 (16:10).
- At a new scale, `conker/rt64_conker_rescale.h` resolves each old multisampled picture and draws it into the new
  target with `textureCopyMS`, the texture copy pipeline with the target's samples (`patches/09-multisampling.patch`,
  `ShaderLibrary::setupMultisamplingShaders`). Before this, the repair skipped multisampled targets and the next
  picture lost the old one.
- Each target of the repair keeps the supersampling factor (`downsampleMultiplier`), because the present thread can
  show the target before the next picture draws into it. Without the factor, it skipped the box filter there.
- `conker/rt64_conker_start.h` already copies between textures of the same sample count, and the CPU writes of the game
  (`takeWrites`, `scanout`) go through RT64's multisampled framebuffer change pipelines.
- The exact N64 depth rules of `RT64_PRIMITIVE_DEPTH_DELTA` (`rawRules` in `patches/09-multisampling.patch`) apply at
  every sample count:
  the fixed primitive depth, no decal test without Z compare, and the exact decal test. With multisampling, the decal
  test runs once for the pixel and reads the depth and delta code of sample 0 (`Texture2DMS` in `RasterPS.hlsl`), so
  where the samples of one pixel hold different surfaces, sample 0 decides for the whole pixel. RT64's own coplanar
  test, which averages the samples, drops decals that the N64 rule keeps. No CPU test reaches this pixel shader rule.
- A translucent face that tests depth and does not write it lies 1/16 of an N64 depth step farther back (`drawTriangle`
  in `conker/rt64_conker_screen.h`). The N64 draws a translucent pixel only in front of the stored depth. Without the
  step, the rounding of RT64's depth drew parts of a face that lies in the plane of the surface behind it.
- Above 1x, the depth of a corner can leave the corner's own projected depth by at most 1 percent of what is left from
  that depth to 1 (`limitDepth` in `conker/rt64_conker_screen.h`). With the game's projection, this is about 1 percent
  of the distance to the camera, and less near the far end (measured in w3 task 671: 0.95 percent at 300 units, 0.70
  at 2,000 and 0.24 at 5,000). The N64 computes the depth plane of a face from corners on quarter pixels. On a narrow
  face that plane is steep, so at the moved corner a face behind another one came out in front of it: a green line
  through the sign post at the Windy entrance, and a dark line on the spiral path in Windy. At 1x the corners do not
  move and the limit does not apply. Above 1x it can also change a corner that does not move, because the plane can
  already be far from the projected depth there. Known limits:
  - The thin gray line on the rock wall above the passage from Windy to Hungover stays. Its two faces are wide, and
    their depths differ by less than one step of the N64. A limit that nearly closes it (0.05 percent) also shows parts
    of see-through layers on the walls of Windy, and a slat in a dark gap of the crate in task 3618 of the recording
    b1. The software renderer shows neither.
  - The limit adds one thin gray line in three pictures of b1 at 7x (tasks 5340 to 5342).
  - Two green specks of 1 to 3 pixels stay at the edges of the sign post in one picture of the approach at 7x.
  - A face without area on quarter pixels, and a face that winds the other way at its moved corners, keep the plane's
    depth of the 1x picture without the limit. In 527 recorded pictures, such faces show in 1,288 pixels where the limit
    would hide them (a count with a model, without a picture of the reference emulator).
- The CPU tests cover the repair at a new scale (`rescale_cases.h`) and the scale arithmetic (`wide_present.h`).
- The sub-pixel corners (`subPixel` in `conker/rt64_conker_screen.h`) depend only on the play scale. Supersampling
  raises the scale, so at a 1x window with supersampling the corners keep their fractions as at 2x. Multisampling
  does not change the scale: at a 1x window the corners stay on quarter pixels, as without it.

The comparison program, the pipe and every comparison run pass zeros, so their pictures do not change.

## Late look

In play with interpolation, a picture shows an input that the game read 60 to 80 ms before. With the late look, the
renderer turns the camera of each in-between picture by what the hand did since then, by 30 degrees at most, right or
left and up or down together. The player turns it on and off with the row "Fast camera response" of the page Camera.

- `CONKER_FAST_CAMERA=1` allows the row in this session. The launcher sets it only in play that a person starts, with
  interpolation and a modern control ([modern controls](../docs/controls.md#modern-controls-version-8)). Without it, the
  late look is off whatever the row has. The row itself is on by default, so nothing else may decide.
- The row counts from the next picture of the game on (`takeLate` in `inproc.cpp`). Off leaves what a session without
  the late look has. While the row is off, the window still counts the mouse and the stick, so on can start at any time.
- The late look draws one more picture for each picture of the game, because the last one of an interval turns too. So a
  slow card has a little more work, and the text for the players says to turn the row off if play is slow.
- `CONKER_LATE_LOOK=N` is for tests: N is the largest turn in degrees, 0 is off, and the row then has no effect. A
  comparison (`PORT_RT64_COMPARE_FD`) never has a late look.
- Only live play has it, with one player, the free camera or the modern aiming, and a window that holds the mouse. A
  replay, a comparison, a cutscene and the title never have it. The game and a recording do not see the turn.
- The game sends for each picture the counts of the mouse and the degrees of the stick that are in it (`ConkerLook`).
  `conker/rt64_conker_late.h` has the calculation. A stick turn is never larger than the game's own.
- The world and the sky of the player take the same turn, or neither does. The side list names the sky (`SIDE_SKY`),
  because the game draws it in a slightly different direction than the world. A level with the star sky (sky mode 1, the
  arena of level 64) has no late turn, because the game computes its stars as finished points.
- There is no late turn where the game drops the look input: while C down moves the camera behind the player, and
  further into a stop of the camera.
- After a cut, the turn counts from the new view only.
- In the free camera, the late turn stops at the lowest and the highest pitch at which the eye stands free with the arm
  that it has: 40 above the ground, and below the ceiling. Further than that, the picture follows at the rate of the
  game, as without this switch. Only the game changes the arm. The game takes the heights from what the free camera
  asked for in the same frame. So the late look asks the collision nothing, and the game does the same work with and
  without the switch.
- A view without a place, such as the HUD, does not turn.
- The walks of the pictures run as late as possible. If one is too late, one more walk runs ahead, up to the number of
  workers, and one less after 2 to 8 calm seconds (`LateAhead`).
- Known limit: the game draws only what its own view shows. In a very fast turn, a strip at the side edge can keep the
  pixels of the picture before, until the next picture of the game. In the worst view that was found (up, in Windy), the
  strip was a fifth of the picture at 30 degrees and a twentieth at 18 degrees. Two other views had no strip at 24 and
  30 degrees.
- Known limit: the renderer does not know the walls. At a very fast turn to the side beside a wall or a post, the eye
  can be behind it for 130 to 170 ms in a row. In five scripts with such turns, this was so in 396 of 63,340 pictures. A
  turn up or down beside a wall can do it too, for at most 46 ms in a row in the scripts.
- Known limit: at the ground, the late turn ends before the game's own turn goes on. While the hand looks up, the
  picture can stand still there for 25 to 71 ms.

Tests: `conker/test/late_cases.h` and the steep view in `sample_cases.h`. For measurements: `CONKER_LATE_LOG=1` writes
each turn, `CONKER_LATE_LEAD` holds the number of walks ahead, and `CONKER_LATE_FIXED` gives each picture the same turn.

## Build requirements

Install Bash, Git, GNU coreutils, util-linux (flock), curl, tar, gzip and rootless Podman. The first run needs network
access to GitHub for source and the SDL and DXC releases, Docker Hub for Ubuntu 24.04 and the Ubuntu package
repositories for the compiler and development headers. The Containerfile installs Clang, CMake, Ninja, C++ standard
library headers, pkg-config and the GTK 3, Vulkan, X11 and Wayland development packages. It downloads the SDL 2.32.10
source release, checks its SHA-256 and builds it as a static library. Podman builds this toolchain locally. Compilation
runs in a network-disabled container. The default port build is independent of this script.

The build also supplies the pipe presenter `conker-live` and the test program `conker-gbi-probe`. The port toolchain
builds the 64-bit programs in `port/build/rt64/game` and the 32-bit software reference in `port/build/rt64/software`. By
default Ninja runs four jobs. Set `RT64_JOBS` to a positive integer to control parallelism. Run the same command after
editing the presenter. Patch or toolchain recipe changes select a fresh build directory. Remove `port/build/rt64` to
discard the downloaded sources and objects. Podman manages the separate toolchain image cache.

To run the built executable on the host, use a graphical Linux session (X11 or Wayland) with GTK 3, a compatible C++
runtime and a Vulkan loader and driver supporting the RT64 shaders. The executable links
against the Ubuntu 24.04 runtime ABI.

## Source and notices

| Component | Identity | Use |
| --- | --- | --- |
| [RT64](https://github.com/rt64/rt64) | `d9817c68ffd7328cd0af383af124971489366e18` | The build applies `patches/*.patch` to the pinned upstream source (below). |
| [Plume](https://github.com/renderbag/plume) | `d890ac899e505fb30040e037a4037cdeca68f033` | RT64's gitlink pins its Vulkan backend. The build applies `plume-stencil.patch` there: the stencil view, the stencil value of a draw, the positions of the samples, the load of the depth in a pass that only reads it, the name of the card in the log, and the checks that end the game after a lost device, a failed allocation or a refused shader. |
| [DXC](https://github.com/microsoft/DirectXShaderCompiler/releases/tag/v1.8.2403.2) | `linux_dxc_2024_03_29.x86_64.tar.gz`, SHA-256 `26051824ec198854b41a481e7040ad295200774616d45698019a05b9f9cf32df` | In place of RT64's `dxc-bin` submodule, `build.sh` extracts only `dxc`, `libdxcompiler.so` and the headers, the release's LLVM/NCSA files ([LICENSE.dxc](LICENSE.dxc)). DXC is a build-time tool here: it builds SPIR-V from the patched HLSL. Nothing from it ships in the executable, and `libdxil.so` is not extracted. |
| [SDL 2](https://github.com/libsdl-org/SDL/releases/tag/release-2.32.10) | `SDL2-2.32.10.tar.gz`, SHA-256 `5f5993c530f084535c65a6879e9b26ad441169b3e25d789d83287040a9ca5165` | The Containerfile builds it without HIDAPI. The executable links it statically. |


All other required dependency revisions come from Git submodule entries in the pinned source trees. The build fetches
RT64 without file contents and keeps three paths out of its sparse checkout, so their files are never downloaded or
written, because they come from emulators: `src/contrib/mupen64plus-core`, `src/contrib/mupen64plus-win32-deps` and
`src/contrib/project64`. `patches/03-build.patch` removes the `mupen64plus-core` include path, the Windows SDL2 lines
that pointed into `mupen64plus-win32-deps`, and the `.gitmodules` entries of both. `src/contrib/project64` had no CMake
or submodule entry. RT64 and Plume use the MIT license. Their full copyright and permission notices are in
[LICENSE.rt64](LICENSE.rt64) and [LICENSE.plume](LICENSE.plume). SDL 2 uses the zlib license
([LICENSE.SDL2](LICENSE.SDL2)). The static build leaves out SDL's HIDAPI. Four other parts of SDL compiled into the
executable carry their own notices: its yuv2rgb code, under the BSD 3-clause license
([LICENSE.SDL2-yuv2rgb](LICENSE.SDL2-yuv2rgb)), and, under MIT-style licenses, `src/video/x11/edid-parse.c`
([LICENSE.SDL2-edid-parse](LICENSE.SDL2-edid-parse)), `src/events/imKStoUCS.c`
([LICENSE.SDL2-imKStoUCS](LICENSE.SDL2-imKStoUCS)) and the code generated from its Wayland protocol files
([LICENSE.SDL2-wayland-protocols](LICENSE.SDL2-wayland-protocols)). Its other third-party code in the executable is
under the zlib license or in the public domain. RT64's `src/contrib/utf8conv`, used only on Windows, is MIT-licensed
code from [GiovanniDicanio/UnicodeConversions](https://github.com/GiovanniDicanio/UnicodeConversions)
`6a7d4612cf18c62456504b2bf60b3802a1b95552` ([LICENSE.utf8conv](LICENSE.utf8conv)). Dependency sources retain their
upstream notices under the generated RT64 source tree.

### The patches

`patches/` has one patch for each topic of the port's changes of RT64. The number in the name gives the order.
`patches.sh` applies them for `build.sh` and for `package/release/build.sh`, and makes the key of the source folder.

| Patch | What it holds |
| --- | --- |
| `01-microcode` | Conker's microcode (GBI) and its vertex rules |
| `02-triangles-and-depth` | Primitive depth, raw faces, exact corners and the depth shaders |
| `03-build` | The targets of the port in RT64's CMake files, the probe and the icon |
| `04-scale-and-wide` | The scale of the targets, the wide picture and screen art |
| `05-interpolation` | The samples between two pictures and their pacing |
| `06-picture-copies` | Copies of drawn images, the tint strips and tiles without a line |
| `07-stall-log` | The log of long waits |
| `08-shadow-map` | The softening of the shadow map |
| `09-multisampling` | Anti-aliasing and supersampling |
| `10-rom-equal-tables` | Libraries left out because their tables equal bytes of the ROM |
| `11-grey-screen` | The game's greyscale of the picture |
| `12-decal-twins` | The decal test against the decal's own base face |
| `13-edge-on-faces` | The decision about edge-on faces at the end of the picture |
| `14-feedback` | The in-between pictures of the frame echo: the copies of the last two pictures, and the shader that mixes them |
| `15-texpacks` | Texture packs: the checked reader, the waits when a pack changes, the memory limit, the smaller levels. Also the new letters and menu pictures of Sharper text |
| `16-half-made` | Plume frees the parts of an object if the card has no memory for the rest. The threads that make the pipelines of the main shader start last, so a refused pipeline before them ends the start with its reason |
| `17-sliding-textures` | The place of a sliding texture in an in-between picture |
| `18-picture-area` | The scale of the picture for whole columns, and the part of it that the window shows |
| `19-own-shaders` | Own random numbers, picture output and three-point texture filter, in place of shader code that RT64 took from other places |
| `20-present-wait` | No wait for the display through VK_KHR_present_wait on NVIDIA cards under Windows, like RT64 under Linux |

Put a change into the patch of its topic. Each later patch must still apply, and `build.sh` stops if one does not. For a
new topic, add a patch with the next free number. A gap in the numbers is allowed.

`19-own-shaders` adds `ConkerTextureSampler.hlsli`, RT64's `TextureSampler.hlsli` after `08-shadow-map` and
`15-texpacks` with the port's own filter, and `patches.sh` then deletes RT64's file. So make each change of the
sampler in `19-own-shaders` too.

## Windows build

The Windows renderer and play program are cross-compiled on Linux.

```sh
port/rt64/build.sh
port/rt64/build-windows.sh
```

The second script copies the patched source of the first one and applies `rt64-windows.patch` to the copy. The Linux
build never uses that patch. The build uses llvm-mingw in the
[Windows toolchain container](../docs/building.md#the-windows-build), the Linux DXC for the shaders, and a static SDL of
the same release without HIDAPI and its Direct3D renderers. The outputs are `conker-play.exe`, `conker-gpu.dll` and
`conker-gbi-probe.exe` in `port/build/rt64`. After all tests pass, the script writes `conker-gpu.stamp` into the build
folder: the build key and the SHA-256 of the DLL. `package/windows.py` takes only a DLL that matches it.

`conker-play.exe` does not import the DLL, because Windows loads an import before `main`. The graphics driver then could
take an address that the game needs. So `main` first takes every fixed range of `port/memory.h`. Then
`src/play/gpu_win32.c` loads `conker-gpu.dll` from the program's folder. Later loads by name, such as `vulkan-1.dll`,
use only that folder and the system folder. Both files hold a hash of `inproc.h` and `side_list.h` (`interface.cmake`).
If the DLL or one of its functions is missing, or if the hashes differ, the program logs the reason and ends with status
2. The launcher then starts N64 mode. With `PORT_MEMMAP=1`, the program logs every region of its memory at the start and
again after RT64 starts. The launcher's `--trace` sets it.

The game and the DLL use different compiler flags. `tools/gpulayoutcheck.py` makes sure that both sides give the
structs of `inproc.h` and `side_list.h` the same size and field offsets. A difference stops the build.

The patch keeps Vulkan only. It leaves out the Direct3D 12 code and shaders of RT64 and Plume, and RT64 does not load
`dxil.dll` or `dxcompiler.dll`. Macro `RT64_D3D12` marks the code that is left out. `gpu.def` lists the exports.
`launcher_pipe.h` gives the ready and recording pipes their Windows form. RT64 receives the native window handle.

On Windows the window uses the display's real pixels, and Windows scales the window's size
(`SDL_HINT_WINDOWS_DPI_SCALING`).

The script stops if the DLL has other exports, or if a program needs a DLL that is not part of Windows 10. Then it runs
three tests under Wine, without a GPU. `windows_gpu.exe` tests the pipes and a start without Vulkan, which must end with
status 2 and send `E` and the reason to the launcher. That start stops when SDL makes the window, so the later setup
steps do not run. `play_start.py` starts `conker-play.exe` with no DLL, with the real DLL and with a test DLL. The test
DLL makes sure that the fixed ranges are taken before it loads. No start reaches the game.
`conker-gbi-probe.exe --groups` is the [interpreter test](#interpreter-tests). It needs `baserom.us.z64` in the
repository root. Wine has no `MALLOC_PERTURB_`, so only the Linux run fills new memory. No test of this build draws a
picture. The DLL needs Windows 10 version 1607 or later (`SetThreadDescription`).

## Display lists

Start the game with `port/tools/play --rom PATH`. The renderer consumes the same copied
[display list packet](../docs/rt64.md#the-gbi1-packet) as the pipe. The software pass draws once
per task and supplies the game's color, depth and completion messages. RT64 owns a separate copy of RAM.
It uses the software result at the end of each task to detect later CPU writes. At each retrace with a
latched buffer, the game supplies the video registers and calls RT64's `updateScreen`.
RT64 presents through its swap chain. It never writes a picture into game memory.

For the control, build the `conker-rt64` target and add `--pipe`. This sends the packet to `conker-live`.
Add `--rdp-words` to send raw RDP words over the pipe instead.
If a software draw stops, RT64 still receives the rest of the task.
Use `--renderer software` for the native framebuffer.

A draw can name a tile that has no line size. The shadow form of one character model
does this: it keeps the mip combiner of its material but sets only tile 0. Such a tile
samples a small black texture, not the texture that happens to have slot 0 of RT64's
cache (`uploadBlank` in `patches/06-picture-copies.patch`). On the N64 the fog weight of that draw is zero, so
its texel never reaches the shadow map.

The game reads its last picture again, for example for motion blur. So a new window size must not delete the color
targets. If the picture scale stays the same, RT64 keeps all targets. At a new scale, `rescaleTargets`
(`conker/rt64_conker_rescale.h`) draws each color target once into a target of the new size. This includes the shadow
map, which has the play scale too, up to 7x. Depth starts again, because the game clears it in each picture. The first
pictures after a larger scale are a little softer, because the old picture had fewer pixels. With multisampling, the
repair first resolves each old target and then draws it with the copy pipeline of the new target's sample count
(`textureCopyMS`, see [Anti-aliasing](#anti-aliasing)).

## Matrix and draw traces

To log every matrix load in RT64 play, run this from the repository root.

```sh
CONKER_MATRIX_LOG=1 port/tools/play --no-record --no-interpolation --rom PATH 2>port/build/matrices.log
```

Each `matrix` line gives the submission number, task slot, view and zero-based command
index in the flat display list. `operand` is the word in the original command. `address`
is the result of `addressOf` before the walker copies the matrix. The log gives the source
and the reason for each decision. For example, `binding` means that the segments did
not identify the expected model. A matrix without a known model stays unassigned. The trace does
not change the display list or apply matrix groups.

To log each fill rectangle, texture rectangle, scissor and projection, run

```sh
CONKER_DRAW_CENSUS=1 port/tools/play --renderer rt64 --no-record --rom PATH 2>port/build/draw.log
```

Each `draw` line gives the task, slot, buffer, view and original command address
(`pc`). The `flat` field is the zero-based command index that RT64 receives.
The `bytes` field gives the packet words in hex, with both continuations for a
texture rectangle. The `role` and `why` fields give the classification and its
evidence. If the evidence conflicts or cannot identify the draw, the role is
`unknown`. The switch controls only the log.

For a GPU-free trace of a US recording, use `port/build/rt64/game/test_side_replay`
with the ROM argument and the same replay environment as `rt64gate.py` sets in
`replay_environment`. The test compares every tag with the final command stream
and writes the same trace to standard error. Keep the replay outputs under `port/build/`.
The strict programs and `conker-play-check` do not collect these records.

The game keeps a [side list](side_list.h) for each pending task. It freezes the records
for the duration of `conker_gpu_task`. Only the game thread reads game memory.
Each matrix and draw record starts with `ConkerCommand`. A texture rectangle
uses the first command index. A projection has a matrix record and a draw
record at the same index. A dropped task has neither kind of record.

## Matrix groups and cuts

[ADR 0023, step 4](../docs/adr/0023-rt64-matrix-interpolation.md) adds a group record
for each matrix command. Free play with interpolation enabled sets the groups in
RT64's interpreter. The game's display list and clock stay unchanged.

Set `CONKER_GROUP_LOG=1` in play or in the GPU-free replay above. The replay keeps
the graphics switches off. The log enables the same matcher on the game thread.
Each `group` line gives the task, command index, view, source number from
`ConkerSource`, ID, previous command index and reason. The indices refer to the
flat display lists. A previous index of 4294967295 means that the matrix stays at
the current pose. ID zero skips every component. A fresh nonzero ID starts a new
history at this pose. The `groups` line counts matched and held loads per task.
The `group-cut` and `group-family` lines give the view or actor slot and the reason.
To compare two runs of `test_side_replay`, set `CONKER_SIDE_DIGEST=1` in both.
Compare the `digest` lines in order and compare the two oracle files byte for byte.
The digests cover task inputs, software pictures, VI registers, completions and
accepted audio buffers. They do not sample GPU output.

The matcher advances history only when the expected buffer appears. It compares
complete keys within one logical swap target. The viewport, player and pass
separate views. The two physical buffers can alternate. A cut assigns fresh IDs
to the affected view or actor family. Repeated model IDs pair in submission order.
Repeated camera setups share the first projection. A conflict holds the draw.
The sky record contains a rotation only if its product with the lens reproduces
the fixed matrix. The renderer keeps the original combined matrix for the endpoint.

A reflected attachment can use one sibling's vertices and another sibling's
matrices. Its key includes both paths to the actor and the lifetimes of the
animation blocks on those paths. If a group command is out of order or the
matrix stack overflows or underflows, the interpreter logs the error and
ignores the remaining groups. The projection returns to AUTO and the next task
starts with an empty stack. The play test fails on
`Conker: holding task at matrix`. Only the synthetic error cases in the
interpreter test expect this line.

### Motion limits

Set `CONKER_MOTION_LOG=1` and `CONKER_GROUP_LOG=1` on `test_side_replay`.
The US sample covers w3, b1, brt and the first 22,904 STATE records of
hoverboard (22,883 tasks). Divide each step by the current task's raw field
count. A gap outside one to six fields restarts history.

For root yaw, compare the same actor lifetime in consecutive tasks. The last
field of each `root` line gives `theta` in degrees, the yaw that
`actor_buildRootMatrix` uses. Take the shorter arc across zero. These samples
include cuts, so the peaks also show the jumps that the matcher can reject.

| Route | 99.9th percentile (degrees per field) | Peak (degrees per field) |
| --- | ---: | ---: |
| w3 | 10.55 | 21.43 |
| b1 | 10.55 | 87.63 |
| brt | 10.55 | 39.51 |
| hoverboard | 5.63 | 89.30 |

The 22.5-degree limit leaves room above the 99.9th percentile. Larger turns
hold the actor and its attachments for one step. A fast continuous turn can
also trigger this rule. At brt task 4,761, actor 0 turns 24.19 degrees per
field without a camera cut.

### Continuous camera motion

Exclude pairs with a view reset in the `group-cut` log. On hoverboard the eye
moved up to 53.72 units per field and the look direction turned up to 10.73
degrees per field. At task 7,181 the eye moved 60.15 units per field, but
the eight-field gap reset history. Root travel reached 53.57 units per field
at the 99.9th percentile across consecutive poses of the same lifetime. Both
travel limits are 64 units per field.

For the lens, take the larger absolute change in horizontal and vertical field
of view. Without camera wobble, the largest continuous step was 0.60 degrees
per field. With wobble it was 1.13 at hoverboard task 3,680. The 1.25-degree
limit allows both and leaves a margin of 0.12 degrees per field.

### Shake

The look direction misses roll. The matcher compares all three axes of the
final view matrix after shake and breathing. It divides out the axis lengths
and allows 12 degrees per field. A separate probe read `gCameraOffsets[0]`
and the copied view matrix at each task. On hoverboard, 1,548 continuous
pairs had a nonzero offset in either picture. The largest axis turn was
7.39 degrees per field in those pairs and 10.73 in the 21,191 other pairs.

The sample did not exercise the separate camera shake tables. In the synthetic
`play_side` test, a 10-degree roll and its return each take one field and both
match. A half-turn with the same look direction cuts the view.

### Known cuts

At hoverboard tasks 8,850 and 13,037 the horizontal field of view changed
from 60.6 to 80.6 degrees in two fields. Both steps followed a level change
and a task that used a CPU surface. The matcher already reports `task-gap`
there. These 10-degree steps describe a transition, so they do not set the
limit for a continuous zoom. At b1 task 1,826 the scene starts and a root
turns 87.63 degrees per field. The scene cut resets the whole view.

### Interpreter tests

After `port/rt64/build.sh`, run the interpreter tests without a Vulkan device.

```sh
MALLOC_PERTURB_=254 port/build/rt64/conker-gbi-probe --groups baserom.us.z64
```

The test runs all four US builds and reads the matched transform indices from RT64's frame map. With two workloads, then
one, then one, the second picture starts a new history and the third matches against it. The last line must be "all
groups cases passed". On Linux it also runs `Renderer::live`, the code for the menu rows that change at once, with a
stand-in for the card, and `exit()` calls during play (`live_probe.cpp`). Without the US ROM or with an unknown option,
the probe ends with status 2. Without options it reads tasks from standard input. `port/tools/rt64gate.py` runs the
probe before the replays, with the call tests of `port/tests/test_rt64_probe.py`. The probe also runs as part of
`port/rt64/conker/test/run.sh` when available. `MALLOC_PERTURB_=254` fills new memory with a nonzero byte, so a workload
field that the sample queue never sets fails the test. Keep it in both commands.

## Sample geometry

[ADR 0023, step 5](../docs/adr/0023-rt64-matrix-interpolation.md#how-rt64-draws-an-intermediate-picture)
builds geometry for a point between two pictures. When interpolation is on,
the renderer copies the flat task and its payload before the game releases
them. Each vertex load records the indices of its world and camera transforms.
The packet preserves the original triangles, even those that clip away, and
the order of viewport, lighting, texture and vertex edits.

The renderer keeps both tasks alive until [`SamplePair`](conker/rt64_conker_sample.h)
finishes the last sample. The interpreter of the samples walks
the packets in CPU memory and stops before the final sync. RT64 matches the
groups and interpolates the model, camera and lens. A singular matrix or a
change of handedness holds that transform at its current value. The log
line `transforms held` counts them. Almost all are parts that the game hides
with a scale of zero. A small effect with a scale below about 0.005 also
counts as singular, so it moves at the game's own rate.

The sample walks the current packet again. It keeps the shade and texture
coordinates that the first walk of the packet made, and projects each vertex
once at the new pose. The existing six planes and `triangleDepth` rebuild the
clipped faces, corner copies and depth deltas. Weight 1 uses the original
fixed matrices. If the walk fails, `build` returns no mesh and the caller
keeps the complete current picture.

The `--groups` test above compares the weight 1 mesh with a draw that uses
no groups. It also tests motion, sky rotation, a face that crosses the near
plane, shared corners with different depths, a decal and ordered vertex edits.

RT64 names its copies of drawn images with numbers that start again in each
packet walk, so one number can mean two different images in two pictures. The
Conker groups skip RT64's tile matching, and the test checks that such draws
keep the image and the tile of the current picture. The render thread never
matches frames in interpolated play (`port/tests/test_rt64_present_fence.py`).

### World sprites

The game projects bees, dust, smoke and sparkles on the CPU and draws them as rectangles. `port/src/play/play_sprites.c`
records their world positions, and `conker/rt64_conker_sprite.h` gives each in-between picture new words for their
depth and rectangle ([ADR 0023](../docs/adr/0023-rt64-matrix-interpolation.md#world-sprites)). Both sides use the rule
in `sprite_rule.h`, and `side_list.h` has the records. `CONKER_SAMPLE_LOG=1` prints a `Conker sprites` line with the
number of moved, new, jumped and held sprites of each in-between picture. With `CONKER_SPRITES_HELD=1` all sprites
hold, for a comparison.

### Worker threads

Worker threads walk the in-between pictures of a picture before their ticks.
The renderer starts `clamp(processors - 2, 1, 4)` workers. Set `CONKER_SAMPLE_WORKERS` to a number
from 0 to 8 to force the count. With 0, each in-between picture walks on the
video thread at its tick, as before.

After `prepare`, the video thread computes the poses of the next ticks and
gives each tick to an idle worker. A worker keeps the RAM, the queue and the
`State` of its walk until the video thread uploads the walk at its tick, in
tick order. The upload moves the walked CPU data into the live slot of the
workload queue. The slot keeps its GPU buffers. If a walk failed or is not
finished at its tick, the video thread walks that tick itself. A late walk
ends on its own reference to the task, and nothing uses its result. A worker
also walks the current task for `prepare` while the endpoint walks. `prepare`
waits at most 20 ms for that walk, and then walks the task itself.

The stock reset of the Conker GBI, `GBI_EXTENDED::Map` and the segment tables are set up once
for all threads (`patches/01-microcode.patch`). The `--groups` test compares the walks of 1,
2, 4 and 8 workers with the walks on the caller, byte for byte, and plants a
late walk, a failed walk and a late early walk.

## Display timing

[ADR 0023, step 6](../docs/adr/0023-rt64-matrix-interpolation.md#two-clocks)
uses the in-process queues in free play. With interpolation off, the renderer
still takes one call at a time and uses RT64's Original rate. With it on, the
game hands the video thread copies of up to eight calls. The video thread
holds a swap task until the VI selects a new picture. It submits intervening
work in order. A repeated field extends the interval.

RT64 uses the Display rate. Each US field adds the display rate in units
of 1/60 of a display tick. The clock carries the remainder into the next
interval. With a frame rate setting, the clock steps k display ticks
(60 k units) from one shown picture to the next, and the remainder is
taken modulo that step. At 240 Hz and 60 fps, a two-field gap gives
weights 1/2 and 1. Each interval starts at its latch. After a shorter field gap it
starts at the previous endpoint. The designed start is as
many fields after the latch as the previous interval overlaps it. The interval keeps the
previous endpoint while that endpoint is at most 2 ms after the designed start. A later
endpoint comes from a late previous latch, and the interval then starts at the designed
start. If the previous endpoint has passed (a host stall), the overlap is gone and the
interval starts at its latch. Without an overlap, an endpoint within 2 ms after the latch keeps the intervals
back to back. A later endpoint comes from a late latch, and the clock drops that
lateness: it does not delay the pictures after it. While no latch is more
than 2 ms late, each interval starts at the previous endpoint or later. When the clock
drops a lateness, an interval can start before the previous endpoint, by up to that
lateness. Rarely it starts even before the previous interval's start: a short-gap latch
inside an overlap whose dropped lateness is longer than that interval's span (24 of
200,000 simulated latches with mixed gaps, none with steady 2-field gaps). No picture
shows out of order, because the video thread waits for each present and skips the
in-between pictures that expired. The only effect is those skipped in-between pictures.
At 120 Hz, a two-field gap gives weights 1/4, 1/2, 3/4 and 1.
The video thread waits for the second picture before it builds any samples.
A sample repeats the cache time of its picture, so the number of samples does not
change how long RT64 keeps a texture, except for a texture that only a sample uses
(about 2% of the samples on the w3 route).
The game does not draw every pixel of a picture. An undrawn pixel keeps the old
picture of its color slot. With interpolation on, the workload queue copies the slot
before the real picture draws, and each sample starts from that copy
(`conker/rt64_conker_start.h`). In a task that draws to both slots, only the first one
gets a copy. A sample starts from black if its first slot is not the copied one, or if
the size, the format or the number of samples per pixel differs.
The workload queue renders each sample once to targets of its own. The present
queue waits for its deadline. The workload queue skips expired draws. If the
sample expires after the present queue acquires an image, the next draw
overwrites that image. A resize cancels the remaining samples. Only the next
real draw can replace the old targets, so the pending endpoint stays available.
The real picture remains available for later reads even when no tick falls on it.

World sprites move (see above). HUD animation and saved effects advance at
game rate. A cut, an unproved match or a read from an earlier picture keeps the
current pose. Look for `Conker hold` for a whole picture and use `CONKER_GROUP_LOG=1` for
individual views and draws. A pause, resize, stall or unknown display rate
restarts the clock.

A picture has the time from its tick to the next one. In a slow scene, each picture needs longer than that. All of
them were then finished just too late and thrown away, and the display fell to the 30 pictures a second of the game
itself. So after one late picture, the next ones show until the next picture of the game is due, also if they are late
(`SlowScene` in `conker/rt64_conker_pace.h`). After an interval with two late pictures, the next interval shows late
pictures from the start, also if it is a calm one. The first late picture of a calm scene is still thrown away. A late
picture does not replace the game's own one. If an interval has only one in-between picture, as at 60 Hz or with a frame
rate of 60, no other one comes after a late one, so a heavy scene still falls to 30 there.

The display shows one picture for each refresh, and the others wait in line. A late picture takes the refresh of the
next one. If all of them showed, each later picture could come one refresh later. So if each refresh has a picture, two
rules keep the line short:

- After a late picture that shows, play leaves out the next one.
- Until an interval had two late pictures, a late picture shows only if it is ready one refresh before the interval ends.

At a frame rate below the display rate, the line gets free refreshes anyway, and these rules do not apply. On a computer
that is fast enough, no picture is late, so none is left out.

After one stall, a picture can still stay in this line. Then each later picture shows one refresh late, also on a fast
computer, until the line gets a refresh without a new picture. The program cannot see the line. Without late pictures
(`CONKER_SHOW_LATE=0`), this fault comes about as often. If the driver waits after the present call, it then comes less
often, but only on computers that lose pictures in calm play too. The test `probeSlowScene` in
`conker/test/pace_cases.h` has a model of the line with two and three images. It compares the two ways.

The present thread waits for the time of a picture with `waitUntil` (`conker/rt64_conker_wait.h`). On Windows this is the
high-resolution timer. It ends about 1 ms late. The ordinary wait of Windows does so only while a program asks for the
short system tick, as SDL does. Without the short tick, it ends about 14 ms late. If there is no such timer, the ordinary
wait stays.

Most displays do not run at a whole number of Hz, and Windows gives the rate only roughly. A display that Windows calls
240 Hz ran at 239.893 Hz. If the port counts with 240, the pictures move slowly against the refreshes, and about every 9 s
they meet. Then a small delay decides which refresh a picture gets. On Windows a burst of 8 to 45 pictures was lost each time.
So on Windows a thread waits for each refresh with `IDXGIOutput::WaitForVBlank` and draws a line through the times
(`conker/rt64_conker_refresh.h`). The display clock then moves the pictures of each interval onto the refreshes
(`Refreshes` in `conker/rt64_conker_clock.h`), so each one is due at the same place between two refreshes. The game and the
sound keep their exact time. So once in each 9 s at 239.893 Hz, one refresh has no new picture or one picture is left out.
With a lower frame rate setting no picture is left out, because the display has free refreshes. Then one picture stays one
refresh longer or shorter. No picture is due more than a tenth of a refresh earlier than without a
measurement, because a slow card needs that time.

Two measured facts decide this place (Radeon RX 9070 XT, 240 Hz, the gargoyle bridge):

- The first picture after a latch needs about 4 ms. If it is due earlier, it is late, and then one or two of the eight
  pictures are lost. So the first picture is due about 4.2 ms after its latch or later (a tenth of a refresh less is
  possible, and above about 476 Hz it can be earlier). At 240 Hz, pictures are due about 3 ms later than with whole Hz. The
  late look still takes the newest input.
- The driver gives an image back 1.15 ms after a refresh. If pictures expire near this moment, a small delay loses them. So
  above 217 Hz a picture is due 0.35 refreshes before its refresh. At up to 217 Hz, and with each lower frame rate setting, it
  is due 0.9 refreshes before. At 60, 120 and 180 Hz with each refresh it is due 0.5 refreshes before. Only this one card gave
  these values. At 360 Hz with a lower frame rate setting, 0.9 refreshes are 2.5 ms, and that can be too near for some drivers.

In the model, the mean time from the moment of a picture to the screen changes like this, with a picture for each refresh:

| Display | Whole Hz | Measured |
| --- | --- | --- |
| 59.9504 Hz | 32.2 ms | 18.4 ms |
| 60 Hz | 10.0 ms | 16.7 ms |
| 119.877 Hz | 18.5 ms | 9.2 ms |
| 120 Hz | 5.0 ms | 8.3 ms |
| 143.856 Hz | 10.7 ms | 13.3 ms |
| 144 Hz | 5.6 ms | 12.5 ms |
| 239.893 Hz | 8.9 ms | 8.2 ms |
| 240 Hz | 3.3 ms | 7.5 ms |

If the times are not even, the clock counts with a whole number of Hz, as on Linux. After a measurement this is the whole
number nearest to it, for example 144 for a display that Windows calls 143 Hz. With a variable refresh rate the
refreshes can follow the pictures, and then the measurement can start and fail a few times. After each failure it waits
longer, from 10 seconds to 10 minutes. The
line `RT64 display timing` of the play log shows the measured rate. `conker/test/refresh_model.sh` compares the two ways on a
model of the display, and `probeRefreshes` tests the measurement.

For tests, variables turn these parts off. The line `RT64 play options` of the play log shows the first two.

- `CONKER_SHOW_LATE=0`: a late picture never shows, and none is left out for the line.
- `CONKER_FINE_TIMER=0`: Windows uses the ordinary wait. Other systems have no other wait.
- `CONKER_TRUE_REFRESH=0`: Windows does not measure the refreshes.
- `CONKER_REFRESH_LEAD`: a picture is due so many refreshes before the one that shows it, for example `0.5`. With `scan`, the
  value changes every 20 seconds. The lines `LATE refresh` of a log with `CONKER_LATE_LOG=1` show it. The lines `LATE place`
  show when the first picture of each interval was due after its latch, and when its walk was done.

[ADR 0023, answer 4](../docs/adr/0023-rt64-matrix-interpolation.md#answers-2026-12-16)
uses the current picture for a hold. If task 418 reads an earlier picture,
show task 418 at weight 1. Do not present task 417 again. Under
[Two clocks](../docs/adr/0023-rt64-matrix-interpolation.md#two-clocks),
repeated fields extend the same picture. The CPU can still change its pixels
before the next swap. The probe logs that change as `Conker cpu-update`
with the field of the last swap. The play test compares those GPU hashes in
order between runs. It rejects a second endpoint even after a hold.

The `--groups` probe tests 60, 120 and 144 Hz with a simulated clock. It
also tests ordered poses and cuts at both aspects. For a separate GPU test,
set the same `CONKER_GATE_JOBS` and `CONKER_GATE_REFS_ROOT` as for
`rt64gate.py`. Use a fresh output directory on a machine with a display.

```sh
python3 -B port/tests/interpolation_play.py w3 -j 1 --out port/build/sample-play
```

This test feeds controller samples to a hidden play window. At each aspect,
it compares STATE, game reads, audio and the save with interpolation off and
on. For each successful visible present, the probe reads back the GPU color
target that RT64 selected and logs its RGB hash. The test requires ordered,
finite camera and actor poses with nonblack samples that differ from the
original picture. Every visible cut must show only the original destination
with the same hash. Every other original picture must also equal the picture
of the run with interpolation off. For this comparison, the probe waits until
RT64 compiled the shaders of a picture. Without the wait, RT64 can draw it with
its general shader, which can round a pixel differently. An original picture that
was not presented is also an error. If samples replaced a late original, the test
repeats the run once. The test also sets the flags for a resize and for new targets
during a scratch present. It requires the same result for that endpoint. The window stays
at its original size so both runs use the same pixel grid.

The read log records `task` at submission and `done` when the event loop
posts the display processor's completion. In free play, `port_beforeRecv`
exits at the final STATE. The event loop can still have one task pending.
The test allows this only for a task that starts in the last logic frame
with no later retrace. All earlier completions must match their task numbers
in order. Both runs must match byte for byte in `reads.bin`, and RT64 must
finish every submitted task before shutdown.

## Frame comparison

ADR 0020 makes the software rasterizer the oracle of RT64 mode. Its first test compares each shown frame of a
recorded segment: the software core's frame, and RT64's frame at 1x, with the original aspect and no interpolation.
The bar is "no artifacts, not exact pixels". So the comparison reports regions over a threshold for a person to judge.

The default comparison runs the same 64-bit game (`conker-play-check`) twice with the play walker.
It runs in process first and then over the pipe in `OUT/pipe`. Both runs use GBI.
For a third replay in `OUT/software`, the harness runs the 64-bit software game with the same observers.
All three runs use the same game objects. To measure differences between the 32-bit and 64-bit builds,
use `--software-game port/build/rt64/software/conker-reads` in a separate run.

- The harness compares the task numbers and hashes of the copied inputs in `tasks.tsv`.
  It compares the ordered records in `reads.bin` for fields, task completions, accepted audio buffers
  and framebuffer reads. To compare the logs again, run
  `python3 port/tools/rt64compare.py reads OUT/software/reads.bin OUT/reads.bin`.
  Only test programs link these observers.
- At each buffer swap, the game supplies the software frame and flags for CPU writes, software stops
  and dropped tasks. The pipe skips later CPU edits to the picture. In process, RT64 can apply these edits.
- With `CONKER_LIVE_COMPARE` set to a folder, the renderer draws at 1x into a hidden window, reads its color target back
  and compares it with the software frame in tiles of 8 × 8 pixels (`live_compare.h`). A tile score is the largest
  difference of the mean red, green or blue, 0 to 255. A frame is over when 3 connected tiles reach the threshold,
  or one tile reaches twice the threshold.
- A pipe limit stops the run. In RDP comparison without `--play`, a tile load without a GPU surface drops its task.
  RT64 gets a full sync alone. The harness reports the lost task and continues.
- `port/tools/rt64compare.py` starts each replay, watches for a crash or a hang, compares the game state with
  `orccompare.py`, and writes the report. Crashes, hangs, missing frames, black frames and the play mode's first
  stop are hard findings. Other episodes are labelled `cpu` (expected in pipe mode), `stopped` (the reference frame
  is incomplete), `dropped` (a task that RT64 did not draw) or `unexplained`. `reused` is only in runs of older builds.

Run one segment from the repository root.

```sh
port/rt64/build.sh
python3 port/tools/rt64compare.py run --ref REF_DIR --out port/build/rt64compare/SEGMENT
python3 port/tools/rt64compare.py report port/build/rt64compare/SEGMENT --threshold 48
```

Use `--handoff inproc` or `--handoff pipe` for just one path. For the original pipe comparison, build the program with
`PORT_RT64_COMPARE=ON` as described in `port/tools/rt64compare.py`. Use `--feed gbi` or `--feed rdp` for one run. With
`--feed both`, the harness runs GBI first. It repeats the same replay in `OUT/rdp` and appends that report to the first
one. Use `--play` to run the play walker through software stops. A walker error, a failed pipe load or a missing surface
ends play with status 2. Use `--scale 2` to render at twice the resolution. The companion averages each 2 × 2 block
before it compares the frames. Before the first task the picture comes from the CPU. RT64 uploads it at its native size,
so the game process compares it at 1x. With `--scale both`, it runs at 1x first and repeats at 2x under `OUT/2x`. Add
`--save-states FIRST LAST` for each inclusive range of STATE records to inspect. The companion saves pairs of images
under `states/` even when the score stays below the threshold.

`REF_DIR` is a reference folder (`reference-prefix.orc`, `audio.bin`, `calls.bin`, `seed.eep`, and
`heap-refusals.bin` where the segment has one). The run needs a Vulkan device and a desktop session (X11 or
Wayland). Both GPU paths draw into a hidden window because SDL has no Vulkan in the offscreen driver.
The output folder holds `report.md`, `episodes.tsv`, `frames.tsv` (one row per shown
frame), `grids.bin` (tile scores for a new report with another threshold) and PNG panels of the worst frames in
`saved/`. These are captures of game frames: never commit them. The header of `rt64compare.py` lists every option.
