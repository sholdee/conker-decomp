---
status: accepted (2026-12-13)
---
# RT64 is the GPU renderer, beside the software core

Amended on 2026-12-14: RT64 work that does not need the in-process HLE seam starts now. It has three parts. The first is
the dependency cleanup. The second is the Conker GBI for microcode builds 1 and 5, with the loader patch to the port's
memory layout. The third is the frame-comparison harness against the software core (oracle plan, step 1). Interpolation
and widescreen need the HLE seam inside the game's process. They wait for the 64-bit build, because the game builds with
`-m32` until then ([ADR 0021](0021-phase6-64bit-plan.md)).

Amended on 2026-12-16: the interpolation and widescreen work starts now. Since that day RT64 walks the Conker GBI
display lists in play. The port feeds them through the pipe (`port/docs/rt64.md`). Both features need
the renderer inside the game's process. ADR 0023 (interpolation) and ADR 0024 (widescreen) move RT64 there first, and
keep the pipe as a control. Version 1 has both features in RT64 play. Interpolation is on by default. Widescreen is off
by default and has a menu switch.

ADR 0006 made a GPU renderer a later feature. ADR 0018 made RT64 an optional Linux play mode in a separate Vulkan
process, fed with raw RDP words. RT64 is an MIT-licensed N64 renderer for Vulkan, D3D12 and Metal. RT64 is the port's
GPU renderer (2026-12-13), and the port builds no GPU renderer of its own. The verified software rasterizer stays the
oracle and the strict renderer.

## Decision

- RT64 is the GPU renderer. The changes for this game are in this repository and keep RT64's MIT notice. They are not
  offered to the RT64 project.
- RT64 mode must have matrix frame interpolation for high refresh rates, widescreen, and the window's native
  resolution in a window or full screen.
- The bar for RT64 mode: the picture can differ from the original, but RT64 must draw everything, without artifacts and
  without a crash.
- Clean-room exception: RT64's own source may be used, read and changed, for the GPU renderer only. Every other source
  rule stays.

- Each RT64 dependency is license-checked. A dependency that comes from an
  emulator or a recompilation needs a decision of its own.
- RT64 work that does not need the in-process HLE seam starts now (2026-12-14). It is the dependency cleanup,
  the Conker GBI for microcode builds 1 and 5 with its loader patch, and the frame-comparison harness against the
  software core. The work that needs the seam, interpolation and widescreen, starts on 2026-12-16. Both
  features first need RT64 inside the game's process. ADR 0023 and ADR 0024, accepted on 2026-12-16, plan the work.
- The design is the hybrid (next section). Widescreen culling is opt-in. There is no timing run for now. A person who
  plays judges the speed.
- Defaults in RT64 play (2026-12-16): interpolation is on by default. This is a dated exception to the rule
  that each added feature is off by default. Widescreen is off by default and has a menu
  switch, because the wider view changes game behaviour.
- Strict replay, the comparisons and N64 mode always have interpolation and widescreen off. The strict build also has
  native resolution off.

## The hybrid

The software core is the port's verified display-list walker and software rasterizer. In the hybrid, the software
core still draws every frame into the game's RDRAM, colour and depth, as in the strict build. This keeps game RDRAM
exact. RT64 draws the same display lists a second time on the GPU, only for the picture that the player sees. The
game reads rendered memory in depth samples, the sniper lens, screen effects and the pause blur. Each of these reads
gets the exact strict-build values, so game state equals the strict build. RT64 never writes game memory. The
alternative was that RT64 copies its own output back for the game's reads. That copy is not bit-exact, and it costs
a second render for each task that the game reads.

- Seam: after the 64-bit build, RT64 runs in the game's process at the HLE seam. HLE (high-level emulation) means that
  RT64 walks the game's display list itself, here with a Conker GBI. The port calls `loadUCodeGBI` and
  `processDisplayLists(..., true)` at each graphics task, beside the software core, and `updateScreen` at the buffer
  swap. The raw RDP pipe of ADR 0018 cannot give interpolation or widescreen. That pipe stays until the HLE seam works.
- RT64 runs with render to RAM off (`src/hle/rt64_state.cpp:822-823`). A code search then finds no RT64 write to
  RDRAM. The game gets its done message from the software core, not from RT64's interrupt.
- A patch of RT64 is needed from the start. At each buffer swap, RT64 compares the shown framebuffer in RDRAM
  with its last hash and shows any change at 1x (`src/hle/rt64_state.cpp:1906-1933`). With render to RAM off, the
  software core's frame counts as such a change every frame. The patch gives RT64 the software core's frame as the
  baseline, so only later CPU changes differ. This is read from the code, not measured.
- Effects that the RDP alone makes (frame echo, tint) use RT64's own GPU copy, at native resolution. Images that
  the CPU changed reach RT64 from the software core's RDRAM. A change of the shown frame (sniper lens, greyscale,
  mosaic) goes in at the swap, through the patch. A change of gZBuffer or gScreenCopy between two tasks (the pause
  blur) goes in through the handoff. Until a task draws into that surface again, a load from it reads the
  software's bytes. The task's payload carries them (`port_liveLoadAddress`, test `play_surfaces`). They
  stay at 1x inside a native frame for now. If greyscale looks poor, it is the first candidate for a GPU redraw.
  In wide play the software draws the wide camera into the original 292 columns (ADR 0024), so its copy holds the
  whole wide picture, narrowed. RT64 stretches a rectangle from its own copy to the whole width (a tile copy), but
  would put a rectangle from the software's copy into the 4:3 middle. So each rectangle onto the screen that reads
  the software's copy gets a stretch anchor in the side list, and RT64 draws it with rect aspect STRETCH
  (`port_liveRect`, `wide_hudResolve`). The copy's black
  edge columns land on the black edges of the wide picture, and the blur darkens the next four columns, as at 4:3.
  The rectangles keep the game's words, and at 4:3 no rectangle gets an anchor.
- The CPU can also change a framebuffer before a task draws into it, for example at a level change. The task's
  software result then already holds the change, so the buffer swap sees no difference. The pixels that the task
  does not draw, such as the columns outside the scissor, would keep RT64's old picture. So at each task start, the
  handoff compares each framebuffer with the last software result of a task that drew into it. If they differ and
  the task draws into that framebuffer, the handoff sends its bytes from before the task (`conker_gpu_write`).
  RT64 takes them as a change at 1x before it draws the task.
- Sync: the game reads rendered memory in five places: the task-done
  message (flare depths), the scheduler before the swap (screen effects), `camera_scanZRow`, the probe read and
  `screen_blurImage`. The game can start a frame before an earlier task's done message, so the last three are
  separate waits. At each, the port waits until the software core finishes every started task. The port also
  delivers each done message at the same place in the message order as the strict build. The first version runs
  the software core at task start, as the strict build does. A thread comes later as a measured step.
- No draw skips the software pass. The pause blur can read any frame's colour.
- Memory layout: RT64 reads RDRAM as an emulator stores it. The port's patch changes RT64's memory loaders to the
  port's data layout. The other way, a swapped shadow of the memory
  that a task uses, costs a copy for each task.

Risks of the hybrid:
- Two full renders per frame.
- A change of the done-message order, or a missed wait, makes game state drift from the strict build.
- A threaded software core can expose game writes to data that a running task still reads.
- CPU effects look 1x inside a native frame.
- The baseline patch is new code of the port in RT64's framebuffer tracking.

## Microcode

RT64 has no GBI for Conker's Rare builds of F3DEX2. The port's Conker GBI must cover builds 0, 1, 4 and 5. It must
follow rules 1 to 8 of `docs/formats/gfx-ucode.md`. The reference for these rules is the game's own microcode. A test
runs the four builds on the RSP and compares each vertex with the GBI (`port/rt64/conker/test`). The software core does
not have rule 7 yet, so it differs from the microcode on builds 1 and 5 (levels 14, 38 and 52). The core's rule 7 gap is
a separate fix. The frame-by-frame match against the software core on the recorded segments (oracle plan, step 1) stays
the acceptance test of the whole renderer. Where the software core and the microcode differ, the microcode decides.

## Placement and dependencies

- The Conker GBI and the patches are in this repository under `port/rt64/`, with RT64's MIT notice
  (`port/rt64/LICENSE.rt64`). `port/rt64/build.sh` fetches RT64's source at a pinned commit.
- The port's patch drops `mupen64plus-core`, `mupen64plus-win32-deps` and `src/contrib/project64`. All three come
  from emulators. `port/rt64/build.sh` never downloads
  them (a blobless fetch and a sparse checkout). The patch removes the `mupen64plus-core` include path, the Windows
  SDL2 lines that pointed into `mupen64plus-win32-deps`, and the `.gitmodules` entries of both. `src/contrib/project64`
  had no CMake or submodule entry.
- SDL2 comes from its own release, not from the `mupen64plus-win32-deps` bundle: SDL 2.32.10, pinned by SHA-256 in
  `port/rt64/Containerfile` and linked statically, with HIDAPI off.
- `utf8conv` is MIT-licensed (`port/rt64/LICENSE.utf8conv`).
- DXC on Linux: `build.sh` takes Microsoft's v1.8.2403.2 Linux release, pinned by SHA-256, in place of `dxc-bin`, and
  extracts only its LLVM/NCSA files (`port/rt64/LICENSE.dxc`). DXC is a build-time tool there. Nothing from it ships,
  and `libdxil.so` is not extracted.
- Open question for Windows on the date of this decision: D3D12 needs Microsoft's proprietary `dxil.dll`. A Vulkan-only
  Windows build would need a patch, because stock RT64 loads `dxil.dll` and `dxcompiler.dll` on Win64 whichever API
  runs. Note of 2026-12-25: the Windows build is Vulkan-only, with that patch
  ([the Windows build](../../rt64/README.md#windows-build)).
- RT64 is part of the play build only. The strict build, its replays and `port/ci.sh` do not link it and need no GPU.

## Features

- Interpolation: RT64's present queue makes the frames between game frames. Draws need stable matrix IDs
  (`gEXMatrixGroup`). The tags come from a side list in port code. The game source stays untouched. Tags in the game
  source would be counted port edits. Interpolation is on by default in RT64 play (2026-12-16).
- Widescreen: RT64's `Expand` aspect on the HLE seam, rectangle and scissor alignment for 2D draws, and a wider
  game view. The wider view changes game behaviour, so it is an opt-in play setting. It is off by default and has a
  menu switch (2026-12-16). Flare behaviour at the sides is tested, and each fault found there is fixed.
- Strict replay, the comparisons and N64 mode always have both features off.
- Native resolution: RT64's window integer scale or manual resolution, presented through RT64's own swap chain in
  a window or full screen.

## Separation of the strict build

The strict build compiles no RT64 code, no extended-GBI tags and no change to the view. Its memory, frames and samples
stay as the strict replays measure them. Play-build options that change game behaviour (the wider view) are off by
default and are named as such in the menu.

## Oracle plan

The software rasterizer is the oracle for RT64 mode:
1. Frame comparison on recorded segments: run a segment with the software core and RT64 at 1x, original aspect,
   no interpolation, and compare each shown frame. The bar is no artifacts, not exact pixels, so the comparison
   reports regions over a threshold for a person to judge.
2. Mode inventory: every othermode, combiner and tile form that the segments use. The surveys of that date hold 129
distinct tuples, but not a census of every draw. One census run that records every draw comes first.
3. Framebuffer-read map: the 10 game places that read rendered memory. In
   the hybrid, a test checks that game memory equals the strict build at each of them.

## Consequences

- ADR 0006: the GPU renderer is RT64, a third-party renderer under the exception above. The software rasterizer
  stays the version 1 oracle.
- ADR 0018: the separate Vulkan process and the raw RDP pipe stay until the HLE seam works in the game's process.
- The clean-room rules ([CONTRIBUTING.md](../../CONTRIBUTING.md)) get this exception. In RT64's tree,
  `src/contrib/mupen64plus-core`, `src/contrib/project64` and `src/contrib/mupen64plus-win32-deps` stay closed.

