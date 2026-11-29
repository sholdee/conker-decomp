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
  decoder does not yet resolve a spawn id to a character or a model. That needs the level's object
  spawns (bank 0x0B for the same level), which another decoder owns. This is an open item (see below).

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
- `targetId` → spawn → `CharacterType`: resolve the object of a type-2 / type-3 track through the
  level's spawn list (bank 0x0B) once that decoder lands, and link the character and model.
- ECTS bank 06 (37 entries, not SeqFiles): identify it.
- The `interp` values other than 0 and 1, and the leftover bytes in the header events, may be tool
  leftovers; the game ignores them.
- On a curved segment `cutscene_getTrackHeading` takes start − end of the arc sample, on a straight
  one end − start. The port keeps this; it may be balanced by the `+ 180` in
  `cutscene_applyObjectTrack`.
- Types 5 and 6 of `SeqTrackInfo` do not occur, so their channel meanings come only from the C.
