# fidelity: compare the explorer's renderer with the real game

Conker Explorer (`viewer/`) draws the models and levels of the ROM with its own renderer. This tool
measures how close its pictures are to the pictures of the real game. It has two parts:

1. `tools/fidelity/fidelity.sh` boots a test ROM in a reference emulator. The emulator runs the game's own
   graphics microcode and a software copy of the console's rasterizer. For each scene the script saves the
   frame that the game drew, and a copy of the console's memory at that moment.
2. `viewer/scripts/fidelity/run.ts` reads the camera, the lights and the colours of each scene from that
   memory copy. It renders the same asset in the explorer with the same camera. Then it compares the two
   pictures and writes the numbers.

The frames, the memory copies and the test ROM are game data. They stay in the output directory
(`build/fidelity` by default, which git ignores). The repository holds only the scripts, the scene list and
the table of numbers ([results.tsv](results.tsv)).

## What it needs

- What `tools/dyntrace/dyntrace.sh` needs: your US ROM at `baserom.us.z64`, the submodules, Podman or
  Docker, and the toolchain image (`conker`, or set `TOOLCHAIN_IMAGE`).
- Network access for the first run. The script builds the emulator image `conker-emu-fidelity` from
  `Containerfile`, which downloads three source archives and one release bundle. Each download has a
  pinned sha256.
- For the second part: Node, and the `node_modules` of `viewer/` (Vite and Playwright with its Chromium).

## How to run it

```sh
tools/fidelity/fidelity.sh                       # build the test ROM, capture every run of scenes.json
cd viewer
scripts/heavy.sh node scripts/fidelity/run.ts --results ../tools/fidelity/results.tsv
```

The first command takes about 3 minutes for the ROM and about 20 seconds for each run (eight runs, three
at a time: about one minute). The second command takes about 3 minutes. It prints the table and writes it
to `--results`.
Its pictures go to `build/fidelity/compare/<scene>/`, or to the directory that `--out` names:

| File | Contents |
| --- | --- |
| `reference.png` | the game's frame |
| `mask.png` | the pixels that the comparison uses (white) |
| `explorer-<variant>.png` | the explorer's render, grey where it drew nothing |
| `heat-<variant>.png` | the difference: black is equal, white is a difference of 96 or more |
| `panel-<variant>.png` | the three pictures side by side, twice the size |
| `info.json` | the state that the game gave the RSP for the scene (numbers only) |

`build/fidelity/compare/materials.tsv` has the error of each material, and `features.tsv` the error of
each pipeline feature (see "How to read the numbers").

Useful options:

- `fidelity.sh --reuse` keeps the test ROM of an earlier run. `fidelity.sh L6 L4` captures only these runs.
- `run.ts --only L6-level,L6-conker` renders only these scenes.
- `run.ts --offset 0,0` renders without the quarter-pixel shift that is the default ("Findings", item 7).

## The reference emulator

The emulator must run the game's real graphics microcode on an emulated RSP (low-level emulation), and it
must draw the RDP commands that come out of it with a rasterizer that follows the hardware. A high-level
video plugin (Rice in `tools/dyntrace`, GLideN64) interprets the display list itself. It has its own idea
of Rare's microcode, so its pictures are not a reference. The candidates:

| Candidate | Accuracy | Headless in a container | Speed | Licence |
| --- | --- | --- | --- | --- |
| mupen64plus 2.6.0 core, cxd4 RSP, angrylion-rdp-plus (chosen) | cxd4 interprets each RSP instruction. angrylion is the software RDP that other renderers are checked against: coverage, dither, combiner and blender follow the hardware bit for bit | Yes. Measured here: Xvfb and Mesa's software OpenGL only show the window, the rasterizer runs on the CPU | Measured here: about 70 frames a second with 4 worker threads, one run of 1400 frames in 20 s | core GPL-2.0-or-later, cxd4 CC0-1.0, angrylion core "MAME licence" (no commercial use), its plugin code GPL-2.0-or-later |
| mupen64plus core, parallel-rsp, parallel-rdp | parallel-rdp is written to give the same bits as angrylion | Needs Vulkan. In a container without a GPU that is Mesa lavapipe. Not tested here | Fast on a GPU. On lavapipe not known | parallel-rdp MIT, parallel-rsp a mix of MIT and GPL parts |
| ares | Own accurate RSP. RDP: parallel-rdp with Vulkan, else a simpler software renderer | A desktop program. It has no interface to read and write memory or to count frames, so the warp and the capture protocol need changes to its source. Not tested here | Fast | ISC |
| simple64, gopher64 | parallel-rdp and an LLE RSP | Desktop programs that need Vulkan. No memory interface. Not tested here | Fast on a GPU | GPL-3.0 |
| CEN64 | Cycle-accurate CPU and RSP, a port of angrylion as RDP | Runs without a window, but has no frame capture and no memory interface. Not tested here | Slow, often below real time | BSD-3-Clause |
| MAME (n64 driver) | LLE RSP and RDP (angrylion started from this code) | Runs without video, Lua gives memory access. The driver is marked as not working well. Not tested here | Slow | BSD-3-Clause and GPL-2.0 parts |

The first candidate is chosen for three reasons. It is the only one with a software rasterizer of reference
quality that needs no GPU. It uses the same core and the same release bundle as `tools/dyntrace`, so the
test ROM, the warp, the hooks and the Python front end work as they are. And it is fast enough: the
emulator is not the slow part of a run.

Pinned versions (`Containerfile`):

| Part | Version | sha256 of the download |
| --- | --- | --- |
| base image | `ubuntu:24.04@sha256:562111b8…` (as `tools/dyntrace`) | |
| mupen64plus bundle | 2.6.0, `mupen64plus-bundle-linux64-2.6.0.tar.gz` (as `tools/dyntrace`) | `37675357fb85f62e0875a75248437a211e8b89a4ce286826ef287ab750d13e3b` |
| mupen64plus-core source (API headers only) | tag 2.6.0 | `e8445c01955ee5f9cb2cc8fa6e5d470223cb3560ddda49adbca1e85fce6b1a6d` |
| mupen64plus-rsp-cxd4 | tag 2.6.0 | `a40eabd118784623e4d91a5d8a5a9a2f2c7dee2392ec30235b0dd6c6fdf88135` |
| angrylion-rdp-plus | commit `9c8b9ed3e7d7f00dff8bc872ccdd3fba1a3673fc` (2025-01-05) | `759090ed6139858b7349aefb576157a4dbacc3d480daf02bae148ad6938623c4` |

The emulator configuration (`fidrun.py`): cxd4 with `DisplayListToGraphicsPlugin` off (the RSP runs the
graphics microcode), angrylion with `DpCompat` 2 (the slowest, most compatible mode) and 4 workers. The
emulator has no code path for a specific game in this configuration.

### Licences

This repository is MIT. The emulator is a tool that you build and run on your own machine. The position:

- No emulator code is in this repository. `Containerfile` downloads the sources when you build the image.
  `fidrun.py` drives the core through its public C API at run time, as `tools/dyntrace/m64run.py` does.
- The viewer's code takes nothing from the emulators. The renderer changes that this tool led to come from
  the decompiled C of the game (the files named at each change) and from the measured numbers.
- The core and the angrylion plugin code are GPL. The GPL sets conditions for people who distribute the
  programs. This tool distributes none.
- The angrylion RDP core has the old MAME licence. It allows use and non-commercial redistribution. It is
  not compatible with the GPL, so a binary that links both cannot be redistributed under both licences.
  Build the image locally. Do not push it to a registry and do not put it in a release.
- cxd4 is CC0.
- The captured frames are pictures of the game. They are game data, like the screenshots of
  `tools/dyntrace`: never commit them.

## How a capture works

`fidelity.sh` calls `tools/dyntrace/dyntrace.sh --build-only` with the hooks of `fidelity.tsv` and the code
of `fidelity.c`. The test ROM has the warp and the anti-tamper edits of `tools/dyntrace/levelpatch.py`, so
it starts in the level that the run names. `fidrun.py` then talks to the game through a mailbox, a block of
words at `0x80400100` in the part of RDRAM that the game does not use:

- The camera. A hook in `camera_buildViewMatrix` takes the eye and the target from the mailbox, as the
  `--focus` mode of dyntrace does. `fidrun.py` computes them: around the focus actor (`"cam": {"view": 0-3,
  "zoom": z}`), around the player (`"cam": {"orbit": [yaw, pitch, distance]}`) or as fixed numbers.
- The actors. A hook in `actor_drawPass` leaves out the player, the focus actor or every other actor.
- The parts of the frame. Two hooks in `game_processMessage` drop the display list commands of the main
  pass (objects, actors, shadows, effects) or of everything after it (flares, screen effects, HUD, text).
  The game drops a player's commands in the same way when its display list is full.
- The capture. After the game sent the graphics task of a frame, the hook `dyn_fidHold` writes the
  addresses of the frame buffer, the Z buffer and the display list into the mailbox. Then the game thread
  waits. The scheduler thread still runs the task and shows the frame. `fidrun.py` waits until the video
  interface shows that frame buffer, saves the frame buffer, the Z buffer and all 8 MB of RDRAM, and lets
  the game thread go on.

Because the game thread waits, the RDRAM copy is the exact state that the saved frame was built from: the
display list, the matrices, the light table and the vertex data. `viewer/scripts/fidelity/framedl.ts`
walks the display list in the copy and records what the game gave the RSP at each draw: the projection and
view matrices, the viewport, the fog words, the light table, the colours, the convert constants and the
segment table. Nothing is taken from a symbol table or guessed from a struct layout.

A capture saves the 16-bit frame buffer (RGBA 5551) as the RDP wrote it, before the video interface filters
it. The picture size is the game's: 292 by 216 pixels.

`fidrun.py` can also change game state before a capture (`"poke"` in a step). The scene set uses this once,
for a fog that no level of the ROM has (see "Findings").

## The scenes

`scenes.json` has two lists.

`runs`: one emulator boot each. A run names a level and a list of capture steps. A step has a name, a
camera, `flags` (1 stop the player, 2 hide the player, 4 hide the focus actor, 8 hide every other actor) and
`layers` (1 drop the main pass, 2 drop everything after it).

`scenes`: what to compare. A scene has a kind:

- `level`: the level geometry view of the level (`t/4/<level>`). `capture` is a frame with only the sky and
  the level mesh (`layers` 3). The mask is every pixel that a Z-buffered surface wrote: the Z buffer is
  cleared each frame and the sky does not write it. `other` is the full frame from the same camera.
- `actor`: the model view of a character (`t/1/<character type>`). `capture` is a frame with the actor,
  `other` the same frame without it. The mask is every pixel that differs between the two.

To add a scene, add its captures to a run and add a scene entry. The runs of the file follow one pattern:
`full`, `level`, `orbit`, `orbit-full`, then one pair of captures for each actor.

## How to read the numbers

Each scene is rendered in four variants:

| Variant | The explorer render uses |
| --- | --- |
| `view` | what the view shows when you open the asset: its default run-time state. For a character, the bone matrices of the capture are used in every variant, because the bind pose of the view does not line up with anything |
| `state` | the state that the capture's display list gave the RSP: the ambient, directional and point lights, the prim, env and fog colours, the render mode table, and lighting for the level mesh |
| `state-bilinear`, `state-nearest` | the same with plain bilinear or nearest texture sampling instead of the N64's three-point filter |

The explorer renders at 4 times the frame size and the script averages each 4 by 4 block. The regions:

- `covered`: pixels of the mask that the explorer also drew.
- `interior`: of these, the pixels where all 16 subsamples belong to one material. Edges are left out, so
  this region shows the shading and not the silhouette.

The columns of `results.tsv`:

| Column | Meaning |
| --- | --- |
| `mae` | mean absolute difference of the colour channels, on the scale 0 to 255 |
| `biasR`, `biasG`, `biasB` | mean signed difference (explorer minus game): a colour or brightness shift |
| `psnr` | peak signal-to-noise ratio in dB. Higher is closer |
| `psnrBlur` | the same after a 3 by 3 box blur of both pictures. The frame buffer has 5 bits per channel and a dither pattern. The blur takes this noise out |
| `ssim` | structural similarity of the luma, in 8 by 8 windows that lie inside the region. 1 is equal |
| `bad%` | share of the pixels where a channel differs by more than 24 after the blur |
| `iou` (notes) | overlap of the mask and the explorer's coverage: 1 means the same silhouette |
| `gameOnly`, `explorerOnly` (notes) | share of the frame that only the game or only the explorer drew |
| `bestShift`, `maeAtBestShift` (notes) | the shift of the explorer picture, in pixels, that gives the lowest `mae`, and that `mae` |
| `otherLayers` (notes, level scenes) | share of the full frame that differs from the level-only frame: objects, actors, effects, the HUD |

The game frame is the 5-bit frame buffer scaled to 0 to 255. The 5-bit steps and the dither limit `psnr`
to about 35 dB even for a perfect render.

How the differences are put into classes:

| Class | How the tool shows it |
| --- | --- |
| Run-time state (lights, colours, tables) | the difference between the `view` row and the `state` row |
| Lighting formula | what is left in `state` on lit materials (`features.tsv`: `lit`) |
| Texture filtering | `state` against `state-bilinear` and `state-nearest`. Mip-mapped materials: `features.tsv`, `mip-mapped (LOD)` |
| Combiner, blender | `materials.tsv`: one row per material with its combiner formula, its blender and its error. A material with a large error and a clear bias points at the stage |
| Missing objects | `gameOnly` for an actor (attachments). `otherLayers` for a level |
| Fog | the `fog` scene |
| Pixel grid | `bestShift` |

## Findings

The numbers below are `mae` over the `interior` region. [results.tsv](results.tsv) has every row for the
renderer as it is now. [results-baseline.tsv](results-baseline.tsv) has the same scenes on the renderer
of commit `6258b305b`, before the fixes that this tool led to.

### The scene set

Eight runs, 25 scenes:

| Run | Level | What it has |
| --- | --- | --- |
| `L6` | `LEVEL_THE_WINDMILL` | outdoors, daylight: white ambient, no point light. Conker (model 1), and Conker with a forced fog |
| `L12` | `LEVEL_W1_BARN_OUTSIDE` | outdoors, daylight, 2 point lights. Three characters (models 108, 21, 30) |
| `L1` | `LEVEL_W1_BARN_INSIDE` | indoors, 8 point lights. Conker and model 44 |
| `L4` | `LEVEL_W2_OUTSIDE_MOLEHOLE` | outdoors at night, 10 point lights. Conker (model 0) |
| `L47` | `LEVEL_W2_LAB` | indoors, dark: ambient 20, 10 point lights |
| `L54` | `LEVEL_W5_BANK` | indoors, 6 point lights. Conker in the suit (model 150) |
| `L7` | `LEVEL_W1_DOG_FISH` | outdoors, daylight, water |
| `L39` | `LEVEL_W1_BEE_CAVERN` | a cave with scrolling textures |

Each run has the level from the game's own camera (`-level`) and from a camera that `fidrun.py` puts
around the player (`-orbit`).

### Before and after

| Scene | baseline `view` | baseline `state` | fixed `view` | fixed `state` | fixed `state` psnrBlur |
| --- | --- | --- | --- | --- | --- |
| `L6-level` | 14.18 | 14.18 | 5.27 | 5.27 | 35.13 |
| `L6-orbit` | 13.68 | 13.68 | 5.81 | 5.81 | 34.61 |
| `L6-conker` | 69.54 | 66.63 | 24.19 | 2.79 | 39.45 |
| `L6-conker-fog` | 152.69 | 16.16 | 116.09 | 4.58 | 35.29 |
| `L12-level` | 13.56 | 13.56 | 9.99 | 9.99 | 24.09 |
| `L12-orbit` | 19.95 | 19.95 | 4.29 | 4.29 | 38.09 |
| `L12-actor1` | 24.31 | 4.38 | 21.71 | 3.84 | 36.28 |
| `L12-actor2` | 34.04 | 4.57 | 30.27 | 4.55 | 36.72 |
| `L12-actor3` | 32.19 | 5.65 | 29.70 | 3.04 | 44.91 |
| `L1-level` | 5.51 | 5.51 | 5.87 | 3.37 | 40.84 |
| `L1-orbit` | 6.68 | 6.68 | 4.08 | 3.23 | 41.32 |
| `L1-conker` | 77.62 | 57.66 | 42.97 | 3.59 | 30.76 |
| `L1-actor1` | 74.20 | 3.65 | 69.83 | 3.23 | 38.01 |
| `L4-level` | 52.31 | 52.31 | 52.27 | 3.00 | 43.06 |
| `L4-orbit` | 39.03 | 39.03 | 39.03 | 3.22 | 42.67 |
| `L4-conker` | 76.82 | 17.83 | 77.58 | 2.72 | 38.55 |
| `L47-level` | 65.82 | 65.82 | 65.84 | 3.81 | 33.13 |
| `L47-orbit` | 73.09 | 73.09 | 73.14 | 3.74 | 33.01 |
| `L54-level` | 35.75 | 35.75 | 43.09 | 2.85 | 44.58 |
| `L54-orbit` | 24.16 | 24.16 | 32.48 | 3.19 | 42.21 |
| `L54-conker` | 49.33 | 17.86 | 44.97 | 3.79 | 34.13 |
| `L7-level` | 9.97 | 9.97 | 9.18 | 9.18 | 25.64 |
| `L7-orbit` | 6.17 | 6.17 | 3.51 | 3.51 | 40.16 |
| `L39-level` | 10.15 | 10.15 | 5.97 | 5.97 | 27.79 |
| `L39-orbit` | 15.80 | 15.80 | 5.15 | 5.15 | 30.44 |
| mean of 25 scenes | 39.86 | 24.01 | 32.89 | 4.31 | |

With the state of the capture, the fixed renderer is at 2.7 to 5.8 in 22 of the 25 scenes. The 5-bit
frame buffer and its dither alone give about 3. The `view` column stays high for every lit scene: the
views do not have the lights of the place (first item of "What is left"). In `L54` the `view` number went
up: the unlit view is brighter now, and the game's frame is dark.

### What the tool found, and what is fixed

Each fix is in the renderer on this branch. The numbers are the `state` render of the scenes that show
the fix most. Fixes 3 to 5 were measured one at a time when they went in, before the default pixel
offset: the before and after table above has the end result.

1. Point lights were missing, and the level meshes were drawn unlit (lighting, run-time state). The game
   draws every level mesh with `G_LIGHTING` on. The level vertices have no normals. The microcode lights
   them by distance alone: `shade = vertex colour * min(1, ambient + sum(light colour * min(1, radius *
   2048 / distance²)))`. This is the sum of the CPU copy in `light_getLitColourAt`. An actor's lights
   carry a direction, and a vertex with a normal also gets `max(0, N·L)`. Both factors are necessary for
   an actor: the four actor scenes with point lights give a mean of 3.3 with both, 17 with the distance
   term alone and 28 with `N·L` alone. The shader now has the point lights (`SceneLights.points`), and the
   harness feeds it the light table of the capture.
   `L4-level` 52.31 to 3.00, `L47-level` 65.82 to 3.81, `L54-level` 35.75 to 2.85.
2. `K5` was 0 (combiner, run-time state). The untextured materials of the character models compute
   `(SHADE - ENVIRONMENT) * K5 + PRIMITIVE`. The game sets `K5` to 255 in `gObjectPassBeginDL`. With 0
   these parts were black. Conker's model 1, which the game shows at normal distance, is mostly such
   parts. `L6-conker` 66.63 to 2.79, `L1-conker` 57.66 to 3.59. `ACTOR_STATE` now has `k5: 255`.
3. Detail textures showed only their detail tile (texture filtering). A material with `G_TD_DETAIL` has
   the detail texture on its first tile and the texture itself on the second. The renderer used a level of
   detail fraction of 0, so it drew the detail tile alone. The fragment shader now computes the fraction
   from the texel size on the screen, with the minimum level of the prim colour (`0xF2`, of which the RDP
   keeps 5 bits: 18/32). A mip-mapped material without detail now blends its first two levels.
   `L6-level` 15.64 to 7.59. A minimum level of 0 gives 7.87 and one of 0xF2/256 gives 9.05, so 18/32 is
   the value that fits.
4. The shade colour was interpolated with perspective correction (shading). The RDP steps the shade colour
   across the screen in equal steps. Large floor polygons with strong vertex colours came out too dark
   near the camera. `L39-orbit` 16.07 to 5.58, `L7-orbit` 6.66 to 4.01, `L1-level` 5.01 to 3.72.
5. The blender's fog mix had full precision (blender). The model render modes mix the pixel with the fog
   colour by the fog alpha in the first blender cycle. The RDP does this with 5 bits: `(P * a + M * (32 -
   a)) / 32` with `a` from 0 to 31. So an actor keeps 31/32 of its colour even without fog.
   `L6-conker` 3.09 to 2.79, `L6-conker-fog` 6.32 to 4.58.
6. The N64 three-point filter is the right default (texture filtering). Over the 25 scenes the mean is
   4.31 with it, 4.36 with plain bilinear and 4.83 with nearest sampling. No change was necessary.
7. The pixel grid (harness only). The explorer picture fits best when it is moved a quarter of a pixel to
   the right and down. `run.ts` does this by default (`--offset`). With it, `bestShift` is 0 or a quarter
   pixel in every scene.

Facts that the captures settle (now in `docs/formats/displaylist.md` and `docs/formats/runtime.md`):

- The level mesh is drawn with `G_LIGHTING` on, in all 20 levels of a survey (levels 0, 1, 2, 6, 7, 10, 12,
  14, 19, 25, 28, 39, 44, 47, 54, 55, 60, 61, 65 and 66). The geometry mode at its first triangle is
  `0x220405`.
- The light table: point lights from offset 0x60, then the directional light, then the ambient.
  `G_MW_NUMLIGHT` is `(point lights + 1) * 0x30`.
- Fog. No frame of the survey has a draw with `G_FOG`, and `G_MW_FOG` is never written. No level header of
  the US ROM has a fog end or a fog preset (level 43 names preset 0, which is its own empty header), so the
  actor fog of `actor_getFogAlpha` never runs. The scene `L6-conker-fog` therefore forces a fog: it writes
  a fog end into the level header in RAM and a colour and range into preset 0 of `gFogPresets`. The game
  then draws Conker with fog colour (119, 158, 255) and fog alpha 37. This scene tests the blender path
  and not a look that the game has.
- The level vertices in RAM are equal to the file's in the five levels checked (6, 7, 39, 1, 4): no code
  changed their colours in these scenes.

### What is left, most visible first

1. The views do not have the lights of the place (lighting, run-time state). Evidence: the `view` rows of
   `L4`, `L47` and `L54` (32 to 73) against their `state` rows (about 3), and every actor scene (22 to 116
   against 3 to 5). The level geometry view shows the mesh unlit. The model view uses the level's ambient
   and directional zones only. The game picks up to 10 point lights for the camera and a few for each
   actor (`light_pickLights`), and gives an actor a directional light that follows the camera. A fix needs
   the level's light list (zones of type 9) and a port of `light_pickLights`. The shader support is there:
   pass `SceneLights.points` and `complete: true`.
2. A triangle that crosses the near plane has an approximate shade (shading). Evidence: `L7-level`
   material 20 (16.7, bias +15) and `L12-level` material 26 (14.0, bias +14): the floor polygon under the
   camera. The console clips the triangle and mixes the shade at the cut. The GPU's clipper mixes shade
   times w. An exact fix must clip such triangles on the CPU for each camera position.
3. Objects and actors are not in the level geometry view (missing objects). Evidence: `otherLayers` is 5 %
   to 75 % of the frame. The assembled level view will cover this.
4. Texture scrolls start at frame 0 (run-time state). Evidence: `L39-level`, the honey wall (materials 4,
   5 and 6: 9 to 12, no bias). The tool can pass the tile sizes of the capture: not done yet.
5. Mip levels after the second are not sampled (texture filtering). The error is small in these scenes
   (`features.tsv`: mip-mapped level materials 4.42, others 5.48), because most surfaces are magnified.
6. Attachments are not in the model view (missing objects). Evidence: `gameOnly` of `L4-conker` (the book
   in Conker's hands).
7. Not checked by any scene: `G_TD_SHARPEN`, texture generation (14 pixels, 16.7), decal materials on
   actors (9 pixels), a blender cycle with B = 1 in the shader, coverage and dither.
8. The fog scene keeps a bias of -3 to -6 after fix 5. The cause is not known.

## Limits and known problems

- Two runs do not give the same frames bit for bit. The emulator runs as fast as the host allows, and the
  number of frames before a capture differs a little between runs. Level scenes repeat within 0.05 `mae`.
  Actor scenes move more, because the actor is at another frame of its idle animation: in three runs,
  `L6-conker` gave 2.79, 4.13 and 3.29, and `L6-conker-fog` 4.58, 7.96 and 4.54. Judge a renderer change
  by the level scenes first, and repeat the capture when an actor scene moves alone.
- The emulator sometimes dies as it starts (a bus error before the first frame) when several containers
  start at once. `fidelity.sh` tries such a run again, up to three times.
- The game frame has 5 bits per channel and a dither pattern. The renderer does not emulate them, so
  `mae` does not go below about 3 and `psnr` not above about 35 dB. `psnrBlur` goes higher.
- The `state` variant takes the lights, the colours, the fog words, the render mode table and the bone
  matrices from the capture. It does not take the eye and expression textures, the texture scroll
  positions or the tile sizes. Differences in those stay in the `state` rows.
- The level mask has only pixels that a Z-buffered surface wrote. The actor mask has only pixels where
  the actor is nearer than the scene behind it. Surfaces that do not write Z are not compared.
- A `full` capture is taken a few frames before its `level` capture, and the player is not stopped for
  it. `otherLayers` therefore includes small movements of the game camera.
- `gFogPresets` is a static table without a symbol in the test ROM. The fog scene finds it by the bytes
  of its preset 1. A change to that table needs a new byte string in `scenes.json`.
- Only the US ROM. The capture code uses `tools/dyntrace`, which builds the US tree.
- The explorer renders in headless Chromium with software WebGL (as `viewer/scripts/shot.ts`). A GPU can
  give slightly other numbers.
- The output directory holds about 10 MB for each capture. Do not put it on a RAM disk.

## Files

| File | What it does |
| --- | --- |
| `fidelity.sh` | the capture driver: image, test ROM, one emulator run per run of the scenes file |
| `Containerfile` | the reference emulator image |
| `fidrun.py` | the emulator front end: camera, layers, capture protocol |
| `fidelity.c`, `fidelity.tsv` | the capture code and its hooks in the test ROM |
| `scenes.json` | the runs and the scenes |
| `results.tsv` | the numbers of the last run on the scene set (no game data) |
| `viewer/scripts/fidelity/run.ts` | renders the scenes in the explorer and compares |
| `viewer/scripts/fidelity/framedl.ts` | reads the state of a frame from its display list in RDRAM |
| `viewer/scripts/fidelity/scenes.ts` | builds the reference, the mask and the explorer scene of each scene |
| `viewer/scripts/fidelity/harness.html`, `harness.ts` | the page that renders one scene with the explorer's decoders and renderer |
| `viewer/scripts/fidelity/lib.ts` | PNG files, frame buffer conversion, the metrics |
