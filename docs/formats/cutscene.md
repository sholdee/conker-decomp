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
| ECTS | 07 | 398 | uncompressed; the structural table walk splits each file into its entries |

In ECTS the explorer's table walk cannot tell a SeqFile from a ROM table, so it goes into each file.
The decoder claims the header entry `t/7/L/C/0` as the cutscene (the whole file is read from the parent
node) and the other entries as `cutscene-part`.

ECTS bank 06 is **not** cutscene data, although the explorer's bank table labels it "Cutscenes".
Its 37 entries do not have the SeqFile shape (`looksLikeSeqFile` is false; many start with
`0xFFFF…`, others with other data) and stay `raw`. Only ECTS bank 07 holds the cutscenes. What ECTS
bank 06 holds is still to be identified, and its bank label is misleading for that version.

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
  channel lists and 2 have more event lists than tracks; the extra lists are dead data.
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
(non-zero leftovers) are dead data: padding.

**Timing** (`cutscene_dispatchEvents`, `cutscene_findEvent`): the clock starts at `[0].value`. An event
with type 0 and delta 0 is a time marker: it sets the clock to its value. Every other event fires at
the clock and then adds its `delta` (a `u8`); delta 0 chains events at the same time. Times are in
ticks: `cutscene_advanceTime` adds `gRawFrameTicks` (VI retraces), and command 0x7A converts seconds
with `* 60`.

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
in the slot is removed first, `text_removeBox`). Pages are split by 0xBD. Action 2 goes to the next
page, for either `unk5`: `unk5` 0 calls `text_closeBoxAfterPage`, `unk5` ≠ 0 calls `text_closeBoxNow`.
Both set `TEXTBOX_CLOSE`; `text_closeBoxNow` also sets `TEXTBOX_SKIP_ANIM`. In `text_updateBox` the
`TEXTBOX_STATE_SHOW` state turns `TEXTBOX_CLOSE` into a page advance: `TEXT_OUT`, then `page++`, then
the next page (with `SKIP_ANIM` the fades take no time). Only when no page is left does the box shrink
away. Action 1 releases the slot: `unk5` 0 calls `text_closeBoxSkipPages` (it sets `page = numPages`,
so the box goes after the current page), `unk5` ≠ 0 calls `text_removeBox` (at once). The box is
`cutsceneOnly`, so the scene's end destroys it. Pages that are left when a box ends are never shown.
The decoder therefore makes exactly one cue per shown page and never joins pages (US: 2863 cues). A
leading 0xBE / 0xBF picks the text box flags 0x8013 / 0x8019. `unk5` (open) and `unk6 − 1` (any close)
pick the colour: white, light yellow, dark grey.

**References.**
- Voice: type 11 action 0 calls `mp3_startTrack(value)`, which loads `rom_findPath(2, 22, value)`, the
  bank 0x16 entry `t/22/<value>`. Two US ids (120, 157) point at empty entries.
- Sounds: types 6 and 10 call `sound_addDynamicSound(value, …)` at the track position.
- Music: type 8 action 0 calls `music_playTune(value)`.
- Textures: part-set actions 2 and 3 pick a texture id from `D_80090214`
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
(`game_updateFrameTiming`). The game runs a whole number of retraces per frame. The stage uses 2 retraces
(30 frames a second): tick = start + 2 × ⌊seconds × 60 / 2⌋. The scrub bar and the frame step move by game
frames. The link keeps the tick (`?tk=`). For EU, the stage keeps 60 ticks a second and shows the
`timingNote` (see Open questions).

### Actors (object tracks, type 2)
`cutscene_spawnTrackActor` finds the `SpawnRecord` whose `unique_id` is `targetId`. It uses
`collision_findSpawnById`: the first match wins, and id 0 never matches. `gSpawnRecords` holds two parts
(`level_loadSpawnTable`):
1. The base records in the debugger segment (`D_1A33F0`). A one-player level has 5 of them. They are the
   0xF0 bytes before the 0x300-byte multiplayer set, and that set ends at the texture pool.
2. The level's own records in bank 0x0E.

Base record 0 is the player (spawn id 1). The game writes the player's type into it. Base record 4 has
spawn id 5. On US, the 483 files have 1348 actors. 324 of them are the player. 1346 resolve to a bank 01
model. Two do not resolve (one has `targetId` 0). The record's `type` is the `CharacterType`. It gives
the model `t/1/<type>`. The anim table (bank 0F) and the clips (bank 02) come from the anim group leader
of the type (`gModelAnimGroups`).

Each frame, `cutscene_applyObjectTrack` applies the type-2 tracks in track order. A track needs path keys
and channel keys. It sets these actor fields:
- The position, with y + `yOffset`.
- `vtilt` = pitch, `lean_angle` = roll, and `theta` = yaw + 180, wrapped to 0-360.
- If `unk18` and `unk1C` are set, the scales `unk18` × 0.01 and `unk1C` × 0.01. If not, the record's
  `xz_scale` and `y_scale` stay.
- The alpha `unk34`, clamped to 0-255.

`actor_emitModel` draws the model under `math_mtxRotScaleF(vtilt, theta, lean_angle, scale_xz, scale_y,
scale_xz)` at the position. This matrix is Rx·Ry·Rz with each row scaled. `actor_computeBones` multiplies
the bone matrices by it. The bone matrices come from the port of `anim_buildBoneMatrices`
(`docs/formats/anim.md`). The stage skins the decoded mesh on the CPU with them (`skin.ts`). A vertex that
the display list loads under matrix slot m goes to (position − bind[m]) × pose[m]. The head turn (`unk40`
yaw, `unk3C` pitch, `cutscene_getHeadAngles`) moves the eye tiles (`src/runtime/look.ts`). It does not
turn the head bone.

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
`face_setDefaultExpression` instead. Type 9 sets `eyeCode[unk4] = value + 10`. The stage applies the
expression through the run-time face code (`src/runtime/face.ts`: eye and swap textures). Then it applies
the eye codes that events set after the expression.

**Lip sync.** While a voice stream plays, `cutscene_advanceTime` calls `face_processMessages`. This
function applies each `L` cue of the stream (`docs/formats/voice.md`) to
`movement_obj[gExpressionTarget]` through `face_applyScriptedExpression`. Cue 0 reverts the face, cue 1
starts the scripted mouth cycle, and other cues call `face_setExpression`. Command 0x7E sets
`gExpressionTarget` to the object of its track. Before that, the target is 0, which is the player (spawn
id 1). The stage puts each cue at `clip start + cue seconds × 60` and shows it as an expression of the
target actor. These parts are not modelled:
- The vertex morphs (`morphTarget`, bank 13, and event type 4).
- The scripted cycle (cue 1).
- `forced_lod` (type 1).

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
does not exist. The camera then keeps its last shot. `cutscene_applyTracks` fills `gCamShot`, and camera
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
  cot(fovX / 2), the y scale is cot(fovY / 2). The near and far planes are `nearPlane` and `farPlane` of
  the level header. The stage shows the cutscene camera in a 4:3 frame with this matrix.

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
  the sequence number. Action 9 stops it. A tune that started before the playhead plays from its start.
  The stage does not apply channel volumes or fades (actions 1-7).
- Sounds (types 6 and 10): `playSound(value)` with volume `unk6` / 255 and `unk5 × 50` cents. The stage
  does not use the 3D position of `sound_addDynamicSound`.
- The synth cannot change its speed, so music and sounds play only at 1×.

### Backdrop
The level comes from a `LevelBackdrop` (`backdrop.ts`). It gives the bounds, the pickable objects, the
level model table for world objects and a per-frame hook. The TEMPORARY provider draws level meshes 0-3
of bank 04 with the model renderer and the run-time level state. It has no level objects, sky or fog. The
level scene assembly replaces it through `setLevelBackdropProvider`.

### Export: camera and actor motion (.glb)
`gltf.ts` samples every game frame. The file has a camera node and, for each actor, a root node with one
node per bone:
- The camera node looks along −Z with +Y up and turns by the roll. Its yfov is 50°. The FOVs of each
  frame are in `cameras[0].extras`, because core glTF cannot animate a FOV.
- The actor node holds the `actor_emitModel` transform. The bone nodes hold the evaluator's local
  matrices.
- Every sampler is STEP. The file has no meshes: the model view exports the models with the same bones.

### Tests
`viewer/test/cutsceneplay.test.ts` checks these points:
- The clock steps (ticks, frames, seconds) and the animation schedule (span fit, `flag8000`, blend
  steps).
- The camera modes, the letterbox, the projection and the skinning.
- On every local ROM, every cutscene builds its stage. At the time of every channel key, the sampled
  state equals the key (29 199 keys on US).
- On US, EU and debug, the stage poses and skins every actor, and every backdrop decodes.
- The .glb of three files per ROM.

## Versions
- US and EU decode to the same structure (EU: 4 fewer type-6 events and one fewer type-0 event).
- debug has 475 files, otherwise the same layout.
- ECTS: same layout, uncompressed, in bank 07, 398 files.

## Open questions
- Language numbers 0–4 (`gTextLanguage`): the C does not name them. EU has only language-0 subtitles
  in this bank.
- EU tick rate. EU sets a PAL VI mode (`osViModePalLan1` in `symbol_addrs.eu.txt`, 50 retraces per
  second), and the end times of all 483 EU files equal the US ones. If EU code does not rescale
  `gRawFrameTicks`, a tick on EU is 1/50 s and EU scenes run 1.2 times longer than the 60 ticks/s
  times. The C in this repo is the US build, so this is not checked. The EU timeline keeps 60 ticks/s
  and carries a `timingNote` (shown in the view, written in the JSON export and as a `NOTE` in the
  WebVTT export; SRT has no comment syntax).
- Playback: the game's ticks per frame in a cutscene (2 is assumed), the sign of `math_mtxRotateRPY`'s
  roll (taken from the asm's rows), the subtitle box position when the track's pitch and yaw are 0, and
  the actor facing (`theta` = yaw + 180 through `math_mtxRotScaleF`) are not checked against a run of the
  game. A dyntrace capture of `gCamShot`, `Actor.theta`, `AnimInstance.frame` and the view matrix in one
  cutscene would settle them.
- Playback does not model the vertex morphs (event type 4, lip-sync `morphTarget`), the scripted mouth
  cycle, LODs, part sets, the type-5 effect commands (fades, particles, fog, iris), lights (type 4) or
  billboards (type 5).
- ECTS: the stage resolves no models (the prototype's level and model banks are not mapped).
- ECTS bank 06 (37 entries, not SeqFiles): identify it.
- The `interp` values other than 0 and 1, and the leftover bytes in the header events, may be tool
  leftovers; the game ignores them.
- On a curved segment `cutscene_getTrackHeading` takes start − end of the arc sample, on a straight
  one end − start. The port keeps this; it may be balanced by the `+ 180` in
  `cutscene_applyObjectTrack`.
- Types 5 and 6 of `SeqTrackInfo` do not occur, so their channel meanings come only from the C.
