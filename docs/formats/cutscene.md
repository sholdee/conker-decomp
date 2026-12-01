# Cutscene data (bank 06)

Decoder: `viewer/src/formats/cutscene/`. Sources: `conker/src/game/Cutscene/Sequence/sequence.c`,
`conker/src/game/Cutscene/SeqEvents/seqevents.c`, `conker/include/structs.h` (`SeqEvent`,
`SeqPathKey`, `SeqTrackInfo`, `SeqTrackState`, `SeqSubtitle`) and `conker/include/conker/cutscene.h`.

## Where the files are
Bank 06 is `[level][cutscene]`. `cutscene_loadFile(map, cutscene, scene)` calls
`rom_loadPathTable(&unused, 0, &size, 3, 6, map, cutscene)`: it inflates the rzip and runs
`rom_relocateTable` with count 0, so the file is itself a `RomTableEntry` table relative to the
file, ended by the entry with bit 31 of `info` set. The entries inside are never compressed.
`gPlayedCutscenes[69]` is an `s64` per level, so a level has at most 64 cutscenes.

| version | bank | files | layout |
|---|---|---|---|
| US | 06 | 483 | rzip per file |
| EU | 06 | 483 | rzip per file, same counts as US |
| debug | 06 | 475 | rzip per file |
| ECTS | 07 | 398 | uncompressed |

In ECTS the files are uncompressed tables themselves. The pinned bank depths of
[containers.md](containers.md) stop the table walk at the file, so each cutscene is one asset, `t/7/L/C`.

ECTS bank 06 is retail bank 05 (the collision quadtree bitmaps and their code tables, [leveldata.md](leveldata.md)),
by the bank map of [containers.md](containers.md). The decoders match `asset.bank`, so the cutscene module claims ECTS
bank 07 and the quadtree formats claim bank 06.

## File layout (`cutscene_start`)
```
entry 0                     SeqFileHeader { u16 numTracks, numChannelLists, numEventLists, numTexts }
entries 1 .. numTracks      SeqPathKey lists, one per track            -> gSeqPathKeys[scene][i]
next numTracks entries      SeqTrackInfo, one 8-byte entry per track   -> gSeqTrackInfos[scene] = file[k].data
next numChannelLists        SeqChannelKey lists                        -> gSeqChannelKeys[scene][i]
next numEventLists          SeqEvent lists                             -> gSeqEventTracks[scene][i]
next numTexts               NUL-terminated texts                       -> gSeqTextLists[scene][i]
```
- Each list's count is `size >> 3`. A missing entry (offset -1 or size 0) becomes a NULL list.
- The game uses the first track-info entry as the whole `SeqTrackInfo` array. That works only because
  the per-track entries are contiguous; this is true in every file of every version.
- Only lists below `numTracks` are read (`gSeqTrackCounts` bounds every loop). 3 US files have more
  channel lists and 2 have more event lists than tracks; the extra lists are never read.
- Bytes that no entry points at (alignment between entries, the end of the file) are zero in every
  file (2784 bytes in US).

### SeqPathKey (8 bytes)
| off | type | field | meaning |
|---|---|---|---|
| 0 | s16 | x | |
| 2 | s16 | y | |
| 4 | s16 | z | |
| 6 | u16 | linear | nonzero: straight segment to the next key; 0: Catmull-Rom (values in the data: 0, 1, 0xFFFF) |

### SeqTrackInfo (8 bytes)
| off | type | field | meaning |
|---|---|---|---|
| 0 | u16 | type | 0 none, 1 camera, 2 object (`collision_findObjectById`), 3 world object (`gfx_findObjectById`), 4 light, 5 billboard, 6 anchor to object, 7 anchor turn |
| 2 | u8 | targetId | types 2, 3: the object id. Type 1: 0 aim by the track's own angles, 1 look at track `refId`, 2 look at object `refId`, 3 look at world object `refId`. Type 6: 0 anchor to an object, 1 to a world object |
| 3 | u8 | refId | see targetId (read as `s8` for a track) |
| 4 | s16 | yOffset | added to the camera's look target |
| 6 | s16 | unk6 | not read |

Track types in US: 0 ×777, 1 ×1718, 2 ×1349, 3 ×444, 4 ×2, 7 ×53. Types 5 and 6 do not occur.

### SeqChannelKey (8 bytes, `sequence.c`)
| off | type | field | meaning |
|---|---|---|---|
| 0 | f32 | value | |
| 4 | u8 | interp | 0: Catmull-Rom (`math_catmullRom`) from this key to the next; any other value: linear. Values 2–227 occur and act as linear |
| 5 | u8 | channel | 0–14, see below |
| 6 | s16 | time | ticks |

The channel writes a `SeqTrackState` field (`cutscene_evalTracks`):

| ch | field | camera | object | world object | light |
|---|---|---|---|---|---|
| 0 | unk2C | | look roll | | blue |
| 1 | unk24 | | look pitch | | red |
| 2 | unk28 | | look yaw | | green |
| 3 | unk20 | | | scale z % | |
| 4 | unk1C | | scale y % | scale y % | |
| 5 | unk18 | | scale xz % | scale x % | radius |
| 6 | roll | roll | lean | roll | |
| 7 | yaw | aim yaw | facing | yaw | |
| 8 | pitch | aim pitch | tilt | pitch | |
| 9 | unk34 | FOV offset (−20..40) | alpha | alpha | |
| 10 | — | position along the path, % of its length | | | |
| 11 | yOffset | | | | |
| 12 | unk40 | FOV y tilt | head yaw | | |
| 13 | unk3C | FOV x tilt | head pitch | | |
| 14 | unk30 | | fog colour (command 0x41) | | |

Commands also point globals at track fields: 0x3B letterbox (`unk28`), 0x64 iris (`unk28` closure,
`unk24` x, `unk2C` y). A subtitle uses its track's `pitch`, `yaw` and `roll` as screen x %, y % and
angle %.

### SeqEvent (8 bytes)
`s8 type, u8 delta, s16 value, union u (4 bytes)`. The first 4 events of a list are a header:
`[0].value` the track's start time, `[1].value` its end time, `[2].value` (track 0) the scene length or
-9999. `[3]` is only an address: `cutscene_findEvent` and `cutscene_dispatchEvents` walk the list from
`&events[4]`. The game reads nothing else of the header: not the types, not the deltas, not
`[3].value`, not the `u` bytes. The decoder checks that the types are 0, -1, -2, -3 and the deltas 0
(true in every file of every version) and warns otherwise; it counts those bytes as covered (checked
constants). `[3].value` (0, or -1 in 2 lists on US, EU and debug and 15 on ECTS) and the `u` bytes
(non-zero leftovers) are never read: padding (proven-unused bytes whose content is known).

**Timing** (`cutscene_dispatchEvents`, `cutscene_findEvent`): the clock starts at `[0].value`. An event
with type 0 and delta 0 is a time marker: it sets the clock to its value. Every other event fires at
the clock and then adds its `delta` (a `u8`); delta 0 chains events at the same time. Times are in
ticks of 1/60 s on every version: `cutscene_advanceTime` adds `gRawFrameTicks` (VI retraces), and US command
0x7A converts seconds with `* 60` (EU: `* 50`, onto its clock). EU counts PAL retraces and converts (see Clock, "EU").

**Types** (handlers in `seqevents.c`): 0 marker / wait, 1 LOD, 2 animation, 3 camera cut (value =
camera track), 4 morph, 5 command (value = command; 132 values have a handler branch, named in `commands.ts`), 6 sound to its
end, 7 subtitle language 0, 8 music, 9 eye code, 10 sound span, 11 voice (MP3), 12 face expression,
13 part set, 14 / 15 / 16 / 18 subtitles for languages 4 / 2 / 3 / 1, 17 track mode (dispatched only
in mode 1). The `u` fields per type are in `structs.h`. US counts: 2: 7291, 5: 8901, 6: 5027,
7: 3730, 3: 3073, 9: 2835 and fewer of the rest; 14, 16 and 18 never occur (EU has the same data).

**Spans.** Many handlers take a duration from `cutscene_findEvent`: the next event of the same type
(and value, and sometimes `unk4`/`unk5`) on the same track, else the scene's end. The decoder gives
such events an `end`: animations and morphs (next of the type), type-10 sounds (next same sound with
`unk4` 1), music fades, voice fades, and the type-5 commands listed in `SPAN_COMMANDS`.

**Subtitles.** Action 0 opens text `value` in a slot of `gSubtitles[3]` owned by the track (an open box
in the slot is removed first, `text_removeBox`). Pages are split at the page break (0xBD; 0xBB on ECTS) by the
game-text decoder of `formats/text` (`textPages`: `text_splitPages`, then the tokens `text_drawString`
reads). The cue's `content` is the page as plain text (`plainText`); the stage draws the page's bytes.
Action 2 goes to the next
page, for either `unk5`: `unk5` 0 calls `text_advancePage`, `unk5` ≠ 0 calls `text_advancePageNow`.
Both set `TEXTBOX_CLOSE`; `text_advancePageNow` also sets `TEXTBOX_SKIP_ANIM`. In `text_updateBox` the
`TEXTBOX_STATE_SHOW` state turns `TEXTBOX_CLOSE` into a page advance: `TEXT_OUT`, then `page++`, then
the next page (with `SKIP_ANIM` the fades take no time). Only when no page is left does the box shrink
away. Action 1 releases the slot: `unk5` 0 calls `text_closeBoxSkipPages` (it sets `page = numPages`,
so the box goes after the current page), `unk5` ≠ 0 calls `text_removeBox` (at once). The box is
`cutsceneOnly`, so the scene's end destroys it. Pages that are left when a box ends are never shown.
The decoder therefore makes exactly one cue per shown page and never joins pages (US: 2863 cues). A
leading 0xBE / 0xBF picks the text box flags 0x8013 / 0x8019 and is not drawn (`cutsceneText`). `unk5` (open) and `unk6 − 1` (any close)
pick the colour: white, light yellow, dark grey.

**References.**
- Voice: type 11 action 0 calls `mp3_startTrack(value)`, which loads `rom_findPath(2, 22, value)`, the
  bank 0x16 entry `t/22/<value>`. Two US ids (120, 157) point at empty entries.
- Sounds: types 6 and 10 call `sound_addDynamicSound(value, …)` at the track position. The value is a 1-based
  sound id: the event links `snd/<value - 1>` (see Sound below).
- Music: type 8 action 0 calls `music_playTune(value)`.
- Textures: part-set actions 2 and 3 pick a texture id from `gCutsceneAttachTexIds`
  (`{0x1063, 0x1065, 0x1064, 0x1066, 0x1C0C}`, `game/Texture/TextureTables/texturetables.c`).
- Levels: command 0x44 changes to level `unk4`.
- Text boxes: command 0x65 kinds 17, 18 and 21 show text `unk6` of the same file.
- Objects are referred to by their spawn id (`SeqTrackInfo.targetId`), not by `CharacterType`. The
  playback stage resolves them (see Playback below): object tracks through the spawn records (bank 0x0E
  and the base records), world object tracks through the object spawns (bank 0x0B and 0x0C entry 2).

## Evaluation (`evaluate.ts`)
`cutscene_evalTracks` samples each track at the scene time. Per channel it finds the last key before
the time and the first key at or after it. Before the first key the first value holds, after the last
the last value holds; in between it interpolates linearly or, when the earlier key's `interp` is 0,
with `math_catmullRom` over up to four keys (a missing end key repeats its neighbour). Channel 10 is
the position along the path in percent. `cutscene_getTrackPos` turns it into a point:
`cutscene_measurePath` sums 100 chord lengths per Catmull-Rom segment (t in steps of 0.01f, 100 steps
in f32) and the straight length of linear segments; `cutscene_findPathSegment` finds the segment and
the arc-length sample, and the point is interpolated between the two sample points. When slot 0 of
`gSeqActiveEvents` is set (type-17 event with value 0), the yaw follows the path heading
(`cutscene_getTrackHeading`).

The port keeps the C's single-precision steps with `Math.fround`. Known differences: `math_atan2` uses
an acos lookup table (the port uses `Math.acos`); the C can index one key past the end in two binary
searches, which the port clamps; `cutscene_anchorPaths` (moving paths to a live object or a set
anchor) is a runtime step that a standalone view cannot do — without an anchor it changes nothing.

## Playback (`stage.ts`, `playback.ts`)
The cutscene view opens on **Playback**: a 3D stage that the timeline drives. The **Timeline** tab is the
earlier view. The work is in three parts:
- `stage.ts` runs in the worker. It finds the actors, objects and level that the scene moves. The decoded
  value holds the result as `stage`.
- `playback.ts` samples everything at a tick. It is pure, so the view, the export and the tests share it.
- `stage3d.ts` (three.js) and `PlaybackView.tsx` draw the result.

### Clock
`cutscene_prescanEvents` sets `gCutsceneTimes` to `gCutsceneStartTime`. This is the time of the first
command 0x77, or 0. Each game frame, `cutscene_advanceTime` adds `gRawFrameTicks` and stops at
`gCutsceneEndTimes`. `gRawFrameTicks` is the number of VI retraces since the last frame
(`game_updateFrameTiming`). The game runs a whole number of retraces per frame. The playback shows the
idealised grid of 2 retraces a frame (30 frames a second): tick = start + 2 × ⌊seconds × 60 / 2⌋. The
game's frames are not all that long. `sched_startGfxTask` (`src/init/Sched/Scheduler/scheduler.c`) resets
`gSchedRetraceCount` to 2 only when it is 255, or when it is 11 or more and (21 or more, or no cutscene
plays). So under load one cutscene frame can carry 2 to 20 ticks. The tracks are functions of the tick,
so a slow frame only skips ticks; the grid shows every second tick. The scrub bar and the frame step move by game
frames. The link keeps the tick (`?tk=`). The stage uses 60 ticks a second for every version.

**The rate per version.** `test/cutscenetiming.test.ts` reads each build's code and pins these instructions.

| version | VI mode (`osViSetMode`) | clock | file tick |
|---|---|---|---|
| US | `gViModeNtsc` (type 0, NTSC) or `gViModeMpal` (type 28), 525 lines: 60 retraces a second | retraces | 1/60 s |
| EU | the mode at 0x8002AF20: type 14 (`OS_VI_PAL_LPN1`), 625 lines: 50 retraces a second | retraces | 1/60 s (converted) |
| debug | the four entries of the table at 0x8005B5DC are one mode: type 0, 525 lines | retraces | 1/60 s |
| ECTS | the four entries of the table at 0x8006941C are one mode: type 0, 525 lines | retraces | 1/60 s |

Every version calls `osViSetEvent(&queue, 0, 1)`: one message every retrace. The scheduler adds 1 to
`gSchedRetraceCount` for each message, and `sched_startGfxTask` copies the count to `gFrameTicks`.
`game_updateFrameTiming` copies `gFrameTicks` to `gRawFrameTicks` without a change. So the clock counts retraces
in every version.

**EU.** The EU clock counts 50 a second, but the EU files hold the US times (all 483 end times are equal). The EU
cutscene code converts between the two. The US C has none of these conversions:
- `cutscene_computeEndTime` (EU 0x1501CE34): `gCutsceneEndTimes[scene]` = the file's end time × 50 / 60, on each of
  its three paths (for example 0x1501CEB0-0x1501CEC8: `sll`, `subu`, `sll`, `addu`, `sll` make × 50, then
  `div` by 60). A new EU word, 0x800C3A68, keeps the file's end time.
- `cutscene_dispatchEvents` (EU 0x1502457C) and `cutscene_evalTracks` (EU 0x1501ECA4): the clock × 60 / 50
  (0x15024668-0x15024678, 0x150246C4-0x150246D0, 0x1501ED14-0x1501ED40), or 0x800C3A68 at the end. The event
  times and the track keys of the file are compared with that value.
- `cutscene_findEvent` (EU 0x15023C60): the time that it returns (a span end, on the clock) is the file's time ×
  50 / 60 (0x15023D7C-0x15023D94, 0x15023E48-0x15023E60).
- The tick counts of the skip and end code are 5/6 of the US ones: a skip needs the clock at 251, not 301
  (`cutscene_canSkip`); 25, not 30, in `cutscene_canSkip`, `cutscene_updateSkip`, `cutscene_skip`,
  `cutscene_finish` and `cutscene_updateSound`; 76, not 91, in `cutscene_updateSkip`. Command 0x7A sets
  `gCutsceneEndTransitionTime` = `unk5` × 50 (0x15026610-0x15026624), and command 0x81 sets `gHudClockTime` =
  `unk6` × 25. The MP3 fade of type 11 action 1 divides by 50, not 60 (`cutscene_handleEvent2`). The lip-sync
  cue length is in samples / 441, not / 367, with a default of 16, not 20 (`face_processMessages`).

So a file tick is 1/60 s on EU too, and the cutscenes play at the US speed. The EU game itself runs in PAL
retraces: `game_updateFrameTiming` makes 0.6 game steps a retrace (`gStepTicks` + ticks × 614, then `>> 10`:
30 steps a second), and it divides `gFrameDeltaInv` by 1.2. A game frame of 2 PAL retraces moves the file time
by 2 or 3 ticks, 2.4 on average (the EU code rounds `retraces × 60 / 50` down). The playback keeps the grid of 2 ticks a frame for
EU too. The tracks are functions of the tick, so this changes only which ticks a step shows.

### Actors (object tracks, type 2)
`cutscene_spawnTrackActor` finds the `SpawnRecord` whose `unique_id` is `targetId`. It uses
`collision_findSpawnById`: the first match wins, and id 0 never matches. `gSpawnRecords` holds two parts
(`level_loadSpawnTable`):
1. The base records in the debugger segment. Most levels load the single-player set (`D_1A33F0` ..
   `D_1A34E0`): 5 records, spawn ids 1-5, the 0xF0 bytes before the multiplayer set. The 8 levels
   `LEVEL_WMP_HEIST`, `TANK`, `BEACH`, `MAIN_WAR`, `BEACH_WAR`, `VOLCANO_RACE`, `TUNNELS` and `RAPTOR`
   (26, 36, 43, 45, 48, 51, 52, 63) load the multiplayer set instead (`D_1A34E0` ..
   `compressed_ROM_START`, 0x300 bytes): 16 records, spawn ids 1-16. That set ends at the texture pool.
2. The level's own records in bank 0x0E.

Base record 0 is the player (spawn id 1). `level_loadSpawnTable` writes the player's type into it from
`player_getStat(0, 1)`. In a one-player game that stat is 0, so the type is `MODEL_CONKER_MATRIX_OUTFIT`
(150) in `LEVEL_W5_BANK`, `LEVEL_W5_BANK_END` and `LEVEL_W5_END_ARENA` (54, 58, 64), and `MODEL_CONKER`
elsewhere. The stage does the same (other player stats, and the multiplayer characters, are not
modelled). On US, the 483 files have 1348 actors. 324 of them are the player. 1346 resolve to a bank 01
model. Two do not resolve (one has `targetId` 0). The record's `type` is the `CharacterType`. It gives
the model `t/1/<type>` and the ModelDef (bank 0x11). The anim table (bank 0F) comes from the anim group
leader of the type (`model_getAnimGroupLeader`, `gModelAnimGroups`), the clips (bank 02) from its base
character type (`player_getBaseCharacterType`, `gCharacterTypeGroups`: `collision_setObjectModel` sets
`Actor.animBankTable` from it), as in the model view and the level scene. The two differ for 8 types; in US
cutscenes the metal box and the giant female box (types 24 and 30, 8 actors in level 12) play their own
clips, not the wooden crate's. The base records, the player type, `rootOffsetY` and the group lookups are
the level scene's and the anim formats' (`level/assemble.ts`, `modeldef/index.ts:rootOffsetYOf`,
`anim/index.ts`).

Each frame, `cutscene_applyObjectTrack` applies the type-2 tracks in track order. A track needs path keys
and channel keys. It sets these actor fields:
- The position, with y + `yOffset`.
- `vtilt` = pitch, `lean_angle` = roll, and `theta` = yaw + 180, wrapped to 0-360.
- If `unk18` and `unk1C` are set, the scales `unk18` × 0.01 and `unk1C` × 0.01. If not, the record's
  `xz_scale` and `y_scale` stay.
- The alpha `unk34`, clamped to 0-255.

`actor_emitModel` draws the model under `math_mtxRotScaleF(vtilt, theta, lean_angle, scale_xz, scale_y,
scale_xz)`. This matrix is Rx·Ry·Rz with each row scaled. Its translation is (xpos, ypos + scale_y ×
`rootOffsetY`, zpos). `rootOffsetY` is ModelDef +0x06 of the actor's type (`collision_spawnObject`,
`cutscene_handleEvent3`), and 0 for type 0xFF. On US, 608 of the 1348 actors have one (Conker: 43, up to
1227). The `heightOffset` that `actor_emitModel` adds while an anim's `frameRom[0]` is 0 is gameplay state
and is not modelled. `actor_computeBones` multiplies
the bone matrices by it. The bone matrices come from the port of `anim_buildBoneMatrices`
(`docs/formats/anim.md`). The stage skins the decoded mesh on the CPU with them (`skin.ts`). A vertex that
the display list loads under matrix slot m goes to (position − bind[m]) × pose[m]. The head turn (`unk40`
yaw, `unk3C` pitch, `cutscene_getHeadAngles`) moves the eye tiles (`src/runtime/look.ts`). It does not
turn the head bone.

**The spawn animation.** `cutscene_spawnTrackActor` spawns an actor that is not yet in the level and calls
`actor_playAnim(obj, 0, 0.0f, ...)`: anim 0 at speed 0. The stage starts every resolved actor this way, as
a stretch marked `spawn`, and holds frame 0 of anim 0 until the first animation event (which blends from
it). An actor that was already in the level keeps its gameplay animation in the game; the stage cannot
know that and shows anim 0 too. An actor whose table has no anim 0 clip, and the 8 US actor frames whose
anim 0 clip has another skeleton (`MODEL_BEEHIVE`: a 4-bone clip on a 1-bone model), stand in the bind
pose. The actor list says which.

**Animation events** (type 2, `cutscene_handleEvent3`) become stretches per actor (`StageAnim`):
- The anim id `value` selects an anim table entry, and the entry selects a bank 02 clip. The game ignores
  an id past the table (`gModelAnimCounts`). An entry of 30000 or more stops the animation. `numFrames` is
  the frame count of the clip header (or `gLongAnimFrameCounts` or 641, `actor_startAnimState`).
- The duration runs to the next type-2 event of the same track, or to the scene's end
  (`cutscene_findEvent`). The handler sets `speed = numFrames / duration × 2`. `anim_advance` adds
  `speed × gFrameDelta` per frame, and `gFrameDelta` is ticks / 2. So the clip plays once over its span.
  When `unk5` is not 0, the speed is 0 and the clip stays on frame 0.
- If the next event is another animation, an end marker with `unk5` 1, or no event, the handler sets
  `flag8000` (the C calls it "loop"). With the flag, the frame stops at `numFrames − 1`. Without it, the
  frame wraps by `numFrames`. An end marker (`unk4` not 0) only sets the flag of the clip before it.
- The blend takes `unk6 − 1` frames. If `unk6` is 0, it takes 5 frames. At the start time it takes 0
  frames. Then `blendStep = 500 / frames`. `blendTimer` starts at 0x3FF and loses `blendStep` per tick. While it is
  above 0, the evaluator blends in the previous clip, which stays on its last frame.
- The same anim id again does not restart the clip, unless `flag8000` is set. In a cutscene,
  `actor_startAnimState` then sets the frame to `startFrame`. A clip ends its span on `numFrames`, so the
  frame at such a restart is 0 in both cases.

**Faces.** Type 12 calls `face_requestExpression(obj, value, 3, duration, unk4)`. If `unk5` is set, the
duration is 0xFFFF. If not, it runs to the next type-12 event. With `unk6`, type 12 calls
`face_setDefaultExpression` instead. Type 9 sets `eyeCode[unk4] = value + 10`: texture table entry `value` on
the eye segment, any entry of the table (see [runtime.md](runtime.md), segments 6 and 7). The stage applies the
expression through the run-time face code (`src/runtime/face.ts`: eye and swap textures). Then it applies
the eye codes that events set after the expression. The lady cogs show their eye state as parts 1-6: the stage hides
the parts whose bit `face_showEyeParts` sets (`RuntimeFrame.eyeParts`), as the model view does, and
otherwise keeps the decoder's hidden parts (the shadow parts) hidden.

**Lip sync.** While a voice stream plays, `cutscene_advanceTime` calls `face_processMessages`. This
function applies each `L` cue of the stream (`docs/formats/voice.md`) to
`movement_obj[gExpressionTarget]` through `face_applyScriptedExpression`. Cue 0 reverts the face, cue 1
freezes it (the scripted mouth cycle that it starts never steps, see [voice.md](voice.md)), and other cues call
`face_setExpression`. Command 0x7E sets
`gExpressionTarget` to the object of its track. Before that, the target is 0, which is the player (spawn
id 1). The stage puts each cue at `clip start + cue seconds × 60` and shows it as an expression of the
target actor. The cues, the expression events (type 12) and the morph events (type 4) also move Conker's mouth
(and the fire imp's) by vertex morph: `StageActor.morph`, see [runtime.md](runtime.md), "Vertex morphs". Type 4
sets `morphTarget = value` with a duration of half the ticks to the next type-4 event of the track (1 to 255).
These parts are not modelled:
- The scripted cycle (cue 1): it never steps (nothing sets `D_800427F0`).
- The jaw bones of the other characters (commands 0x16 and 0x17, `levelMode`, `bone_addLevelCommands`).
- `forced_lod` (type 1).

**Jaw bones.** Commands 0x17 and 0x16 set `levelMode` / `level2Mode` (closed, open, random walk) and the ranges of
the actor's level channels; `bone_addLevelCommands` turns them into bone commands each frame. The stage keeps them
in `StageActor.jaw` (see [runtime.md](runtime.md), "Jaw bones"). US: 204 actors in 156 scenes.

### World objects (type 3)
`gfx_findObjectById(targetId)` searches `db_Object_array`. That array is bank 0x0B (ungrouped spawns)
followed by bank 0x0C entry 2 (grouped spawns). An ungrouped spawn with id 0 gets a free id at load
(`level_findFreeObjectId`), so the stage cannot match it. On US, 440 of the 444 world object tracks
resolve. A track sets these fields:
- x, y + `yOffset` and z.
- t, u and v from pitch, yaw and roll.
- If `unk18`, `unk1C` and `unk20` are set, the scales from them × 0.01.
- The alpha from `unk34`. A value of 0x100 or more gives 255, and a value less than 0 gives 0.

If `displayList` is 1 or 2, the model comes from the level's model table. If not, it comes from bank 03.
`gfx_getObjectModelMtx` places it: the scale first, then Rx(t)·Rz(v), then Ry(u), then the position.

### Camera (type 1)
At the start, `cutscene_pickCameraTrack` picks the camera track. Each camera cut (type 3) changes it. The
game skips a camera track without channel keys or path keys. It also skips a track whose look-at object
does not exist. The camera then keeps its last shot. `shotAt` (`playback.ts`) gives that shot: the shot of
the last game frame up to the tick whose track was applied, cached per scene, so a seek or a link shows the
same camera as playing to it. The view and the .glb both use it. On US, 17 scenes have no camera shot at
all (in 14 the picked camera track has no track info, in 3 it is a type-0 track): the game shows its
gameplay camera there, and the stage shows the free camera's fit, labelled "no cutscene camera". A scene
whose first shot comes after its start shows that first shot before it. `cutscene_applyTracks` fills `gCamShot`, and camera
message 7 applies it:
- The eye is the track's position. The FOV offset is `unk34` clamped to −20..40. If `unk34` is unset, the offset is 0. The x
  tilt is `unk3C` and the y tilt is `unk40`, with the same clamp.
- `targetId` 1, 2 or 3 (mode 0): the focus is track `refId`, actor `refId` or world object `refId`. Its y
  gets `SeqTrackInfo.yOffset` plus the state's `yOffset`. The roll is −roll.
- `targetId` 0 (mode 1, aim): the eye y gets `yOffset`. Pitch, yaw and roll wrap to 180 or less. The focus
  is eye + (0, 0, −400), turned by the pitch and then by the yaw. The pitch gives y = sin p · 400 and
  z = cos p · −400. The yaw then gives x = sin y · z and z = cos y · z. The roll is −roll.
- The view matrix (camera mode 0x40000) is `guLookAtReflect(eye, focus, up 0,1,0)`, multiplied by
  `math_mtxRotateRPY(0, 0, Roll)`. So the picture turns by Roll.
- `view_widenFov` sets frustumFovX = 60.6 + x tilt + FOV offset and frustumFovY = 50 + y tilt + FOV
  offset. Rare's `guPerspectiveF` takes the horizontal FOV in its "aspect" argument: the x scale is
  cot(fovX / 2), the y scale is cot(fovY / 2). The near and far planes are `gDefaultNear` and
  `gDefaultFar`: the level fog's planes after `env_blendFog` (`level/env.ts:levelFog`, the same values the
  level scene uses; on every retail level they equal the header's `nearPlane` and `farPlane`). Command
  0x25 overrides the near plane (`unk4`, 0: the default) and command 0x58 the far plane (`unk6` × 10)
  through `view_setClipPlanes` (`StageWorld.near` / `far`, `WorldState`). The stage shows the cutscene
  camera in a 4:3 frame with this matrix.

The **free camera** is the shared `CameraRig`. When the user drags the view, the free camera starts at
the cutscene camera's place.

### Screen
- Subtitles: the stage shows the timeline's cues (one per page) in the chosen language, with the ROM
  font (`formats/font`). The colours come from `cutscene_handleEvent1`: white FFFFFF, light yellow
  FFFFA0, dark grey 3C3C3C. The text is drawn at the game's scale (one pixel of the 320-pixel screen).
  `text_placeBox` puts the box's anchor at width × x % and height × (1 − y %), where x and y are the
  track's pitch and yaw (`config.screenXPercent`, `screenYPercent`). The track's roll sets the angle of
  the body. The stage keeps the box inside the view, in proportion to the anchor. It does not port the
  body angle and the view clamp (`text_clampBoxToView`). When pitch and yaw are both 0, the stage puts the
  box at the bottom centre. The stage does not draw the box style, the frame or the fades.
- Letterbox (command 0x3B): `*gLetterbox` is the track's `unk28`, in percent. Take an amount a and a
  240-line view. `screen_drawLetterbox` moves the top bar to (0.7 h + 30) × a − 30 lines. It moves the
  bottom bar to (0.3 h + 30) × a − 30 lines.

### Sound
- Voice (type 11): the stage takes the clean MP3 of `t/22/<id>` from the voice exporter. The browser
  decodes it (`decodeAudioData`) at the stream's rate. The clip starts at its tick, or part way in. The
  next stop or start event of the stream cuts it. The volume is `unk6` / 255. The clip follows the
  playback speed.
- Music (type 8): action 0 plays sequence `value` on the game synth. In `music_playTune` the tune id is
  the sequence number. Action 9 calls `music_stopTune(value, 0)`, which stops that tune (all tunes for id
  0). The stage stops the synth's sequence player when the tune is the one it plays; sounds play on. A
  tune that started before the playhead plays from its start.
  The stage does not apply channel volumes or fades (actions 1-7).
- Sounds (types 6 and 10): the event's value is a 1-based game sound id. `sound_startVoice` passes it to
  `audio_playSound`, which plays `soundArray[id - 1]` of the bank's instrument 0 (`audio_allocSoundState(bank,
  soundId - 1)`), the asset `snd/<id - 1>`; it plays nothing for id 0 or an id of 1763 or more (7 US events).
  The stage plays that sound with volume `(unk6 × 0x7FFF) >> 8` and `unk5 × 50` cents, on bus 0 (type 6;
  bus 1 with `unk4` 2: the record's 0x400 / 0x800 bus override). Type 6 plays to its end. Type 10 stops at its
  end event, or at the scene's end; the stage stops that one sound then (a tagged synth sound). On US 279 of
  the 341 type-10 sounds are samples that loop for ever (ADPCM loop count -1), and 179 of the 5027 type-6
  ones (`test/cutscenesound.test.ts`). The stage does not use the 3D position of `sound_addDynamicSound`.
- The synth cannot change its speed, so music and sounds play only at 1×.

### Backdrop
The level comes from a `LevelBackdrop` (`backdrop.ts`). It gives the bounds, the pickable objects, the
level model table for world objects, a per-frame hook, the background pass and the level's lights. The
provider is the assembled level scene (`level/backdrop.ts`, registered with `setLevelBackdropProvider`):
the `LevelContent` of the level view (`level/scene3d.ts`) with the level meshes, the placed world objects,
the sky pass, the run-time materials (the level clock steps with the scene's game frames) and the game's
draw distances for the cutscene camera. The actors take the level's actor lights and the world objects its
ambient (`light_pickLights`), as in the level view.

Characters and objects are not drawn twice. `levelVisibilityAt` (`playback.ts`) follows the C:
- `cutscene_spawnTrackActor` moves the actor already spawned from the track's spawn record
  (`actor_findOnPath`), or spawns it; the stage draws it at its track, so the level's character with that
  `unique_id` is hidden (US: 1346 such copies over the 483 scenes).
- While a cutscene runs (`gCutsceneActorLock`) `actor_drawModel` draws only bound actors
  (`cutscene_isActorBound`), unless command 8 sets `gCutsceneShowUnboundActors` (9 US scenes). The level's
  other characters show only then, and their models load only for such a scene.
- A type-3 track's world object (activated when inactive) is drawn by the stage, so the level's copy is
  hidden (US: 443). With command 9 off (`gCutsceneShowUnboundObjects`), `gfx_buildDrawLists` draws only the
  objects whose `unique_id` some track names (`cutscene_isActorIndexBound`).
- Command 0x6D (`gCutsceneHideWorld`) hides the level display lists (`view_buildWorldDisplayList`).
- Command 0x15 (`gCutsceneRunTimedEvents`) lets the actors' anim timed events run (see Anim timed events).
The commands are steps in time (`StageWorld`); the view lists the active ones under the stage.

### Removal and attachment (commands 0x14 and 0x3D)
- Command 0x14 on an actor's track: `unk4` ≠ 0 calls `actor_remove`. The actor is gone for the rest of the scene:
  `cutscene_spawnTrackActor` runs only at the start, and later events of the track find no object. The stage hides
  it from that tick (`StageActor.removedAt`, `ActorFrame.removed`; the .glb scales it to 0). `unk4` 0 calls
  `actor_handleDeath`, the type's death reaction (gameplay): only noted. US: 65 actors in 50 scenes are removed.
- Command 0x3D, `unk4` 0: `attach_char` = the slot of the actor whose `unique_id` is `unk6`
  (`collision_findObjectSlotById`) + 1, `basemtx` = `unk5`, `unk101 |= 4`; `unk4` ≠ 0 sets `attach_char` to 0. While
  it is set, `actor_buildRootMatrix` builds the actor's root from the parent's bone matrix `basemtx`
  (`ob_matrix_ptr + basemtx`): each of its three rows normalised and scaled by the actor's `scale_xz` (rows 0, 2) or
  `scale_y` (row 1), at the bone's translation (`playback.ts:attachedRoot`). The track still moves the actor's own
  fields, but they do not place the model. The stage poses the parents first, as the view, the .glb and the tests
  do. US: 88 attachments in 74 scenes, all to an actor of the same scene. A dyntrace run of W2 Harbour / 1 logs
  `attach_char` = the plane's slot + 1 and `basemtx` 1 and 2 for the two soldiers, as the events say.

### Anim timed events (command 0x15)
`anim_advance` runs an actor's anim timed events (the `TimedEvent` list of its anim table entry,
`event_runTimedEvents`) in a cutscene only while `gCutsceneRunTimedEvents` is set: command 0x15 sets it to
`!unk4`, and `cutscene_init` clears it. Each game frame the events whose frame is at or before the new anim
time run (`Actor.speccnt` walks the list; a time below `lastEventTime`, after a wrap, starts it again). While the
flag is clear `anim_advance` makes no such call, so the events wait: when the flag turns on, the earlier events
of the current pass run at once. Only the call `anim_advance` makes after a wrap comes regardless of the flag; it
uses up the events it passes, and their handlers run only with the flag. `actor_startAnimState` gives a new anim its list; the same anim again
keeps it. `event_skipNextEventInCutscene` uses up the next event too. `stage.ts:animTimedEvents` replays this on
the idealised frame grid (`StageActor.timedEvents`). The stage applies `event_createPartSet` and
`event_removePartSet` (the parameter is the 1-based part set id) as part set events; the other handlers
(sounds, emitters, chasing) are listed but not modelled. The handler table is the same in US and EU; the
prototypes' events are not run. US: 25 scenes set the flag, and 50 part set events come from anims in 21 of
them (W1 Windmill / 1: Conker's anim 52 puts the cash, set 15, in his hand at its frame 20 and takes it away at
frame 60, after command 0x14 removed the cash on the ground).

### Part sets
An actor has its spawn record's part set from the start (`collision_spawnObject`), and the type 0xD events of its
tracks create (action 0) and remove (action 1) sets, or set `seg6Id` / `seg7Id` of a set's first attachment to
`gCutsceneAttachTexIds[texture]` (actions 2 and 3). `StageActor.partSets` holds both; `stage.ts:activePartSets` gives the sets at a
tick and the tick each was created. Each frame the stage resolves them for the anim the actor plays
(`runtime/attachments.ts`, with `gCutsceneStates[0] == 1`: the water and weapon hooks keep their parts) and poses
them on the actor's bone matrices (`formats/partsets/pose.ts`): a held prop takes its anim from the actor's and its
frame from the actor's frame (`attach_hookHeldProp`), another animated part runs from its creation tick (frames =
ticks / ticks per frame). The parts that hide owner bones (Conker's hand models 0x8F and 0x90) collapse those bones of the actor.
See [models.md](models.md), "Part sets and attachments". On US the cutscenes create 486 sets; Conker's hands (sets
0x40 and 0x41) come in 105 cutscenes.

### Export: camera and actor motion (.glb)
`gltf.ts` samples every game frame. The file has a camera node and, for each actor, a root node with one
node per bone:
- The camera node looks along −Z with +Y up and turns by the roll. Its yfov is 50°. The FOVs of each
  frame are in `cameras[0].extras`, because core glTF cannot animate a FOV.
- The actor node holds the `actor_emitModel` transform, with y + scale_y × `rootOffsetY`. The bone
  nodes hold the evaluator's local matrices.
- The camera follows `shotAt`, as the view does.
- Every sampler is STEP. The file has no meshes: the model view exports the models with the same bones.

### Tests
`viewer/test/cutsceneplay.test.ts` checks these points:
- The clock steps (ticks, frames, seconds) and the animation schedule (span fit, `flag8000`, blend
  steps).
- The camera modes, the letterbox, the projection, the root lift (`rootOffsetY`) and the skinning.
- On every local ROM, every cutscene builds its stage. At the time of every channel key, the sampled
  state equals the key (29 199 keys on US). Every actor's `rootOffsetY` is its type's, the player record
  has the type `level_loadSpawnTable` gives it, and `shotAt` does not depend on what was asked before.
- On every ROM, at the start, the middle, the end and the start of every animation stretch, every
  actor with a clip for its skeleton gets a pose, with the decoded model's bones as the view uses
  (17 274 poses on US), its root sits `scale_y × rootOffsetY` above its position, and it skins. Every
  world-object model decodes, every level part is in the level's model table, and every backdrop decodes.
- The single-player and multiplayer base spawn sets (5 and 16 records).
- The .glb of three files per ROM.

`viewer/test/cutsceneactors.test.ts` checks the anim timed event replay, `attachedRoot`, the cash of W1 Windmill / 1,
the soldiers of W2 Harbour / 1 on the falling plane, and the counts and a hash of every scene's removals,
attachments and anim part sets.

`viewer/test/cutscenetiming.test.ts` reads the VI mode, the retrace counting and the EU conversions of each version
from its code (Clock, "The rate per version").

## Versions
- US and EU decode to the same structure (EU: 4 fewer type-6 events and one fewer type-0 event). The times are
  1/60 s in both: the EU code converts them for its PAL clock (Clock, "EU").
- debug and ECTS run an NTSC VI and count retraces. Their `sched_startGfxTask` resets the count to 2 at 255 or at
  11 and more, also in a cutscene (retail lets a cutscene frame have up to 20).
- debug has 475 files, otherwise the same layout.
- ECTS: same layout, uncompressed, in bank 07, 398 files. Its stage resolves through the bank map like the others
  (`ex.retailAsset`): 1,098 of its 1,101 actors get a model, 48 scenes get a level backdrop, and 24 spawn clips are
  for another skeleton (the beehive, the boxes of level 12, the aerial bomb and two Conker clips of level 41).

## Open questions

See [open-questions.md](open-questions.md#cutscenes).
