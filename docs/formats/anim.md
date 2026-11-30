# Animation

Four banks hold animation data. The decoders are in `viewer/src/formats/anim/`.

| bank | path | what | loader |
|---|---|---|---|
| 0F | [model] | a model's animation table, with its timed events, reactions, hit reactions and object scripts | `model_loadAnimTable` (`game/Model/ModelLoad/modelload.c`) |
| 02 | [model][entry] | character clips: entry 2k is a clip's data header, entry 2k + 1 its frames | `actor_startAnimState`, `actor_loadAnimFrames` |
| 0A | [set][entry] | the clips of AnimInstance models (attachments, effect and HUD models), the same layout | `anim_play`, `anim_createInstance` (`game/Anim/AnimInstance/animinstance.c`) |
| 13 | [group][part][keyframe] | vertex morph keyframes | `anim_morphVertices` (`game/Anim/VertexMorph/vertexmorph.c`) |

Banks 02 and 0A are stored uncompressed. The game DMAs a clip's header once when the clip starts, and then on
each draw only the one or two frames that it needs. Banks 0F and 13 are rzip files.

## Bank 0F: the animation table

`rom_loadPath(&size, 2, 15, model_getAnimGroupLeader(id))`. The models of one row of `gModelAnimGroups` share the
table of the row's first model (`model_shareAnimTable`), and actors read their clips from bank 02
[`baseCharacterType`]. The file is:

| offset | contents |
|---|---|
| 0x0 | `AnimHeaderRaw`: `s32 scripts`, `s32 hits`, `s32 reactions` (offsets from the file start, 0 = none), `u32 reactionsSize` |
| 0x10 | the table: 8-byte `ActorAnim` entries up to the one whose first u16 is 999 |
| ... | the timed event lists, the reactions, the hit reactions, the object scripts and the script list, in this order |

An entry (`actor_playAnim`, `actor_startAnimState`; the C reads it as `u16 entry[4]`):

| offset | type | meaning |
|---|---|---|
| 0x0 | u16 | the clip's header entry in bank 02 [`baseCharacterType`] (always even; its frames are the next entry). 999 ends the table, a value >= 30000 stops the actor's animation |
| 0x2 | u16 | index into `gAnimStateProcs`: the callback when the clip reaches its last frame (`AnimInstance.callback`) |
| 0x4 | s32 | offset of the entry's timed event list from the table (file + 0x10), or 0 |

The index of an entry is the anim id that the game plays (`actor_playAnim(actor, anim, ...)`, `Actor.animseq`).

A timed event list (`event_runTimedEvents`) is a run of 12-byte `TimedEvent {f32 time; u8 pad[3]; u8 id; s32
parameter}`. `id` indexes `gTimedEventProcs`. The first event with `time >= 900` ends the list (the files use
999.0). Entries can share a list. Conker's table (0F/0) also holds 28 lists that no entry points at; the decoder
reads them as unused lists.

`reactions` points at `reactionsSize / 0x18` `ActorReaction` entries (`actor_findReaction`, `actor_advanceReaction`):
`u8 kind`, `s32 sound` at 4, `u8 unk8`, then three `{u16 anim; u8 speed (percent); u8 flags}` steps from 0xA. Table
0F/21 has one more `ActorReaction` that its header does not point at (`reactions` = 0).

`hits` points at the `HitReaction` table (0x28 bytes, `include/structs.h`; `actor_getHitReactions`). The file does
not give its length; it runs to the next section. `HitReaction.handler` indexes `gHitReactionProcs`.

`scripts` points at a list of 8-byte `ScriptEntry {s32 script; u8 id; u8 pad[3]}` that ends with `script` = 0
(`script_getScript`). The script offsets are relative to the table (file + 0x10), as `model_relocateOffsetList`
relocates them. A script is a run of 5-byte `ObjScriptCmd {u8 op; u8 args[4]}`; `op` indexes
`gObjScriptHandlers`, and a byte >= 247 is a one-byte label (`script_runActor`). A script runs to the next
script or section; a zero tail of fewer than 5 bytes is alignment.

## Banks 02 and 0A: clips

`actor_startAnimState` loads two table entries: the header (entry `animEntry[0]`, or `anim * 2` for an AnimInstance)
and the frames (the next entry; `frameRom`). The header goes into `AnimInstance.header[ch]` (0x1D0 bytes).

### The data header

| offset | type | meaning |
|---|---|---|
| 0x0 | s8 | root X base: `base << 12`, in 1/1024 units |
| 0x1 | u8 | bones + 1 (`anim_decodeChannel` decodes header[1] - 1 bones; `actor_stopAnim` writes `gModelBoneCounts + 1`) |
| 0x2 | s8 | root Y base |
| 0x3 | u8 | frame count (`numFrames`). 0xFF: see below |
| 0x4 | s8 | root Z base |
| 0x5 | u8 | bytes per stored frame (0: a static clip; `frameRom` = 1) |
| 0x6 | u8 | bits of the root X (high nibble) and root Y (low nibble) channels |
| 0x7 | u8 | flags (high nibble) and the bits of the root Z channel (low nibble) |
| 0x8 | u8 | step - 1: one frame is stored every `step` frames |
| 0x9 | u8 | 0 in every clip of this layout; no code reads it |
| 0xA | s16 | flag 0x40: the root Z at which the clip ends (`gAnimRootMotionEnd`) |
| | s16 | flag 0x20: the turn at the end; `actor_startAnimState` reads only its low byte (header[0xB]) into `Actor.animEndTurn` (u8). In all 31 clips with 0x20 but not 0x40, header[0xA] is the sign extension of header[0xB]; the decoder checks that, and leaves a byte that is not uncovered |
| | u16[] | flag 0x80: one bit per bone (MSB first) for the bones with a translation track, `(bones + 15) / 16` words |
| | u16[] | one descriptor per bone and axis (X, Y, Z): bits 0-3 the channel width, bit 4 "a scale descriptor follows", bits 5-15 the base. A scale descriptor has the same form |

The descriptors end before the entry does; the rest of the entry is zero up to a multiple of 8. The flags:

| flag | meaning |
|---|---|
| 0x80 | each frame starts with s16 x, y, z translation offsets for the masked bones (1/16 units) |
| 0x40 | root motion: the root Z is not posed; it goes to `gAnimRootMotion`, and `actor_computeBones` moves the actor by it |
| 0x20 | end turn (above); `gAnimModAngle` is set from bone 0's Y angle |
| 0x10 | the frames are decoded whole and blended as quaternions (`gAnimQuatLerpNext`), not interpolated in packed form |

In clip 2/33/20 both 0x40 and 0x20 are set: the asm skips 2 bytes per flag (`func_150A8B00`: `t3 += (flags & 0x40) >>
5`, then `+= (flags & 0x20) >> 4`), but the root-motion reader (`lh 0xA($a3)`, the only `lh` off the header) and the
end-turn reader (`header[0][0xB]`) both read 0xA-0xB, so the 2 bytes at 0xC (not 0 there) are never read. They are dead
data and count as padding. The same holds for header[0xA] of a 0x20-only clip, which only the 0x40 path loads.

Which header bytes the game reads: the asm loads bytes 0, 1, 2, 4, 6, 7 and 8 and the s16 at 0xA off `$a3`, the header
(`bonemtxeval.s`, `anim_decodeChannel` on), then the flag words and descriptors from `t3`; the C reads `header[i][1]`, `[3]`,
`[5]`, `[7]`, `[8]` and `[0xB]` (`actormotion.c`, `objectupdate.c`, `attachment.c`). Nothing reads header[9]. The debug
and ECTS `anim_decodeChannel` (0x150A7FD8, 0x150A3578) are the US code word for word, apart from addresses.

### Early header layout

Seven clips have an older header with no bytes 8-9: US, EU and debug 2/82/0 (`MODEL_CARL_AND_QUENTIN`), and in ECTS
also 2/0/310, 2/0/312, 2/0/314, 2/21/4, 2/24/4 and 2/30/4. Bytes 0-7 are as above; the flag words and descriptors start
at 0x8; the step is 1. The evidence (`parseAnimHeader`, `viewer/src/formats/anim/header.ts`):

- With the retail layout, the descriptors of each of them run 2 bytes past the entry, so the game would read stale
  `AnimInstance.header` bytes. Header entries are the header zero-filled to 8 bytes, so a header that the exporter wrote
  whole cannot be longer than its entry.
- With the descriptors at 0x8 they end at the entry's data (the rest is zero fill), and the bits of a frame fill
  header[5] bytes exactly (2/82/0: one translated bone and 82 bits, 17 bytes; 2/0/310: 528 bits, 66 bytes; 2/0/314: 544
  bits, 68 bytes; the others 5 bytes or static).
- The frames entries then hold the header's frame count at step 1: 75 frames of 17 bytes (2/82/1), 66 of 66, 101 of 68,
  50 of 5. Under the retail layout 2/82/0 has step 9 (header[8] = 8) and 2/0/310 step 252, which read 10 and 2 of them.
- The frames read this way change smoothly: the mean step between stored frames is 2-3% of a channel's range (a random
  reading gives about 25%).

The game code reads these headers with the retail layout, but no anim table of the ROM names any of them, so the game
never plays them. The decoder uses the early layout only for a header that meets the first two points, decodes every
byte of these clips, and warns. `test/anim.test.ts` pins the list.

Frame count 0xFF: `actor_startAnimState` takes the length from `gLongAnimFrameCounts` for `MODEL_MIGHTY_POO` anims
20 to 23, and 641 for the three weasel band models. Clip 2/124/72 also has 0xFF, but no code gives it a length, so
the game plays 255 frames; its 79 stored frames at step 4 hold about 313.

### The frames

Stored frame *i* is at `frameRom + i * frameSize`. The stored frames are `(numFrames - 1 + step - 1) / step + 1`:
frame *f* reads stored frame `f / step`, and the last frame is always stored (`actor_loadAnimFrames`). The entry is
zero-filled up to a multiple of 8. `actor_loadAnimFrames` is the only code that reads `frameRom`: it copies frameSize
bytes per stored frame (two for the current and next frame, or the last frame and frame 0). A frame is:

1. flag 0x80: s16 x, y, z for each masked bone, in bone order;
2. a bit stream, MSB first: root X, root Y, root Z (header widths), then for each bone and axis the angle value and,
   when the descriptor has a scale descriptor, the scale value. A zero-width channel is constant.

The evaluator reads the stream through a 64-bit window that it refills at byte boundaries (`ldl`/`ldr`); that reads
the same bits as a plain sequential reader. It consumes 6 bytes per translated bone (`addiu $t4, $t4, 0x6`) and then
exactly the channel widths (each read shifts the window left by its width, `dsllv`). So when header[5] is larger than
the bytes a frame needs, the tail of every frame is copied but never used: proven-unused bytes, which count as padding whatever
they hold (only when the descriptors do not run past the entry; otherwise the widths are not defined).

## Evaluation (`anim_buildBoneMatrices`)

The bone matrix code is hand-written asm: `game/Anim/BoneMatrices/bonematrices.s`, `game/Anim/BoneMtxEval/bonemtxeval.s`
and `game/Anim/BoneMtxState/bonemtxstate.s`. `viewer/src/formats/anim/eval.ts` ports it with every f32 operation in
the original order. The steps:

- **Fraction** (`anim_decodeChannel`): `t = frame / step` (past the last full step, `(frame - s) / (numFrames - 1 - s)`
  where `s` is the last multiple of the step below `numFrames - 1`), and `t9 = round(frac(t) * 1024)`.
  Between the last frame and `numFrames` the clip blends back to frame 0 (`actor_loadAnimFrames` loads frame 0 as
  the next frame).
- **Packed interpolation**, between the current and next stored frames:
  - root: `(s8 base << 12) + (((cur << 10) + (next - cur) * t9) >> 5)`, times 1/1024 at the end; Y also gets the
    actor's `scale_y * heightOffset << 12`.
  - angle: `base + ((cur + (sext11(next - cur) * t9 >> 10)) << 5)` as a u16, 0x10000 = 360 degrees. The difference
    is sign-extended from 11 bits, so angles take the short way round.
  - scale: `base + (((cur << 7) + ((next - cur) * t9 >> 3)) >> 2)` as a u16; the row scale is `u16 * 2^-14`, 0 = 1.
  - translations: `cur + ((next - cur) * t9 >> 10)`, times 1/16, added to the bone's offset.
- **Bone commands** (`func_150A8EBC`): s16 pairs from `bone_buildCommands` add to angles (< 0x800, byte offset) or
  scale scales (>= 0x800); 0x1000 ends the list.
- **Matrices**, row-vector (`v' = v * M`):
  - one pose (`.L150A9000`): `R = Rx * Ry * Rz` applied as rows: row 0 = `(cy cz, cy sz, -sy)`, row 1 =
    `(sx sy cz - cx sz, sx sy sz + cx cz, sx cy)`, row 2 = `(cx sy cz + sx sz, cx sy sz - sx cz, cx cy)`. sin and
    cos come from the quarter sine table, indexed by `angle >> 5`.
  - two poses (a blend with the previous clip while `blendTimer > 0`, weight `blendTimer / 1024`; or flag 0x10,
    weight `t9`): each pose becomes a quaternion from half-angles (`angle >> 6`, `anim_halfAngleTerms`), they are blended
    linearly (the second negated when the dot product is negative), and `s = 2 / |q|^2` builds the matrix. Scales
    blend with 0 read as 0x4000, translations and the root linearly.
  - each row is scaled by its row scale; row 3 is the bone offset plus the translation.
- **Hierarchy** (`func_150A9400`): the root transform's translation moves by the root translation; the first bone
  record is multiplied by it, every later one by its parent's world matrix, in record order, in place.
  After a bone with a remap value (`gBoneRemapLists`), the handler of `gAnimQuatLerpFrac` runs (head turns, aiming).

The quarter sine table is 513 f32 from `gQuarterSineTableStart` (0.0f) on: `sin(i * pi / 1024)` rounded to 6 decimals. 12
entries differ from that by 1e-6, so the decoders read the table from the game code (`sine.ts`, by signature).

Animation time: `anim_advance` adds `speed * gFrameDelta` per frame, and `gFrameDelta` = 60 Hz ticks * 0.5, so
clips play at 30 frames per second.

The animated glTF export of a character and the model view's player are in [animation.md](animation.md).

## Bones

A model's bone table (`ModelHeader.bones` of bank 01, `AttachModelHeader.bones` of bank 09; 16 bytes per bone):

| offset | type | meaning |
|---|---|---|
| 0x0 | u8 | parent matrix (0xFF in the first record of every model; not read for the first record) |
| 0x1 | u8 | the matrix this record writes |
| 0x2 | u8 | the animation channel (bone index into the decoded arrays) |
| 0x3 | u8 | 0 in every model of banks 01 and 09 |
| 0x4 | f32[3] | offset from the parent |

## Bank 0A sets and their models

Nothing in the ROM pairs a set with its model: `anim_createInstance(model, bank, ...)` gets both from the caller.
The pairs that the C gives (`PartDef.unk6` of the part sets with type 2, `statcounter.c`, `hudoverlay.c`,
`segmentburst.c`, `amounttext.c`, `delayedburst.c`) are in `instance.ts`; the tests check that each pair agrees on
the bone count. Sets 3, 10, 18 and 21 have no pair in the C; the view offers the bank 09 models with the same bone
count.

## Bank 13: vertex morphs

`gVtxMorphGroups` (`vertexmorph.c`): group 0 is `MODEL_CONKER` with 16 keyframes and parts of 337, 12 and 12
vertices; group 1 is `MODEL_FIRE_IMP` with 7 keyframes and parts of 109, 25 and 24 vertices. A file is s16 x, y, z
per vertex, zero-filled to a multiple of 16. `anim_morphVertices` writes `from + (to - from) * blend` into the
model's vertices from `gModelVtxIndices[id][part]` on.

## Versions

US and EU are identical in these banks. The decoders match `asset.bank`, so they run on the prototypes, whose banks
are numbered differently (ECTS: the retail bank + 1). The `CharacterType` indices of banks 02 and 0F are the US ones
in every version ([containers.md](containers.md), "Bank map").

- **Debug**: the same formats, 30 more anim tables in bank 0F, six more entries (three clips) in bank 02 [0].
- **ECTS** (prototype only, from ROM evidence): the same clip, table and morph formats; 5139 clip entries, 180 tables,
  69 morphs. Two anim tables (0F/40 and 0F/119) have an event list with no end entry before their reactions: the
  decoder ends the list at the section (the game would read on into the reactions) and warns.
- **Bank 09 ids.** `INSTANCE_MODELS` (and the attachment runtime and the HUD water model) hold the US ids of the C;
  `instance.ts` `BANK09_IDS` maps them both ways (`bank09Id`, `usBank09Id`). Below 0x83 the runs come from byte-identical
  files or files of the same size and section table (debug: the same ids; ECTS: deltas from -4 to +4, with gaps).
  Debug: one model fewer before 0x82, so -1 from 0x83 (US 0x83-0x88, 0x8A-0x9E and 0xA0-0xCA are byte-identical, or
  the same size and section table, to debug id - 1). ECTS: US 0x96-0x9B have the size and section table of ECTS
  0x8F-0x94, US 0x9D-0x9E of 0x95-0x96, US 0xA1-0xA2 of 0x98-0x99, US 0xA4 of 0x9A; US 0x9C, 0x9F, 0xA3 and 0xA5 have no
  counterpart; for 0x83-0x95 (changed files) -7 is the only shift under which all 17 sets get a model of their clips'
  bone count, and US 0xA0 is ECTS 0x97 (4 bones, the same section sizes). With the map, 45 ECTS clip entries keep a
  bone count that differs from their skeleton (US: 13), all clips of a few characters with clips of other bone counts.
  US 0x38 and 0x39 are two 424-byte files with the same header; ECTS has one (0x3A, 4 bytes from US 0x38), so US 0x39
  has no counterpart. Above 0xBB no 0A set pairs a model, so each US file is paired with the ECTS file of the same
  unpacked size and the same first 0x20 bytes (the ModelAsset header), keeping both ids increasing: the longest such
  chain over the whole bank. It gives the same ECTS id as the runs above for all 157 US ids where both exist, and adds
  199 pairs (17 byte-identical): -8 to -6 for 0xBE-0xE3, -46/-45 for 0x10D-0x1A0, -55/-56 for 0x1AA-0x1BF.
  `test/anim.test.ts` checks that the map is one to one and that every pair but the bone-count ones has the same header.
  **Left:** 360 of the 483 US ids have an ECTS id; 61 of the 422 ECTS models have no US id (US 0xE4-0x10C, 0x1A1-0x1A9
  and 0x1C0-0x1E2 have no ECTS file of the same header, and the ECTS files between the runs have none), so those models
  get no game-logic runtime. US 0x39, 0x9C, 0x9F, 0xA3 and 0xA5 have no ECTS model, so INSTANCE_MODELS sets 8, 23 and
  25 lose one of their models and set 28 its only one on ECTS.
- **Coverage**: every byte of banks 02, 0A, 0F and 13 is decoded or proven unused (padding) in all four ROMs. ECTS has six more
  early-layout clips (above) and the raptor clip of 2/83/36 at 2/83/42.

## Validation

`viewer/scripts/anim-capture/capture.sh` runs `tools/dyntrace` three times (about 3 minutes) with the probes of
`probes.tsv`. One probe follows the `anim_buildBoneMatrices` call of `actor_computeBones` (bank 02 clips), the other the
call of `anim_updateInstance` (bank 0A clips). A probe logs the inputs of the call (the AnimInstance state, the root
transform, the bone commands, the remap bones, the height scale), the globals it leaves (`gAnimModAngle`, `gAnimRootMotion`,
`gAnimRootMotionEnd`) and the matrices it wrote. It logs the player every 64th frame, and every actor or AnimInstance model
whose clip has flag 0x80, 0x20 or 0x10 once per clip quarter. The runs:

- `walk`: level 4, the `walk` input, 4600 frames;
- `force`: level 4, the `stand` input, 3800 frames, with `force.tsv`: from frame 1400 the player plays each of
  Conker's six 0x10 clips (anims 61, 65, 167, 217, 275 and 382; 167 and 382 also have 0x40) for 360 frames. Only the
  choice of anim is forced (`actor_playAnim`); the game computes the matrices as always;
- `levels`: level 25, the `walk` input, 2400 frames. Type 0xA5 (`MODEL_RAPTOR_RED`) there plays the only 0x20 clips
  that a survey of 33 levels with these probes reached.

`scripts/anim-capture/fixture.ts` writes `test/fixtures/anim-capture.json`: the run-time inputs, and one hash per bone
matrix (the first 8 hex digits of the SHA-1 of its 12 f32 bit patterns). It holds no decoded values and no ROM bytes;
the raw rows stay in `build/anim-capture`. `test/anim.test.ts` replays the 305 distinct captures (188 actor, 117
AnimInstance) through `eval.ts` and compares every bone:

- Every matrix outside the subtree of a bone with a remap handler (`gBoneRemapLists`, run-time code that the port does
  not run) matches bit for bit, and so do `gAnimModAngle` and the root motion. In the handler subtrees, only these
  differ: Conker's head (matrices 12-15, remap value 1; `MODEL_CONKER` and `_LOD4`) in 19 captures, the subtree of
  bone 4 of `MODEL_SHC_SOLDIER` (4-15, value 2) in 6 and of bone 5 of `MODEL_RAPTOR_RED` (5-7, value 2) in 5. The
  subtree of Conker's bone 7 (value 1) matches in every capture. The test pins these counts.
- An AnimInstance capture does not say which bank 09 model it is: the test takes the model with `numParts` bones whose
  matrices all match. For sets 9, 13, 14 and 25 that is the model that `instance.ts` pairs with the set.
- The test counts the captures per path and asserts that each path occurs. In the current fixture: single pose 245,
  blend between clips 51, quaternion lerp of the next frame (0x10, `func_150A8A00`) 9, the 0x10 path with root motion
  (re-weighted from `gAnimRootMotionCur`) 3, translations (0x80, `.L150A8B84`) 70, blended translations of two 0x80 clips
  (`func_150A8538`) 4, end turn (0x20, `gAnimModAngle`) 10, root motion (0x40) 8, bone commands 57, height scale 91.

Checked by reading the code only: the 0x10 path of a clip that also has 0x80 (only 2/22/18 has both, and no run reached
it), and the clips of the 0A sets other than 9, 13, 14 and 25.

## Anomalies

- 2/82/0 (`MODEL_CARL_AND_QUENTIN`): no anim table entry plays this clip. It has the early header layout (above):
  with it, all 75 frames of 17 bytes are decoded. With the retail layout its descriptors would run 2 bytes past the
  header and the game would read 10 frames of 11 bytes. When a retail-layout header's descriptors overrun, or the
  entry holds far more frames than the header reaches (more than twice the frames, plus 8), only the frames the game
  reads are claimed; no such clip is left. Other clips with a few extra whole frames (2/124/72, 2/146/42 and others)
  are decoded whole.
- 2/83/36 (`MODEL_RAPTOR`; ECTS 2/83/42): no anim table entry plays this clip. Frames are 61 bytes; the descriptors
  read 59 (471 bits), and the 2 bytes at the end of each frame are not zero. The header has no overrun, so the reading
  is defined, and the bit reader never consumes those 2 bytes (see "The frames"): 16 proven-unused bytes, counted as
  padding. The frames read rough under this header (mean step between stored frames 22% of a channel's range, against
  15% for other clips at step 4), and no other reading was found: 16 more bits before any one channel (for example a
  16-bit root Z, whose width would not fit the low nibble of header[7]) gives 18% at best.
- Two entries of the Conker table (0x239 and 0x34E) name clips whose frames entry is empty.
- `HitReaction.pad21` is 0x0E in hit 7 of tables 0F/0 and 0F/128 (and of 21 tables in the debug and ECTS ROMs). It is a
  byte between `u8 unk20` (0x20) and `u8 immunity` (0x22) in `include/structs.h`, and nothing reads it: no C names it,
  and the readers (`actor_applyHit`, `actor_resolveHit`, `actor_testAttack`, `actor_hitScripted`,
  `actor_startKnockback` in `actormotion.c`; the `gHitReactionProcs` handlers get only the u8 reaction kind) load 0x20,
  0x22 and 0x24 but not 0x21. In the game code from 0x15059000 to 0x15060000, which holds the actor code of every
  version, the only loads at offset 0x21 are the three US ones of `actor_moveHorizontal` and
  `actor_updatePlayerControls`, which read `Actor.mv` (an `ActorCtl`), and their debug and ECTS counterparts. So the
  byte counts as padding whatever it holds. The other pad bytes of `TimedEvent`, `ActorReaction`, `HitReaction` and
  `ScriptEntry` count as padding only when they are 0 (all are).
- `gModelAnimGroup3` lists `MODEL_TEDIZ_VARIANT_1` twice.
