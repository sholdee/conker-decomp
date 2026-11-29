# Character animation: glTF export and playback

This page covers what the viewer builds from the animation formats of [anim.md](anim.md) for a character model
(bank 01, [models.md](models.md)): the animated `.glb` export and the player of the model view. The code is
`viewer/src/formats/anim/character.ts` (which animations a model has, sampling, morph targets),
`viewer/src/render/gltf.ts` with `gltfwriter.ts` (the glTF writer), `viewer/src/render/pose.ts` (posing on the CPU)
and `viewer/src/formats/model/AnimPlayer.tsx` (the player).

## The animations of a model

| step | source |
|---|---|
| The model's anim group leader: the first model of its `gModelAnimGroups` row (5 rows), else the model itself | `model_getAnimGroupLeader` (`game/Model/ModelLoad/modelload.c`) |
| The anim table: bank 0F [leader] | `model_loadAnimTable` |
| The model's base character type: the first model of its `gCharacterTypeGroups` row (7 rows, `D_8009D920` .. `D_8009D950`), else the model itself. The loop is the same as `model_getAnimGroupLeader`'s; the table is not | `player_getBaseCharacterType` (`game/Player/SpawnPoint/spawnpoint.c`) |
| The clips: bank 02 [base character type] (`Actor.animBankTable`; `actor_startAnimState` reads the clip from `actor->baseCharacterType`) | `collision_setObjectModel` (`game/Collision/Spawn/spawn.c`), `actor_startAnimState` |
| Anim id *a* plays the clip whose header is entry `table[a].asset` and whose frames are the next entry. An `asset` of 30000 or more stops the animation and plays nothing | `actor_playAnim`, `actor_startAnimState` (`game/Actor/ActorMotion/actormotion.c`) |
| The frame count: header[3], or `gLongAnimFrameCounts` / 641 for the 0xFF clips of `MODEL_MIGHTY_POO` and the weasel band | `actor_startAnimState` (`frameCountFor` in `header.ts`) |

The two tables differ. A model can take its anim table from one index and its clips from another: for example
`MODEL_ROCKMAN_BOW_TIE` (0x38) has its own table (0F [0x38], 51 entries) and plays the clips of `MODEL_ROCKMAN`
(02 [0x10]); `MODEL_SHC_SOLDIER_VARIANT` (0x80) has an 857-entry table and Conker's clips (02 [0]); the black bats
(0x9A, 0x9B) use 02 [0x50] and `MODEL_RAPTOR_RED` (0xA5) 02 [0x53]. The boxes of the crate anim group (0x18, 0x1E)
share the crate's table (0F [0x15]) but play their own clip banks. `CharacterAnims` keeps both: `leader` (the bank 0F
index) and `clipBank` (the bank 02 index); the root `extras` of the export hold them as `animGroupLeader` and `clipBank`.

The list (`CharacterAnims`, in the decoded model as `anims`) has one entry per anim id, and one more per bank 02 clip
that no anim id plays. Two anim ids can play the same clip; each is listed. A clip is left out, with the reason in
`skipped`, when its bone count differs from the model's (`numBones` of the header against the model's bone records)
or when its header says it has stored frames and its frames entry is empty.

| ROM | character models | with anims | anims (all models) | frames | distinct skeletons |
|---|---|---|---|---|---|
| US | 183 | 174 | 19 799 | 1 188 478 | 171 |
| EU | 183 | 174 | 19 799 | 1 188 478 | 171 |
| debug | 184 | 174 | 19 656 | 1 180 977 | 171 |
| ECTS | (not mapped) | | | | |

`test/animexport.test.ts` prints these numbers for each ROM ("distinct skeletons": distinct anim table, clip bank and
bone table). The models of one group share the clips but not always the bone offsets, so most of them sample
differently. The only entries left out are clips with another bone count (31 on US and EU), plus, on the debug ROM,
the 37 entries of model 0x68, whose table (0F [0x68]) is in that ROM but whose clip bank (02 [0x68]) is not.

Conker (`t/1/0`) has 856 anims: its table has 857 entries, which play the 766 clips of bank 02 [0] (91 entries share
a clip with another). The one left out, `anim 0x144`, plays a 32-bone clip; Conker has 28 bones (so does the same
entry of `MODEL_SHC_SOLDIER_VARIANT`, which plays Conker's clips). Three single-bone models (0x13, 0x4D,
0x83) have a table whose only clip does not fit them.

### Names

The C has no names for anim ids: `actor_playAnim(actor, anim, ...)` takes a number that indexes the model's own table,
so the same id means another motion on another model. The export names an animation `anim 0x0NN` (the id in hex) and
a clip no anim plays `clip N (no anim plays it)`. The glTF `extras` of each animation hold what the C does name:

| key | meaning |
|---|---|
| `anim`, `clip`, `source` | the anim id (null for an unplayed clip), the clip number (header entry / 2) and the header asset |
| `numFrames`, `fps` | the game's frame count and 30 |
| `flags` | header[7] & 0xF0 (0x80 translations, 0x40 root motion, 0x20 end turn, 0x10 quaternion blend) |
| `rootMotion` | the clip moves the model root (below) |
| `stateProc` | the `gAnimStateProcs` handler the game runs at the last frame (`AnimInstance.callback`) |
| `events` | the timed events: frame, `gTimedEventProcs` handler, parameter |

The root node's `extras` hold the anim table asset, the anim group leader, the clip bank and the left-out entries.

## Sampling

`sampleClipTRS` (`formats/anim/export.ts`) runs the evaluator (`eval.ts`, which matches the game's
`anim_buildBoneMatrices` bit for bit) at every whole frame `0 .. numFrames - 1` and turns each bone's local matrix
(`EvalResult.locals`: the bone relative to its parent) into a translation, a rotation and a scale:

- the scale of a row is its length; a length within 1e-5 of 1 is 1 (rows of the sine table are 1 within 1e-6; the
  scale channels step by 2^-14, so no real scale is that close to 1);
- the rotation is the quaternion of the rows divided by their scales; consecutive samples are kept in the same
  hemisphere, so that linear interpolation takes the short way;
- the translation is row 3 (the bone offset plus the 0x80 translation), plus the root translation for the first bone.

The game's rows are images of the axes (`v' = v * M`), so a matrix scales a row and then rotates it: that is glTF's
`T * R * S`, and the hierarchy (`parent * child` in glTF, `child * parent` in the row-vector code) is the same
product. The test composes the samples as glTF does and compares the result with the evaluator's matrices at every
frame of every animation of every character.

The export samples at 30 Hz (`anim_advance` adds `speed * gFrameDelta` per frame and `gFrameDelta` is half a 60 Hz
tick). It adds one more sample at `numFrames / 30` s, equal to frame 0: between the last frame and `numFrames` the game
blends back to frame 0 (`actor_loadAnimFrames` loads frame 0 as the next frame), so a clip of *n* frames lasts *n* / 30
s and loops without a jump. That is the looping case of `anim_advance` (`game/Anim/AnimPlayback/animplayback.c`):
when the frame passes `numFrames` it wraps to the start. The game holds frame `numFrames - 1` instead when the anim
was started with flag 0x8000 (`actor_playAnim`'s last argument) or the actor's `mvmt_control` has bit 1, 2 or 3 set;
both are run-time choices, so the file always has the looping tail. The state proc runs when the frame reaches
`numFrames - 1` and often starts another anim there. glTF interpolates the samples linearly (rotations: slerp), where the game interpolates the
packed values between stored frames; at whole frames the two are equal.

The bone commands (head turns, aiming: `bone_buildCommands`) and the remap handlers are run-time state, so the export
and the player show the clips without them.

## Root motion

A clip with flag 0x40 does not pose its root Z. `anim_buildBoneMatrices` writes it to `D_80088554` (the Z the clip has
moved by so far, the packed value << 10) and the root Z of the end to `D_80088558` (header 0xA). `actor_computeBones`
(`game/Actor/ObjectUpdate/objectupdate.c`), when `D_80088558` is not 0, turns them into `Actor.unk1F8` (the distance so
far, `D_80088554 / 32768.0f`) and `Actor.unk1F4` (the distance since the last frame), and `actormotion.c` makes the
actor's speed from it: `speed = 2 * unk1F4 * scale_xz / gActorTimeStep`, along the actor's heading. The distance is
in model units (the actor's `scale_xz` turns it into world units).

The export does the same: the bones stay where the game poses them (no root Z), and the model's root node (node 0, the
parent of the joints) gets a translation track `(0, 0, D_80088554 / 32768)`, with the last sample at the end
(`D_80088558 / 32`). A player that applies the root node's motion moves the model forward as the game moves the actor;
a tool that extracts root motion finds it on one node. When a file has any root-motion clip, every other clip has a
one-key `(0, 0, 0)` track on the root node, so that switching clips resets it. Clips with flag 0x40 and an end of 0
do not move (the game skips them too).

The model view's player has a **Root motion** switch for these clips (off by default: the model then plays in place,
as the game's pose is).

## The glTF file

`modelGlb` (`render/gltf.ts`) writes the file with a small glTF writer (`render/gltfwriter.ts`, from the glTF 2.0
specification: no three.js and no canvas, so it runs in the worker; PNGs come from `core/png.ts`).

- **One skin.** Node 0 is the model root, the joints hang below it (the first bone record from the root, the others
  from the record that writes their parent matrix), and every skinned mesh uses skin 0. three's GLTFExporter wrote one
  skin per mesh (24 for Conker), each with its own inverse bind matrices. The inverse bind matrix of a joint is the
  translation by minus its bind position (the display lists ran on translation-only bind matrices, `readBones`).
- Skinned meshes are scene roots: a skinned mesh ignores its node transform, and validators warn when it has a parent.
  Meshes with a vertex that no bone moves are not skinned and stay under node 0.
- **Animations:** per clip, a translation, rotation and scale channel for every joint (and the root, see above). A
  channel whose samples are all equal is one key at time 0; equal one-key outputs and equal time lists are shared, and
  each clip's samples are one buffer view. Bone 0's rotation keeps all samples, so that every clip keeps its length.
- **Morph targets** (Conker and the fire imp, below), with `mesh.weights` 0 and the names in `mesh.extras.targetNames`.
- Materials, textures and `extras.n64` as before ([models.md](models.md#export)).

The exporters (worker side, `formats/model/index.ts`): **glTF (.glb, bind pose)** and **glTF with animations and
morphs (.glb)**. For Conker the second is about 25 MB (856 animations, 54 000 samples; 15 MB of samples, 10 MB of
JSON) and takes about one second.

## Vertex morphs as morph targets

`gVtxMorphGroups` (`game/Anim/VertexMorph/vertexmorph.c`) gives two models a morph group: `MODEL_CONKER` (16 keyframes)
and `MODEL_FIRE_IMP` (7). `anim_morphVertices` writes `from + (to - from) * blend` into the actor's copy of the model
vertices, part *p* from vertex `gModelVtxIndices[id][p]` on. glTF morph targets do the same with weights: with target
*k* = keyframe *k* minus the model's own vertex, weights `1 - blend` on the previous keyframe and `blend` on the
current one give `from + (to - from) * blend`. The export writes one target per keyframe (`morph 0` ...), on the meshes
that hold a vertex that moves.

A mesh vertex finds its model vertex through the offset its `Vtx` was read from: the interpreter now records it
(`DlResult.vtxOffsets`, `vtxSegments`); segments 0 and 1 are the model file (`actor_emitModel` binds segment 1 to
`modelData - 0x38`), so vertex *i* is at `0x38 + 16 i`. The morphed vertices are in bone space; the bind matrices are
translations, so the offsets hold in the mesh's space too.

The game sets the keyframe from facial expressions (`expression.c`, `scriptedexpression.c`) and cutscene events
(`seqevents.c`), not from the clips, so the animations have no weight channels. LOD models (`MODEL_CONKER_LOD1` ...)
do not morph: `anim_morphVertices` morphs the base model's vertices for them.

## The player (model view)

The model view of a character with animations has an **Anims** tab (the list, with a filter and **Bind pose**) and a
transport under the viewport: Play/Pause (Space), the frame lane (the shared timeline: wheel to zoom, drag to scroll,
click to go to a frame; the timed events are the diamonds), a scrub slider, the speed (0.1x to 2x), **Root motion**
and the **Morph** keyframe. The pose is the evaluator's, skinned on the CPU onto the textured, lit model
(`render/pose.ts`: every vertex follows one matrix, `v' = (v - bind) * M`, normals turn with `M`), so the N64 shaders
stay as they are. The skeleton overlay follows the pose. The clip view (banks 02 and 0A) draws the same textured model
on its skeleton player (`render/skinned.ts:loadSkinnedModel`). The bone tables (`anim/skeleton.ts`) and the
morph view's vertices (`anim/morph.ts:modelVertices`) are read with the model formats' parsers
(`model/index.ts:characterModelSections`, `characterVertices`; `modelasset/index.ts:attachModelSections`;
`model/common.ts:readBones`).

The link keeps the anim (`clip`: the anim id, or `c` and the clip number) and the frame (`t`). A link with a frame
opens paused on it.

## Validation

`viewer/test/animexport.test.ts`, on every local ROM:

- every character model exports with one skin that all its skinned meshes share, and no NaN in any float accessor;
- every animation of every character samples to finite values, and the samples composed as glTF composes them equal
  the evaluator's matrices at every frame: within 2e-5 on the rotation and scale elements and within 2e-5 of the
  pose's size (its largest translation) on the translations. The largest errors on US are 7.4e-6 and 3.6e-6: float32
  samples against the game's float32 matrices;
- the only anims left out are clips of another bone count (and the debug ROM's model 0x68, which has no clip bank),
  and every model with an anim table and a non-empty clip bank plays at least one anim, except three one-bone props
  (0x13, 0x4D, 0x83) whose clips animate 4, 8 and 6 bones;
- the animated `.glb` of every distinct skeleton (178 on US) has one skin, one animation per anim, channels on
  existing nodes, `min`/`max` on every sampler input, input and output counts that agree, and no NaN;
- Conker and the fire imp export every animation and every morph keyframe; the `.glb` loads in three's `GLTFLoader`
  (in Node, without images) with the same animation names and durations (`numFrames / 30`), every skinned mesh binds
  the same joint objects, the morph targets are there, and an `AnimationMixer` pose at several frames of several clips
  (one with root motion) equals the game's matrices plus the root motion.

The Khronos glTF validator could not run through `npx` alone (the package has no command), so it was installed by
hand into a scratch folder outside the project (npm `gltf-validator` 2.0.0-dev.3.10; not a project dependency, not in
`package.json`) and run from there. It reported 0 errors and 0 warnings for Conker's bind-pose and animated files, the fire imp's animated file (with its
morph targets) and two files each of the model asset, level mesh, attachment and swarm formats. Its only notes are
`IMAGE_NPOT_DIMENSIONS` (a level texture whose tile is not a power of two) and `NODE_EMPTY` (an empty swarm model).
After the clip-bank fix, the animated files of `MODEL_ROCKMAN_BOW_TIE`, `MODEL_BAT_BLACK` and `MODEL_RAPTOR_RED` (and
Conker and the fire imp again) also report 0 errors and 0 warnings; the red raptor has one `IMAGE_NPOT_DIMENSIONS`
note.
The test suite does not run it: it is not a dependency of the project.

## Versions

US and EU export the same. The debug ROM has the same formats (and more anim tables); its models export the same way.
The model formats do not claim anything in the ECTS prototype yet, so it has no export.

## Open questions

- Names for anim ids. Literal ids in the C (for example `actor_playAnim(gCurrentActor, 0x38, ...)` in
  `timedevent.c`, `0xD6` in `movement.c`) name what the player model plays there; a table of them for the player is
  possible but would be a guess for the other models of the group.
- `Actor.unk1F4`, `unk1F8` and bits 0-2 of `unk1FC` (see the rename candidates in the report).
