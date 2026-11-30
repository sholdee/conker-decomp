# Open questions

This is the one list of what is still not known about the formats and the run-time state that Conker Explorer shows.
It replaces the "Open questions" sections of the format docs and the open questions in the workers' findings
(triage of 2026-11-29). Each item has a class, the evidence so far and the next step:

- **(c) experiment**: a run of the game settles it. The step is a `tools/dyntrace` run (probe rows are in the format
  of `tools/dyntrace/probes.tsv`: function, where, tag, expressions).
- **(d) research**: it needs more reading of the decomp, a disassembly of a version that has no C (EU, debug, ECTS),
  or new code in the explorer. The effort is an estimate.
- **(e) closed**: it cannot be answered from our evidence, or the answer would change nothing in the explorer. The
  reason is given.

Evidence comes only from this repository's decomp, the ROMs and runs of the game. Two scripts help:
`viewer/scripts/triage/xref.ts` lists the relocations of the build's objects that name a symbol (who loads, stores or
calls it), and the other scripts in `viewer/scripts/triage/` measure the ROMs (run them through `scripts/heavy.sh`).

The answers that the triage found are in the format docs. They are listed at the end, under "Answered".

## The nine that matter most

Ranked by what they change in the explorer's correctness or coverage.

| # | item | class | effect |
|---|---|---|---|
| 1 | [Guessed textures](#t1-the-guessed-textures) | d | 493 US texture files (6.4%) are shown with a guessed format and count as not decoded. 484 of them (and 2 readings that are not counted) are proven never drawn, so they count as identified dead data |
| 2 | [Level lights that effects make at random, and light events](#r1-level-lights) | e, d | the level views of `L47` are still 8.6 to 9.6 (of 255) away from the game's frames, against 3.5 to 3.7 with the frame's own lights |
| 3 | [Clips with another bone count](#a1-clips-with-another-bone-count) | d | 31 US and EU anim table entries, 3 props and the debug boxes are skipped or stand in the bind pose |
| 4 | [Cutscene camera and actor conventions](#c2-cutscene-conventions) | c | roll sign, actor facing, subtitle box and ticks per frame of the playback are not checked |
| 5 | [Block loads with a dxt that does not fit the tile](#t2-block-loads-with-a-foreign-dxt) | d | 16 US display-list textures may be read with the wrong row order |
| 6 | [World fog](#r2-world-fog) | d | the fog range of every level object drawn with `G_FOG` is not known |
| 7 | [Angle conventions of camera poses and spawn headings](#l1-angle-conventions) | c | the camera-pose glyphs, spawn heading ticks and the horror-intro sky may be mirrored |
| 8 | [Script opcode meanings](#s1-script-opcode-meanings) | d | 40 handler opcodes and the effect class still show numbers; 414 have names (119 of the US scripts' 4772 constant calls stay numbers) |
| 9 | [Weak readings on debug and ECTS](#t3-weak-readings-on-the-prototypes) | d | 378 debug and 316 ECTS readings are shown but not counted, because the prototype census proves few textures unused until the icon index is bounded (T6) |

## Textures

### T1. The guessed textures
**(d)**. The load census (`evidence/census.ts`, [textures.md](textures.md), "Load census") did the dyntrace run that
this item asked for, over every level, the front end, the pause menu and the matches. With the evidence modules,
504 of the 1000 guessed US textures are counted now. 493 are still guessed (1,259,620 bytes). All of them but the
10 character texture-table entries (T7) are proven never drawn, so they are identified dead data (486 textures with
2 of the 3 readings that are not counted, 1,252,836 bytes): they count as identified and never as decoded
([textures.md](textures.md), "Identified dead data"). EU has the same at its ids. What stays open is their format,
which changes the decoded figure and the picture, not the identified figure. The structure tests read only CI images
and mip chains.
Next: a structure test for the other formats (RGBA16, RGBA32, IA, I), with its own calibration on the textures that
the game describes. A byte-identical copy in a version that is not checked yet is another route.

### T2. Block loads with a foreign dxt
**(d)**, about 2 hours. 16 US display-list block loads have a non-zero dxt that does not match the tile's line (for
example dxt 132, about 15.5 words, with a 4-word line), so the RDP swaps odd *load* lines that are not tile rows.
The index reads these textures as linear. `blockLoad` (used for the particles) already simulates such a load.
Next: run the 16 loads through `blockLoad` and the tile read, and compare the two readings by their noise score. A
fix changes pixels, not coverage; add a test that pins one of the 16.

### T3. Weak readings on the prototypes
**(d)**. A reading that only a twin, a prototype or a structure test decides counts only with a proof that the game
never draws the texture. US has that proof from the decomp and the traces, and EU from the US code relinked
([textures.md](textures.md), "The census on EU"): both count 494 such readings and leave 3. The debug and ECTS
prototypes have a census of their own code ([textures.md](textures.md), "Load census of the prototypes"). It counts
14 and 11 such readings and leaves 378 and 316, and it makes 45 and 42 guesses dead data. It proves little until the
icon index of `text_drawQueue` is bounded in their code (T6). It also leaves these:
- ECTS: the 144 files of the two sky blocks of set 6 are loaded by the sky preload and drawn by no face. The proof
  that nothing draws them needs every reader of `gTextureAddrs` in the ECTS code.
- ECTS 0x7F5 has a `code` reading from the US `hud_drawImagePanel` constant, but the ECTS code never loads it.
  `CODE_TEXTURE_IDS` carries US constants to the other versions by their bytes. A constant that the version's own
  code does not have should give a `prototype` reading there. `linkConstants()` can tell.
- The two prototypes get no twin readings: `evidence/twins.ts` has a table for US (and EU, at its ids) only. With a
  table per version, more of their dead data can get a reading.
- The prototypes keep the nine ids below their `&D_11AD` reachable: the proof that `gHudClockTime` is never negative
  (`census.ts` `CLOCK_NOT_NEGATIVE`) reads the US and EU scripts and code only.

### T4. 0xEBF: half a file
**Answered** (2026-11-29). `D_80091858 = {0xEBF, 1, 0, 64, 64, I4}` (`texturetables.c`, `gEffectAnimTextures[66]`)
is the only load path of 0xEBF, and every `TextureDesc` load reads frame 0 of a single-id desc
(`sprite_setSharedTexture`, then `sprite_loadTexture` with frame 0). So the first 2048 bytes are I4 64x64, and the
other 2048 are never read: identified dead data ([textures.md](textures.md), "Load census").

### T5. Other texture questions
- **(c)** The menu runs of the census sweep use the container command by hand. An `--input` for the `attract`
  scenario of `dyntrace.sh` can replace that.
- **Answered:** the cutscene part-set binds (`gCutsceneAttachTexIds`) are evidence now (`evidence/named.ts`): 0x1063 and 0x1C0C
  are `dl-runtime`, and 0x1064 and 0x1065 are proven never loaded.
- **(d)** The other writers of `Actor.swapTexture` (`actorexplode.c`, the multiplayer team colours, the cutscene
  events) are assumed to store texture-table indices, as `actor_bindSwapTextures` reads them. Porting them would turn
  `dl-table` readings into `dl-runtime` evidence. About 3 hours.
- **(d)** Debug and ECTS: the bank-9 numbers of the `CODE_BINDS` models come from comparing files, not from code;
  ECTS has no `texturetables.c` layout that the C explains ([containers.md](containers.md)). Needs a disassembly of
  the debug build's texture binds. About a day.
- **(d)** Conker's microcode commands 0x10-0x1F (and the vertex-colour-like words after them) are treated as "draw
  here"; their encoding is not decoded. The microcode harness (`src/gfxrsp/`) can run them; about a day.
- **(e)** Why some mip chains stop early (32x64 CI4 at 2x4, 64x32 CI4 at 1x1): a property of Rare's tools. The
  decoder reads what the tiles load.
- **(e)** `ringeffect.c` loads `gEffectTextures[67]` as a CI4 mip chain under an IA4 render tile. Its `TextureDesc`
  decides the texture already; the mixed tile setup changes only how a ring would sample it.
- **(e)** Real ambiguities such as tex 1645 (CI8 32x66 twice, 48x44 once): the pick follows the use counts and is
  flagged. A T1 run would settle them as a side effect.
- **Answered:** a separate coverage figure for the guessed bytes that the game never draws. Core `Decoded` has the field
  `dead`, and the coverage report has the status `dead` (identified dead data: identified, never decoded). See
  [textures.md](textures.md), "Guesses".
- **Answered:** ECTS particle files 17 and 18 hold 6 and 8 frames where its `gParticleTexInfos` says 5. No ECTS level
  loads either file, so the extra frames are proven unused and count as padding ([textures.md](textures.md), "ECTS files
  17 and 18").
- **(e)** The last column of a 2D sprite with a border (`beam_showFadeSprite`) loads `w * h` texels while the render
  tile reads rows a whole word long. The files are stored at the rounded width, so the reading counts the whole file;
  nothing is left to find.
- **(e)** Particle segment binds (`modelparticle.c:particle_bindSegmentTexture`) are not ported: they can bind only
  first ids of `gEffectTextures` entries, which the desc scan already decides.

### T6. The `#` icon bounds of the prototypes
**(d)**, about two days of reading for ECTS and more for debug. The first estimate, half a day, was too low.

**PARKED (2026-11-29).** The census bound stays 254 (`ICON_INDEX_MAX`), and no texture status changes. The work
below stays in the code and the tests. Three things stop the rest:
- A warm boot (the reset button) keeps the `.bss`: the init code clears it on a cold boot only. So the settings
  and the menu state keep their last values, also from the middle of a function, and every bound that reads
  `.bss` state holds from a cold boot only.
- The invariant of the menu state, which the ECTS mode name and the language need. The match-score stores of
  fn_151CB09C (one has an upper test only) and nine places where the menu state pointer leaves a function stop it.
- The loader of the menu text (0x151CB938) is not checked: the file index, the size of the pointer table, and the
  table entries after the strings of the file.

The census of the prototypes proves little today ([textures.md](textures.md), "Load census of the prototypes").
It needs a bound of the icon index of `text_drawQueue` from the prototype code. `node->icon` is a u8. So the census counts the
`gHudIcons` records 0 to 254. The `.data` after the table (92 records on debug, 51 on ECTS), read as records,
reaches most ids. Today 57 of 1039 unexplained debug textures and 48 of 990 ECTS ones are never loaded. With the
index inside the table the numbers are 826 and 564.

Done (2026-11-29, in code and tests. See [textures.md](textures.md), "The `#` calls"):
- Every call of `text_print` and `text_printAt` is listed with its format (`test/iconargs.ts` `printCalls`,
  `protocensus.ts` `hashCalls` and `variableFormats`). Debug has 52 `#` calls and ECTS 33, all with the format `"#"`.
- The reading starts from the calls. Some `.data` words point at bytes that start with 0x23: debug 0x8005F48C,
  0x8005F7C4 and 0x80063DA4, and ECTS 0x80072414 and 0x8006CE2C. Such a word can be a format only through one of
  the formats that are not constants (open, below).
- The 23 `#define` strings of ECTS are argument words of calls to one function (0x15130EA8). That function stores
  its argument registers and returns. The test pins its seven instructions.
- 41 debug and 26 ECTS arguments are a constant or a comparison plus a constant. The largest are 88 and 51. Both
  are inside the tables.
- `gPauseConfirm` (debug 0x80068D94, ECTS 0x800770F0) is 0 or 1, from every store to it.
- `gRoster[i] + 1` (two calls for each ROM) is 1 to 4. Every store to the roster stores -2 to 3. The two loop
  counters get their bound from the test of their loop. Each register that can carry a roster pointer out of a
  function is not used there. Each call is behind a branch on the sign of the byte.
- The slot counter + 1 of `hud_drawModeMenuOverlay` (one call for each ROM) is 1 to 4. The loop ends at the slot
  count, a byte of the frame that is 2 or 4.
- When every `hashCalls` entry has an interval and `iconOpen` is empty, `protoIconIndexMax` gives the bound to
  the reachable set. Today it gives 254 on both ROMs. It does not look at `variableFormats` (below).
- The value icon of the ECTS option menu (0x151C8E50) is 15 to 22 (cold boot) (2026-11-29). The test runs the ECTS
  code (`test/mipsrun.ts`): the descriptor walk gives settings 9, 20 and 21 a value icon, and every store to the
  settings keeps them in their range plus or minus one. The settings start as 0 after a cold boot, which is in that
  range for the three; a warm boot keeps them (above). See [textures.md](textures.md), "The `#` calls". So 32 of
  the 33 ECTS calls are bounded.

Open on ECTS (one call and the formats). Both need one invariant of the menu state (0x800D0BA8, 0x90 bytes, behind
the pointer 0x80077128). The test pins the stores named below and proves no bound from them.
- **The mode name** (0x151C6088). The icon is `lh` of mode record `first + i` of the table at 0x80091324, or that
  value + 1. `first` and the count come from a byte table of mode counts. The index of that table is
  `displayedStop`, offset 0x2C of the menu state (0x800D0BA8, behind the pointer 0x80077128). The bound needs
  `displayedStop` from 1 to 7 on that page. This is what the camera function (0x151CBB5C) does. It is read, not
  pinned:
  - The node count is 6 for `menu` (0x3E) 0, and 8 for other values.
  - At its end it sets `displayedStop = currentStop`, adds 1 on one path, wraps up and down by the node count, and
    maps the result through a byte table (0x80091200) for `menu` 1. So `displayedStop` is 0 to 7 for a
    `currentStop` (0x2B) from -6 to 10.
  - `currentStop` gets the constants 0, 4 and 5. The idle path subtracts 1 and wraps. The end of a step adds 1 with
    no wrap (0x151CBD7C). A step runs while `stepSpeed`, the float at offset 4, is not 0, and its end sets
    `stepSpeed` to 0. Only the idle path makes `stepSpeed` non-zero, before its wraps.
  - So the proof needs an invariant over frames: `currentStop` is 0 to 8, and at most 7 while `stepSpeed` is not 0.
    It also needs every store to offset 4 in other functions. It needs the indexed stores into the byte arrays
    at 0x2E to 0x3D too, because an index of 4 reaches `menu`.
  - `unexplainedEscapes` leaves nine escapes of the menu state pointer: two calls of 0x10006870 with the pointer in
    `$a0`, and functions that return through the handler table at 0x80077140.
  - Read since (2026-11-29): `displayedStop` 0 leaves the page at once, and 1 to 7 gives the mode records 0 to 12
    (the counts at 0x80077234 are 1, 1, 1, 5, 1, 2, 2). The largest name is 47, and the name + 1 is 48. The proof
    that is left is the invariant: `menu` is 0 or 1, `currentStop` is 0 to 8 and at most 7 while `stepSpeed` is not
    0, so `displayedStop` is 0 to 7 (the byte table at 0x80091200 maps 0 to 7 to 0 to 7). Every store with a fixed
    offset fits it: `currentStop` gets 0, 4, 5, - 1 with a wrap, + the node count, - the node count, and + 1 at the
    end of a step; `stepSpeed` gets 0 or, in the idle path before its wraps, one of two constants.
  - What stops the proof:
    - Five stores of fn_151CB09C add to the scores of a match (bytes at 0x45 + i, shorts at 0x56 to 0x62 + 14 * i).
      Four have an index that the code tests for 0 or more. The fifth (0x151CB2B4, 0x5E + 14 * j) uses the index
      of its second argument in the player array (0x800B3DE8, 0x324 bytes each) and has an upper test only. With j
      = -2 it reaches offsets 0x42 and 0x43. The one caller is 0x1505A9A4. The upper tests read the player counts
      (0x800770E4, 0x800770E8), whose stores are not read.
    - The stores of `save_updateMenuPages` with an index are in one loop over the four controllers. Pinned: the
      counter starts at 0, gets + 1, and the loop goes on while it is not 4. Not pinned: that each round adds 1
      exactly once, and that the second counter (the offset of the shorts, + 2 for each round) keeps step with it.
    - Nine places where the pointer leaves a function. Two are `bzero` of the scores (0x56 for 0x38 bytes, 0x45
      for 0x10 bytes). The others are a pointer left in `$a2` or `$a3` at a call, and functions that return with
      the pointer in `$v0` to a caller that is found through the handler table at 0x80077140.
    - The start. A cold boot clears the memory from 0x80017F90, so the menu state starts as 0. A warm boot clears
      from 0x800DE630 only, and `save_initMenu` does not set `displayedStop` or the mode index. So after the reset
      button the two bytes keep their last values, also from the middle of the camera function (where
      `displayedStop` can be 8 or 9 for a moment). The camera function is called from 0x1511A89C, not from the
      menu pages, so the order of the two in a frame is one more thing to read.
- **The language** (`gSettings[10]`). Shown since (2026-11-29) by a run of the end of the option menu with every
  mask of its two callers: the only stores that can change it are the steps of the option menu under its cursor
  (0x800771CC), and the cursor that a call leaves is 0 to 21 and on an option of the mask. One caller passes
  0x300200 or 0x308200 (0x151C4F08). The other (`save_updateOptionsPage`, 0x151C63CC) passes a word of the table at
  0x800913EC, picked by byte 4 of the mode record of the mode index (offset 0x42 of the menu state). No mask has bit
  10 for a mode index from -6 to 14. So the language stays 0 if the mode index stays in that range.
  - The mode index has one store with a fixed offset (0x151C6014): the page cursor (offset 0x41) plus the first
    mode of the stop. The page wraps the cursor by the count of the stop once, not to the count, so a cursor from
    the stop with 5 modes can stay above the count of the next stop. With `displayedStop` 1 to 7 and the page
    cursor 0 to 4 before the step, the mode index is 0 to 14 (on the last stop, whose first mode is 11, the cursor
    is at most 3 after the wrap).
  - It is not proven that the language can leave 0, and not proven that it cannot. What is left is the invariant
    of the menu state above.
- **The formats that are not constants** (11). Eight are entries of the two text pointer tables: the table at
  0x800D0D40, and the 80 pointers at the address in 0x800D0C38. The loader 0x151CB938 fills them with pointers
  into the menu text file of language `gSettings[10]`.
  - The files of language 0 hold no 0x23 byte. Files 0 and 2 of languages 1 to 4 are packed twice in this ROM.
    The game unpacks once, so it reads packed bytes as strings, and 0x23 bytes are among them. The test pins this.
  - The saved record does not set the language. `save_readSettings` fills the settings with -1 on every path. The
    test pins this.
  - Still needed: the language (above). The file index that the loader gets (its two callers are 0x151CA264 and
    0x151CA274; the index is its argument - 1, and for index 0 it also loads file 2). That no call uses a table
    entry after the strings of the file: the loader stores one pointer for each string and does not clear the
    rest, so a later entry keeps a pointer into a buffer that the loader freed. The loader has no test against the
    size of the table either (152 words up to `gSettings`), and it takes 80 strings from file 2 with no test against
    the end of the file. The three pointer variables: 0x800D0F28 and 0x800D0F04 are table entries 0x7A and 0x71,
    and 0x800D1044 is the text entry buffer, whose writers are not read. Four more calls of the option menu pass a
    table entry as the argument of a `%s` (0x151C8ED0, 0x151C8F10, 0x151C8F74, 0x151C8F94). Whether a `#` in such
    a string takes an argument word is not read.

Open on debug (six calls and the formats):
- **The mode name** (0x151E2878). As on ECTS. The menu state is behind the pointer 0x80068DD0, and the instance is
  at 0x800C1520. The debug camera function wraps `currentStop` immediately after the + 1 (0x151E8C28), as the US C
  does.
- **The option menu** (0x151E598C the label, 0x151E5A5C the value). The function has 710 of the 977
  instructions of the US one. The ECTS test shows the way: run the walk and the stores (`test/mipsrun.ts`).
- **`gMenuListCategory + 0x42`** (0x151E1B98). Its stores step it and wrap it: store, compare, store again. Each
  needs a reading that follows the branch.
- **`gTeamColorIds[i]` plus 0x4C or 0x59** (0x151E4068, 0x151E684C). The value is a copy from the team setup
  record that the menu selection picks. The proof needs the selection: the cursor and the mode counts. It also
  needs the order of the pages, because some modes have a negative team setup index. This call makes debug the
  harder ROM.
- **The formats that are not constants** (21). No menu text file of debug holds a 0x23 byte (pinned). Still
  needed: the writers of the pointer tables, and the text entry buffer. The text box lines: three functions with
  the US instructions print them, and the callers of the text box constructors supply them. The debug display at
  0x1503FA64 formats into a buffer on the stack.

The tools for the rest are in `test/iconargs.ts` (`valueReader`, `defReader`, `liveReader`),
`test/statewriters.ts` (`stateWriters`, `unexplainedEscapes`) and `test/mipsrun.ts` (`Machine`: runs a block of
the build's code on a chosen state). To close a ROM, first show that no format in `variableFormats` holds a `#`
(`protoIconIndexMax` does not check them), then clear its `iconOpen` and fill the intervals in `hashCalls`. The
census takes the bound from there.

### T7. The 10 US character texture-table entries
**(d)**. 0x3B0, 0x792, 0x7B5, 0xC1D, 0x1006, 0x1109, 0x11F7, 0x1E25, 0x1E34 and 0x1E37 (EU: the same files at the EU
ids) are loaded or loadable, and no tile reads them ([textures.md](textures.md), "Character texture-table entries").
They are the only US and EU textures that are neither decoded nor identified (14,528 bytes). The bind sweep
(`tools/dyntrace/texbind.tsv`) saw no bind of any of them, so a probe at the draw has nothing to log. What is left is
a `loaded-never-drawn` proof (every writer of `Actor.eyeCode`, `swapTexture` and `expression` for the owning models,
the scripts with variable arguments, and the segments that later models inherit), or the maintainer's decision that
they stay uncounted.

### T8. Checks that are still loose (PR #77 re-review)
- EU option menu: the per-option steps (EU 0x151E4428-0x151E443C, `$s0`/`$s7` at 0x151E43D8/43E0) are read but not pinned,
  and the fade value stored to 0x8B($sp) (from EU 0x800E0EB4 or `gSettings[sel]`) is not bounded.
- `gSettings` range, on EU: read and pinned (2026-11-29; [textures.md](textures.md), "The settings, read from the EU
  code"). `save_validateSettings` resets every one of the 28 entries that is out of range (run on the EU code for
  every byte value), the EU settings screen stores only to `gSettings[23, 24, 26, 27]`, and the four settings with
  a value icon (9, 20, 21, 25) get no store with a fixed offset. Still not read: the option menu's steps of the
  selected setting, the source of the copy in `save_initMenu`, the indexed stores of six functions into the objects
  next to the settings (from 0x800E1030, and 0x800E1000 to 0x800E100F), and two places where a settings pointer
  leaves a function (0x151DFD04, 0x151E6288). On US it is a C reading that no test shows (the US control skips the
  option menu).
- Format pointers held in `.data`: narrowed. `printCalls` (`test/iconargs.ts`) now lists every call of `text_print`
  and `text_printAt` on US and EU and resolves the format from the call: it finds the same 53 and 59 `#` calls as
  the reading from the strings, 40 calls with a constant format without a `#`, and 29 whose format is a word load
  or a buffer on the stack. So US 0x80086E0C (in gPartSets) and 0x8008ABD4 (in gAttachSpawnSlotLists), and their EU
  counterparts, can be a format only through one of those 29 loads. That each load reads a text table, a text box
  line or the text entry buffer is a C reading; no test follows the loads.
- The prototype menu test accepts the index registers by name (`$s1`, `$a1`). The range of `j` is not shown.
- `drawsImagePanel(v) === p.imagePanel` compares a value with itself. It could check `p.hudSites` instead.

## Rendering

### R1. Level lights
Mostly answered. The ten-nearest pick (`light_pickLights`), every light callback (`levellights.c:light_runCallback`:
pulse, jitter, flicker, cycle, lightning, flash, colour animation follow, and the lights that hang under a world object
or a lamp: 7, 17-19, 51-54, 73-75, 80-85), the lab's sway lights (`level_setupLab`), the disco ball zone (type 22),
`light_setDaylight` (day or night: `RuntimeState.daylight`, day by default, a new game; the sky part is not ported) and
the floor material's dimming of an actor's ambient (`light_getAmbientAt` arg5, for the actors whose update runs the
floor probe) are ported and run on the level clock ([runtime.md](runtime.md), "Lights"). 176 of the 204
US zone lights with a callback run an effect; the other 28 have an effect without an update, which an event starts.
`level_setupThroneRoom` and `level_setupHarbour` make no point light (flare glows; a world object's work). The lab's
models update before their lights in a frame (the C's object type order, and a `tools/dyntrace` run: answered). The
fidelity `level` variant of the actor scenes takes the directional light from the game's camera (`Camera.CameraPitch`,
`TrueCameraAngle` in the RAM copy): `L4-conker` 19.31 to 2.73, the `state` number; the mean of the nine actor scenes
32.94 to 17.46 (`tools/fidelity/README.md`, "Run-time lights: the game's camera and the lights that follow"). What is
left:

- **(e)** Lights that effects make at random: in `LEVEL_W2_OUTSIDE_MOLEHOLE` the ground flashes of zone type 21
  (colour 255, 232, 178, radius 7) and the flak bursts of the type-19 zones (white, radius 70 to 100, 8 to 20
  frames); the gameplay lights (attachments, weapons, particles, the multiplayer player marker, cutscene tracks).
  And the ported effects draw from the game's random generator, but not at the moments of a captured session: a
  jitter or flicker light can be in another phase (`L47-level`: its flicker light is dark in the view at the
  capture's frame and at its peak in the game's), and so can a lamp's swing or the disco ball's start rotation. A view
  cannot match one session's random moments; the evidence is the `view` rows of `L4`, `L47` and `L54` (too dark by 1
  to 9: `tools/fidelity/README.md`, "What is left").
- **(e)** The directional light is eased 3 % a frame towards the camera: after a camera turn `gPlayerLightDirs` lags
  behind it (`L12-actor2`, `L12-actor3`, `L1-actor1`, `L1-conker`; with the eased value of the RAM copy these rows are
  within 0.4 of `state`). The viewer has no camera history and puts the light at rest.
- **(d)** Light events: event 0x33 (the flash lights, callbacks 56 and 57), the switch events 0x17, 0x18 and 0x1F of
  `light_handleEffectEvent`, `light_setGroupDisabled` from scripts, the swinging lamps' toggle (message 0x1E) and the
  disco ball's spin presets (message 0x32). None falls out of the ports: they need the scripts and cutscenes that send
  them.
- **(d)** What the follow lights and the floor dimming take from gameplay: the ray test leaves out collision map 2
  (the objects; `collision_castRayWorld` tests them after map 0) and takes the nearest hit of all of map 0 where the
  routine stops at the first quadtree cell with a hit; the floor under a placement is map 0's (`collision_findFloorEx`
  also tests the objects, with `gFloorQueryReach`, and an actor moves off its placement); which actors probe the floor
  follows every update handler of `gActorUpdateHandlers` (`viewer/src/formats/level/floor.ts`); a `prop_sway` object (light callback 7) moves only while a view
  draws it, which the viewer does not track. About half a day for map 2.
- **(d)** `light_setDaylight`'s sky: `env_setSky` (4 by day, 6 or the stars at night) and the header's background
  colour in the windmill, cog land, the dog fish, the barn outside, the bank entrance and the training level. The
  assembled level builds the sky once from the header. About 2 hours.
- **(d)** Local ambient and directional zones (types 15 and 24, `light_findZone`): not applied (no fidelity level has
  one). About 2 hours.
- **(e)** In the orbit captures `L1` and `L4` the port takes the same ten lights in another order (the capture code
  sets the camera inside `camera_buildViewMatrix`, so the game's pick probably reads `Camera.eye` and `target`).
  The microcode sums the lights, so the order changes nothing in the picture.

### R2. World fog
**(d)**, about 2 hours. `gfx_drawObject` sets `G_FOG`, but no C sets `G_MW_FOG` (no `gSPFogPosition`; the only
`gMoveWd` calls are in `pointlight.c`). `fog.c` computes `gFogNear`, `gFogFar` and the colour.
Next: count `G_MOVEWORD` index 8 in every ROM display list (the `dl.ts` statistics), and read the microcode's default
fog words in DMEM with the `src/gfxrsp/` harness. Then the fog factor that the stock code puts in alpha (442
vertices) can be compared.

### R3. Other rendering questions
- **(d)** Local ambient and directional zones (types 15, 24) are not applied to actors; an actor's lights depend on
  where it stands (`light_pickLights` with mask 2). Exact for the level meshes. Part of R1.
- **Answered:** the clipper. The .NoN microcodes cut at w = 0, the far plane and a 3x guard band, and the renderer
  follows it (`n64/clip.ts`, checked against the microcode's RDP triangles in `test/gfxucode.test.ts`). Its texture
  coordinates were not compared separately; they are mixed by the same instructions as the colour.
- **(d)** `G_BRANCH_Z`, `G_CULLDL`, `G_MODIFYVTX` and texture rectangles were not compared with the microcode. No
  model display list uses them. About half a day with `scripts/gfx-ucode.ts`. `G_TD_SHARPEN` is never used by a US
  model display list, so it stays unexercised.
- **(d)** A material with the LOD bit and one level ([displaylist.md](displaylist.md), "Mip-mapped textures": 34 US
  materials have the LOD bit with `G_TEXTURE` level 0) was not checked against a frame: the fidelity frames do not
  show one where it is minified. Next: a fidelity scene with such a material far from the camera.
- **(d)** What microcodes A, B and C of the code block are for (text 0x1718, 0x1710, 0x1730 bytes). No C references
  them below `gUcodeRomTable`'s offsets ([code.md](code.md)). Running them on the RSP harness would show what
  commands they take. About a day.
- **(e)** Stale normals: a lit display list without `G_MOVEMEM` 14 takes x and y of its normals from the draw
  before it. It shows only on objects with status bit 2 near a point light; the renderer follows the microcode.
- **(e)** The model view has no level around a character, so it shows the default lights. That is a choice of the
  view, not a gap in the knowledge.

## Cutscenes

### C2. Cutscene conventions
**(c)**, about 3 hours. Not checked against a run: the sign of `math_mtxRotateRPY`'s roll (taken from the asm's
rows), the actor facing (`theta` = yaw + 180 through `math_mtxRotScaleF`), the subtitle box position when the
track's pitch and yaw are 0, the heading on a curved segment (`cutscene_getTrackHeading` takes start − end there, end
− start on a straight one), and the game's ticks per frame (2 to 20, `sched_startGfxTask`; the playback shows 2; on EU
a frame of 2 PAL retraces moves the file time by 2 or 3 ticks (2.4 on average), see [cutscene.md](cutscene.md), Clock).
Next: one cutscene with probes on `cutscene_applyObjectTrack` (entry: `target->theta; target->xpos; target->zpos`)
and on `sched_startGfxTask` (`gSchedRetraceCount`), plus the view matrix from `camera_buildViewMatrix`; replay the
same ticks in the stage and compare.

### C3. Other cutscene questions
- **(c)** An actor that is already in the level at the start (`actor_findOnPath != NULL`) keeps its gameplay
  animation; the stage shows anim 0 at frame 0. Log `AnimInstance` of those actors at the cutscene start.
- **(d)** Not modelled in playback: the vertex morphs (event type 4, lip-sync `morphTarget`), LODs, the type-5
  effect commands (fades, particles, fog, iris), lights (type 4), billboards (type 5), `heightOffset`. Each is a port
  of a few hundred lines of C.
- **(d)** One type-2 track on US (two on ECTS) matches no spawn record; it probably names an actor spawned at run
  time. Find it by listing the track's `targetId` against `script_spawnActor` calls of that scene.
- **(d)** The language numbers 0-4 (`gTextLanguage`, `gSettings[10]`) are not named in the C. The debug ROM has all
  five languages; reading its language menu text would name them (half an hour; no text goes into git).
- **(e)** WMP levels: the player's character comes from the multiplayer setup (`player_getStat`); the stage assumes
  stat 0. Correct for the single-player scenes, and the multiplayer setup is a choice, not data.
- **(e)** Two closes before the box shows again would merge into one page advance (`TEXTBOX_CLOSE` is one bit). The
  event spacing in the data makes this unlikely; nothing in the explorer depends on it.
- **(e)** The `interp` values other than 0 and 1 and the leftover bytes of the header events: the game ignores them
  (tool leftovers).
- **(e)** `SeqTrackInfo` types 5 and 6 do not occur in any ROM; their channel meanings come from the C.

## Animation

### A1. Clips with another bone count
**(d)**, about 2 hours. The game sizes the matrices from the model (`objectupdate.c:actor_updateObject`:
`count = actor_getBoneMatrixCount(id)`, then `anim_buildBoneMatrices(..., gModelBones[id], count, ...)`), not from the
clip. The explorer skips a clip whose bone count differs: 31 entries on US and EU (Conker's `anim 0x144` plays a
32-bone clip on 28 bones), the one-bone props 0x13, 0x4D and 0x83 (clips of 4, 8 and 6 bones), and on debug
`t/6/12/8`, where the boxes play the 4-bone clip `t/2/21/10` on 5-bone models.
Next: read how `actor_loadAnimFrames` fills the frame buffer when the clip has more or fewer bones than the model
(what the extra bones read). If the game is well defined, evaluate those clips with the model's count and add them
to the anim test.

### A2. Other animation questions
- **(c)** The 0x10 + 0x80 path of the anim table (only clip 2/22/18, `MODEL_UGA_BUGA_BLUE_HEADGEAR`) is checked only
  by reading. Force that actor's anim in a level where it spawns and log `AnimInstance` (a probe on a non-player
  actor index).
- **(d)** Names for anim ids: the C has only literal ids at its call sites (`timedevent.c` 0x38, `movement.c` 0xD6).
  A table for the player is possible from the call sites (about a day); for the other models it would be a guess.
- **(e)** Debug model 0x68 has an anim table (0F [0x68]) but no clip bank (02 [0x68]): a dropped character whose clips
  were left out of that build. Nothing can play it.
- **(e)** `spawn.c` loads `animBankTable` only when `gModelAnimCounts[baseCharacterType] != 0` (the base type's count,
  not the model's). The base type's table is always loaded first in practice, so the explorer does not model it.

## Models and part sets

- **(d)** Which code gives which actor a part set by number (the player's items in `actoractions.c`, `movement.c`)
  is not tabled. The model view lists every set; a table would say which ones the game uses for a character. About
  half a day of reading call sites of `collision_createPartSet`.
- **(d)** `ModelAsset.unk18`, the two leading `materials` words of a level mesh and the meaning of a material word.
  Start from the collision code that reads `materials` (`floorMaterial`). About half a day.
- **(d)** Bone record byte 3 ([models.md](models.md), "Bones"). Neither `bonematrices.s` nor `bonemtxeval.s` loads
  offset 3 through the record pointer `$t0` (they load bytes 1 and 2 and the offset at 4-0xC). Byte 0 is not loaded
  through `$t0` either, so the parent walk uses another register: trace it (about an hour) before calling byte 3
  unused.
- **(d)** The two undecoded blocks of bank 04. About half a day.
- **(e)** `ModelAttachment.unk15` (from `PartDef.modelLoadFlags`) is written by `attach_add` and never read (`attachment.c`).
- **(e)** The usage score of the model sheet counts a base-table record once for each level that loads the table, so
  0x35 comes first. That is a presentation choice (`usageScore` in `facts.ts`). (0x35's own record in
  `LEVEL_GENERIC_CUTSCENES`, which `frontend.c` loads as a level, is listed as a level record.)
- **(e)** ECTS bank 09: 61 of its 422 models have no US id (`instance.ts` `BANK09_IDS`), so an attachment among them
  gets no game-logic runtime; US 0x39, 0x9C, 0x9F, 0xA3 and 0xA5 have no ECTS model. Without ECTS code the ids
  cannot be mapped further.

## Levels, level data, spawns and paths

### L1. Angle conventions
**(c)**, about 2 hours. The camera-pose glyph draws `CamPose` yaw about +Y from +Z and pitch about the local x axis
(`level/overlays.ts`); the spawn heading tick assumes angle 0 faces +Z and grows towards +X ([spawn.md](spawn.md));
the horror-intro sky turns by +119 degrees about +Y. `spawn.c` sets `theta = (angle + 0x4000) * 360 / 65536`.
Next: in one level, log `cameracommands.c` eye and target for a known `CamPose` and the position and `theta` of a
walking actor over a few frames (`actor_updateObject` entry: `actor->xpos; actor->zpos; actor->theta`). The direction
of motion fixes the heading convention; the eye-target vector fixes the pose's.

### L2. Other level questions
- **(d)** `TriggerZone` data1-3 per zone type, and the `unk*` fields beyond what the handlers show. Read each zone
  type's handler. Until then it is not proven that no zone type stores a `CharacterType` (none of the handlers read so
  far does). About a day.
- **(d)** `LevelHeader.unk4`, `pad20`, `pad22` and `CamPose.pad6` hold data that no US code reads. The debug and ECTS
  builds may read them; that needs their disassembly.
- **(d)** Base record 4 of the single-player table (type 0x35, interaction state 2, removed 1, at the origin): which
  task spawns it (the model is `MODEL_SKELETAL_HAND`, named by the maintainer from the explorer view). Search the scripts for spawns of
  type 0x35. About an hour.
- **Answered:** `zone_isPointHiddenFromView` is ported (`viewer/src/formats/level/visibility.ts`, with the zone-tree
  leaf of the camera and the view bits of `gfx_copyLevelDlCulled`'s walk). The level view's "Zone culling" option hides
  the zone-culled objects and characters as the game does ([levels.md](levels.md), "Visibility").
- **(d)** The level mesh is not zone-culled: `gfx_copyLevelDlCulled` copies only the list-0 triangles of the leaves the
  camera's leaf can see (`gShadowFaceFlags`); the view draws list 0 whole. Objects are zone-culled exactly
  ([levels.md](levels.md), "Visibility"), and `visibility.ts` already gives the view bits of every node. About half a
  day.
- **(d)** What an actor's behaviour plays after its spawn anim (`script_runActor`, `actor_playMoveAnim`). The level view's
  "After spawn" pose is the end of anim 0 or of the chain its state handler starts.
- **(d)** The base records in the debugger segment (`D_1A33F0`) are not decoded. About half a day.
- **(d)** The spawn record fields `flags`, `unk10`, `unk12`, `unk14`, `family`, `intelwalk` beyond the header notes.
- **(c)** `removed` is 1 in 861 of the 962 US records; it seems to mean "spawned only when a task asks"
  (`script_spawnActor` clears it). Log `script_spawnActor` entry (`scriptId; cmd`) in a few levels.
- **(d)** Path graph `type` and `param` values are named only by their uses. The 0xFD links of the machine-gun-nest
  graph would make `path_search` read past the node array: find whether that level's scripts call it (the callers are
  `actorcmd.c` and `objscript.c`).
- **(d)** Debug `gGroupedObjectDefaults` is found only by shape (one run of 114 records; 54 differ from US). A
  reference in the debug code would confirm it.
- **(e)** Levels 17 and 62 have spawn files of level models but no level model table or header (level 28's code table
  has no bitmap): leftovers of cut levels. Nothing loads them.
- **(e)** Placement index 7: the same contents in 10 levels, read by nothing.
- **(e)** Whether `setStateBit2` being sticky across objects is an original bug: the decoder copies the C either way.
- **(e)** Path graph `unk2`: `path_load` copies it into the file-static `D_80087294` (`pathgraph.c`), and nothing in
  that file reads it.

## Scripts and tasks

### S1. Script opcode meanings
**(d)**, a few hours per item. 414 opcodes of the query and command handlers have names: the enums of
`conker/include/conker/script.h`, which the listing shows ([script.md](script.md), "Opcode names"). Of the US
scripts' 4772 query and command calls with a constant class and opcode, 4653 show a name. The rest stay numbers,
because the code does not show what they mean. The US call counts are in brackets.
- Class 1 cutscene, query 6 (6): the same body as query 3. Nothing tells why there are two.
- Class 2 actor, commands 0x0D (the case of 0x0C) and 0x52, 0x5E (one empty case): a shared or empty case has no name of
  its own. Commands 0x22, 0x29, 0x58, 0x70, 0x75 (16): they write a field that has no name
  (`unk2D8`, `unk251`, `unk140`, `mv->unk128`, `unk2F8`). Commands 0x1A and 0x7B write the newly named
  `widenAmount` and `mv->touchRadiusScale`; their opcodes have no names yet. Commands 0x6A, 0x6B: bits of
  `unk101`. Commands 0x6C (9), 0x6D (2): they call `func_15063404`, `func_15063570` and `func_150634E4`, which
  have no names. Command 0x78 (8): a switch on `a[0]` with six unrelated actions.
- Class 2 actor, queries 0xA2 (1), 0xAD, 0xD1, 0xD2, 0xD9 (1), 0xF3 (2): they read a field that has no name
  (`mv->unk57`, `unk251`, bits of `unk22C`, `unkA9`). 0xCF: what `path_search` picks from the node list is not
  clear. 0xD3: it groups `context_b` values into 0-3 with no clear meaning. 0xF2 (1): it indexes `movement_obj`
  with `lifting` and no `- 100`, maybe an original bug.
- Class 3 object, query 22 (1): `object_status & 4`. The code does not show how it differs from query 19.
- Class 4 zone, queries 8 (4) and 9 (2): `data2` has no single meaning across the zone types.
- Class 5 task, command 13 (2): `gLevelOpeningMode = 1`, a global with no name. Command 21 (1): calls `func_151E4DC4`.
  Query 29 (16): a mask of the players whose `gDefaultCharacters[j]` is not 10; the meaning of character value 10
  is not known. Query 37 (2): an unnamed bit of `gMatchFlags`. Query 41 (6): `gFrontEndState == 2`; the front-end
  states have no names.
- Class 9 camera, command 13: an empty case.
- Class 10 music, query 7 (5): it returns `func_1000E0F8(tune)`, which is TRUE for a tune that plays or is queued
  to start and FALSE for one that is being stopped or replaced. Name that function first.
- Class 15 misc, command 8 and query 7 (10): they call `func_1508C194` and `func_1508E6D0`, which have no names.
  Query 8 (1) returns 0 and reads nothing. Query 15 (1): an unnamed bit of `gMatchFlags`. Query 21: the same body as
  query 20.
- Class 14 effect (22 calls): the second argument is a phase that each effect id reads in its own way, so there is
  no opcode to name.

Next: name the fields and functions above (a later naming wave), then name the opcodes that use them.

### S2. Other script questions
- **(d)** ECTS `ResourceDescriptor` `unkC`, `unkE`, `unk10` (0, 0x01000000 or 0x02000000). `unkC`/`unkE` look like a
  second level and packed spawn point. Needs the ECTS code that reads the manifest.
- **(d)** `conker.ects.yaml` gives `game_data` VRAM 0x8018C0E0, but the ROM gives VRAM = ROM + 0x7FE59470 for the
  manifest's region, and no `%hi`/`%lo` pair reaches `gUcodeRomTable` there ([code.md](code.md)). The ECTS segment
  starts and VRAMs need checking against its code. About half a day.
- **(e)** `IdRecord.unkC` and `unk16` are 0 in every file; no C file that uses `IdRecord` reads them.
- **(e)** The `alwaysTrue` builtins are stubs in retail; their arguments suggest debug prints. Nothing more can be
  learned from a stub.
- **(e)** Modes 3, 4 and 6 are the same to the interpreter; the split is the compiler's and is kept for readability.

## Text and font

- **(d)** ECTS: does its `save_loadTextBank` (or `rom_loadPath`) inflate the twice-packed files of languages 1-4 a
  second time? If not, the game prints the packed bytes for them. Bank 0x0A ids 221 and 224 (not text) are also packed
  twice and stay `raw`. Needs the ECTS machine code of the loader. About 2 hours.
- **(d)** ECTS: which text code draws which icon `TextureDesc`, and what codes 0xBA and 0xBC-0xBF do. Its icon chain is
  found ([font.md](font.md)); the code-to-desc map is the US order, inferred. The ECTS `text_drawString` switch (its
  jump table) gives the map. About 2 hours.
- **(d)** Uncompressed context resources are walked as ROM tables because the bank depth is pinned at 3, so each is
  two assets. A per-bank "file is a table" flag in `romtable.ts` would make each one asset. About 2 hours.
- **(e)** Glyphs 83 and 91 are unreachable duplicates; whether their art shows other letters (ë, û) would change
  nothing, since no charset entry reaches them.

## Audio and voice

- **(c)** Not checked on the console: sound effects (`audio_playSound`) and the note API, the MP3 voice in the mix,
  the other three versions, and what `tune.c` does for a level (channel masks, fades, markers). Extend
  `scripts/acmd-console.ts` with runs that play a sound and a voice track ([audio-engine.md](audio-engine.md)).
- **(c)** The console check ran in an emulator: the AI_LEN_REG values that steer the frame length come from it.
  A run on hardware would confirm them; an emulator cannot.
- **(d)** Whether the EU build computes its frame length differently (736 samples per 1/25 s is not enough for 22,020
  Hz). Needs the EU audio manager's code; about 2 hours. A hint: the EU lip-sync code computes cue lengths with 441
  samples a tick at 50 ticks a second (22,050 Hz), where US uses 367 at 60 (22,020 Hz) (`face_processMessages`).
- **(d)** The record layout of `gMusicInfo` in the debug and ECTS builds (not found, so sequences play at full
  volume there). About 2 hours of signature search.
- **(d)** What command 0 of the audio microcode computes on the RSP (the handler was not disassembled), and what reads
  the last 0x350 bytes of `gAudioUcodeData` (0x800-0xB50, not in the task's DMA; only the MP3 commands 7 and 8 can use them,
  since sequences and sounds render the same with them cleared). About half a day with the RSP interpreter.
- **(d)** The 4 loops whose stored ADPCM state differs from the decode by 1-3: encoder rounding, or a difference
  between our saturation and the RSP's. Decode those loops on the RSP interpreter. About an hour.
- **(d)** How ECTS maps track ids to bank 0x17 (the file index is assumed); whether ECTS decoded from the
  `gMp3HuffCodes` lists in its game block. Needs ECTS code.
- **(d)** The meaning of the expression numbers per character (the model definitions' expression tables): view the
  morph targets of each table in the model view. About half a day per group of characters.
- **(e)** The MIDI export approximates the game's polyphony on one key with one MIDI voice. The game synth plays the
  exact behaviour; MIDI cannot express it.
- **(e)** The `unk14` lists of sound effects 1331-1630 and their constant 0x4200: `_bnkfPatchWaveTable` clears
  `unk14` while relocating, so the game never reads them ([audio.md](audio.md)).
- **(e)** Voice cue byte 1 (always `:`) and byte 2 (1 or 2): the C reads neither. Byte 2 is 2 only in US tracks 4, 9
  and 10, which hold all 7 expression-1 cues, so it may tell two speakers apart; nothing in the game depends on it.
- **(e)** How the encoding tool made the stream tails (a byte-reversed copy, often from 2,040 bytes before the end):
  a property of Rare's tool.

## Prototype banks

- **(d)** Which level and character each `after17` recording plays. (Files 0-2 store 100 records more than the
  replay reads: those records are proven never read, because the prototypes' `os_playDemoInput` keeps the US bound
  0x1F3; [proto.md](proto.md).) The US code cannot tell: nothing writes the demo scene variables ([proto.md](proto.md)). Needs the
  debug build's front end. About half a day.
- **(d)** What reads `before00`, and what section 0's u16 words mean (one of them, 4, may be the record count of
  section 2). Needs the debug or ECTS code.
- **(d)** ECTS placement index 0: s16 copies of some of the level's aim points with a flag of 1. Needs ECTS code.
- **(d)** ECTS: the 0x124 bytes between the task records and the handler tables (words such as 0xD0000000 to
  0xD0040000).

## Explorer code

- **(d)** Some controls are still mouse-only: cutscene lane blocks and marks, plot points, the code view's symbol
  header rows. Other controls reach the same results from the keyboard. Each needs `rowNav` or key handlers; about
  half a day.
- **(e)** Each sortable datakit column header is its own tab stop. Acceptable; a single sort control per table is a
  design choice for the user.
- **(e)** Derived assets of a compressed parent are refused. No format needs them yet; when one does, a derived asset
  needs an offset into the parent's unpacked bytes.
- **(d)** `tools/rename.py` now also rewrites `viewer/wasm`, `build-wasm.sh` and `acmd-console.ts`. It was tested with
  `--dry-run` and its own `apply()`, not with a full run under the land lock, and its failure path (the `git checkout`
  of the added paths) was not exercised. Test both at the next rename pass. About an hour.
- **(e)** Whether workers or the merge update `viewer/coverage.json`: a process question for the merge owner, not a
  format question.
- **(e)** `onThemeChange()` lives in `formats/audio/views/common.tsx`; moving it to `ui/theme.ts` is housekeeping.

## Answered

Answered by the triage, with the evidence in the doc named:

| question | answer | where |
|---|---|---|
| Which event uses which camera shake table | 0 and 1 from `actoractions.c` (shots, ray hits, the sniper reload); 2 and 3 never | [camshake.md](camshake.md) |
| Who writes `D_800427F0` | nothing: scripted expression modes 1 and 2 are inert | [voice.md](voice.md) |
| What `D_800CBD4C` is for | nothing reads it | [font.md](font.md) |
| Bank 0x1C file 2, pointers 71-79 | never drawn: the list page's highest index is 70 | [text.md](text.md) |
| `packedId` bits 29-31, spawn point bits 12-15 | bit 31 is the debug task menu's group mark; the others are never read | [script.md](script.md) |
| Uncompressed particle files 40-45 | no level loads them (43 of 69 files are never loaded on US) | [textures.md](textures.md) |
| Who sets the demo spawn point `gDemoSpawnPoint` | nothing in US (nor `D_8008FDB4`, `D_8008FDAC`) | [proto.md](proto.md) |
| `drawtype` 5 | a projectile that only its part set draws; no `ModelDef` uses it | [models.md](models.md) |
| Controllers 0x23 and 0x41 | aux-bus level of the channel's voices; inverted dry signal in surround | [audio.md](audio.md) |
| `keyMax` bits 0x40/0x80, sound-effect velocities | never read | [audio.md](audio.md) |
| EU tick rate (C1) | a file tick is 1/60 s on every version. EU runs a PAL VI and its clock counts 50 retraces a second, but its cutscene code converts the file times × 50 / 60 onto the clock and back; debug and ECTS run NTSC. The `timingNote` is gone; `test/cutscenetiming.test.ts` pins the instructions | [cutscene.md](cutscene.md), Clock |
| The order of the lab's light effects and model particles in a frame (R1) | the models first: object type 25 before 53 in `effect_updateObjects`; a dyntrace run of `LEVEL_W2_LAB` agrees in 451 frames | [runtime.md](runtime.md) |

Already answered elsewhere (the stale notes were removed): ECTS bank 06 is retail bank 05 ([cutscene.md](cutscene.md));
the 0xBC escape's argument is drawn as a glyph by `text_drawString` and skipped by `text_measureString`
([text.md](text.md)); `ALSound`/`ALInstrument`/`ALBank.flags` are the relocation flags ([audio.md](audio.md));
`PartDef.modelLoadFlags`/`unk5` ([models.md](models.md), part table); `ParticleTexInfo.unk9` is not read (`structs.h`); the ECTS
icon chain ([font.md](font.md)); the shared ECTS bank map (`versions.ts` `banks`); the part sets and attachment
matrices ([models.md](models.md)); cutscene targets to character types ([cutscene.md](cutscene.md), Playback).

Rename candidates that the docs listed as questions (`D_800DD2EA`/`D_800DD2EE` in `fog.c`, `Actor.unk1F4`/`unk1FC`; `unk1F8` is now `rootMotionPos`)
belong to the rename pass, not here (`gFogStart`, `gFogEnd` and `ExpressionRecord.morphTarget` are applied).
