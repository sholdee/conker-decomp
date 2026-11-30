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
- `run.ts --captures DIR` reads the captures of another output directory, for example those of another
  worktree. Give `--out` too: the default puts the pictures into `DIR/compare`.
- `run.ts --frame-step 8.2258` takes the game frame on the scale of the first tables ("The scale of the
  game frame").
- `run.ts --clip 0` renders without the clipped pass, and `run.ts --rdp-math 0` with real-number arithmetic
  in the combiner, the filter and the blender: the renderer as it was before "The rasterizer" below.
  `scale.ts` takes the same two options.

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

Each scene is rendered in four variants (an actor scene in five):

| Variant | The explorer render uses |
| --- | --- |
| `view` | what the view shows: its run-time state, with the view's clock at the capture's game frame count (`gameFrame` of `captures.json`: light effects, level texture binds, texture scrolls at two ticks a frame; `FIDELITY_VIEW_CLOCK=0` renders the state at the level start instead) and the capture's camera (the level view picks its point lights from the camera). For a character, the bone matrices of the capture are used in every variant, because the bind pose of the view does not line up with anything |
| `level` (actor scenes) | the model lit as the assembled level lights the level's placement of that character type nearest to the captured actor (the player's placement for the player): the level's actor colours, the directional light from the camera, the point lights `light_pickLights` gives that placement (`viewer/src/formats/level/lights3d.ts`), at the capture's clock |
| `state` | the state that the capture's display list gave the RSP: the ambient, directional and point lights, the prim, env and fog colours, the fog range, the render mode table, for an actor the geometry mode bits `G_LIGHTING` and 0x400000, and for a level the level clock: the run-time state stepped to the capture's game frame count, with the texture scrolls at the tick count that gives the frame's tile sizes ("The rasterizer", item 11) |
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

The game frame is the 5-bit frame buffer with 8 for each step ("The scale of the game frame"). The
dither moves each channel up or down to a 5-bit step. For a perfect render that alone gives a `mae` of
about 2.6 and a `psnr` of about 38 dB (an error of 2.6 in the mean and 3.2 in the root mean square, when
the low 3 bits take every value equally often).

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
of commit `6258b305b`, before the fixes that this tool led to. Both files are on the same frame scale
(see "The scale of the game frame").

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

### The scale of the game frame

A channel of the frame buffer has 5 bits: a value `v` from 0 to 31. The explorer computes 8 bits. To
compare them, the tool must turn `v` back into the 8-bit value that the RDP had before it stored the
pixel. There are four candidates:

| Reconstruction | What it is |
| --- | --- |
| `v * 8` | the 8-bit value with the low 3 bits at 0. `run.ts` uses it (`lib.ts:FRAME_STEP`) |
| `v * 8 + 4` | the middle of the step. It is right only for a frame buffer without dither |
| `v * 255 / 31` | the first version of this tool: 31 becomes 255. `--frame-step 8.2258` gives it |
| `(v << 3) \| (v >> 2)` | the expansion of the video interface (VI) when its dither filter is off |

**What the hardware does.** The RDP computes each channel with 8 bits (`c`). For a 16-bit frame buffer
it adds a dither value `d` (0 to 7) and keeps the top 5 bits: `v = floor(c / 8)`, plus 1 when `c mod 8`
is more than `d`. Every draw that the comparison uses has the magic-square dither (other mode H bits 6
and 7 are `G_CD_MAGICSQ` in the display lists of all captures; only effects use `G_CD_NOISE`). The magic
square has each value from 0 to 7 twice in each 4 by 4 block of the screen. So over a block of one
colour the mean of `v` is exactly `c / 8`: `v * 8` has no bias for `c` up to 247. (From 248 up, `v` is 31.
That is 0.6 % of the compared samples, and the explorer's mean there is 248.4.) On the console the game
switches on the VI's dither filter (`src/game/Game/LevelInit/levelinit.c`: `osViSetSpecialFeatures(64)`,
`OS_VI_DITHER_FILTER_ON`), which gets the 8-bit value back from the neighbours. So the screen shows
about `c` too, not `(v << 3) | (v >> 2)`. The explorer's render is `c`, computed in floating point. The
right scale is therefore `v * 8`.

**What the captures show.** The numbers are from the `state` renders of the 25 scenes, over the
`interior` pixels:

1. The dither. The mean of `v * 8` minus the explorer value, at each of the 16 places in the 4 by 4 block,
   is `3.5 - M` within 0.07, where `M` is the value of the magic square at that place. The explorer's own
   errors do not depend on the place, so this measures the dither alone. It is the magic square, with the
   rule above.
2. Blocks of one colour. In 13,141 blocks (one channel each) the pixels have two neighbouring values, and
   the high pixels are exactly those where `M` is less than some `k`. In such a block the RDP's value is
   known exactly: `c = 8 * low + k`. The mean of each reconstruction minus `c` over these blocks: `v * 8`
   0.00, `v * 8 + 4` +4.00, `v * 255 / 31` +1.76 (+0.4 for `c` below 32, +6.6 for `c` from 224),
   `(v << 3) | (v >> 2)` +1.63 (+0.1 to +7.0).
3. The bias against brightness. For each scene and colour channel (69 values without the two scenes with
   the near-plane problem), and for each material and channel with 300 pixels or more (531 values):

   | Reconstruction | Slope, scene and channel | r | Slope, material and channel | r |
   | --- | --- | --- | --- | --- |
   | `v * 8` | +0.005 | 0.34 | +0.007 | 0.36 |
   | `v * 8 + 4` | +0.005 | 0.34 | +0.007 | 0.36 |
   | `v * 255 / 31` | -0.023 | -0.84 | -0.022 | -0.79 |
   | `(v << 3) \| (v >> 2)` | -0.025 | -0.86 | -0.024 | -0.81 |

   On a scale that is right, the bias does not grow with the brightness. On `v * 255 / 31` and on the VI
   expansion the explorer looks 2.3 % to 2.5 % darker the brighter the place is: the error of the scale.
4. Each scene. On `v * 8` the bias (explorer minus game) is positive in all 25 scenes, +0.25 to +2.44
   outside the two near-plane scenes (mean of the 25: +1.49). On `v * 8 + 4` it is negative in 23 scenes (mean
   -2.51). On `v * 255 / 31` it follows the brightness of the scene: -4.1 in the fog scene (the brightest,
   fog colour 119, 158, 255), -3.2 in `L6-level`, 0.0 in the dark `L4-level`. In the fog scene the bias of
   the three channels is +0.5, +0.5, +0.6 on `v * 8`, and -2.9, -3.7, -5.8 on `v * 255 / 31` (2.8 % of each
   channel).

Items 1 and 2 do not depend on how close the renderer is: item 1 uses only how the error changes with
the place in the block, and item 2 does not use the renderer at all. Items 3 and 4 depend on it, and they
agree.

The scale decides which lighting rules look better. The microcode multiplies the vertex colour by the
light and divides by 256, not by 255 (`docs/formats/gfx-ucode.md`, rule 1). On `v * 255 / 31` the
microcode's rules gave a worse `state` number than this tool's own first formula in 19 of the 25 scenes
(mean 4.38 against 4.31): that scale makes every game pixel 2.8 % brighter, so a render that is too
bright wins. On `v * 8` the microcode's rules are better in all 25 scenes (4.18 against 4.28). The
microcode's rules are measured on the microcode itself, so `v * 8` agrees with the independent
evidence, and the earlier scale does not.

At that time the explorer was still a little brighter than the game in every scene: on `v * 8` the bias
was about +0.5 plus 0.5 % of the value. "The rasterizer" below has the causes and the fixes.

`results.tsv` and `results-baseline.tsv` are both on the scale of 8. `viewer/scripts/fidelity/scale.ts`
repeats this analysis on a set of captures (about 20 seconds; it prints numbers only). For the blocks of
item 2 it also prints the explorer's value minus the RDP's, by brightness and as a line: this is the
renderer's own bias, without the dither.

```sh
cd viewer
scripts/heavy.sh node scripts/fidelity/scale.ts --captures ../build/fidelity
```

### Before and after: the first fixes

The numbers of this section and of the next one ("What the tool found") are from the first set of captures.
`results.tsv` is from a later set and a later renderer: see "The rasterizer".

Three renderers on the same captures, all on the frame scale of 8:

- "before" is commit `6258b305b` ([results-baseline.tsv](results-baseline.tsv)).
- "first" is commit `5162c7cc9`: fixes 2 to 5 below, and the lighting formula that this tool first
  fitted to the frames.
- "now" has, in place of that formula, the lighting rules that were measured on the microcodes
  themselves (`docs/formats/gfx-ucode.md`, `viewer/src/n64/vertexlight.ts`). Its views draw the level
  meshes lit, and its level view has the level's point lights.

| Scene | before `state` | first `view` | first `state` | now `view` | now `state` | now `state` psnrBlur |
| --- | --- | --- | --- | --- | --- | --- |
| `L6-level` | 12.83 | 4.67 | 4.67 | 4.59 | 4.59 | 37.83 |
| `L6-orbit` | 12.41 | 5.28 | 5.28 | 5.20 | 5.20 | 36.80 |
| `L6-conker` | 65.13 | 25.92 | 2.84 | 25.55 | 2.61 | 40.30 |
| `L6-conker-fog` | 12.07 | 113.93 | 2.44 | 113.78 | 2.43 | 46.24 |
| `L12-level` | 12.19 | 11.06 | 11.06 | 10.83 | 10.83 | 23.53 |
| `L12-orbit` | 18.55 | 4.66 | 4.66 | 4.55 | 4.55 | 36.19 |
| `L12-actor1` | 5.48 | 23.29 | 4.04 | 22.97 | 3.88 | 35.45 |
| `L12-actor2` | 5.96 | 32.61 | 4.26 | 32.14 | 4.17 | 37.49 |
| `L12-actor3` | 6.31 | 31.04 | 2.99 | 30.70 | 2.95 | 44.88 |
| `L1-level` | 6.18 | 7.00 | 3.09 | 3.96 | 3.02 | 44.53 |
| `L1-orbit` | 7.75 | 4.82 | 3.15 | 3.53 | 3.11 | 42.05 |
| `L1-conker` | 55.72 | 44.83 | 3.70 | 44.38 | 3.56 | 31.14 |
| `L1-actor1` | 3.62 | 71.53 | 3.14 | 71.01 | 3.03 | 39.35 |
| `L4-level` | 53.58 | 53.53 | 3.18 | 2.88 | 3.12 | 40.99 |
| `L4-orbit` | 40.57 | 40.57 | 3.32 | 15.36 | 3.26 | 41.24 |
| `L4-conker` | 16.83 | 78.63 | 2.81 | 78.18 | 2.67 | 38.76 |
| `L47-level` | 66.82 | 66.84 | 3.71 | 21.56 | 3.69 | 33.03 |
| `L47-orbit` | 73.96 | 74.02 | 3.62 | 16.40 | 3.61 | 32.89 |
| `L54-level` | 37.03 | 44.37 | 3.07 | 10.10 | 3.01 | 41.89 |
| `L54-orbit` | 25.89 | 34.23 | 3.64 | 4.01 | 3.53 | 39.03 |
| `L54-conker` | 17.16 | 46.12 | 3.83 | 45.73 | 3.68 | 34.44 |
| `L7-level` | 8.85 | 9.91 | 9.91 | 9.74 | 9.74 | 25.06 |
| `L7-orbit` | 5.41 | 3.17 | 3.17 | 3.14 | 3.14 | 43.75 |
| `L39-level` | 8.89 | 5.91 | 5.91 | 5.77 | 5.77 | 28.00 |
| `L39-orbit` | 14.25 | 5.50 | 5.50 | 5.33 | 5.33 | 30.02 |
| mean of 25 scenes | 23.74 | 33.74 | 4.28 | 23.66 | 4.18 | |

With the state of the capture, the renderer is at 2.4 to 5.8 in 23 of the 25 scenes. The 5-bit frame
buffer and its dither alone give about 2.6. The other two scenes have the floor polygon under the
camera (item 2 of "What is left"). `L7-level` is the one scene that is further from the game than before
the fixes (9.74 now, 8.85 before). The cause is that polygon (material 20): before, it was 14.2 away and too
dark by 11; now it is 18.4 away and too bright by 17. The other materials of the scene came closer.

The `view` column of the lit levels (`L4`, `L47`, `L54`) came down from between 34 and 74 to between 2.9
and 21.6, and `L1-level` from 7.00 to 3.96: the level view now lights the mesh with the level's point
lights. Where every light that reaches the picture is a light of the level's zone table that does not
change, the view is as close as the capture's own state (`L4-level` 2.88). Item 1 of "What is left" says
what the other scenes lack. The `view` column of the actor scenes did not move: the model view has no
place in a level.

### Run-time lights

`viewer/src/runtime/pointlights.ts` ports `light_pickLights` and the light callbacks (`docs/formats/runtime.md`,
"Lights"). On the 16 level captures the port takes the same ten lights as the game (read from `gPointLights` in the
RAM copy, with the camera of the view matrix). The table has the `interior` `mae` of the captures of 2026-11-29, before
(the renderer before the fixes of "The rasterizer") and after, from the same captures; `state` did not move in any
scene.

| Scene | before `view` | after `view` | `view` at clock 0 | `state` |
| --- | --- | --- | --- | --- |
| `L47-level` | 19.64 | 9.30 | 17.35 | 3.73 |
| `L47-orbit` | 18.80 | 8.39 | 16.67 | 3.61 |
| `L54-level` | 5.44 | 5.18 | 10.75 | 3.02 |
| `L54-orbit` | 7.35 | 4.28 | 13.29 | 3.45 |
| `L1-level` | 3.82 | 4.16 | 6.95 | 3.03 |
| `L1-orbit` | 3.94 | 3.11 | 4.28 | 3.11 |
| `L4-level` | 3.99 | 3.99 | | 3.59 |
| `L4-orbit` | 4.55 | 4.55 | | 3.08 |
| `L39-level` | 5.75 | 5.64 | 5.75 | 5.75 |
| `L39-orbit` | 5.34 | 5.39 | 5.34 | 5.34 |

The jitter lights start at radius 127 and settle in about a second, so the level start ("clock 0") is far brighter
than a frame later on. `L1-level` is worse after because one of its four jitter lights is in a high excursion (52
in the view, 28 in the game) at that frame. `L39` moves by its texture scrolls, which the clock now advances.

The actor scenes, `level` variant (the `view` rows did not change): `L4-conker` 19.87 (view 77.90), `L54-conker`
22.39 (44.77), `L1-conker` 18.90 (40.80), `L1-actor1` 41.96 (70.48), `L12-actor1` 14.07 (22.99), `L12-actor2` 29.15
(31.14), `L12-actor3` 26.44 (30.69), `L6-conker` 23.63 (25.22). The directional light makes most of the rest (item 1
of "What is left").

With the rasterizer ("The rasterizer", items 9 to 12) the `state` rows are those of that section (mean 3.30) and the
`view` mean of the 25 scenes is 20.84 (21.70 with the rasterizer alone, 21.72 with the lights alone). The `state`
render steps the run-time state to the capture's game frame count and takes the texture scrolls at the tick count
that the frame's tile sizes give; the `view` render has the scrolls at two ticks a frame. The level scenes, `view`:

| Scene | rasterizer alone | lights alone | both | `state` |
| --- | --- | --- | --- | --- |
| `L47-level` | 19.91 | 9.30 | 9.55 | 3.66 |
| `L47-orbit` | 19.06 | 8.39 | 8.59 | 3.52 |
| `L54-level` | 4.21 | 5.18 | 6.34 | 2.69 |
| `L54-orbit` | 5.52 | 4.28 | 3.96 | 2.78 |
| `L1-level` | 4.13 | 4.16 | 3.86 | 2.93 |
| `L1-orbit` | 4.05 | 3.11 | 2.96 | 2.96 |
| `L4-level` | 4.77 | 3.99 | 4.77 | 3.10 |
| `L4-orbit` | 4.75 | 4.55 | 4.75 | 2.98 |
| `L39-level` | 5.33 | 5.64 | 5.22 | 2.96 |
| `L39-orbit` | 3.99 | 5.39 | 4.04 | 2.94 |

The rows where both are worse than one alone (`L4`, `L47`, `L54-level`) are views that are too dark (item 1 of
"What is left"); the rasterizer took out a brightness that hid a part of it. The actor scenes, `level` variant, with
both: each 0.05 to 0.7 better than with the lights alone (`L12-actor1` 14.07 to 13.75, `L4-conker` 19.87 to
19.31), mean of the nine 32.94 (33.47).

### Run-time lights: the game's camera and the lights that follow

Three changes of 2026-11-29 (R1 of `docs/formats/open-questions.md`; `docs/formats/runtime.md`, "Lights"):

- The `level` variant of an actor scene takes the directional light from the game's own camera:
  `scenes.ts:gameLightDir` reads `Camera.CameraPitch` and `TrueCameraAngle` of `camera_global_Cameras[0]` from the RAM
  copy and gives the light the direction `light_easePlayerLight` gives them at rest, stored as an s8 vector as
  `gPlayerLightDirs` is (`FIDELITY_LIGHT_DIR=view` takes the capture's camera as before; `=eased` takes
  `gPlayerLightDirs` of the RAM copy). `info.json` has the fields (`gameCamera`).
- The level start's `light_setDaylight(1)` (a new game, the default of `RuntimeState.daylight`): the five zone lights
  of `LEVEL_THE_WINDMILL` are off, as in the `L6` captures.
- The floor material's dimming of an actor's ambient (`light_getAmbientAt`), for the actors whose update runs the
  floor probe (`viewer/src/formats/level/floor.ts`): Conker of `L1` stands on material 0x26 (dimmed); the actor of
  `L12-actor3` stands on 0x4B but has `noshove` 0x8000, no probe and `floorMaterial` 0 (not dimmed).

The light callbacks that follow a world object or a lamp, and the disco ball zone, are ported too, but no level of the
scene set has one that is on (the windmill's are off by daylight), so no row moved by them.

The `level` variant, `interior` `mae` (no other row moved: the `state` mean stays 3.30, the `view` mean 20.84):

| Scene | before | game camera only | all three | all three, `=eased` | `state` |
| --- | --- | --- | --- | --- | --- |
| `L4-conker` | 19.31 | 2.72 | 2.73 | 2.73 | 2.72 |
| `L12-actor1` | 13.75 | 3.52 | 3.52 | 3.52 | 3.52 |
| `L6-conker` | 23.03 | 8.81 | 3.69 | 3.69 | 3.69 |
| `L54-conker` | 21.73 | 4.68 | 4.69 | 4.69 | 3.57 |
| `L1-actor1` | 41.42 | 8.86 | 8.91 | 3.32 | 3.04 |
| `L1-conker` | 18.27 | 15.47 | 10.01 | 3.12 | 2.99 |
| `L12-actor2` | 28.44 | 15.56 | 15.23 | 4.39 | 4.05 |
| `L12-actor3` | 25.79 | 8.49 | 8.46 | 2.86 | 2.86 |
| `L6-conker-fog` | 104.73 | 99.87 | 99.87 | 99.87 | 2.42 |

The mean of the nine went from 32.94 to 17.46 (14.24 with `=eased`). What is left:

- `L12-actor2`, `L12-actor3`, `L1-actor1` and `L1-conker`: the game's camera turned in the frames before the capture,
  and the light, eased 3 % a frame, is behind it (`gPlayerLightDirs`). With the eased direction these rows are within
  0.4 of `state`; the viewer has no camera history.
- `L54-conker`: 1.1 above `state` with either direction (not studied).
- `L6-conker-fog`: the forced fog of the scene is in the capture only.

### What the tool found, and what is fixed

Each fix is in the renderer. The numbers are the `state` render of the scenes that show the fix most.
Fixes 2 to 5 were measured one at a time when they went in, on the earlier frame scale and before the
default pixel offset: the before and after table above has the end result.

1. Point lights were missing, and the level meshes were drawn unlit (lighting, run-time state). The game
   draws every level mesh with `G_LIGHTING` on, on a microcode that reads no normals. The rules for the
   shade colour are in `docs/formats/gfx-ucode.md` (rules 1 and 3 to 7). They were measured on the
   microcodes themselves, vertex by vertex, and they replace the formula that this tool first fitted to
   the frames. That formula had the same distance term. It differed in three things: it gave an actor's
   point lights the `N·L` factor by the kind of the draw, where the microcode gives it by geometry mode
   bit 0x400000; it lit the vertices that bit 7 of `Vtx.flag` marks as unlit; and it had no factor
   255/256. The harness feeds the shader the light table of the capture, and for an actor the two
   geometry mode bits of the capture. `L4-level` 53.58 to 3.12, `L47-level` 66.82 to 3.69, `L54-level`
   37.03 to 3.01.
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
   4.18 with it, 4.23 with plain bilinear and 4.73 with nearest sampling. No change was necessary.
7. The pixel grid (harness only). The explorer picture fits best when it is moved a quarter of a pixel to
   the right and down. `run.ts` does this by default (`--offset`). With it, `bestShift` is 0 or a quarter
   pixel in 24 of the 25 scenes (`L1-orbit`: half a pixel, for a gain of 0.17).
8. The scale of the game frame (harness only): see "The scale of the game frame".

Facts that the captures settle (now in `docs/formats/displaylist.md` and `docs/formats/runtime.md`):

- The level mesh is drawn with `G_LIGHTING` on, in all 20 levels of a survey (levels 0, 1, 2, 6, 7, 10, 12,
  14, 19, 25, 28, 39, 44, 47, 54, 55, 60, 61, 65 and 66). The geometry mode at its first triangle is
  `0x220405`. This is what the C gives (`docs/formats/gfx-ucode.md`, "The geometry mode at entry to the
  level display lists"), without the microcode's own `G_CLIPPING`.
- The light table: point lights from offset 0x60, then the directional light, then the ambient.
  `G_MW_NUMLIGHT` is `(point lights + 1) * 0x30`. The game pads the point lights to an even count with a
  black light of radius 0.
- A frame's light table has lights that are not in the level's zone table, and zone lights with another
  radius than the zone gives them. In `LEVEL_W2_LAB` three of the nine lights are white lights of
  radius 12 that no zone makes, and four of the six zone lights have a callback and another radius
  (11 in the zone and 70 in the frame, 21 and 4, 24 and 7, 17 and 21). In `LEVEL_W2_OUTSIDE_MOLEHOLE` no
  zone light has a callback and all have the zone's radius; the frame has three more lights: a white one
  (radius 79 in one capture, radius 88 at another place in the other) and two of colour 255, 232, 178
  and radius 7.
- Fog. No frame of the survey has a draw with `G_FOG`, and `G_MW_FOG` is never written. No level header of
  the US ROM has a fog end or a fog preset (level 43 names preset 0, which is its own empty header), so the
  actor fog of `actor_getFogAlpha` never runs. The scene `L6-conker-fog` therefore forces a fog: it writes
  a fog end into the level header in RAM and a colour and range into preset 0 of `gFogPresets`. The game
  then draws Conker with fog colour (119, 158, 255) and fog alpha 37. This scene tests the blender path
  and not a look that the game has.
- The level vertices in RAM are equal to the file's in the five levels checked (6, 7, 39, 1, 4): no code
  changed their colours in these scenes.

### The rasterizer

Four more fixes, measured on a second set of captures of the same 25 scenes (`results.tsv` has its rows).
Each column adds one fix to the columns left of it; the numbers are `mae` of the `state` render over the
`interior` region. "Before" is the renderer of the section above on these captures.

| Scene | before | + clipper | + RDP arithmetic | + level clock | + mip levels (now) | bias before (R, G, B) | bias now | now psnrBlur | now `view` |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `L6-level` | 4.66 | 4.66 | 4.51 | 4.51 | 4.00 | +0.4, +0.8, +0.1 | -0.1, +0.1, -0.2 | 39.58 | 4.00 |
| `L6-orbit` | 5.18 | 5.18 | 4.99 | 4.99 | 4.48 | +0.6, +0.8, +0.2 | +0.0, +0.1, -0.2 | 38.66 | 4.48 |
| `L6-conker` | 3.81 | 3.81 | 3.69 | 3.69 | 3.69 | +0.6, +1.4, +1.7 | -0.8, +0.1, +1.0 | 27.55 | 24.43 |
| `L6-conker-fog` | 2.46 | 2.46 | 2.42 | 2.42 | 2.42 | +0.5, +0.5, +0.8 | +0.0, -0.0, +0.5 | 46.81 | 106.67 |
| `L12-level` | 10.83 | 4.20 | 4.07 | 4.07 | 4.05 | +10.4, +9.8, +5.8 | +0.2, +0.0, +0.1 | 38.47 | 4.05 |
| `L12-orbit` | 4.55 | 3.83 | 3.72 | 3.72 | 3.67 | +2.8, +2.2, +1.0 | +0.1, +0.1, +0.1 | 41.80 | 3.67 |
| `L12-actor1` | 3.73 | 3.73 | 3.58 | 3.58 | 3.52 | +1.5, +2.2, +0.1 | +0.6, +0.8, +0.0 | 37.83 | 22.31 |
| `L12-actor2` | 4.17 | 4.17 | 4.05 | 4.05 | 4.05 | +1.4, +1.1, +0.8 | +0.2, +0.1, +0.1 | 38.09 | 30.28 |
| `L12-actor3` | 2.97 | 2.97 | 2.86 | 2.86 | 2.86 | +0.7, +0.8, +0.8 | -0.0, -0.0, -0.0 | 46.57 | 29.88 |
| `L1-level` | 3.03 | 3.02 | 2.93 | 2.93 | 2.93 | +0.3, +0.3, +0.4 | -0.1, -0.2, -0.1 | 45.96 | 4.13 |
| `L1-orbit` | 3.11 | 3.10 | 2.96 | 2.96 | 2.96 | +0.5, +0.2, +0.4 | +0.1, -0.1, +0.3 | 44.29 | 4.05 |
| `L1-conker` | 3.22 | 3.22 | 2.99 | 2.99 | 2.99 | +1.2, +1.0, +0.4 | -0.1, -0.2, -0.1 | 36.70 | 39.86 |
| `L1-actor1` | 3.05 | 3.05 | 3.04 | 3.04 | 3.04 | +0.5, +0.5, +0.2 | -0.5, -0.4, -0.3 | 39.07 | 69.42 |
| `L4-level` | 3.59 | 3.18 | 3.10 | 3.10 | 3.10 | +2.9, +1.6, +0.4 | +0.3, +0.3, +0.1 | 44.60 | 4.77 |
| `L4-orbit` | 3.08 | 3.05 | 2.98 | 2.98 | 2.98 | +0.9, +0.6, +0.3 | +0.2, +0.2, +0.2 | 46.00 | 4.75 |
| `L4-conker` | 2.76 | 2.76 | 2.74 | 2.74 | 2.72 | -0.2, +0.3, +0.0 | -1.1, -0.7, -0.4 | 36.98 | 76.98 |
| `L47-level` | 3.73 | 3.72 | 3.71 | 3.71 | 3.66 | +0.7, +0.8, +0.7 | +0.4, +0.4, +0.4 | 32.88 | 19.91 |
| `L47-orbit` | 3.61 | 3.60 | 3.58 | 3.58 | 3.52 | +0.6, +0.6, +0.7 | +0.3, +0.3, +0.4 | 33.12 | 19.06 |
| `L54-level` | 3.02 | 2.77 | 2.73 | 2.73 | 2.69 | +1.1, +1.1, +1.3 | +0.1, +0.1, +0.1 | 47.71 | 4.21 |
| `L54-orbit` | 3.45 | 2.83 | 2.80 | 2.80 | 2.78 | +1.8, +1.9, +2.2 | +0.0, +0.0, +0.1 | 48.12 | 5.52 |
| `L54-conker` | 3.70 | 3.70 | 3.57 | 3.57 | 3.57 | +0.6, +0.6, +0.6 | -0.3, -0.3, -0.2 | 34.54 | 43.87 |
| `L7-level` | 9.83 | 4.13 | 3.99 | 3.99 | 3.91 | +6.8, +7.2, +8.0 | -0.2, -0.2, -0.1 | 38.80 | 3.91 |
| `L7-orbit` | 3.20 | 3.20 | 3.08 | 3.08 | 3.05 | +0.3, +0.3, +0.5 | +0.0, -0.1, +0.1 | 44.92 | 3.05 |
| `L39-level` | 5.75 | 5.49 | 5.39 | 3.02 | 2.96 | +1.9, +1.4, +0.4 | +0.2, -0.1, +0.2 | 42.42 | 5.33 |
| `L39-orbit` | 5.34 | 4.10 | 4.00 | 2.94 | 2.94 | +3.7, +2.8, +0.8 | +0.1, -0.0, +0.1 | 42.78 | 3.99 |
| mean of 25 scenes | 4.23 | 3.60 | 3.50 | 3.36 | 3.30 | | | | 21.70 |

No scene is further from the game than before, in any column. The mean bias of the 25 scenes went from +1.49
to +0.03. The 5-bit frame buffer and its dither alone give a `mae` of about 2.6.

The `view` column moved with the `state` column where the view has the state of the capture (`L6`, `L12`,
`L7`). In `L1`, `L4` and `L47` it went up by 0.1 to 0.8 (`L4-level` 3.99 to 4.77): the view lacks the lights
that the frame has and is too dark there, and the renderer was too bright, which hid a part of it. The view
of `L39` is at level time 0, so its scrolled textures are at another place than the frame's.

#### 9. The clipper (shading)

The game's microcodes are the builds without a near plane. They cut a triangle at w = 0, at the far plane
and at a guard band of three times the view, into a fan, and the RDP shades each triangle of the fan with
its own plane (`docs/formats/gfx-ucode.md`, "The clipper": measured on the microcode). A floor polygon that
reaches behind the camera is cut far below the screen, and its shade near the camera comes from that cut.
The renderer had one plane over the whole triangle, cut by the GPU at the near plane: too bright by 17 on
the floor of `L7-level` and `L12-level`. Every large triangle that leaves the guard band has the same
error, a smaller one, which was the brightness bias of `L12-orbit`, `L4-level`, `L54-level`, `L54-orbit`
and `L39-orbit` (+1 to +3.7 before, +0.2 to +0.9 with the clipper).

The renderer now clips such triangles on the CPU for each camera, as the microcode does, and draws the
fans (`viewer/src/n64/clip.ts`, `viewer/src/render/n64clip.ts`). `L12-level` 10.83 to 4.20, `L7-level` 9.83
to 4.13, `L39-orbit` 5.34 to 4.10, `L12-orbit` 4.55 to 3.83, `L54-orbit` 3.45 to 2.83.

#### 10. The RDP's arithmetic (combiner, blender, lighting)

`scale.ts` finds the places of a frame where the dither pattern gives the RDP's 8-bit value `c` away: 14,285
blocks of 4 by 4 pixels of one colour (one channel each). There the renderer can be compared with the RDP
itself, to a fraction of a unit:

| Renderer | explorer - c, as a line | mean | mean of the absolute value |
| --- | --- | --- | --- |
| before | +1.13 + 0.0181 c | +2.08 | 2.15 |
| with the clipper | +0.14 + 0.0036 c | +0.33 | 0.50 |
| with the clipper and the RDP's arithmetic | +0.07 + 0.0001 c | +0.07 | 0.32 |

The slope of 0.0036 is 1/256 (0.0039). The RDP computes a combiner cycle `(A - B) * C + D` on bytes as
`((A - B) * C + D * 256 + 128) >> 8`: the factor counts 256ths, so a factor of 255 is not 1, and each
multiplication takes 1/256 off. The result is rounded, not cut: with a cut the line would be 0.5 lower.
What the renderer now does as the hardware does, and what each part is worth in the mean of the blocks:

- the combiner on bytes, with the factor in 256ths: the slope, 0.0036 to 0.0001;
- the lit vertex colour as whole bytes, as the microcode stores it (`docs/formats/gfx-ucode.md`, rule 1; the
  sweep's mean difference of 0.35 was this fraction): 0.09;
- the blender's fog mix of the actor render modes as whole bytes, the fraction dropped: 0.43 in the actor
  scenes (+0.66 without it, +0.23 with it);
- the shade colour of a pixel as a whole byte, and the three-point filter with 5 bits of each fraction, rounded:
  no change of the mean (they round).

The actor scenes keep a line of +0.58 - 0.0029 c in their 1,308 blocks. The cause is not known.

#### 11. The level clock (run-time state)

The texture scrolls of a level depend on the time since the level started. The `state` render now takes
the clock of the capture. The harness finds it from the frame itself: the game rewrites the origin of each
scrolled tile every frame, so the `G_SETTILESIZE` commands of the frame that the file does not have are the
scrolled ones, and `viewer/src/runtime/scroll.ts:texScrollClock` looks for the tick count that gives them,
nearest to the game frames that the capture code counted. `L39-level`: 1,913 ticks (counted: 776 frames, 1,552
ticks at two a frame; the scroll repeats every 1,280 ticks). Two errors of the renderer came out on the way:
the second tile of a mip-mapped scrolled texture is level 1 of the same scroll (half the position of the
first tile, with the first tile's period), and the second tile of a material without mip levels does not
scroll at all (`docs/formats/runtime.md`, "Texture scrolls"). `L39-level` 5.39 to 3.02, `L39-orbit` 4.00 to
2.94; the honey wall (materials 4, 5 and 6) 12.2, 8.6 and 9.6 before, 2.3, 3.3 and 4.6 now.

#### 12. Mip levels (texture filtering)

The renderer sampled the first two mip levels of a texture. 1,237 materials of the US models have three to
five. It now takes the level from the whole part of log2 of the level of detail and blends it with the next
one, as the RDP does (`docs/formats/displaylist.md`, "From RDP state to a shader"). `L6-level` 4.51 to 4.00,
`L6-orbit` 4.99 to 4.48; 0.02 to 0.08 in ten other scenes. `features.tsv`: mip-mapped level materials 3.13,
others 3.78.

### What is left, most visible first

1. The views do not have the lights that effects make at random (lighting, run-time state). Since the run-time
   lights ("Run-time lights") the views pick their point lights as the game does and run the light
   callbacks; what is left: in `LEVEL_W2_OUTSIDE_MOLEHOLE` the ground flashes of zone 24 (type 21, colour 255, 232,
   178, radius 7) and the flak bursts of the type-19 zones (white, radius 70 to 100, 8 to 20 frames), both random
   (`docs/formats/runtime.md`, "Lights no zone makes"): `L4-orbit` 4.75 against 2.98 in `state`, `L4-level` 4.77
   against 3.10. The effects that are ported draw from the game's random generator, but not at the moments of the
   captured session: a jitter or flicker light can be in another phase (`L47-level` 9.55 against 3.66, with its
   flicker light dark in the view at that frame and at its peak in the game's; `L54-level` 6.34 against 2.69). All
   these `view` rows are too dark (bias -2 to -9), and the rasterizer's fixes, which took a brightness of +0.3 to
   +2.9 out of the renderer, made them darker still: with `--clip 0 --rdp-math 0` they are at the numbers of
   "Run-time lights" (`L4-level` 3.99, `L47-level` 9.29, `L54-level` 5.17). The actor scenes' `level` variant takes
   the directional light from the game's camera now ("Run-time lights: the game's camera and the lights that
   follow"): `L4-conker`, `L6-conker` and `L12-actor1` are at `state`; nearly all the rest is the light's easing
   after a camera turn (with `gPlayerLightDirs` of the RAM copy the rows are within 0.4 of `state`, but `L54-conker`
   1.1). The model view itself has no place in a level:
   its `view` rows stay at 22 to 107. Open items: `docs/formats/open-questions.md`, R1.
2. Objects and actors are not in the level geometry view (missing objects). Evidence: `otherLayers` is 5 %
   to 75 % of the frame. The assembled level view will cover this.
3. The `state` render of an actor does not take the eye and expression textures of the capture (run-time
   state). Evidence: `L6-conker` material 13, the decal of the eyes: 84 over 157 pixels in the capture where
   Conker blinks, 3.2 in `L6-conker-fog` where he does not. `features.tsv`: actor decals 39.
4. Attachments are not in the model view (missing objects). Evidence: `gameOnly` of `L12-actor2` (25 %),
   `L12-actor3` (19 %), `L1-conker` and `L1-actor1` (70 % and more: the capture's mask has more than the
   actor there).
5. The actor scenes keep a small error that falls with the brightness: +0.58 - 0.0029 c in the blocks of
   "The rasterizer", item 10. The blender's fog mix is the part of the pipeline that only they have.
6. Texture detail. What is left in the level scenes (2.7 to 4.5, with the dither's 2.6 in it) has no bias in
   any material with 2,000 pixels or more: it is the place of single texels. The renderer takes the level of
   detail from the GPU's derivatives; the RDP takes it from the next pixel in x and y of the same scanline
   walk. Not measured apart.
7. Not checked by any scene: `G_TD_SHARPEN` (no model display list of the US ROM has it), a material with
   the LOD bit and one level where it is minified (the RDP should then read the first tile for both
   texels; 34 materials, on characters), coverage and dither. A blender cycle with B = 1 is the pass cycle
   in every model display list (P and M the pixel, A 0), which the shader has exactly. Texture generation
   has 14 pixels (3.6).

## Limits and known problems

- Two runs do not give the same frames bit for bit. The emulator runs as fast as the host allows, and the
  number of frames before a capture differs a little between runs. Level scenes repeat within 0.05 `mae`.
  Actor scenes move more, because the actor is at another frame of its idle animation: in three runs,
  `L6-conker` gave 2.79, 4.13 and 3.29, and `L6-conker-fog` 4.58, 7.96 and 4.54 (on the earlier frame
  scale). Judge a renderer change
  by the level scenes first, and repeat the capture when an actor scene moves alone.
- The emulator sometimes dies as it starts (a bus error before the first frame) when several containers
  start at once. `fidelity.sh` tries such a run again, up to three times.
- The game frame has 5 bits per channel and a dither pattern. The renderer does not emulate them, so
  `mae` does not go below about 2.6 and `psnr` not above about 38 dB. `psnrBlur` goes higher.
- The `state` variant takes the lights, the colours, the fog words, the render mode table, an actor's
  lighting bits, the bone matrices and the level clock from the capture. It does not take the eye and
  expression textures, or tile sizes that something other than a level's texture scroll set. Differences in
  those stay in the `state` rows.
- The level clock is the tick count that explains the most scrolled tile commands of the frame. A level
  without a scrolled texture in the picture keeps the clock at 0, and two scrolls with different periods
  that are both out of the picture cannot be told apart.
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
| `results-baseline.tsv` | the same scenes on the renderer of commit `6258b305b` |
| `viewer/scripts/fidelity/run.ts` | renders the scenes in the explorer and compares |
| `viewer/scripts/fidelity/scale.ts` | checks which 8-bit value a 5-bit step of the game frame stands for, and the renderer's bias where the RDP's value is known |
| `viewer/scripts/fidelity/framedl.ts` | reads the state of a frame from its display list in RDRAM |
| `viewer/scripts/fidelity/scenes.ts` | builds the reference, the mask and the explorer scene of each scene |
| `viewer/scripts/fidelity/harness.html`, `harness.ts` | the page that renders one scene with the explorer's decoders and renderer |
| `viewer/scripts/fidelity/lib.ts` | PNG files, frame buffer conversion, the metrics |
| `viewer/scripts/fidelity/objects.ts` | the level view's culling against the game's draw lists, object by object, from the RDRAM copies |
| `viewer/scripts/fidelity/silhouette.ts` | the assembled level's objects (with and without the game's culling) against the pixels the game drew in front of its level mesh |

### Objects and actors in the level scenes
The `level` scenes compare the level mesh only. Two more scripts check what the assembled level view
(`lvl/<level>`) shows of the placed objects and actors, with the game's camera of each capture:
```
scripts/heavy.sh node scripts/fidelity/objects.ts --captures ../build/fidelity [--verbose 1]
scripts/heavy.sh node scripts/fidelity/silhouette.ts --captures ../build/fidelity [--only L6-orbit]
```
`objects.ts` needs `symbols.txt` of the capture directory (the test ROM's symbol table): it reads the zone tree,
`db_Object_array`, view 0's draw list (`gViewDrawLists`), `movement_obj`, the view matrix and the frustum constants from RAM. Both print numbers only. The
results and what they mean are in `docs/formats/levels.md`, "Visibility".

### Addressing a static table in a poke
IDO writes no symbol for a file-`static` table, so a poke cannot name one. The fog scenes write the static
`gFogPresets` table of `src/game/Env/Fog/fog.c` (9 presets of 16 bytes) through the next listed symbol: `"at":
"D_8008CD00"` with offsets −144, −140 and −136 reach preset 0 at 0x8008CC70. Use the same method for other static
tables; avoid `find:` signatures, which put game bytes in the scene file.
