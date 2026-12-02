# Run-time state

The display lists read things the asset files do not hold: textures bound to segments, the render mode
table on segment 8, tile sizes, colours and lights. The game sets them before it calls a model's display
lists. This file describes what `viewer/src/runtime/` ports of that code, where each value comes from,
and what is still a default. Paths in backticks are relative to `conker/` unless they start with
`viewer/`. The display lists themselves are in [displaylist.md](displaylist.md).

## How the viewer uses it

- The decoders run the display lists once, with the default state. `viewer/src/formats/model/runtime.ts`
  then resolves each runtime texture slot to the texture the game binds by default, and decodes every
  slot image with every texture that slot can hold (`ModelRuntime.variants`). The decoded images and the
  .glb export show the default state. The .glb root node carries the slot list in `extras.runtime`.
- `viewer/src/runtime/model.ts` turns a `RuntimeState` (eye state, expression, look, alpha, clock, ...)
  into a `RuntimeFrame`: the texture on each segment, per-material tile offsets, prim/env/fog colours,
  the lights and the render mode table. The model view applies it as uniforms and texture swaps; only a
  render mode table change rebuilds the materials.
- The clock runs at 30 game frames a second with `gFrameTicks` 2, as the game does at that rate.
  Random state comes from `math_random` (`src/game/Math/Rand64/rand64.s`), seeded with the initial
  `gRandomState`; the game's real random state at any moment depends on everything else that ran.

Every slot carries a source:

| source | meaning |
|---|---|
| game logic | the ported C picks the texture from the model, the level header and .data tables |
| labelled default | the C reads live gameplay state there (zone activity, cash, an owner's task flags, an earlier draw); the viewer shows the initial or most common value and says so |
| not bound | the code that binds it is not ported or the segment keeps whatever an earlier draw bound |

## The .data tables

The texture ids live in `src/game/Texture/TextureTables/texturetables.c`, a data-only unit. The viewer
reads them from the ROM's game data relative to its first word `gLevelAssetList4`. In the US ROM the address
comes from the linker map (`viewer/scripts/gen.ts` SYMBOLS), in the others from `versions.ts` `symbols`. The
unit can also be found by its shape (`viewer/src/runtime/tables.ts:findTextureTables`): `gLevelAssetList4[7]`,
`gLevelAssetList1[6]`, `gLevelAssetList2[16]` and `gLevelAssetList3[11]` each end with a zero word, and the four lists share
entries. That finds it in US (0x80090150), EU (0x80090500) and the debug prototype (0x80069140), once in each,
and there the unit has the US layout: every US texture id with a byte-identical texture in the version names
that texture's id at the same offset. The ids differ between versions (`D_80090324[4]` names another pool
texture in EU than in US), so they are always read from the ROM.

The ECTS prototype lays the unit out differently (its first arrays hold other ids, and words come and go between
the tables). `versions.ts` `textureTables` maps 36 runs of US words to ECTS words, found by aligning the two units
(see "Tables in the .data of other versions" in [containers.md](containers.md)). `readGameTables` copies those runs
into a US-layout word array, so `textureWord` reads ECTS ids at US addresses; a word outside every run reads as no
id, and its slot falls back to the labelled default.

`gCosTable`, the tint presets and `gRandomState` are read at the addresses `versions.ts` records for each version
(byte-identical to US in all four); without an address `Math.cos`, no tint and seed 1 stand in.

Several reads run past their declared arrays, and the viewer reads the words they hit:

- `D_80090298` is declared `[8]` but is one table of 30 words: `[0x14]` (`levelsetuppoocabin.c`) is
  `D_800902E8`, `[27]` and `[28]` (`attach_hookScrollTexV`) are `gAttachToggleTexIds[2]` and `[3]`.
- `D_80090324` is declared `[5]`; `effect_bindMaterialTextures` reads `[8]` to `[12]`, the words of
  `D_80090338`.
- `gCutsceneAttachTexIds[5]` (cutscene attachment textures) is followed by `gAttachCashLowTexId` and `gAttachCashHighTexId`.

## Characters (bank 01): segments 6, 7, 10, 11

`src/game/Actor/ObjectUpdate/objectupdate.c:actor_bindSwapTextures` binds texture table entries
(`ModelHeader` textures, `ObjTexture`) of the model:

- segment 6 and 7: the eyes. `texIndex[i]` is `Actor.eyeCode[i] - 10` when the eye code is 10 or more
  (an expression set it), else `ModelDef.texture[i][eyeCode[i]]` (0 open, 1 half, 2 closed). With a
  non-default expression and an eye code below 10, the expression's eye texture replaces the open eye,
  and always when it equals the model's closed texture. An expression is not the only writer of a code of 10
  or more: a cutscene's eye event (type 9, `eyeCode[unk4] = value + 10`) names any entry of the texture
  table. So both eye slots offer every entry of the table as a variant (`faceCandidates`), the eye states and
  the expressions' codes first. The entries that only such an event reaches stay weak texture-table uses in the
  texture evidence (`texture/runtimetex.ts`), as `gCutsceneAttachTexIds` does: the cutscene, not the model,
  picks them, and `texture/evidence/named.ts` cites the event. Before this, 120 eye events of 32 US cutscenes named an entry without a
  variant and the eye drew black (`test/cutsceneeyes.test.ts`).
- segment 10 and 11: `Actor.swapTexture[0..1]`: `ModelDef.swapTextureDefault` at spawn
  (`src/game/Collision/Spawn/spawn.c`), then whatever `face_applyExpression` sets: the record's
  `swapTexture[0..1]`, or `swapTextureDefault` for 0. Other code sets them too (actor explosions, multiplayer team
  colours, cutscene events); those are offered as manual choices only when an expression uses the
  texture.

Every way the game shows an expression (`face_requestExpression`, `face_setExpression`, the scripted
expressions) goes through `face_applyExpression`, which sets both eye codes to the record's eye textures
plus 10. From then on `actor_updateEyes` and the blink leave the eye codes alone, so the eye state has no
effect: the face shows the expression's eye textures until `face_revertExpression`. The viewer disables
its eye state control while that is so. (Conker's expression 0x2A, the hangover, shows its own heavy-lidded eye
textures and swap textures whatever the eye state.)

**Expressions** (`src/game/Face/Expression/expression.c`). The records are bank 0x11 entry 1
(`ExpressionRecord`, 10 bytes). The viewer lists all of them. Showing one is `face_requestExpression`
with priority 3 and no timeout; showing the default is `face_revertExpression`. The game has no names for
expressions; the viewer names the ones whose purpose the C shows: Conker 0x15 drunk (`pissed_up`,
`actorcmd.c` command 0x24), 0x2A hangover, 0x35 and 0x39 the context 0x2A idle (`actor_updateContextB`),
0x44 the music marker (`src/init/Audio/Tune/tune.c:music_readMarkers`). 22 models of the US ROM have an
expression table; Conker's has 90 entries.

**Blinking.** `face_updateBlink` counts `blinkTimer` down by `gFrameTicks`. When it runs out the eyes
toggle closed for one frame (timer 1), then open for 10 to 149 ticks (`math_random() % 140 + 10`). A new
actor waits 50 to 99 ticks (`actormotion.c`). `actor_updateEyes` steps each eye code one state per frame
towards `actor_getEyeTarget(eyeClosed)`. Because `face_updateBlink` does not reopen while
`eyeCode[0] == 1`, one blink shows half, closed, half, open: four frames. An actor blinks only in its
default expression (`face_canBlink`; Conker also in 0x15, Carl and Quentin always), and the boiler never
does; in another expression the blink changes only `Actor.eyeClosed`, which nothing shows while the
expression's eye codes are set. The lady cogs show their eye state as model parts 1 to 6 instead (`face_showEyeParts`).

**Look** (`actor_setTextureScroll`). Tiles 5 and 4 get `uls = headYaw[i] + 2`, `ult = headPitch[i] + 2`
and the size of texture table entry 14 (Conker), 7 (Matrix outfit), 4 (tank), 5 (Conker's LOD models)
or 0. No character display list sets tiles 4 and 5 itself, so the decoders pass these as the initial
tile sizes (`DlInitialState.tileSizes`; the tiles get `sizeFromState`). `aim_turnHead`
(`src/game/Aim/AimUpdate/aimupdate.c`) maps a head turn of -45 to 45 degrees yaw and -15 to 30 pitch to
`headYaw/headPitch` through `ModelDef.headYaw[2]` and `headPitch[2]`. The bombs scroll a progress
texture instead (`particle_setProgressTextureScroll`, not ported).

## Vertex morphs: the mouth (Conker, the fire imp)

Conker's mouth does not move by texture or by bone. `gVtxMorphGroups` (`src/game/Anim/VertexMorph/vertexmorph.c`)
gives `MODEL_CONKER` 16 keyframes and `MODEL_FIRE_IMP` 7 of the vertices of three head parts (bank 13, see
[anim.md](anim.md) and [animation.md](animation.md)). Keyframe 0 is the model's own vertices. At the end of each
actor update (`objectupdate.c`) `anim_morphVertices(actor->morphTarget, actor->morphDuration, index)` writes the
model's vertices, before the bones move them:

- A target other than `morph->cur` starts a blend: `prev = cur` (prev stays keyframe 0 the first time, when cur is
  still 0xFF from `collision_spawnObject`), `cur = target`, `blend = 0`, `rate = 1 / duration` (a duration of 0 is 1).
  A new target in the middle of a blend starts from the keyframe it was blending to, not from where it stood.
- Every frame `blend += rate * gFrameTicks` (f32), up to 1, also in the frame that took the new target.
- The vertices are `prev + (cur - prev) * blend` (stored as s16; the viewer keeps the fraction, under one unit).
- An actor at another LOD morphs the base model's vertices, not the drawn ones; the stage draws LOD 0.

`Actor.morphTarget` and `morphDuration` have three writers:

| writer | morphTarget | morphDuration |
|---|---|---|
| `face_applyExpression` (every expression) | `ExpressionRecord.morphTarget`, only when it differs | the caller's, or the record's for 0, only then |
| `face_setExpression` | (through `face_applyExpression`) | the caller's, or the record's for 0, always |
| cutscene event type 4 (`seqevents.c`) | `value` (none with the end marker `unk4`) | half the ticks to the next type-4 event of the track, 1 to 255 |

So the lip sync is the voice streams' `L` cues ([voice.md](voice.md)): `face_processMessages` gives each to
`face_applyScriptedExpression`, which calls `face_setExpression` with the cue's duration (samples to the next cue
/ 367, EU / 441, clamped to 1-20). Conker's expressions 4-9, 14-20, 24-29, 34-39 and 84-89, the ones the cues use,
have morph targets 0-5: the mouth shapes. Cue 0 sets expression 0 over 10 ticks; cue 1 changes nothing.
`face_update` reverts a timed-out expression to the default over 10 ticks (`face_revertExpression`).

The viewer: `viewer/src/runtime/morph.ts` ports `anim_morphVertices` and the morph part of the expression code.
The cutscene stage (`stage.ts:morphSchedule`) runs them frame by frame on the 2-tick grid for each actor with a morph
group, in the order of `game_updateFrame` (`src/game/Game/MainLoop/mainloop.c`): each frame the voice cues of that
frame (`cutscene_advanceTime`), then `face_update` (`game_updateActors` → `cutscene_updateActors`), then the type 0xC
and type 4 events (`cutscene_dispatchEvents`, by track and index), then the morph (`actor_updateObjects`). So a timed
expression reverts in the frame after its timer reaches 0 or less, and an event that frame wins over the revert. `StageActor.morph` lists the frames where a blend starts; `playback.ts:morphAt` gives
prev, cur and blend at any tick, and the playback view adds `prev + (cur - prev) * blend` of the keyframes'
offsets (`DecodedModel.morph`) to the mesh before it skins it.

US: 236 actors in 234 cutscenes morph (232 Conker, 4 fire imp); 10,027 voice cues and 463 morph events drive them.
Before, the stage showed the cues as expressions (eye and swap textures) only, and the mouth never moved.
Ground truth: a `tools/dyntrace` run that starts W1 Bull Paddock / 1 (`cutscene_start(0, 1, ...)`) and logs the
arguments of `anim_morphVertices` gives the same 106 blends, with the same keyframes and durations, as the stage.
The game takes each one 4 to 7 ticks later: the voice stream starts a frame or two after its event, and the
game's frames are 2 or 3 ticks. The viewer starts the voice audio at the event, so the mouth keeps the same
place in the sound.

Other characters do not morph. Many of them move a jaw bone while they speak instead: see "Jaw bones" below.

## Jaw bones: the mouths of the other speakers

Most speaking characters other than Conker (his mouth is a vertex morph) open and close the mouth with a bone. A
character model names up to two animation channels in its last header section (`ModelHeader.levelChannels`,
`model_getLevelChannel(id, 0)` and `(id, 1)`, 0xFF for none; 104 US models have one). Every frame that an actor's
bones are built (`actor_buildRootMatrix` → `actor_computeBones` → `bone_buildCommands`; not while it is culled),
`bone_addLevelCommands` (`src/game/Bone/BoneChannels/bonechannels.c`) appends bone commands for them, from the actor's
current levels, and then moves the levels:

- First channel: rotation `level × scale / 255` at byte `channel × 6` (the Poppet: `+ 4`), with `scale` 8191.875
  (45 degrees) for `levelRange` 0, else `levelRange × 182.04` (degrees to angle units); and a jitter rotation
  `(levelJitter × level) / 255 × 65535 / 255` at `+ 2` (the Poppet: `+ 0`). The scythe of Gregg writes neither, but
  `bone_updateObject` lowers its matrices 10 and 11 by `value × 0.000763 × scale_xz` (`bone_lowerBones`).
- Then `levelMode` 0 closes by 60 a frame, 2 opens by 60 (and clears the jitter), 1 and 3 walk at random: at 0, at
  255 or with no step, a new step of `math_random() % 20 + 40` (the flamethrower imp `% 40 + 80`) away from that
  end, and at 0 a new jitter of -10 to 9 (none for the Jugga, the Poppet and the SHC Sergeant). Mode 3 counts
  `levelTimer` down by `gFrameTicks` and then closes (mode 0).
- Second channel: `level2` from -255 to 255 in the direction of the sign of `level2Range` (s8), rotation
  `-(level2 × |scale| / 255)` at `channel2 × 6`; the same three modes, a random step of 40 to 59, turned at the ends.

The bone evaluator applies the commands as rotation offsets of the channel (`anim/eval.ts:applyCommands`, func_150A8EBC).
Writers of the modes: cutscene command 0x17 (`levelMode = !unk4`, plus `unk5` when set; with `unk4` 0 also
`levelRange = unk6`) and 0x16 (the same for `level2Mode`, `level2Range`), and the anim timed event
`event_moveMouthForTicks` (mode 3 for its parameter in ticks; no US cutscene runs it).

The viewer: `viewer/src/runtime/jaw.ts` ports `bone_addLevelCommands`, `bone_lowerBones` and the writers.
`stage.ts:jawSchedule` runs them frame by frame on the 2-tick grid for every actor whose tracks have these commands:
each frame, in the order of `game_updateFrame`, the commands of that frame (`cutscene_dispatchEvents`, by track and
index), then `bone_addLevelCommands` (`actor_updateObjects`, in `movement_obj` slot order; the stage approximates
it as the player, then the actors in the order their tracks spawn them, the attached ones after their parents: an
actor that already exists keeps its slot through `actor_findOnPath`), then the anim timed events of
that frame (`anim_advanceObjects` at the end of `actor_updateObjects`: `event_moveMouthForTicks` shows from the next
frame).

Together with the vertex morphs, one game frame of a cutscene runs: the voice cues (`cutscene_advanceTime`), then
`face_update` (`game_updateActors`), then the events: types 0xC and 4, commands 0x16 and 0x17
(`cutscene_dispatchEvents`), then `actor_updateObjects` (each actor's jaw bones as it builds its bones, then its
morph), then `anim_advanceObjects` (the anim timed events). The two schedules share no state, so the stage runs them
apart, each in that order.
`StageActor.jaw` keeps the command values of each frame. `playback.ts:jawAt` gives a frame's commands, and `actorPose`
(the view, the tests) and the cutscene .glb pass them to the bone evaluator. The random walk is a labelled
stand-in: the game's `math_random` stream is shared with everything that runs, so the stage runs one stream for the
scene's speakers, seeded with the initial `gRandomState`. The stage also does not know which actors the game culls
(a culled actor's level does not move).

US: 204 actors in 156 cutscenes. Before, their mouths never moved. Ground truth: a `tools/dyntrace` run that starts
W1 Barn Inside / 2 (`cutscene_start(1, 2, ...)`, then / 3 through command 0x1E) and logs the inputs of
`bone_addLevelCommands` shows the modes of the haystack, Reg and Franky change in the frame of their 0x17 events
(ticks 1666, 1725, 1798, ... and 557, 640, 672, 819, 919, 934), the level open and close by 60 in modes 2 and 0, and
the random walk turn at 0 and 255 with steps of 40 to 59 and jitters of -10 to 9.

## Attachments (bank 09): segments 6, 7

`src/game/Attach/Attachment/attachment.c:attach_draw` binds `texture_getAddress(att->seg6Id)` to segment
6 (and `seg7Id` to 7) only when the id is not 0. `attach_add` clears both; the attachment's hook
(`gAttachHooks[handler]`, the handler from `PartDef` in `src/game/Collision/PartSets/partsets.c`) sets
`seg6Id` before the first draw. `seg7Id` is set only by cutscene events (`seqevents.c`, from cutscene data).

| model | part set, handler | segment 6 at the first draw | other states |
|---|---|---|---|
| 0x13 | 0x09, 1 `attach_hookScrollTexH` | `D_80090298[6]` | `[7]` during owner action 13, frames 23-40 |
| 0x19 | 0x15, 2 `attach_hookCycleTexture` | `gAttachCycleTexIds[0]` | steps 0 1 2 2 1 0, one per frame |
| 0x31 | 0x4C, 4 `beam_hookFrameTexture` | `gBeamFrameTexIds[6]` | `[0..8]` in owner state 0xAE |
| 0x50 | 0x66, 19 `attach_hookScrollTexV` | `D_80090298[27]` | `[28]` once owner action 0x18D reaches frame 46 |
| 0x99 | 0x1A, 15 `attach_hookToggleTexture` | `gAttachToggleTexIds[0]` | `[1]` every other 16 ticks |
| 0x8D | 0x3B and 0xAC, `attach_applyOwnerEffects` | `gAttachCashLowTexId` (cash below 100: a new game; labelled default) | `gAttachCashHighTexId` |

Handler 5 (`attach_hookHeldProp`) sets `D_800902D0` (or `D_800902D4` when `taskint[1]` is set) for any
model held by a Tediz. Which part set a Tediz carries comes from the level spawn data, so the held-prop
models show `D_800902D0` as a labelled default in their own view. Where the owner is known (the parts of the level
scene, the model view and the cutscene playback, [models.md](models.md), "Part sets and attachments"), the resolver
runs the hook and binds what it picks; the cutscene events' `seg6Id` / `seg7Id` (`gCutsceneAttachTexIds[i]`) are bound too. Every other attachment keeps the segment of an earlier
draw: attachments are drawn after the actors, so they see the last actor's eye and swap textures
(segments 10 and 11 too). The viewer offers the cutscene table `gCutsceneAttachTexIds` as choices.

## World objects (bank 03) and bank 09 effect models

`texture_emitBindings` (`src/game/Texture/TextureLoad/textureload.c`) binds what an object's behaviour
added that frame with `texture_addBinding`. The behaviour comes from the level spawn data (banks 0x0B and
0x0C), not from the model, so no bank 03 model has a fixed binding; none of them uses a texture segment
in the US ROM. The bank 09 effect and HUD models (US 0xBA, 0x10D, 0x10E, 0x130, 0x131) are bound from
particle parameters (`modelparticle.c`) or by the HUD (`hudoverlay.c`, `playeroverlay.c`): not ported.

## Levels (bank 04)

The world draw (`src/game/View/Projection/projection.c:view_buildWorldDisplayList`) binds per level id:

| level | function | segments |
|---|---|---|
| `LEVEL_W1_DINO_ARENA` | `effect_bindBounceRecordFrames` | 1-10: frame `pos >> 8` of record i, from `gTexFrameTable0` (records 0-4) or `gTexFrameTable1` (5-9) |
| `LEVEL_WMP_HEIST` | `effect_bindFlagLightTextures` | 2, 3: `D_80090324[(gLevelTexFrame >> 2) % 3]` and the next; 4-8: `D_80090324[3 + flag]` |
| `LEVEL_W2_HARBOUR` | `effect_bindMaterialTextures` | 2-4: `D_80090324[8]`, or `[9 + gLevelTexFrame]` while the material zone is active (gameplay state: inactive by default) |
| `LEVEL_WMP_VOLCANO_RACE` | `effect_bindAnimatedTextures` | 2-7: frame `(gTexAnimClock >> 8) + 13 i` mod 5 of `gTexFrameTable0` (2-5) or `gTexFrameTable1` (6, 7) |
| `LEVEL_W1_POO_BOSS` | `effect_setScrolledTileSizes` | no texture: tile 0 and 1 sizes, before lists 0 and 1 |

The level update hooks (`LevelHeader.updateCallback`, `gLevelUpdateHooks` in
`src/game/Effects/LevelUpdate/levelupdate.c`) animate them: hook 9 moves the bounce records
(`effect_updateBounceRecords`, seeded by `level_initBounceRecords`), hook 10 counts `gLevelTexFrame`
and toggles the five flags at random (`effect_levelUpdateFlagLights`), hook 7 advances the frame every 6
ticks and scrolls the active materials (`effect_levelUpdateMaterialScroll`), hook 20 the Poo Boss tiles,
hook 24 `gTexAnimClock`.

**Level object models** (models 4 and up of a level file) also get the textures their behaviour binds.
`prop_animateTexture` (`src/game/Prop/TextureAnim/textureanim.c`) looks its animation up in the static
`gTexAnims[24]` by level and level model index; segment 4 gets the frame and segment 5 the 16-colour
palette at its end. `viewer/scripts/gen.ts` copies the table from the C into `src/gen/levelscroll.ts`
(the frame lists by address). The animation plays back and forth from frame 1. The slot map is per file,
so the first animated object of a level stands for all of them (exact where all rows of a level share
one list, as in the windmill levels). `effect_updateTumblingProp` binds `gTumblingPropTexIds[0]` to segments 4-7 of
level model 0xC (the canyon).

**Texture scrolls.** The level setup routine (`LevelHeader.setupCallback`, `gLevelSetupFuncs` in
`src/game/Game/LevelInit/levelinit.c`) registers scrolls with `flamethrower_addTexScroll(dl, texture,
doubled, occurrence, isNew, which, speedS, speedT)`. `gen.ts` copies the calls (speeds and the .data word
of the texture) into `src/gen/levelscroll.ts`. Each `G_SETTIMG` of the texture in list 0 or 1 gets its own
`TexScroll` (`flamethrower_newTexScroll`: period `(lrs + 2, lrt + 2)`, doubled when asked, position
`uls << 3`). Every frame `flamethrower_updateTexScrolls` writes `uls = x / 8 + 2` (wrapped to the period,
halved per mip level) into the `G_SETTILESIZE` after it, then adds `speed * gFrameTicks`. The haunted
house registers its scrolls with speed 0; its scripts set them later (not ported).

Which tile commands a scroll rewrites: `flamethrower_findTileSizeCmd` takes the first `G_SETTILESIZE`
after the `G_SETTIMG` and counts the `G_SETTILE`, `G_SETTILESIZE` pairs that follow it directly. Those are
the mip levels of the texture: level i gets the position of level 0 divided by 2^i, and level 0's size is
the period for all of them (`ScrollTarget.base`). A material without mip levels has one such command. Its
second tile is what an earlier material left on that tile, and the game does not move it: in each such
material of the 13 US levels with scrolls the count is 1, and a captured frame of `LEVEL_THE_WINDMILL` has
the file's values on the second tile. The renderer gives the levels after the second half of the offset of
the level before.

The scrolls depend on the level clock: the sum of `gFrameTicks` since the setup routine ran. The level
views count it from 0. `viewer/src/runtime/scroll.ts:texScrollClock` goes the other way: from the
`G_SETTILESIZE` commands of a frame to the clock that gives them. `tools/fidelity` uses it to render a
captured frame at the capture's own time.

**Tint.** `texture_updateTint` (`src/game/Texture/TextureTint/texturetint.c`) runs only while the camera
is under water (`Camera.SpecialFlags` bit 0); otherwise `env_drawSky` clears the tint to 0 every frame.
Under water each channel is `amp * cos(phase) + target - 127`: positive into the prim colour, negative
into env, capped at 127, with the rows of `gTintPresets[LevelHeader.tintPreset]` (`level_initTintWaves`).
The viewer offers it as a toggle.

## Segment 8: render mode tables

| draw path | rule |
|---|---|
| characters (`actor_emitModel`) | draw mode 3 or 5: `gModelShadowRenderModes`; alpha below 255: `gModelXluRenderModes`; else `gModelOpaRenderModes` |
| attachments (`attach_draw`) | the attachment's alpha times the owner's below 255: `gModelXluRenderModes`; else `gModelOpaRenderModes` |
| world objects (`gfx_drawObject`) | alpha below 255: `gWorldObjectXluRenderModes`, else `gWorldObjectOpaRenderModes` |
| effect models (`modeleffect.c`) | either colour alpha below 255: Xlu, else Opa; flag 0x40: the NoZ tables |

A material whose other modes came from table entry n gets entry n of the new table
(`viewer/src/runtime/rendermode.ts:withRenderModeTable`); no asset display list changes the other modes
after it calls an entry.

## Colours

| path | prim | env | fog |
|---|---|---|---|
| characters (`actor_getDrawColours`, `actor_emitModel`) | tint, alpha 0 | tint, the actor's alpha | the actor's fog colour (0 without a fog mode), or the level fog colour when `LevelHeader.fogEnd` is set; alpha `actor_getFogAlpha` (distance: 255 near) |
| world objects, level meshes (`texture_setTintColors`) | tint, alpha 255 | tint, the object's alpha (255 for levels) | not set by the draw |
| effect models (`effect_drawModelEffect`) | the particle parameters (`math_pickPrimColour`): not ported; the viewer keeps 0, alpha 0 | the particle parameters (`math_pickEnvColour`): not ported; 0, alpha 255 | 0, 0, 0, 255 |

`fogEnd` is 0 for every level of the US ROM, so the game never fades an actor to the fog colour there.
The fog alpha depends on the camera distance; the viewer offers a slider and starts at 255 (no fade).
`tools/fidelity` forces a fog in one scene to check the blender path: the RDP mixes with 5 bits of the
alpha, `(pixel * a + fog * (32 - a)) / 32`, so an actor keeps 31/32 of its colour at alpha 255.

Two more values come from the draw code and not from the files. `gObjectPassBeginDL` sets the convert
constant K5 to 255 for characters and attachments: their untextured materials compute `(SHADE -
ENVIRONMENT) * K5 + PRIMITIVE`. Every draw path sets the minimum level of detail to 0xF2 with the prim
colour (`gDPSetPrimColor(gfx, 0xF2, 0, ...)`): it limits how far a detail texture fades in. The level settings bank (0x15) is decoded by another worker
too; this one reads the fields it needs (`setupCallback` 0x0A, `updateCallback` 0x0B, `tintPreset` 0x29,
`fogEnd` 0x3E, `fogColour` 0x42) directly. Bank 0x15 entry `t/21/<level>/0` is the `LevelHeader`; the
level id indexes banks 0x04, 0x15 and 0x0C alike (`LEVEL_W2_HARBOUR` has setup routine 15,
`level_setupHarbour`).

## Lights

`light_reset` (`src/game/Lighting/LevelLights/levellights.c`) starts a level with a white ambient and no
directional light. The level's TriggerZone table (bank 0x0C entry 5, 0x34-byte records,
`src/game/Env/ZoneBounds/zonebounds.c`) then sets them in `light_applyZone`: a `LIGHT_CONTROL` zone
(type 10) sets `gAmbientColour` from `data1`; a `LIGHT_DIRECTIONAL` zone (type 16) sets the directional
colour (`data1`), its amount (`data2 >> 24`), the ambient tint (`data2`) and amount (`data1 >> 24`). The
colour bytes are little-end first: red is `data1 & 0xFF`. For an actor `light_pickLights` mixes them:
directional `= colour * (amb + (255 - amb) * amount / 256) / 256`, ambient
`= tint * (amb + (255 - amb) * ambientAmount / 256) / 256`, where `amb` is the ambient dimmed by the actor's floor:
`light_getAmbientAt` takes `gAmbientColour * (256 - 64 * ((floorMaterial >> 5) & 3)) / 256` (`Actor.floorMaterial`,
the material word of the floor triangle). 422 of the 97,071 collision map 0 triangles of the US levels have those bits
(levels 1, 6, 10, 12, 25 and 59).

Only the floor probe writes `Actor.floorMaterial` (`collision_findFloorEx`, `collision_findFloorInRange`); it is 0 at
spawn (`actor_clearSlot`). The probe runs for an actor whose update handler (`gActorUpdateHandlers` by `Actor.type`,
the spawn record's `interaction_state`) reaches it: `actor_updatePlayer` (type 1; skipped with `noshove` 0x8000) and,
through `actor_updatePhysics` or directly, `actor_updateFloorAndWalls` (types 2 and 17 `actor_updateCommon`, 12
`actor_updatePathFollower`, 4 and 33 the projectiles, 7, 9 and 10 the hover updates, 19 and 20 `func_150C3994`, 21
`player_updateFlying`, 24 `particle_updateRolling`, 26 `effect_updatePushableActor`, 32 `effect_updateRideableActor`, 38 `particle_updateBomb`),
which returns before the probe with `noshove` 0x8000 (no floor)
or 0x200000 (a fixed floor height). `noshove` is the spawn record's `objFlags`. The other handlers of
`gActorUpdateHandlers` do not reach it. A cutscene track probes the floor of each actor it moves
(`cutscene_applyObjectTrack`). The assembled level takes, for a probing placement, the material of the map 0 triangle
under it: the highest at most `gFloorQueryReach` above it (`viewer/src/formats/level/floor.ts`; 150 in levels 50 and
51, 85 in a multiplayer game, else 50: `quadtree.c:collision_setFloorReach`). The game's probe also tests the objects
of map 2, and an actor moves off its placement. The RAM copies of `tools/fidelity` agree: Conker of `L1` (type 1)
stands on material 0x26 (bit 5: the ambient times 3/4) and the viewer finds it at his placement (`L1-conker` `level`
15.47 to 9.71); the actor of `L12-actor3` (type 2, `noshove` 0x200C001) stands on the floor of material 0x4B of its
placement, but with 0x8000 it has no probe, `floorMaterial` 0 and `floorY` -10000, and the viewer does not dim it.
World objects and level meshes get the ambient and no directional colour (the world pick passes 0). Local ambient and
directional zones (15, 24) depend on the position and are not applied (no level of the fidelity scenes has one).

**Daylight.** After the setup routine, `game_initLevelSubsystems` calls `light_setDaylight(!(gTaskDoneBits[4] &
0x80))` (`src/game/Game/LevelInit/levelinit.c`, `src/game/Effects/Light/light.c`): a task bit of the story, so day or
night. `RuntimeState.daylight` chooses; the default is day, a new game (the model view's "Daylight" switch, the
assembled level's "Daylight" button). The viewer ports the lights (`viewer/src/runtime/lights.ts:lightSetupAt`,
`model.ts:withDaylight`):

| level | day (`light_setDaylight(1)`) | night (`light_setDaylight(0)`) |
|---|---|---|
| `LEVEL_THE_WINDMILL` | group 10 off (`light_setGroupDisabled(10, 1)`), ambient `gDaylightOnAmbient` (white) | group 10 on, ambient `gDaylightOffAmbient` (48, 56, 95) |
| `LEVEL_W5_BANK_ENTRANCE` | ambient white | ambient 48, 56, 95 |
| `LEVEL_W1_DOG_FISH`, `LEVEL_W1_BARN_OUTSIDE` | nothing | ambient 48, 56, 95 |

Not ported (they change the sky, which the assembled level builds once from the header): `env_setSky(4)` by day in
`LEVEL_W1_COG_LAND` and the windmill, `env_setSky(6)` at night in the windmill, the dog fish, the barn outside, the bank
entrance and cog land, `env_setSky(1)` (the stars) at night in `LEVEL_W1_TRAINING` (`src/game/Env/Sky/sky.c`: a skybox
level, `skyMode` 4, loads that sky texture set), and the header's background colour, which becomes
`gDaylightOnBackground` (white) by day in the windmill and the bank entrance and white at night in the four night
levels. The `L6` captures (a new game) have the windmill's five zone lights off.

**The directional light** comes from the camera. `light_easePlayerLight` (`playerlight.c`) eases
`gPlayerLightDirs` by 3 % a frame (10 % or at once in some camera modes) towards the camera's pitch and yaw, keeps
it within 90 degrees of the camera yaw, and `light_pickLights` puts it in every light table. At rest it points from
the camera's target to its eye: in all eight level captures of `tools/fidelity` the direction of the light table and
`eye - target` of the view matrix agree to two decimals. The viewer therefore puts it at the viewer
(`viewer/src/formats/model/applyframe.ts:GAME_LIGHT_DIR`, +z in view space; before, it was a guess "slightly above").
The capture code moves the view matrix, not `Camera.CameraPitch` and `TrueCameraAngle`, so in the actor captures
the light comes from the game's own camera; `viewer/scripts/fidelity/scenes.ts:gameLightDir` reads the two fields
from the RAM copy for the `level` variant (`L4-conker` 19.31 to 2.73, the `state` number). In four captures the
camera turned in the frames before (`L12-actor2`, `L12-actor3`, `L1-actor1`, `L1-conker`): `gPlayerLightDirs` lags
behind the fields there (30 to 90 degrees in the first three), and the eased value gives the `state` numbers to within
0.4 (`FIDELITY_LIGHT_DIR=eased`). The viewer has no camera history and puts the light at rest.
The "viewer preview" light of earlier versions stays as an option; for a level file it is a white ambient, because
the level meshes' microcode has no directional term ([gfx-ucode.md](gfx-ucode.md), rule 6) and the preview would
only dim them.

**Point lights.** A `LIGHT_SETUP` zone (type 9) makes a point light at the zone's position: colour
`data1` (low three bytes), `lightMask` `(data1 >> 24) & 0x7F`, off at level start when bit 31 of `data1`
is set, radius `(data2 >> 8) & 0xFF`, a callback number in the low half of `data3` and a group (for
`light_setGroupDisabled`) in its high half (`light_applyZone`, `light_createPointLight`). The lights are one list
(`gPointLights`) in the order they are made: the zones in table order, then what the level setup routine and the
effects add. `viewer/src/runtime/pointlights.ts` runs them on the level clock (`RuntimeState.lights`).

**`light_pickLights`** (`pointlight.c`) gives each draw the lights nearest to it, nearest first; the viewer's port
is `pointlights.ts:pickLights`. Rules, all from the C:

- A light can be taken when it is on, when `lightMask & mask` is not 0, and when either the world pick of this frame
  took it (`PointLight.pickedPlayers`), or the caller passes flags 0x20, or its mask has no bit 0. So an actor (mask
  2) gets a light of mask 3 or 0xFF only if the world pick took it in the same frame.
- The distance is measured in integers: the position is an s16, the squared distance an s32 that wraps past 2^31.
  Without flags 4 a light farther than `radius << 17` (squared) is dropped. Equal distances keep the earlier light.
- The draw takes `maxLights - 1` lights. The world pick (`view_buildWorldDisplayList`: mask 1, flags 0x25,
  `gViewGfxLightMax` 11) takes ten, with no radius cut, measured from the point 1000 units ahead of the camera eye
  along `target - eye`. The level meshes and the world objects share it: `gfx_drawObjectList` re-emits the world
  pick (`light_reemitLights`), so a world object gets the level's ambient, no directional colour and the same ten
  point lights (earlier notes said "ambient only": that was the viewer, not the game). An actor (`actor_emitModel`:
  mask 2, flags 2, or 0xA on its first drawn frame) takes `Actor.maxLights - 1`, where `maxLights` is the spawn
  record's or, for 0, 5 for player 0 and 3 for the others (`spawn.c:collision_allocActorLights`); its parts re-emit
  the owner's (`attach_draw`).
- `light_fillGfxLight` gives an actor's lights the unit vector from the actor to the light times 127 as direction,
  the world's (0, 0, 127).

The port takes the same ten lights as the game in all 16 level captures of `tools/fidelity` (the lights read from
`gPointLights` in the RAM copy, the camera from the view matrix), and in the same order in 14 of them. The other two
are orbit captures (`L1`, `L4`), whose camera the capture code sets inside `camera_buildViewMatrix`; the pick probably
reads the game's own `Camera.eye` and `target` there. The level view
of a level file picks from its own camera (the ten follow the camera); the assembled level picks for its camera, and
for each character at its placement; the cutscene stage picks for each actor where it stands (Actor.maxLights 3, the
default for an actor that is not player 0: labelled). The list in the level view's run-time panel shows each light,
its radius now, whether the pick took it and what drives it.

**Light callbacks.** `light_applyZone` runs callback `data3 & 0xFFFF` (`light_runCallback`, `gLightCallbacks[89]` in
`levellights.c`) on the new light. Most attach a light effect (`src/game/Effects/Light/light.c`, effect object 53)
whose update runs once a game frame. `viewer/scripts/gen.ts` copies the table, each callback's creator and arguments
and the effect tables (`gLightPulseBases`, `gLightJitterLows`, ...) into `src/gen/lighttables.ts`; `pointlights.ts`
runs the updates with the game's random generator (its own copy from the initial `gRandomState`, so the effects
behave as in the game but not at the same moments):

| effect | callbacks | radius |
|---|---|---|
| pulse (`light_applyPulse`) | 1, 13, 15, 33, 34, 38, 41, 43, 44, 50, 58, 59, 61, 63, 64, 77 | `base + amplitude * sin(phase)`, random start phase |
| jitter (`light_applyJitter`) | 2, 21, 23, 29, 30, 35, 36, 45-48, 60, 66-68, 76, 78, 79 | starts at 127, eases (0.2489 a frame) to a new random target every 0-10 frames: between low and mid three times in four, else between mid and high |
| flicker (`light_updateFlicker`) | 14, 16, 20, 37, 40, 49, 62, 86-88 | the peak (`gLightFlickerPeaks`); with chance 0.005 a frame 1-5 drops to 0, each after a random delay, ramping back |
| cycle (`light_updateCycle`) | 24-27 | low, ramp, high, ramp (its callbacks flag a world object: not run) |
| lightning (`light_updateLightning`) | 28, 55 | 0, with bursts of flashes (the thunder is not played) |
| flash (`light_updateFlash`) | 56, 57 | 0 until event 0x33 relights it (no events are sent) |
| colour animation follow (`light_updateColourAnimFollow`) | 31, 32, 42 | `base + scale * blend`; 31 and 32 have a static animation whose blend stays 0 (until `effect_setColorAnimBlend`), 42 a sine |
| no update (update -1) | 3-6, 8-12, 22, 39, 65, 69-72 | the zone's; an event starts them |
| mount (`light_updateMounted`) | 7 | the zone's; the light hangs at (0, -415, 0) in the frame of world object 249 (`math_mtxRotateRPYF(t, u, v)`) |
| swing (`light_updateSwing`) | 73-75 (`light_cbSwingOnObjectByLevel`, `particle_initLightSwingOnObject`: offset -150, scale 4.5), 80-85 (`light_cbSwingOnObject`: -400, 4) | the zone's; (0, offset, 0) rotated by (t * scale, 0, v * scale) about the object |
| lamp particle (`light_updateLampParticleLight`) | 17, 18, 51-54 | the zone's; 150 * size under a lamp at `gLampPositions[kind]` that rolls by 17.3 sin(phase), random start phase |
| swinging lamps (`light_updateLampLight`) | 19 | the zone's; where a ray down the first lamp model (swung by 7.1 degrees) meets the floor |

The objects come from the level's spawn lists (`viewer/src/formats/model/lightcontext.ts`, `gfx_findObjectById`:
the first object with that `unique_id`; callbacks 73-75 take objects 7-9, or 8-10 in `LEVEL_THE_WINDMILL`, 80-85
objects 2-7). Their rotations run on the level clock before the light effects, as `game_updateFrame` runs
`gfx_runObjectUpdates` before `effect_updateObjects` (`viewer/src/runtime/lightattach.ts`): object 249 of
`LEVEL_W2_BOILERROOM` has `prop_sway` (t and v 16 sin of phases that start at 0), the hinge objects of the windmill,
the exploded windmill and `LEVEL_W3_HORROR_INTRO` `prop_swingHinge` variant 11 (v 10 sin(phase), the phase 0.04 a
tick; state bit 2, so they update every frame). `prop_sway` objects update only while a view draws them
(`gfx_flagObjectUpdates`); the viewer updates them always. The lamp particles (object type 25) update before the light
effects (type 53) of the same list, the swinging lamp models (type 84) after them, so that light reads the swing of
the frame before. A ray (the swinging lamps, the disco ball below) is the triangle test of
`collision_castRayWorld` (`src/game/Collision/RayWorld/rayworld.s`, `collision_testRayMapTri`: the plane hit, the triangle's
bounds, the nearest distance, an inside test that rejects a point exactly on an edge) over every triangle of
collision map 0. The routine walks the map's quadtree cells along the ray and stops after the first cell with a hit,
so a triangle of that cell hit beyond it can win over a nearer hit in a later cell, where the viewer takes the nearest
of all; it then tests the objects of map 2, which the viewer leaves out. Sines and cosines are the game's (libultra
`sinf` where the C calls it, `math_sin` and `math_cos` of `sincos.s` in `math_mtxRotateRPYF`:
`viewer/src/runtime/gamemath.ts`), and `math_transformPoint` adds in the order of `transformpoint.s`.

Of the 204 zone lights with a callback in the US ROM, 176 run a ported effect; the other 28 have an effect without an
update (an event starts it). The jitter lights start at 127, so
the first frames of a level are brighter; they settle in about a second. In `LEVEL_W2_LAB` and `LEVEL_W5_BANK` the
captured radii are the ones these effects give (the integrator's "zone 11, frame 70" is the flicker light at its
peak; 21 and 24 are jitter 20 lights, 3 to 18; 17 is pulse 13, 5 to 30; in the bank 24 is pulse 8, 1 to 41).

**Lights no zone makes.**

- `LEVEL_W2_LAB`: `level_setupLab` (`src/game/Level/LevelSetupLab/levelsetuplab.c`, `LevelHeader.setupCallback`)
  places six floating models and gives models 0, 2 and 5 a white light of radius 12 (mask 0xFF) whose effect
  (update 22, `effect_placeSwayLight`, `src/game/Effects/SwayObject/swayobject.c`) hangs it 495 units under the
  model, swung by three times the model's sway (`effect_updateSway`: amplitudes 2 to 5.8 degrees, random phases and
  speeds from `osGetCount() * math_random()`). Ported (`pointlights.ts:labLights`): these are the three white lights
  of radius 12 in the captures. The models update first: `effect_updateObjects` runs the object types in order, and
  the models (model particles, type 25) and the lights (type 53) are both in list 1. A `tools/dyntrace` run of
  `LEVEL_W2_LAB` with entry probes on `effect_updateSway` and `effect_placeSwayLight` agrees: in each of the 451
  frames it traced (1049 to 1499) the six sway updates come before the three light placements. The viewer does the
  same (the light reads the sway of its own frame).
- `LEVEL_W2_OUTSIDE_MOLEHOLE`: the two lights of colour 255, 232, 178 and radius 7 come from zone 24, type 21
  (`level_spawnMissileZone`, `src/game/Level/ZoneSpawn/zonespawn.c`): a spawner (timed effect 0x2C,
  `effect_spawnGroundFlashes`, `src/game/Effects/GroundFlash/groundflash.c`) that sends lights of the zone's colour
  and radius (`data1`) across the zone at a random rate, on the floor (`effect_updateGroundFlash`: a collision
  probe). The white lights of radius 70 to 100 are flak bursts: the type-19 zones (`level_spawnFlackZone`, timed
  effect 0x29) fire `particle_spawnImpactBurst`, whose light (`src/game/Particle/ImpactBurst/impactburst.c`) lives 8
  to 20 frames with radius `math_random() % 31 + 70`. Both are random in time and place: not ported (labelled here).
- The disco ball zone (type 22, `LEVEL_W1_ROCK_SOLID` and `LEVEL_W5_END_ARENA`): `level_spawnDiscoBallZone`
  (`src/game/Level/ZoneSpawn/zonespawn.c`, after the setup routine) makes six lights of radius 5 and mask 0xFF at the
  zone, coloured `gRaySpinnerChildColors` (all red in the end arena), and a ray spinner (`effect_updateRaySpinner`,
  `src/game/Effects/RaySpinner/rayspinner.c`) that turns by `data1 & 0xFFFF`, `data1 >> 16` and `data2 & 0xFFFF` times
  0.152587890625 / 1000 degrees a frame unit and puts each light where one of its six axis rays meets a wall (radius
  `(data2 >> 16) * 0.457763671875e-6` times the length of the ray; off when the ray meets nothing). Ported, with the
  ray test above; the start rotation is random (`osGetCount() * math_random()`: the viewer's own generator stands for
  it, as for the lab).
- `level_setupThroneRoom` makes four flare glows (`flare_spawnGlow` with the quad particle update `flare_glowFlicker`,
  a sprite size flicker) and `level_setupHarbour` sets the work of world object 0xF6 and clears `gMaterialGlowLevels`:
  neither makes a point light.
- Other makers of point lights, all gameplay (not ported): actor attachments and weapons (`actorattachments.c`,
  `aimedbeam.c`, `characterflamethrower.c`), impact and spark particles, the player marker of multiplayer
  (`playermarker.c`), cutscene tracks (`light_createSeqTrack`, `seqevents.c`).

### The light record and the lighting formula

The game's microcodes were run to get these ([gfx-ucode.md](gfx-ucode.md)); `viewer/src/n64/vertexlight.ts`
is the result and the shader follows it.

- A light is 0x30 bytes (`PointLightGfx`, `include/structs.h`, filled by `light_fillGfxLight`): colour at
  0x00, a copy at 0x04, a signed direction at 0x08 (for an actor's point light the unit vector from the
  object to the light times 127, for others (0, 0, 127)), the radius at 0x0C, the view-space position
  (s16) at 0x20 and a copy at 0x28. The microcode writes the direction, rotated into model space, to
  0x18.
- The table: look-at at 0x00 and 0x30, point lights from 0x60 (padded to an even count with a zero
  light), the directional light last, then the ambient. `G_MW_NUMLIGHT` is `(count + pad) * 0x30 + 0x30`.
- `G_MOVEWORD` 0x10 loads the inverse of the projection diagonal, so the RSP can get view-space vertex
  positions back for the point lights.
- **Shade = vertex colour times light**: `colour * min(255, ambient + directional * N.L + point lights)
  / 256`. A point light counts `min(1, radius * 2048 / d^2)` of its colour, as the CPU copy of the
  lighting does (`light_getLitColourAt`).
- **Geometry mode bit 0x400000** multiplies each point light by N.L with the light's own direction
  field. It is set for actors in light mode 8 and objects with status bit 2, cleared for light mode 0xC.
- **Bit 7 of the high byte of `Vtx.flag`** leaves a vertex unlit.
- **The level mesh** runs on a second microcode (`gAltUcodeText`, "F3DEXBG") in every level but
  `LEVEL_W5_BANK_END`; it is entered with `G_LIGHTING` set and lights without normals: colour times
  (ambient + point lights). Most levels have a dark ambient, so a level mesh without its point lights
  is dark except for its unlit vertices.
- Levels `LEVEL_W2_TANK_FACTORY`, `LEVEL_W2_MACHINEGUNNEST` and `LEVEL_WMP_TUNNELS` use the "BS"
  microcodes (`LevelHeader.ucode` 1), which add the lights to colour times ambient.

The same rules were then checked on whole frames of the game (`tools/fidelity`, a low-level emulator
that runs these microcodes and a software copy of the RDP). With the light table of a captured frame,
the level mesh of `LEVEL_W2_OUTSIDE_MOLEHOLE` (10 point lights, ambient 69, 46, 41) differs from the
game's frame by a mean of 3.1 of 255; before the renderer lit the level meshes the difference was
52 (`tools/fidelity/README.md`, "Before and after").

## Particles

The game draws its particles, trails, beams and effect models as effect objects. This section describes the
parts of that system that the viewer reads or ports for the cutscene playback.

### The effect objects

- `src/game/Effects/ObjectList/objectlist.c`: `gObjectLists[2][OBJ_TYPE_COUNT]` holds one list for each list
  number (0 or 1) and object type. `effect_linkObject` puts a new object at the head of its list.
- `effect_updateObjects` updates list 0 and then list 1. In each list it walks the types from 0 to 100, and
  each type from the head. It saves the next object before each call. A timed effect (type 35) can spawn an object of a
  higher type, for example a sprite particle (type 0x2B). The walk then updates that object in the same frame.
- `game_updateFrame` (`src/game/Game/MainLoop/mainloop.c`) runs the cutscene events and tracks first, then the
  actor matrices, then `effect_updateObjects`. `game_drawMainPass` draws the world and the opaque actors
  first. Then it draws the object groups 0 and 1 (types 1 to 0x40 and 0x42 to 0x4E), and then the second
  actor pass.
- A timed effect (`src/game/Effects/TimedEffect/timedeffect.c`) is type 35, or 95 with flag 2. With flag 1 set,
  its timer counts down by `gFrameTicks`. Its tick callback runs every frame. Below 0 the effect is removed.

### The effect texture table

`gEffectTextures[207]` (`texturetables.c`) is the table that the `texture` index of each particle descriptor
names. Each entry is a `TextureDesc`: `addr`, `frameCount`, `pad5`, `width`, `height`, `fmt` and `siz`. When
`addr` is below 0x10000000 it is the texture id itself (entry 55). Otherwise it points to a list of
`frameCount` texture ids, one for each frame. `sprite_setSharedTexture` (`src/game/Sprite/SpriteDraw/spritedraw.c`)
loads a frame of the entry's size and format. Entry 94 has `addr` 0 and names nothing.

The viewer shows the table as the asset `game/data/effecttextures`
(`viewer/src/formats/effecttextures/`, `viewer/src/runtime/particles/textures.ts`). It reads the entries
from the ROM's own copy of `texturetables.c`. A frame list address is taken relative to that unit, which has
the US layout in US, EU and debug. The ECTS prototype has no TextureDesc where the US unit has them, so ECTS
has no such asset. The game reads every byte of an entry except `pad5`, which is 0 in every entry (padding).

The same unit holds `gTrailTexIds`, the 16 textures of the motion trails, and `gTrailTexture`, the `Texture` that
`trail_drawMotionTrail` points at one of them before it loads it (16 by 64 texels, RGBA 32-bit). The asset decodes
them too (`trails` of its value, `viewer/src/runtime/particles/textures.ts:readTrailTextures`).

`gEffectAnimTextures` (`objectlist.c`) is a second texture table: 70 pointers to TextureDescs of the same unit (NULL at
14 and 28 to 31). The style particles, the billboards and the beams name its entries (`StyleParticle.texture`,
`animIndex`). `scripts/gen.ts` copies the US VRAM of each entry from the C (`EFFECT_ANIM_TEXTURES` in
`viewer/src/gen/particles.ts`: each is a `&D_<vram>`), and the asset decodes them like the entries of
`gEffectTextures` (`anims` of its value, `readEffectAnimTextures`).

`scripts/gen.ts` copies the other tables of the particle code into `viewer/src/gen/particles.ts`:
`gCombineModes` and `gEffectRenderModes` (`quadparticle.c`), the tables for each effect kind (`steam.c`) and
the dust emitter presets (`dustemitter.c`).

### Cutscene effect spawns

The type-5 commands of a cutscene call the effect code. The dispatcher is `cutscene_dispatchEvent`
(`src/game/Cutscene/SeqEvents/seqevents.c`). For an object track (type 2) it gives the handlers `obj`, the actor.
For a world object track (type 3) it gives `actor`, the WorldObject. Then it offers the event to `cutscene_handleEvent1`,
`cutscene_handleEvent2` and `cutscene_handleEvent3`. The playback stage lists each event that spawns an effect,
with the C function that it calls, as `CutsceneStage.effects` (`viewer/src/formats/cutscene/effects.ts`).
`effectSpawn` follows the conditions of each branch:

- A span command spawns only with `unk4` 0. An event with `unk4` 1 ends the span. The span commands are 0x05,
  0x0A, 0x0B, 0x0F, 0x11, 0x21, 0x22, 0x23, 0x2D, 0x2F, 0x32, 0x36, 0x39, 0x48, 0x4C, 0x50, 0x51, 0x53, 0x5B,
  0x5D and 0x65. With `unk5` 1 or `unk4` 0, command 0x5E spawns.
- With `unk4` 1, command 0x1A fires a projectile (`particle_fireTrailProjectile`). With any other value it
  spawns a tracer beam (`beam_spawnTracer`).
- Command 0x5F spawns by `unk4`. Case 2 is a shot of the actor's character: a segment beam for the Tediz, bone beams
  for Don Weaso, the submarine and the Berri in the matrix outfit, muzzle effects for the weasel guard. Other
  characters make nothing.
- On a world object track, 0x28 and 0x29 spawn rectangle particles and a level model burst. On an object track
  they call `func_15171BF4` and `effect_removeActorWithLavaBallBurst`. Command 0x2D starts an afterimage of either.
- Command 0x4C starts an anchor emitter for the Higgins boat and the SHC soldier, and an actor emitter for the
  others.
- Command 0x65 spawns by `unk5` (with `unk4` 0), 0x6C by `unk4` (stat pickup, emitter preset, stream start and stop, scatter
  trail, line emitter, blood strip) and 0x1B by `unk6` (with `unk4` 0). The text boxes, screen effects, lights,
  messages and rumbles are not effects in the world, so the list leaves them out.
- The stage takes the object of a track as present. The game drops an event whose object it does not find.

The census on US (`viewer/test/cutsceneeffects.test.ts`): 170 of the 483 cutscenes spawn effects, through 85
functions. The most frequent:

| function | events | scenes | what it makes |
|---|---|---|---|
| `particle_throwSplashes` (commands 0x24, 0x3A) | 426 | 60 | splashes of an effect kind (`unk5`: 0 water, 2 poop, 10 prune juice and others) |
| `beam_spawnTracer` (0x1A, `unk4` not 1) | 315 | 8 | a tracer beam |
| `cutscene_spawnDebrisBurst` (0x5F 14) | 188 | 20 | debris |
| `blood_sprayFromBone` (0x10) | 177 | 17 | blood spray from a bone |
| `particle_spawnBlast` (0x5F 8) | 104 | 21 | a blast |
| `particle_attachOwnerEmitter` (0x1F) | 100 | 3 | an emitter on the actor |
| `weapon_spawnImpactBurst` (0x5F 10) | 87 | 3 | an impact burst on a bone |
| `particle_spawnDroplets` (0x27) | 75 | 3 | droplets |
| `particle_spawnModelDroplets` (0x02) | 66 | 8 | droplet models |
| `particle_newFallingEmitter` (0x0A, 0x0B) | 34 | 15 | falling particles |
| `particle_startObjDustEmitter` (0x47, 0x65 20) | 19 | 4 | the dust emitter of an actor (the cow's poop in W1 Bull Paddock) |

The anim timed events of the actors spawn effects too (`StageActor.timedEvents`), for example
`event_spawnThrottledEmitterIfCameraAboveLimit` (id 51, Conker's foot dust) in 23 scenes. That one spawns nothing in a
cutscene of any version: it calls `particle_spawnThrottledEmitter` only when `level_isCameraAboveLimit` is true, and that
needs `hasCameraLimit` 1 in the level header. No level header of US, EU, debug or ECTS has it (they have 0 or 2:
`viewer/test/particlestyle.test.ts`). The level update hooks (`effect_updateLevel`,
`gLevelUpdateHooks`) and the actors' own updates also make effects while a cutscene plays. The viewer does
not list those.

### The simulation

`viewer/src/runtime/particles/` ports the object system and the effects one by one. It is pure: a
`ParticleWorld` holds the lists, the random state and the objects, and `clone()` copies all of it.

- `world.ts`: the lists (a new object goes to the head), `effect_updateObjects` (list 0, then list 1, types
  0 to 100, each from its head, and an object that is destroyed is skipped), the timed effects and the sprite
  particles. A tick callback or a sprite update function that is not ported is counted, not run.
- `sprite.ts`: `particle_updateSpriteParticle` (timer, gravity, move, fade, scale and animation frame), the
  colour modes (`particle_getSpritePrimColor`, `particle_getSpriteEnvColor`).
- `dust.ts`: the dust emitter (`particle_startObjDustEmitter`, `particle_spawnDustEmitter`,
  `particle_updateDustEmitter`) and its particles (`particle_spawnDustParticle`, `particle_pulseDust`,
  `particle_landDust`). The emitter reads the bone matrices of its owner. Without matrices it only drains its
  rate. When the owner is gone it ends. It keeps its floor probe from frame to frame (the cached probe below),
  and each particle takes a copy of the floor triangle. A particle that falls below its floor dies there. 2 units
  above the floor it leaves a mark of its kind on that triangle (`particle_spawnKindEmitter`: half size
  `baseSize * 0.08308`, 100 ticks, lit) and throws a splash (`particle_spawnSplash`: a random direction, pitched up
  by 0.207 to 1.207 radians at a speed of 5.336 to 8.893, falling by 0.206 to 0.412 a tick, 35 to 55 ticks, 5 to 11
  point slots, half width `baseSize * 0.02495`, no ground test). The random numbers come in the C's order: the
  mark's texture, angle and two flip bits, then the splash's four floats and two integers.
- `collision.ts`: the floor probes with the cached triangle (`collision_probeFloorSurfABSet0Cached`,
  `collision_probeFloorWithSet3Cached`). A hit keeps its triangle. While a later probe's point lies over that
  triangle's ground plan, only that triangle is measured (`collision_retestCachedFloor`): a hit when its height is
  between the bottom and the point, else a miss without a search. Otherwise the probe takes the highest level mesh
  triangle at or below the point (`collision_probeFloorSet0`, the host's `floorUnder`). That triangle is cached
  even when it is below the bottom (a miss). The object surfaces (sets A and B, for example the grate of W1 Bull
  Paddock) and collision set 3 are not in the playback, so a particle falls through them to the level mesh. The
  dust emitter starts from no cached triangle: the game copies its owner's floor triangle
  (`collision_initHitFromObject`), which the stage does not have.
- `quad.ts`: the quad sprites (types 0x1B and 0x4A, `particle_newQuadSprite`). `particle_spawnSurfaceQuadSprite`
  lays the four vertices on a floor triangle (`particle_layQuadSpriteOnSurface`): in the plane of the triangle's
  edge and binormal (`math_getTriEdges`, both normalised), turned by a binary angle. The vertices are s16, so
  each coordinate is truncated. A degenerate triangle (or none) destroys the sprite at once.
  `particle_updateQuadSprite`: the lifetime, the fade of the alpha (or of `rgba[3]`) below `fadeStart` by
  `lifetime * fadeRate`, the 16.16 animation.
- `trail.ts`: the motion trails (types 0x22 and 0x4D, `effect_newEffectObj` with `trail_createMotionTrail`). The
  object's life counts down (`effect_updateEffectObj`). Then `trail_updateMotionTrail` runs the state handler: state
  1 (`trail_moveAndAppendPoint`) moves every point by the trail's x and z velocity and its own falling y velocity,
  and adds a point at the spawn point each frame until `itemCount - 1` points are out. Each time the points get
  their texture t again, from 0 to 0x1000 along the trail. Then state 3 (with a ground test,
  `trail_movePointsGroundTest`) or 2 (`trail_movePoints`). The ground test probes from the oldest point's new x and
  z, at its old height, down to its new height. On a hit it runs the hit handler, which `particle_spawnSplash` sets
  to `particle_splashBurst` (`splash.ts`). For a hit on collision set 3 it is `particle_splashSpray`, which is not
  ported: the playback has no set 3.
  State 4 (`trail_dropNewestPoint`) drops a point a frame and ends the trail below 3 points. Below `fadeStart`
  ticks of life the alpha fades to `life * fadeRate`.
- `steam.ts`: `particle_spawnKindEmitter` (the mark: the kind's splat texture, a random angle and flip, lifetime
  100 and a fade over the last 32 ticks, render mode 3, combiner 0x3B (texel times shade) when lit with three
  point lights. Its `withDrip` option is not used by the ported callers and not ported) and `particle_spawnSplash`
  (the motion trail of a kind: trail texture `gKindSplashTextures[kind]`, 16 more ticks of life than asked, fading
  over the last 16, render mode 3, combiner 0x46, lit with two point lights. With `hitsFloor` it tests the
  ground). Neither draws a random number of its own beyond the ones listed.
- `splash.ts`: `particle_throwSplashes` through `particle_spawnSplashSprayAtAngles` (`burstconfigs.c`): `count`
  splashes all round (yaw 0 to 255) and upwards (pitch -64 to -18 binary degrees, `math_dirFromBinAngles`), at a
  speed of 10 to 20.2, falling by 0.613 to 1.216 a tick, 30 to 60 ticks (plus 16), alpha 155 to 255, half width
  5.5 to 8.44, 3 to 5 point slots. Half of them, by a random float, test the ground. The random numbers: one for
  the count (its range is 0), then for each splash, in argument order: yaw, pitch, speed, gravity, life, alpha, half
  width, item count, ground test. Where a splash's oldest point lands, `particle_splashBurst` draws a random bit:
  a mark (`particle_spawnKindEmitter`, half size `halfWidth * 3 * 1.7`, on the hit triangle) or a squash
  (`particle_spawnSquash`, size `halfWidth * 1.1 * 1.7`), 2 units above the floor with the splash's alpha. Then the
  splash drops its points. The squash is a quad particle (type 0x56: `particle_newQuadParticle`,
  `particle_updateQuadParticle`) of the kind's particle texture: 100 ticks, a fade over the last 32, and
  `particle_updateSquashEffect` (a phase that steps by 6 to 8 a tick: scale x `1 + a * wave`, scale y
  `1.3 - b * wave`). Its random numbers: the texture, the step, the two amplitudes, the flip. The draw of view 0
  sorts the lists of types 0x1C and 0x56 by texture and frame (`particle_sortDrawList`, a stable insertion sort).
  That order is also the next frame's update order, so the playback sorts them at the end of each frame.
- `steam.ts` also has the steam particles (`particle_spawnSteamParticle`): sprite particles of type 0x52 with a texture
  of their effect kind (`gKindParticleTexturePickers`), `lifetime` + 18 ticks with a fade over the last 18 (-99: 300
  ticks, not counted down), render mode 3 with combiner 0x22 (0x44 lit), prim colour mode 6 and env colour mode 8.
  Their size wobbles around the base size (`particle_wobbleSteamSize`, update function 0x22: two u8 phases that step
  by 5 to 10 a tick, amplitudes of 0.2 to 0.45 of the size). Textures 0x40 and 0x67 take 0.7 of the size. With
  `hitsFloor` (update function 0x21, `particle_updateSteamParticle`) a particle that moves down probes the floor between
  its old and new height on its own CollisionHit (`particle_steamFloorHit`). On a hit it dies and leaves, by a random
  bit, a mark (half size `(width + height) / 2 * 0.09 * burstScale`) or a squash (`(width + height) / 2 * 0.025 *
  burstScale`) 2 units above the floor; with the bounce flag it bounces at 0.399 of its speed and stops below 0.326.
  The random numbers: the texture, the two flip bits, the two phases, the two steps, the two amplitudes. The flip bits
  come in an or-chain, `(random & 1 ? 0x40 : 0) | (random & 1 ? 0x80 : 0)`: in the compiled function the right one comes
  first, so the first number gives `FLIP_T`. Flag 0x800000 (`KIND_FLAG_A`) only
  changes how `math_gfxLoadTextureFrame` loads the texture.
- `blood.ts`: `blood_sprayFromBone` (`bloodspray.c`): the two points of `gBloodBonePoints[type]` (27 entries, copied
  by `scripts/gen.ts`) through the entry's bone matrix, and `blood_spray` (`blood.c`) between them with a radius of 0.71
  to 2.41. The spray is 3 to 7 splashes (`particle_spawnSplash`, kind 0: 20 to 40 ticks, alpha 100 to 200, half width
  1.9 to 6.1, 3 to 5 point slots, gravity 0 to 1.013, no ground test), each at 0.201 to 0.819 of the way to the second
  point plus a random direction of the radius' length. Then 10 to 20 steam particles of kind 0 (31 to 82 ticks, alpha
  155 to 255, size 50 to 100, gravity -0.302 to -0.155, no floor test), each at up to 0.2 of the way plus a random
  direction. The C draws the random numbers in statement order. Where the floor under the first point is collision
  set 3 (water), `blood_spray` throws kind sprites instead (`particle_spawnKindSprite`). The playback has no set 3, so
  it always takes the first branch. The C skips an actor that is culled in every view (`cullMask & 0xF`): the playback
  takes the actor as drawn.
- `model.ts`: the model particles (types 0x19 and 0x48, `particle_newModelParticle`). Each one draws a particle model,
  `gParticleModelIds[model]` (233 bank 09 models in US numbering, copied by `scripts/gen.ts`), at its own position,
  rotation (degrees) and size. `particle_updateModelParticle` runs the update function, then counts `lifetime` down by
  `gFrameTicks` (flag 0x80, dead below 0), then fades the alpha to `lifetime * fadeRate` below `fadeStart` (flag
  0x2000), then tests the world bounds (unless flag 0x80000). The ported update functions are `particle_movePhysics`
  (1, below) and `particle_moveBallistic` (8: y moves by `vel.y * dt + gravity * dt * dt / 2`, then `vel.y` and the
  rotations change). The second update function runs after the first one, and a particle that dies runs its destroy
  function. The ported ones are those of the blood debris (`blooddebris.ts`); the others are counted, not run, as is
  the squash function (flag 0x10 after a fast hit). `particle_movePhysics` adds `gravity * dt` to `vel.y` (flag 8),
  then moves by the new velocity (0x20) and spins (0x40). With any of flags 7 it probes the floor on the particle's own
  CollisionHit (`collision_probeFloorSurfABSet0Cached`) from the new x and z at the old height down to `y - radius`. A
  hit on the level mesh sets `hitFlags` 1 and runs the floor function (`gModelParticleFloorFuncs`) with the old
  position and the floor height. The wall test (flag 4) is counted, not run. `particle_newModelParticle`
  makes nothing while more than 300 model particles are live (`gModelParticleCount`). The C also fails when the model
  does not load: the playback takes every model as loaded.
  `particle_spawnDebrisBurst` (`burstconfigs.c`, US: with the flag argument) throws `countBase + random % (countRange + 1)`
  pieces. Each piece has a random yaw and pitch, starts `radius` out along that direction and moves that way at a random
  speed. It also has a random rotation, spin about x and z, gravity, lifetime, and a random entry of the variant tables
  (model and size). The pieces are ballistic, lit (flag 0x800, three point lights) and fade over their last 12 ticks by
  21 a tick (flags 0x29E8). The random numbers: the count, then for each piece the yaw, the pitch, the three rotations,
  the speed, the two spins, the gravity, the lifetime, the variant and the size.
  `cutscene_spawnDebrisBurst` (`eventeffects.c`) gives it 10 to 17 pieces of one model, pitched up by 29 to 53 binary
  degrees at a speed of 10 to 18, gravity -1.324 to -0.58, 50 to 70 ticks, size 0.6 to 1.4 times the scale, and a spin
  of up to 26.2 degrees a tick. The pieces do not test the floor: they fall through it until their lifetime ends.
  `particle_spawnGrowFade` (`burstconfigs.c`) makes model particle 84 (flags 0x100140: not lit, no lifetime count)
  with `particle_updateGrowFade` (15): the size is `growth * sqrt(elapsed)` (along xz only when a height is given),
  the alpha `alpha - alpha / duration^2 * elapsed^2`, and the particle ends once `elapsed` passes the duration. With no
  height it turns at random on all three axes and spins about x and z by up to 4.256 degrees a tick (five random
  floats). Else it turns about y only (two).
  `cutscene_spawnTrackEffect` (`eventeffects.c`) makes particle model `id` placed by a cutscene track: lit with three
  point lights (flags 0x980), the uniform matrix (2), for `duration` ticks, with the update function 0x15
  (`cutscene_updateTrackEffect`), which copies the track's state every frame: size xz `unk18 * 0.1`, size y
  `unk1C * 0.1`, the pitch, yaw and roll, and the position (`ParticleHost.trackState`). The C leaves the template's
  `drawFn` unset (a stack byte), as the droplets do: the playback takes -1 (none).
- `blooddebris.ts`: `blood_spawnDebris` (`blooddebris.c`, US flags 0x21E9): `count` pieces of particle model 0x1B, each
  at a random point within `radius` of the position along a random yaw and pitch. The velocity comes from the mode (0:
  a horizontal speed along the yaw and a separate `vel.y`, 1: a speed along the direction, 2: `dir`, 3: `dir` times a
  speed). Each piece has a random size (`radius` 30 times it), gravity and spin about x and z. The random numbers for each
  piece: the yaw, the pitch, the distance, the mode's (speed, then `vel.y` for mode 0), the size, the gravity, the two
  spins. The pieces are not lit, move by `particle_movePhysics`, and fade over their last 32 ticks by 7 a tick. Each
  piece has a blood trail on its position (below). Below 32 ticks it drops the trail (`blood_dropDebrisTrail`, second
  update function 5), and the trail goes with it when it dies (`blood_destroyDebris`, destroy function 1).
  `blood_onDebrisFloorHit` (floor function 4) puts the piece on the floor (`y = floor + radius`) and drops the trail.
  A landing with `vel.y` above -18 stops the piece: no more probe, gravity, move or spin, and at most 32 ticks left.
  A faster one bounces it at the elasticity 0.2 (`vel.y` reversed). The landing puffs (`particle_scatterChannelParticles`)
  are counted, not run: no cutscene event asks for them. The commands 0x4D and 0x4E of `cutscene_handleEvent2` give
  mode 1 and 90 ticks. 0x4D: 5 to 9 pieces within 4.7, yaw -7 to 38, pitched up by 20 to 52 binary degrees, speed 24.8
  to 40.3, size 0.267 to 0.51, gravity -2.041, spin up to 3 degrees a tick. 0x4E: 6 to 11 pieces within 151.5, all
  round, pitched up by 24 to 64, speed 15.1 to 40.3, size 0.388 to 0.631, gravity -1.02, spin up to 4. The count's
  random number comes first.
- `blood.ts` also has the blood trails (`blood_spawnTrail`, `blood_updateTrail`: type 0x2A). A trail follows a point
  (the same array as the piece's position) and draws nothing. It skips its first update. Then each update adds
  `(1 + distance / diameter) * gFrameDelta * rate` to an accumulator (at most 7), where `distance` is how far the point
  moved. For each whole unit above 1 it emits a drop through `gBloodTrailEmitters[emitter]` at a random fraction of
  the move, offset by up to the radius on each axis (four random floats). The debris trails (radius 15 times the
  piece's size, rate 0.358) use emitter 1, `blood_emitDebrisDrop`: a drag-fade sprite (no drag, colour (86, 39, 0),
  size 400 to 900 times the piece's size, 15 to 35 ticks, alpha 100 to 200, gravity -0.6 to -0.009) that goes the
  piece's way at 0.16 to 0.326 of its speed, so it falls behind (five random numbers, then the sprite's two flip bits).
  `blood_startShortTrail` (radius 10.3, rate 0.5009, for `lifetime` ticks, callback -1) uses emitter 5,
  `blood_emitTrailSpray`: a lit steam particle of kind 0 against the move at 0.247 to 0.359 of it, gravity -0.31 to
  -0.04, 25 to 40 ticks, alpha 155 to 255, size 129 to 248 (the speed, then the gravity, life, alpha and size). A trail
  can follow a pointer that the host answers (`BloodTrail.follow`, a PointRef: the cutscene's `pos`), read in
  `effect_updateObjects`. The other emitters and the owner callback (flag 4) are counted, not run.
- `blood.ts` also has `blood_scatterDecals`: (108 to 413) / 1000000 of the area `pi * radius^2` blood marks, less one and
  rounded up, at random binary angles and distances within the radius (`math_dirFromBinAngleXZ`), each where the floor
  probe from the actor's y + 500 down to its y - 5000 finds a floor that is not collision set 3 (one CollisionHit for the
  call): a kind 0 mark (`particle_spawnKindEmitter`) of half size 10 to 30, alpha 100 to 200, 400 to 600 ticks, render
  mode 2, lit. The C starts the probe's cache from the actor's floor triangle (`collision_initHitFromObject`); the
  playback starts from none.
- `style.ts`: the sprite emitters (`particle_newSpriteEmitter`, `particle_updateSpriteEmitter`: type 0x11) and the style
  particles (`particle_newStyleParticle`, `particle_updateStyleParticle`: type 0x12). An emitter's countdown falls by
  `gFrameTicks`. While it is below 0 it rises by `interval` and the emitter makes `burst` particles, each with the chance
  `chance / 256` (0: always). A particle starts at the followed point (flag 0x20: an f32 point, each coordinate cut to an
  s16, y plus the emitter's z) or at the emitter's (x, y, z). Then it moves to a random point within `radiusXZ` across
  (`math_sinBinAngle` and `math_cosBinAngle` of a random binary angle, a random length) and `radiusY` up. It takes a
  random scale and the template's velocities plus their random parts. The random numbers for each particle: the
  chance, the angle and length of each radius, the scales, `velocityY`, then the four velocity bytes, each only where
  its range is not 0. The timer falls by `gFrameTicks`, and the emitter ends at 0 (0xFFFF: never). A style particle
  lives on the integer grid. Its lifetime (u8) falls by `gFrameTicks` to 0, then the update function of its kind
  (`gStyleUpdateFuncs`) runs, then y (8.8 fixed point) moves by `velocityY` a tick. The ported kind is 4,
  `particle_updateStyleTint`: the alpha rises by 16 a tick to 255 while the lifetime runs, then falls by
  `gFrameTicks << fadeShift` and the particle ends at 0. The scale grows by `growX` and `growY` a tick (the particle
  ends when `scaleX` is 0 or less: the C tests `scaleX` twice and never `scaleY`). The colour goes from `rgb0` to
  `rgb1` as `blend` rises by a tick to 127. A particle of another kind is counted and ends at once. Not ported (counted):
  emitters on an object's bone (`gSpriteEmitterSegments`), the random direction (flag 8), the segment velocities (0x80),
  s16 points (0x10), the trigger volume of `particleLink`, and the alternate types 0x66 and 0x67, which are above
  `OBJ_TYPE_COUNT` in US. `particle_spawnEmitterFollowingPos` (command 0x1B case 0) is an emitter with flags 0x21:
  one particle every 4 ticks for the span, within 30 across, of kind 4 from black to (253, 253, 253), scale 0x155 to
  0x2A9 growing by 8 a tick, 40 ticks and then a fade by 2 a tick, rising by 0x168 to 0x17F (1.41 to 1.5 units) a tick.
  The point it follows is `cutscene_dispatchEvent`'s `pos`, a pointer: the actor's `xpos` for an object track, else the
  track's state. The emitter reads it in `effect_updateObjects`, after `cutscene_applyTracks`, so the playback gives it
  the position of that frame (`ParticleHost.point`). After the actor is removed (command 0x14), the pointer goes on
  reading its slot, which keeps the position of its last frame: the playback gives that position. It does not model
  a later actor that takes the slot.
- `billboard.ts`: the billboards (`effect_spawnBillboard`, `effect_updateBillboard`: type 5) and the falling emitters
  (`particle_newFallingEmitter`, `particle_updateFallingEmitter`: type 7). A billboard is a copy of its
  `BillboardTemplate`. Each frame its life falls by `gFrameTicks` (0x7FFF: never) and it ends at 0. A `fadeStep` above 0
  takes the alpha down by that much a frame. Then its callback (`gParticleCallbacks`) runs. While it lives, `velY` grows
  by `accelY` a frame, x, y and z (24.8 fixed point) move by their velocities a tick, and the 8.8 frame steps by
  `frameStep` a tick. Past the last frame of its `gEffectAnimTextures` entry the animation ends the billboard
  (`BILLBOARD_DIE_AT_END`), turns back (`PINGPONG`) or wraps, and below 0 the same with `DIE_AT_START`. A falling emitter
  emits at the point it follows (each coordinate cut to an s16) every frame: `count` falling particles, then 4 more
  with 1.5 times `velY` and twice `velYRange`. Then its timer falls by `gFrameTicks`, and it ends below 0. It is type 7
  and the billboards type 5, so a new billboard waits for the next frame. `particle_spawnFallingParticle` puts a
  billboard 15 out at a random angle and moves it out at `speed` and up at `velY`, each plus a random spread. It falls by
  160 a frame (8.8), lives 400 ticks, and is animated at a frame a tick. The colour is (0x68, 0x38, 0x10) for kind 2,
  else white. The spreads are `(math_random() % range) - (range >> 1)` on the full 32-bit number. The C calls the u8
  view `math_randomU8`, but the matched asm does not mask its value before the `divu`, so a spread of 360 covers -180
  to 179. The random numbers: the angle, the speed and `velY` spreads, then the pulse phase (`unk2B`, a byte). The template's
  `subX`, `subY`, `subZ` and env colour are stack bytes that the C leaves unset: the playback takes 0.
  `particle_updateFallingParticle` (callback 0): kind 1 pulses (the phase steps by 6 a tick, and the base size falls
  to 0.99 of itself a frame; the width is `(sin + 3) / 3` of it and the height `(cos + 3) / 3`). The other kinds
  shrink by 4 a tick to the minimum size. At or below its floor (the spawn height) the particle ends. Within 64 above
  it, while it falls, its alpha is 4 times the height. Kind 0's floor sprite and sound are counted, not run. The commands 0x0A
  (`gEffectAnimTextures[3]`, kind 3, 2 a frame, `velY` 800 +- 600, speed 400 +- 100, size 455 shrinking to 102) and 0x0B
  (entry 0x2F, kind 1, 6 a frame, `velY` 2000 +- 500, size 1024 pulsing) of `cutscene_handleEvent2` follow the
  dispatcher's `pos` for their span. The other particle callbacks and the death callbacks (`gObjectCallbacks`) are
  counted, not run.
- `blast.ts`: `particle_spawnBlast` (`hitimpact.c`): the blast spray, the light flash, then a grow-fade fireball of 12 to
  16 ticks, growth 1.641 and alpha 200 to 255 (a random float, then a random integer, then the fireball's own).
  `particle_spawnBlastSpray` is `particle_spawnJetSprayBursts` with fixed ranges: 9 to 12 bursts
  (`particle_burstAtYawPitch`) all round, from 64 binary degrees up to 10 down. Each burst is 7 to 10 drag-fade sprites
  (`particle_spawnDragFadeBurst`): the k-th of n, at t = k / n, moves along the burst's direction at `speed * (1 - t)`
  (323 to 537), is `size + slope * t` big (203 to 466, slope 677 to 1572), starts up to 45 units out in a random
  direction (its offset), and lives 15 to 30 ticks plus 12. Its colour is one of black, (89, 0, 0), white and grey.
  The random numbers: the count, then for each burst its yaw, pitch, speed, size, slope and sprite count (left to
  right), then for each sprite the delay, the offset's yaw and pitch and length, the colour, the gravity, the alpha,
  the spark chance and the sprite's two flip bits. `particle_spawnDragFadeSprite` makes a sprite particle of type 0x52,
  texture 39, render mode 3 with combiner 0x52, prim colour mode 7, env colour mode 2, with its offset (flag 0x1000).
  The flip bits come in an or-chain as in the steam particle, but here the compiled function takes the 0x40 bit from
  the first number. `particle_updateDragFade` (update function 0x11) sets the brightness to `timer * (255 /
  fadeOutStart)` below `fadeOutStart` (20). At 25 ticks left (a chance of 0.0802 for each sprite) it runs event 0 once,
  `particle_spawnTrailBurstAtSprite`. Then `particle_updateDrag` (0x10) multiplies the velocity by 0.602 once a tick.
  `particle_spawnLightFlash` keeps a light effect (type 0x35) with a point light of colour (255, 161, 162) and radius 34
  to 57 for 20 to 30 ticks (`light_updateEffect`). The playback does not light the scene with it.
- `fallingtrail.ts`: the sparks. `particle_spawnTrailBurstAtSprite` throws 8 to 14 falling trails
  (`particle_spawnTrailBurst`, `trail_spawnFallingTrail`: effect objects of type 0x22 with update kinds 8) at the
  sprite's position plus its offset: all round, from 64 binary degrees up to 22 down, at a speed of 8 to 18, falling by
  0.268 a tick, 3 or 4 point slots, 17 to 35 ticks, a half width of 0.02 to 0.0553 times the sprite's mean size, and
  the colour (255, 200 to 255, 200 to 255). The random numbers for each trail: the slots, the life, the width, the
  gravity, the yaw, the pitch, the speed, the four colour components, the four of colour 2, the colour level.
  `effect_updateEffectObj` counts the life down, then `trail_moveFallingTrail` moves every point by the trail's x and z
  velocity and its own falling y velocity. Then `trail_fadeFallingTrail` runs the shape handler (`trail_growFallingTrail`
  adds a point at the spawn point until `itemCount - 1` are out), fades the alpha to `life * 36` below 7 ticks, and
  shrinks the width (flag 8, not set for the sparks).
- `kinds.ts`: the textures of each effect kind (`gKindParticleTexturePickers`, `gKindSplatTexturePickers`).
- `droplets.ts`: the droplets (`droplets.c`). `particle_spawnModelDroplets(pos, radius, size, count, model)` takes
  `count` random points within `radius` of pos (a binary angle and a distance, and a height from pos.y + radius down by up
  to 2 * radius). Where the floor probe (`collision_probeFloorSurfABSet0Cached` down to -10000, one CollisionHit for the
  whole call) finds a floor it makes a model particle of size `size` that splashes there (update2 2) and 1 to 4 small
  ones (size 0.1 to 0.4) up to 16 * size around and 16 * size to 16 * size + 25 above it, which end at the floor
  (update2 3). All are list 0, 300 ticks, lit (flags 0x9E8: gravity -1.3, move, spin, lifetime; no floor probe of their
  own), spinning by up to 25 degrees a tick about x and y, matrix function 0, each with the floor height after it
  (`FloorParticle.floorY`). `particle_splashOnFloor` (update2 2): below its floor the droplet ends and throws 4 to 7
  droplets of its model from the floor (size up to half its radius plus 0.05, 5 to 15 at a binary pitch of -32 to -63,
  50 ticks; above size 0.25 they splash again, the others fade in by height and lifetime: `particle_fadeInAboveFloor`,
  update2 4), then a growing billboard (`particle_spawnGrowingBillboard`, mode 1: type 5, list 1, owner 0xFF,
  `gEffectAnimTextures[0]` at a frame a tick, 600 ticks, fading by 10 a frame, rising by 300 to 500 / 256 a tick, size
  radius * 200 growing by (20 to 30) * radius a frame through callback 9, `particle_updateGrowingBillboard`, and the
  colours of `math_pickPaletteColour` (`gColourPalettes`, palette 1 for model 4, else 0). The C leaves the template's
  `drawFn` unset (a stack byte): the playback takes -1 (none).
- `screensprite.ts`: the screen sprites (`screensprite.c`: types 0x5D, and 0x57 with flag 0x20), texture rectangles on
  the screen in pixels from the view's centre. `sprite_newScreenSprite` makes none when given sprite kinds and its
  rectangle overlaps a live sprite of one of them (`sprite_overlapsScreenSprite`). `sprite_updateScreenSprite`: with flag 1
  the timer counts down by `gFrameTicks` (below 0 the sprite ends), the update function runs, and with flag 8 the alpha
  falls to `timer * fadeRate` below `fadeStart`. `blood_spawnSplat` (`blood.c`): a splat of kind 2 (texture 0x3A or
  0x3B, flipped at random; 0x3A also in t) that grows by (0.1 to 0.2) * size a tick and drifts by up to 0.006 times its
  position a tick for `delay` ticks, then runs down the screen (`blood_updateSplat`, update function 3: y by
  vel.y * dt + gravity * dt^2 / 2, growing by |mean x velocity| * spread). It ends 200 pixels from the centre. With it
  come (100 to 400) * size / 1000 - 1, rounded up, sparks (kind 3, texture 0x3C or 0x3D, 50 ticks, fading over the last
  16) at a random angle, (1.3 to 1.6) * size out. A new splat over a live one (kind 2) is not made, nor its sparks.
- `tracer.ts`: the tracers (`beam_spawnTracer`, `beam_updateTracer`: type 0x0B, list 0, owner 0xFF, `tracer.c`). The
  playback ports mode 0 (no owner; the modes that fire again and again from an owner's bone are not ported). A tracer
  starts at its first point with the yaw `math_atan2(-dx, -dz)` and the pitch `math_atan2(dy, horizontal distance)`
  towards its second point, and timer 1. Each frame its lifetime counts down by `gFrameTicks` (below 0 it goes), its
  direction is (0, 0, -1) turned by the pitch and then the yaw (`math_sin`, `math_cos`), and it moves `speed *
  gFrameTicks` along it. Before its first draw (`beam_drawTracer` sets `drawn`) the direction is halved, so the first
  step is half long. With `stopDist` it stops at its target; the cutscene's tracers have `stopDist` 0 and fly on past
  it for their whole life. The impact effect (`effect_spawnMaterialImpact`) and the ray test against the objects are
  not ported (no ported spawn uses them). `math_atan2` (`atan2.c`) is ported with the arc cosine tables of
  `acostable.c` (`gen.ts`: `ACOS_TABLES`); for an s16 from 32760 the C reads one entry past `gAcosTableFine`, which is
  the 0 of the file's .data padding.
- `afterimage.ts`: the afterimages of the actors (`afterimage.c`, type-0 bone trails in `gBoneTrailLists[0]`; they are
  not effect objects). `trail_startActorAfterimage` adds a trail at the end of the list with 3 history frames, alpha 20
  and the timer `duration`; for an actor that has a trail already it only raises the timer (never lowers it) and takes
  the new `maxDist`. `trail_updateBoneTrails(0)` runs after the cutscene events and before `actor_updateObjects`: the
  timer counts down by `gFrameTicks`, the history shifts (`trail_shiftActorHistory`), and the alpha goes up by 16 a tick
  to 255 while the timer runs, then down by 8 a tick; at 0 the trail goes. The history is double-buffered on
  `gDrawBufferIndex`: frame i of this frame's half takes frame i + 1 of the other half, and the newest frame takes
  `ob_matrix_ptr`, which still holds the matrices of the frame before. So the three frames are the poses of the three
  frames before. Those matrices were collapsed at the end of their frame (`bone_collapseAllMaskedBones`: the 3x3 part
  of each bone in `Actor.hiddenBones` zeroed), so each history frame keeps the hidden bones of the frame it was
  captured in (the stage's host gives each actor's `hiddenBones` from its parts). `numFilled` counts up from 0, but the
  draw takes frames 0 to `numFilled - 1` of the history: for the first two frames of a trail it draws frames that the C
  cleared (`bzero`), which draw nothing. An owner without matrices sets `numFilled` to 0. After the display list is
  built, `game_mainLoop` collapses the hidden bones, flushes the matrices to fixed point and runs
  `trail_limitHistorySpacing(0)`, all before `cutscene_sendGfxTask`. The afterimage draws point segment 3 at the history
  itself, so the frame draws the limited history. The limit pulls each history frame whose root bone is more than
  `maxDist` from the next newer one (for frame `numFilled - 1` the owner's matrices of this frame) towards it: every
  bone's translation by the ratio of the root bones, written as an integer (the fraction cleared). `maxDist` 0 turns
  this off. `actor_remove` removes the actor's trails. The playback keeps the history as f32 matrices: the s15.16
  rounding of `math_mtxFToLInPlace` is not modelled (only the limit's integer write is).
- `coloremitter.ts`: the colour emitter (`coloremitter.c`). `particle_startColorEmitter` (US and EU) runs
  `particle_spawnFlashBurst` first when `burst` is set, then makes a timed effect (tick 0x5B, flag 1) for `duration`
  ticks (an s16) at a copy of `pos`. `particle_updateColorEmitter` adds (0.136 to 0.257) * `gFrameDelta` to its
  accumulator and, above 1, makes a sprite particle (kind 0: type 0x2B, in the emitter's list, no floor hit) for each
  whole unit: texture 0x6C at the emitter, gravity 0.191 to 0.342 (it rises), 110 to 145 ticks, alpha 200 to 255, half
  size 403 to 773 that grows by 1.006579 a tick below 120 ticks, a fade below 40 ticks (alpha = timer * 6), flags
  0x80DE07 with random flips (`FLIP_T` from the first number), render mode 3 with combiner 0x51, prim colour mode 8 and
  env colour mode 6. Its colours are (0xEF, 0xE0, 0xCD) and (0x30, 0x30, 0x30), or with `randomColors` one of three
  pairs. Update function 0x16 (`particle_wobbleSmoke`) moves its offset round an ellipse of radii 0 to 50
  (`particle_wobbleSpriteOffset`: phase steps of 4 to 8 a tick from phase 0) and keeps 0.97047 of its velocity a tick.
  The C leaves `views`, `minSize` and `maxSize` of the particle unset; no flag reads them. The flash burst: a flash
  sprite (`effect_spawnFlashParticle`: kind 1, one of the textures 0x60 to 0x63, white, half size 1700 to 2300, 13 to 17
  ticks fading over the last 3, render mode 3 with combiner 0x22, all views, no motion; it leaves `minSize` and
  `maxSize` unset), 12 to 19 drops (`particle_spawnDropSprayAtAngles`: `particle_spawnSteamParticle` of kind 12, lit,
  any yaw and a binary pitch of -64 to -4, so upwards, speed 8 to 18, gravity -1.097 to -0.727, 36 to 96 ticks, half
  size 280 to 670; 0.6 of them test the floor and all of them bounce), a short light flash
  (`particle_spawnShortLightFlash`: a light effect of colour (255, 232, 171) and radius 20 to 32 for 4 to 6 ticks; it
  does not light the scene, as for the blast) and a white flash of view 0 (`screen_spawnFlash`: alpha 150 to 200 for 8
  to 12 ticks, a timed effect with tick 0x39 and draw 3; each update sets the alpha to `alpha / duration` times the
  time left). The random numbers come in the C's order (the asm of each or-chain checked).
- `stream.ts`: the level streams (`levelstream.c`). At level start `level_spawnZones` runs `level_spawnStreamZone` for
  each effect zone (type 12) with `subTypeData` 10: `trail_createStreamTask` makes a timed effect (owner 0xFF, list 1,
  timer 300, flags 0 so it never ends, no tick) whose message handler is `trail_onStreamTaskEvent`; its id is the zone's
  `data1` and its texture index the low byte of `data2`. The stage lists those zones as `CutsceneStage.streams` (for a
  scene that starts or stops a stream), and the playback makes the tasks in its first world, in zone order.
  `trail_startStream(id)` and `trail_stopStream(id)` (ids 0 to 3) send `STREAM_EVENT_START` or `STREAM_EVENT_STOP` to the
  timed effects (`effect_sendEventToTimedEffects`: types 0x23 then 0x5F, list 0 then 1, each from its head). On START
  each task of that id without an emitter makes one (`trail_createStreamEmitter`, US and EU): an effect object of type
  0x22 (flags 0x34, kind 0xB, shape kind 7, update kinds 9 and 9) with 35 particle slots at the top centre of the zone
  (x, y + ySize, z), its floor at the zone's y. Per frame (`dt` = `gFrameDelta`): `trail_moveStreamParticles` moves
  each particle by `v * dt - 0.1275 * dt^2` and `v` by `-0.255 * dt`; a particle below the floor drops itself and every
  older one, and the oldest left is put at the floor. `trail_spawnStreamParticles` advances the sway phases (0.03 and
  0.04 * dt, amplitude xSize / 8) and the width phase (0.055 * dt: width xSize * 0.875 +- xSize / 16), wrapped to [0,
  2pi] (`math_wrapRadians`), owes 0.273 * dt particles and moves the texture t on by (10220 to 19654) * 0.01 * dt (one
  random number a frame), kept below 16384. For each whole particle owed it adds one at the top with x, z, width and t
  stepped from the last spawn towards the new values, falling at -3.772 and moved by one frame of the fall; a full ring
  drops its oldest. `trail_fadeStreamEnds` (flag 0x10) ramps the alpha from 0 over the lowest 19.7% of the column's
  height and down to 0 over the top 10%. STOP (`trail_stopStreamEmitter`) turns the spawning off; below 2 particles the
  stream ends and `trail_destroyStreamEmitter` sends `STREAM_EVENT_ENDED`, so the tasks of its id forget their emitter
  and a later START makes a new one. Not ported: `trail_testStreamContact` (the event an actor in the column gets) and
  the zone's `inactive` byte (gameplay only).
- `drips.ts`: the drip emitters (`drips.c`, tables of `dripdata.c` in `gen.ts`: `DROP_KINDS`, `DRIP_EMITTER_KINDS`).
  `particle_newDripEmitter` (US) first sends `MSG_0E` about its actor (`particle_sendDripMsg`: the timed effects, then the
  objects of type 0x20), which destroys the actor's other drip emitters and retry tasks (the debug ROM's sends no
  message, and its handlers do not take `MSG_0E`, so an older emitter of the actor stays; the playback runs the US form
  for every version); then it makes an object of type
  0x20 with the link (actor, timer, flag 1: the timer counts down, kind) and the effect kind of the context
  (`particle_getContextEffectKind`: `level_getEffectKind`, 2 in W1 Bull Paddock, Poo Cabin and U-Bend, 6 in W2 Tank
  Tunnel, else 5). `particle_updateDripEmitter` runs in `effect_updateObjects`, after `actor_updateObjects`, so it reads
  the actor's bone matrices of this frame. The link's timer counts down by `gFrameTicks`; below 0, or with the actor
  gone, the emitter is destroyed, and its destroy handler lets every held drop fall straight down
  (`particle_releaseDrips`). Each held drop goes to its mount (a bone point of the kind; `rot` keeps where it was) and
  its hold timer counts down; below 0 it falls with its sideways speed (`(pos - rot) / gFrameDelta`, y 0). The free
  mounts form a ring from the last free one down; with any free, the accumulator takes `rate * gFrameDelta` (0.45, or
  0.18 for kind 2) and above 1 makes drops at random free mounts (the skip, the alpha 100 to 200, two wobble steps 4
  to 8, the flip bit (always 0, `% 1`, but drawn), the hold time) until it is below 1, no mount is free or `maxDrops`
  hang. A drop is a quad particle (`particle_newQuadParticleWhite`: type 0x1C, owner 0xFF, list 0) of texture
  `gKindSpriteTextures[kind]`, combiner 0x10 with render mode 1, flip 2 unless `D_800AB404[kind]`. While it hangs,
  update function 12 (`particle_wobbleDrip`) eases its size halfway to `base + wobble * cos(phase - 0x40)` each frame.
  When it falls: update functions 13 (`particle_fallDrip`: x and z velocity times `drag * gFrameDelta` (0.2), gravity
  -1, a floor probe from its old height minus its height down to its new; on a hit it dies there and leaves, by a random
  bit, a mark of its kind (`particle_spawnKindEmitter`, half size `width * height * 0.15`, 80 to 120 ticks, render mode
  2, lit) or a squash (`width * height * 0.05`, lit)) and 18 (`particle_fadeDrip`: below 15 ticks the alpha falls to
  `lifetime * 17`), a lifetime of 20 to 40 ticks (30 to 50 for drop kind 1) and flag 1. Without the actor's matrices the
  emitter becomes a retry task (`effect_newTimedEffectNoDraw`, tick 13, callback set 8, owner 0xFF, list 0, the link's
  timer when it counts, else 300) that makes the emitter again once the matrices are there (`particle_retryDripEmitter`).
  Approximations: the stage has no actor water height, so the C's test `waterHeight < pos.y - baseHeight -
  wobbleHeight` is taken as true (no water: every drop is made); `collision_initHitFromObject` would start the drop's
  probe from the actor's floor triangle, the playback searches on the first probe; in W1 Bull Paddock the kind is 10
  while player 0 is in zone 0x1C, which the playback does not know (no drip scene is there). The C leaves the drop's
  `ParticleDef.type` (the handler set of its destroy, free and event handlers), `zone`, `viewportMask`, `material`,
  `primMode`, `envMode`, `fadeStart` and `fadeRate` unset: its flags (0, then 1) read none of them, and the playback
  takes handler set 0.
- Numbers: the f32 steps use `Math.fround`, the u8 and s16 fields wrap as in the C, and the random numbers
  come from the port of `math_random` and `math_randomFloat` (`viewer/src/runtime/random.ts`). The arguments
  of a call are taken left to right.

The cutscene playback (`viewer/src/formats/cutscene/particles.ts`) runs one game frame for each 2 ticks
from the scene's start. In each frame it first spawns the effects of the events up to the frame's tick. Frame 0
also takes the events at or before the start. Then it runs `effect_updateObjects`, as `game_updateFrame` does. "Jaw bones" gives the frame order: the voice
cues, `face_update`, the events, `actor_updateObjects` (each actor's jaw, then its morph), the anim timed events.
The effect events are part of `cutscene_dispatchEvents`. `effect_updateObjects` comes last, after
`actor_updateObjects` and the `anim_advanceObjects` at its end. So an emitter reads the bone matrices of its own
frame, jaw included (`playback.ts:actorPose`), and the floor of that frame. A seek back starts from a copy
that the playback keeps every 30 frames. Ported spawns: the dust emitter (command 0x47 for 0x32 ticks in list
0, command 0x65 sub-command 20 for its span in list 1), `particle_throwSplashes` (command 0x24: `unk4`
splashes, 10 for 0, of kind `unk5`, 0 from 13 on; command 0x3A: kind 6; list 0), `blood_sprayFromBone`
(command 0x10: type `unk4`, 0 from 0x1B on; list 0) and `cutscene_spawnDebrisBurst` (command 0x5F case 14, list 1:
particle model `unk5`, 0 from 0xE9 on, and the scale `unk6 * 0.01`, 1 for 0. `unk5` is an s8: a negative value is 0xE9
or more as a u16), `particle_spawnBlast` (command 0x5F case 8, list 1), `blood_spawnDebris` (commands 0x4D and
0x4E, list 1), `particle_spawnEmitterFollowingPos` (command 0x1B case 0, list 0: texture `unk5` for the span) and
`particle_newFallingEmitter` (commands 0x0A and 0x0B, list 0, for the span), the tracers (command 0x1A with `unk4`
not 1: from the track's first path key, `gSeqPathKeys[scene][track]`, towards its state (x, y + yOffset, z) as
`cutscene_evalTracks` left it, at speed 40, half width 8, length 60, for 600 ticks, texture 0x23), the droplets
(command 0x02: `particle_spawnModelDroplets` of model 0x1E; command 0x27: `particle_spawnDroplets`, model 4; `unk4`
droplets, 1 for 0, of size `unk5 * 0.1`, 1 for 0, within `unk6`, 30 below 0, of the dispatcher's pos), the blood on the camera (command 0x48 with `unk4` 0: `blood_spawnSplat` at a random point, x
-100 to 100 and y -150 to 150, half size 10 to 30, gravity 0.035 to 0.1, spread 0.2 to 0.36, alpha 100 to 200, a delay
of 4 to 6 ticks, for the span up to the end event with the same `unk5`, fading over its last 4 ticks; list 1), the
short blood trails (command 0x21 with `unk4` 0: `blood_startShortTrail` on the dispatcher's `pos` for the span, list
0: the trail starts from the pointer's value at the event, the actor's position of the frame before for an object
track, and then reads it each frame), the blood marks (command 0x52 on an object track: `blood_scatterDecals(obj, 90)`,
list 1), the track effects (command 0x65 sub-command 13: `cutscene_spawnTrackEffect` of particle model `unk6` as a
u16, 0 from 0xE9 on, on the event's track for the span, list 1; the stage loads the model), and the afterimages
(command 0x2D on an object track: `trail_startActorAfterimage(obj, span, unk5)`; its end event removes the trail only
while the scene is skipped, so the trail ends by its timer). The colour emitter (command 0x1B with `unk4` 0: `unk6` 3 calls
`particle_startColorEmitter(pos, (s16)span, 1, 1, sceneTag, 0)`, with the flash burst and the random colours; `unk6` 4
calls it with 0, 0) takes a copy of the dispatcher's `pos`. The US census has 8 events, all `unk6` 3, in 5 scenes. The
debug ROM's function has no `burst` and `randomColors` (it always bursts and always picks a random pair), and its
`cutscene_handleEvent2` has only `unk6` 3, called with (pos, span, sceneTag, 0): the same emitter as the US call with 1,
1. So the one debug difference is that `unk6` 4 does nothing there; the playback skips it on the debug ROM (the ECTS
prototype is not checked). The streams (command 0x6C case 6: `trail_startStream(unk5)`; case 18: `trail_stopStream(unk5)`;
5 US scenes each start and stop one: W1 Bull Paddock / 2 and W3 Haunted House / 9 to 12) start from the tasks of the
level's stream zones. The playback starts each scene with no stream running: in the game a stream that gameplay or an
earlier scene started may still run (a START then makes no second one). The drip emitters (command 0x65 sub-command 9 on an object track, 5 US scenes: The
Windmill / 20, W1 Cog Land / 6, W5 Throne Room / 7 and two in the front end): `particle_newDripEmitter` with the span as
the link's timer, owner sceneTag, list 1, emitter kind 1 for the money bag and the brown sack, 3 for Conker in the
matrix outfit, else 0. The playback runs the trail update after the events, with
the actor's matrices of the frame before (collapsed by that frame's hidden bones), and the spacing limit at the end of
the frame with its own matrices, so that the world after a frame holds the history as that frame draws it. The
stage lists the bank 09 asset of each particle model that its effects spawn
(`CutsceneStage.particleModels`, also in its links), and the playback loads them. The blood spray reads the actor's
bone matrices when the event runs, before `actor_updateObjects`: `ob_matrix_ptr` still points at the matrices of the
frame before, in the bone pool of the other draw buffer (`gBonePools[gDrawBufferIndex]`, `objectupdate.c`). The
playback takes the matrices of the frame before. (The dust emitter reads them in `effect_updateObjects`, after they
are rebuilt.) The position of the splashes, the debris (both kinds) and the blast is the `pos` of
`cutscene_dispatchEvent`. For an object track that is the actor's position, which `cutscene_applyTracks` sets
after the events: the playback takes the actor's position of the frame before. For another track it is the
track's state, which `cutscene_evalTracks` works out before the events (`cutscene_dispatchEvents(0, 0)`).

**Random state.** The game has one random generator for everything. Its state at the start of a cutscene
depends on all that ran before, so no viewer can give the same numbers. The playback starts each scene from
the initial `gRandomState` of `.data` (`CutsceneStage.randomSeed`). The rates, sizes and lifetimes have the game's distributions, but each
particle is not the one that the game makes.

### Drawing

`viewer/src/render/particles3d.ts` draws the effect objects of the playback's world in the cutscene stage: the
sprite particles (`particle_drawSpriteParticle`), the quad sprites (`particle_drawQuadSprite`) and the motion
trails (`trail_drawMotionTrail`).

- The game draws a sprite particle as a texture rectangle on the screen. Its centre is the projected position.
  Its half size is `size * (1 / w) * projScaleX * 16.949` pixels. The whole rectangle has the depth of the centre
  (`gDPSetPrimDepth`, `G_ZS_PRIM`). In world units this is a quad that faces the camera, at the centre's depth.
  Its half width is `width * 16.949 * tan(30.3 deg) / 151` and its half height is `height * 16.949 * tan(25 deg) /
  113`, for every FOV of the shot. The screen is 292 by 216 (`boot_initScreen`), and the one-player view takes all of
  it (`view_initLayouts`, `view_setupView`): `halfWidth` 146 and `halfHeight` 108. The projection puts a length L at
  depth w at `L * (halfWidth + 5) * cot(fovX / 2) / w` pixels (the viewport's `vscale` is `width + 10`), and
  `projScaleX` is `tan(60.6 / 2) / tan(fovX / 2)` (`pixelTanX` is `tan(30.3 deg) / halfWidth`), so the FOV cancels.
  (Before part 6b the viewer took a 320 by 240 view, 165 and 125, and drew every sprite about 9% too small.) A quad parallel to the near plane has one depth, so the depth test is the
  game's. A particle at a depth of 6000 or more, or nearer than the near plane, is not drawn
  (`math_projectToScreen`).
- The combiner is `gCombineModes[renderMode >> 8]` (packed as `particle_setCombineMode` packs it). The blender and
  the z modes come from `gEffectRenderModes[renderMode & 0xFF]`. The texture is frame `frame >> 16` of
  `gEffectTextures[texture]`. `PARTICLE_FLIP_S` and `PARTICLE_FLIP_T` start s and t at the far edge.
- The prim and env colours come from the colour modes. With `PARTICLE_LIT` the env colour is
  `light_getLitColourAt`: the ambient light where the particle is, and each point light times
  `radius * 2048 / distance squared` (at most 1). The point lights are `gPickedLights`: whatever the last
  `light_pickLights` call left (the pick for the camera eye or for the last actor drawn). The game does not pick
  lights at the particle. The stage takes the lights that the level picks for an actor at the particle: this is
  an approximation.
- The draw order is the game's: group 1, then group 0, then group 2 (`game_drawMainPass` without camera flag 1).
  In a group, list 0 comes before list 1, the types are in ascending order and each list starts at its head
  (`effect_drawObjectGroup`). The type numbers and the group ranges are the US ones. The debug build numbers
  the types differently.
- In the game, groups 0 and 1 draw before the second actor pass (the translucent actors) and group 2 after it.
  The viewer draws the whole layer after all the actors. The dust particles are type 0x52, in group 2, so they
  are not affected. The marks (0x1B) and the splashes (0x22) are in group 0: in the game a translucent actor
  drawn in the second pass covers them, in the viewer they cover it.
- The MIN_SIZE and MAX_SIZE clamps, the draw functions and the view masks are not ported. No ported spawn uses
  them.
- A quad sprite is its four vertices with triangles 0 1 2 and 0 2 3. The texture coordinates are those of
  `particle_setQuadTexCoords` (0 and `(size - 1) << 6` in S10.5, swapped by the flip) at the texture scale 0.5 of
  `gQuadParticleSetupDl`: texel 0 to texel `size - 1`, centre to centre. The prim and env colours are
  `math_pickPrimColour` (mode `primMode` with flag 0x100, else 3) and `math_pickEnvColour` (`envMode` with 0x200,
  else 4) of `rgba`, white with the sprite's alpha, and `colorLevel`. One cycle, the blender and z modes of
  `gEffectRenderModes[renderModes & 0xFF]`, the combiner `renderModes >> 16`.
- A motion trail with 2 points or more is a ribbon from the newest point to the oldest. At each point the side
  vector is the cross product of the segment to the next older point and the vector from the camera, scaled to the
  half width (at the newest point the camera vector of that point, at the others that of the older point of the
  segment, as the C computes it). The vertices are the point plus and minus the side (s16). s is 0x43C0 and
  0x4000, t the point's phase plus 0x4000: at the texture scale 0.5 of `gEffectObjRenderSetupDl` and from the tile
  origin (256, 256) of `sprite_loadTexture`, texels 15 and 0 across and `phase / 64` (0 to 64) along the
  16 by 64 trail texture. The colours come from `math_pickPrimColour` and `math_pickEnvColour` of the trail's alpha
  and shade (env mode 12: the alpha alone).
- A squash (`particle_drawQuadParticle` with `particle_buildSquashQuad`) is an upright quad that faces the camera's
  yaw: half width `width * scale.x` to either side along `(cos a, -sin a)`, `height * scale.y` high, where the
  camera looks along `(-sin a, -cos a)` (`TrueCameraAngleRad`, the heading of `math_vec3Heading`). The texture
  coordinates are those of a quad sprite, with the particle's flip. The prim colour mode is `primMode` with flag
  0x40000 (else 4), the env colour mode `envMode` with 0x80000 (else 5). It is lit with flag 0x100000 and drawn in
  two cycles with 0x20000000. The squash is type 0x56, in group 2. The other vertex functions are not ported.
- Lit draws (quad sprites with flag 0x400, and the trails, which always set `G_LIGHTING`): the microcode lights each vertex.
  The vertex colours are white and their normal bytes 0xFF (-1, -1, -1), so the directional light adds at most
  1/74 of its colour (left out), and the shade is `255 * min(255, ambient + point lights) / 256`, each point light
  at the vertex. The lights are picked where the object is (`math_emitPointLights`: the sprite's position, the
  trail's oldest point), at most 3 for a mark and 2 for a splash. The stage takes the lights that the level picks
  for an actor there.

- A model particle (`render/modelparticles3d.ts`) is its particle model's asset built as a three.js scene, placed by
  the matrix of its matrix function: `particle_buildUniformMatrix` (2: `math_mtxRotScaleXZ`, the rotation
  `math_mtxRotateRPYF` of `rot`, rows 0 and 2 times `sizeXZ` and row 1 times `sizeY`, at `pos`) or
  `particle_buildScaledMatrix` (0: `math_mtxRotScaleAxes`, the same with column c also times `scale[c]`). The other matrix
  functions are not ported: such a particle is not drawn. `particle_drawModelParticle` binds `gEffectXluRenderModes` to
  segment 8 below alpha 255, else `gEffectOpaRenderModes`. It sets the env colour to (0, 0, 0, alpha), and before the
  display list it sets G_ZBUFFER, G_SHADE, G_SHADING_SMOOTH, G_LIGHTING with flag 0x800 and 0x400000 with flag
  0x1000. It clears the culling, G_FOG and the texture generation. The asset decoder ran the display list from the
  effect state (`formats/modelasset`, `EFFECT_STATE`). So a material bit that still has the decoder's start value takes
  the draw's value, and a bit that the display list changed stays as the list sets it. A lit particle takes the
  lights that the level picks for an actor at its position (`math_emitPointLights` picks at the particle). The
  drawFn texture binds (`gModelParticleDrawFuncs`) are not ported: no ported spawn uses them. The model particles are
  type 0x19, in group 0. The viewer draws them with the other effects, after the actors.

- A falling trail (`trail_drawFallingTrail`) is a ribbon from the newest point to the oldest, with the side vectors of
  a motion trail and the trail's width. Its texture is `gEffectTextures[66]` frame 0, loaded from the tile origin
  (0, 0) at the effect objects' texture scale 0.5: s runs from 0 to 0x800 along the ribbon (texels 0 to 32), t is
  0x3FF and 0 across. The vertex colour is white with an alpha that rises from 0 at the newest point to
  `alpha * k * (255 / (count - 1)) >> 8` at the k-th older point. The prim and env colours are `math_pickPrimColour`
  and `math_pickEnvColour` of colour 2, the colour and the colour level. The draw clears G_LIGHTING.
- A style particle (`particle_drawStyleParticle`, `sprite_drawWorld`) is frame `frame` of
  `gEffectAnimTextures[texture]` as a rectangle that faces the camera, centred on its point at that point's depth
  (`G_ZS_PRIM`). `sprite_place` makes it `tex.width * scaleX * gScreenScaleX * projScaleX / w` pixels wide (gScreenScaleX
  is 292 / 292), so with the projection of the sprite particles it is `tex.width * scaleX * tan(30.3 deg) / 151` world
  units wide and `tex.height * scaleY * tan(25 deg) / 113` high. Nothing is drawn at a depth of 4000 or more
  (`sprite_project`), at or nearer than the near plane, or with a scale of 0. The combiner is `(PRIMITIVE - ENVIRONMENT)
  * TEXEL0 + ENVIRONMENT`, alpha `PRIMITIVE * TEXEL0`, with the prim colour (r, g, b, alpha) and the env colour (envR,
  envG, envB); a texture of format 5 takes two cycles and the alpha of TEXEL1. The render mode is `G_RM_AA_ZB_XLU_SURF`
  with `G_ZS_PRIM` (0x5049DC). The style particles are type 0x12, in group 0. The emitters draw nothing.
- A billboard (`effect_drawBillboard`) is drawn by `sprite_drawWorld` as a style particle is: frame `frame >> 8` of
  `gEffectAnimTextures[anim]`, `width` and `height` as the scales, with the flips of its flags. The combiner and render
  mode: with `BILLBOARD_CUSTOM_MODE` they come from `unk4`. A texture not of format 5 takes combiner 0xD with render mode 3. Format 5
  takes 0xD with 0x12 under flag 0x10, else 0xF with 0x11 in two cycles. The prim colour is
  (primR, primG, primB, primA). The env colour is (envR, envG, envB) with `BILLBOARD_ENV_COLOR`, else (0x80, 0x80, 0xFF)
  for `D_800907FC`, white for `D_8009053C` and black for the others. A width or height below 0 (scaled by the camera's
  angle and pitch) is not ported: such a billboard is not drawn. The billboards are type 5, in group 0. The falling
  emitters draw nothing.
- The light effects and the blood trails draw nothing.
- The screen sprites (`sprite_drawScreenSprite`) are drawn over everything, after the scene: type 0x57 in group 2 of
  the main pass, then group 4 (type 0x5D) in `game_drawViewOverlays`. Each is frame 0 of `gEffectTextures[texture]`
  stretched over its rectangle (flag 2 flips s, 4 flips t), with the colours of `math_pickPrimColour` and
  `math_pickEnvColour` (colour 2, colour 1, `colorLevel`), `gCombineModes[combiner]` and
  `gEffectRenderModes[renderMode]`, one cycle, bilerp. A pixel offset p from the view's centre is p / 151 across and
  p / 113 up in clip space (the viewport's scale is (width + 10) / 2 and (height + 10) / 2 pixels). Not ported: the
  rectangle's quarter-pixel rounding, the scissor at the screen's edge (the stage shows the 5 pixels beyond it), and
  flags 0x10 (one viewport), 0x40 (no draw in a cutscene), 0x80 (scaled), 0x100 (texture offset), 0x200 (the texture
  wraps: cm 0 instead of 2), 0x400 (the texture load's asset argument 0x3E instead of 3) and the iris bits (no ported
  sprite sets them).
- A tracer (`beam_drawTracer`) is a quad from its head (position + length times direction) back to its position.
  At each end the side vector is (end - eye) x direction, scaled to the half width; corners 0 and 1 are the head plus
  and minus it, 2 and 3 the position. The texture is frame 0 of `gEffectAnimTextures[texture]`: s from 0 at the
  position to width - 1 at the head, t across, clamped, with the tile at (256, 256) so that the coordinates' 0x2000
  offset lands on texel 0. The texture scale is taken as 1: the tracer's setup (`gTracerRenderSetupDl`) does not set
  `gSPTexture`, so the game keeps what the draw before it set. `G_CC_DECALRGBA`, `G_RM_ZB_XLU_SURF` in one cycle with
  bilerp. On the first frame of a tracer the half direction makes it half as long. When a side vector has length 0
  the C draws nothing (and does not set `drawn`); the playback takes every tracer as drawn.
- A colour flash (`screen_drawFlash`, timed effect draw 3, view 0 only) is `screen_fillView`: a fill of the view's
  rectangle (292 by 216) in its colour and alpha, `G_CC_PRIMITIVE`, other modes 0x002CFF and 0x504344 (blended, no z).
  The playback draws a quad over that rectangle in front of the camera, in the object order of the main pass (type
  0x23, group 0), so the effects drawn after it (the colour emitter's sprites among them) are over it. As for the other
  effects of groups 0 and 1, the viewer draws it after all the actors; the game draws the second (translucent) actor pass
  over it.
- A stream (`trail_drawStream`, draw kind 9) with 2 particles or more is a ribbon from the newest particle back to the
  oldest, a quad (triangles 0 1 2 and 1 3 2) for each neighbouring pair. Each particle gives two vertices (s16) at `pos +-
  (cos * width, 0, -sin * width)`, s 0 and 0x7FF, t its `tc` (s16) and the vertex colour (255, 255, 255, alpha). Where
  the t wraps between a pair (the newer below the older), the older pair takes t - 0x4000 in that quad (the C edits the
  vertices after `gSPVertex`, and the next quad starts from an unedited copy). The texture is frame 0 of
  `gEffectTextures[gStreamTextures[textureIndex]]` (25, 26, 192), loaded with wrap (cm 0) at the effect objects' texture
  scale 0.5; combiner 0x4E (TEXEL0 times SHADE), `gEffectRenderModes[3]` in one cycle with bilerp. While `EMITTING`
  the ribbon starts at the emitter, but no code sets that flag. `sin` and `cos` are `gCameraAngleSines` and
  `gCameraAngleCosines` (`effect_preDrawObjects`: the camera's `TrueCameraAngleRad`). In the cutscene mode (0x40000,
  not one of `camera_runSpecialModes`' modes) `camera_update` still runs `camera_updateAngles`: the angle is the heading
  of target - eye (`math_vec3Heading`: a view direction of (-sin, -cos) in x and z) minus `YawAngle`, which the cutscene
  camera messages set to 0. It is this frame's: `game_updateFrame` runs `cutscene_applyTracks` (which queues message 7
  with this frame's `gCamShot`) before `camera_updateAll`, and the draw's `effect_preDrawObjects` comes after. In
  `camera_update` the eye and target restored from `savedEye` and `savedTarget` (the frame before's, set by
  `camera_buildViewMatrix`) are overwritten by `camera_processMessages` (message 7: the shot's eye, and its focus or aim
  target), and `camera_updateAngles` then takes the heading. The playback takes the heading of the shot's view of the
  frame it draws. (The steps between them in `camera_update`, the focus move, occlusion and collision, are taken not to
  move the cutscene camera.)
- A drop (`particle_buildDripQuad`, vertex function 13) is a quad hanging from its position across the view
  (`gCameraAngleCosines`, `gCameraAngleSines`, as for the stream): half width `size.width` to each side, `size.height`
  down, tilted by `sqrt(sideways speed) * stretch` (at most pi / 2), the speed on the screen of the move from `rot` to
  `pos` over `gFrameDelta`. The vertices are s16; the texture coordinates come from the vertex template
  (`particle_setQuadTexCoords` with the flip), drawn as the squash is (prim colour mode 4, env mode 5).
- An afterimage (`trail_drawActorAfterimage`, `actor_drawModel` mode 4) draws its actor's model again for each history
  frame below `numFilled`, oldest first, at the history's bone matrices (`gBoneTrailMtxs`) and the alpha
  `((i + 3) * 32 * alpha) >> 8` (`gAfterimageAlpha`), times the actor's own alpha `>> 8`; at 0 (or with the actor at
  alpha 0) nothing draws. The alpha is below 255, so `actor_emitModel` binds `gModelXluRenderModes` to segment 8 and
  the env alpha is that alpha. The owner's `hiddenParts` is the trail's while it draws: 0, so every part but the shadow
  parts shows. The matrices are the history's, collapsed by the hidden bones of the frame each was captured in. The rest
  is the actor's state of this frame: its morphed vertices (the morph writes the model's own vertices), its colours,
  textures and lights. The cutscene stage builds up to three copies of the
  actor's model for this (`stage3d.ts:ActorModel.showGhosts`) and draws them after the effects of groups 0 and 1, as
  `game_drawMainPass` draws `trail_drawBoneTrails` before the second actor pass. The game draws the model of the
  actor's level of detail (`collision_getLodModelId`); the stage has one model for each actor. A vertex without a matrix
  slot takes the actor's root matrix of this frame.

The playback panel lists the effect spawns of the scene by C function and says which ones it draws.

**Hidden feet in W1 Bull Paddock / 4.** On the grate (from about tick 1500) the cow's feet go below the grate
in the viewer. In the frames of a `tools/dyntrace` run (the PR #132 run, and again for this check) large brown and
blue shapes around the cow's legs hide them. They are not the landing marks and splashes: the marks have a half
size of 10 to 25 units and the splashes a half width of 3 to 7. Ablations in dyntrace runs, each from frame 2200
(cutscene tick about 1700) with screenshots before and after, did not change the shapes:

- the cow drawn with no part (`Actor.hiddenParts` all set), and the player (far away at (419, 0, -2517)) the same;
- every effect object list emptied for the draw (all types but the text box), and before that the quad sprites
  (type 0x1B) and the effect objects (type 0x22) destroyed;
- every model attachment at alpha 0 (the one attachment is the player's, model 0x89);
- every world object that draws there (objects 0, 1, 2, 5, 8, 10, 12) marked removed (`state |= 8`): the grate
  bars go, the shapes stay;
- the level mesh not drawn (`gCutsceneHideWorld`): the sky takes the rest of the screen, the shapes stay;
- the real-time shadow not drawn (`shadow_drawRealTime` given view 1, so it returns before it draws; it ran for
  view 0 before);
- the blob shadows (type 0x4B, `actor_updateBlobShadows`, `gfx_updateObjectShadows`) destroyed, and with the
  other effect lists emptied as above;
- no reflection (the cow has no water plane: `waterHeight` -10000) and no afterimage (`gBoneTrailLists` empty).
  The frame echo is off (`gFrameEchoPass` and `gScreenCopyAlpha` are 0, so `screen_drawFrameEcho` does not run).

`actor_emitModel` runs for the cow only. None of the ablated draws makes the shapes. dyntrace runs the game in
mupen64plus with the Rice video plugin, a high-level emulation of the graphics microcode. The shapes are most
likely an error of that plugin with Rare's microcode: the viewer draws nothing in their place. A frame of the
low-level emulator of `tools/fidelity` can settle it. A first try did not start the cutscene in that harness.

## Not ported

- Gameplay-driven states: actor explosions and multiplayer team colours on `swapTexture`, cutscene
  textures, the attachment hooks' later states (offered as manual choices), the point lights that effects and
  gameplay make (ground flashes, flak bursts, attachments; see "Lights no zone makes"), light events (switches,
  flashes: event 0x33) and local light zones, the camera-distance fog, texture UV wobbles (`texture_updateUvWobbles`), the haunted house
  scroll speeds, the object scrolls of the prop behaviours (`scenery.c`, `scrollbob.c`, `propupdates.c`).
- Bank 09 effect and HUD model textures, and bank 03 object textures that depend on the spawn data.
- The s16 rounding of the morphed vertices.
- The other bone commands of `bone_buildCommands` (the player's lean and aim pitch, the tanks, the bull, the turret,
  the boiler, Reagan, the Tediz and weasel aim): gameplay state.

## Open questions

See [open-questions.md](open-questions.md#r1-level-lights).
