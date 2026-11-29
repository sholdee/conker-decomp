# Models

Banks 01, 03, 04, 09 and 11. Decoders: `viewer/src/formats/model/` (bank 01),
`viewer/src/formats/modeldef/` (bank 11) and `viewer/src/formats/modelasset/` (banks 03, 04, 09).
The display lists inside them are described in [displaylist.md](displaylist.md). Paths in backticks
are relative to `conker/` unless they start with `viewer/`.

Every model file starts with a table of `RomTableEntry {s32 offset; s32 info;}` pairs, which
`rom_loadPathTable` turns into pointers (`src/game/Rom/RomTable/romtable.c:rom_relocateTable`). The
offset is from the start of the file, bits 0-27 of `info` are the size in bytes, and bit 31 of `info`
marks the last entry. An absent section has size 0. The number of entries tells the formats of bank
09 apart.

A vertex is a libultra `Vtx`: `s16 ob[3]`, `u16 flag`, `s16 tc[2]`, `u8 cn[4]`, 16 bytes. The low
byte of `flag` is the z of the vertex normal, and bit 7 of its high byte marks a vertex that lighting
leaves alone ([displaylist.md](displaylist.md), differences 2 and 3).

## Bank 01: character models (`model`)

Indexed by `enum CharacterType`. Loaded by `src/game/Model/ModelLoad/modelload.c:model_load` with a
table of 7 entries (`ModelHeader`, 0x38 bytes). The file, in the order the data lies:

| part | header entry | contents |
|---|---|---|
| header | | 7 (offset, size) pairs |
| vertices | | `Vtx` from 0x38 up to the next section present (`gModelVertexCounts`) |
| `vtxIndices` | 0 (0x00) | `s32` each: the first vertex of each vertex group, for vertex morphs (`src/game/Anim/VertexMorph/vertexmorph.c`) and UV animation (`model_saveTexCoords`, `actor_rotateModelTexCoords`). Present in 8 models |
| `dlists` | 1 (0x08) | `u32` offsets of the display lists, one per model part. `actor_emitModel` calls them in order and skips parts hidden by `Actor.hiddenParts` |
| `dlists2` | 5 (0x28) | `u32` offsets of the shadow display lists, one per part. Present in 31 models |
| `bones` | 2 (0x10) | 16-byte bone records |
| `textures` | 3 (0x18) | `ObjTexture`, 12 bytes: `u32 addr`, `s32 id`, `u16 width`, `u16 height`. In ROM `addr` equals `id`; the loader replaces it with the loaded address |
| display lists | | the lists that `dlists` and `dlists2` point to |
| normals | 4 (0x20) | `ModelHeader.unk20`: 64-byte blocks, 2 bytes (x, y) per vertex cache slot, one block per `G_MOVEMEM` 14. Unused slots are 0 or stale |
| `levelChannels` | 6 (0x30) | `u8` each, read by `model_getLevelChannel` |

Display list and vertex addresses in the lists are offsets from the start of the file;
`model_relocateDisplayList` adds the load address to `G_VTX` and `G_MOVEMEM` 14 addresses unless they
are in a segment. In the ROM all `G_VTX` addresses are already in segment 1, which the game binds to
the actor's copy of the file.

### Bones

Source: `src/game/Anim/BoneMatrices/bonematrices.s:anim_buildBoneMatrices` and
`src/game/Anim/BoneMtxEval/bonemtxeval.s`.

| offset | type | meaning |
|---|---|---|
| 0 | u8 | matrix slot of the parent bone, 0xFF for a root |
| 1 | u8 | matrix slot this bone writes; display lists select it with `G_MTX` at segment 3 offset `slot * 0x40` |
| 2 | u8 | index of the bone's rotation channel in an animation frame (6 bytes per channel) |
| 3 | u8 | flags (not decoded) |
| 4 | f32[3] | offset from the parent bone |

Each vertex is loaded under one matrix, so every vertex follows one bone and its position is
relative to that bone. The viewer builds the bind pose from the offsets alone, with no rotation.
Animation (bank 02) comes later.

### Shadow display lists

`actor_emitModel` calls `dlists2[part]` in draw mode 3, with the `D_800832C0` render modes and with
lighting off; `src/game/Shadow/RealTimeShadow/realtimeshadow.c` skips models that have none. The
viewer lists them as hidden parts.

## Bank 11: model definitions (`modeldef`)

One per character model id. Loaded by `model_loadDef` with a table of 2 entries:

| entry | contents |
|---|---|
| 0 | `ModelDef` (`include/structs.h`), always 0x40 bytes |
| 1 | `ExpressionRecord[]` (`include/conker/face.h`), 10 bytes each; absent for most models |

`face_getExpressionRecord` reaches the records through the table entry that lies 8 bytes before the
`ModelDef`. The decoder gives every `ModelDef` byte a field, with the names of the header. The fields
that matter for drawing are `texture[2][3]` (0x08: the texture table index of each eye slot for the
three eye states) and `eyeDefault[2]` (0x3B: the default swap textures). The model view uses them as
the defaults of the runtime texture slots.

## Model assets (`modelasset`): bank 03, bank 09, and inside bank 04

`ModelAsset` (`include/structs.h`): a table of 5 entries (0x28 bytes), the vertices, then the rest.

| entry | field | contents |
|---|---|---|
| 0 (0x00) | `displayList` | one display list. Its offset also marks the end of the vertices |
| 1 (0x08) | `unk8` | the vertex normals (64-byte blocks, as in bank 01). Often absent: the normals then follow the display list with no entry of their own |
| 2 (0x10) | `materials` | one `u32` collision material word per triangle, in the order the display list draws them (a four-triangle command counts four, its unused places included). The game reads `materials[tri - firstTri]` for objects (`src/game/Level/LevelObjects/levelobjects.c`, `src/game/Collision/Floor/floor.c`). A level mesh (bank 04, models 0-3) has two more words in front, which `level_setMeshTriMaterials` skips |
| 3 (0x18) | `unk18` | never present in the US ROM |
| 4 (0x20) | `rangeList` | `VtxColorGroup[]` (`Color24 *colors; u16 *vertexIndices; s32 count;`), ended by a null entry; the colour and index arrays lie before it (`level_rebaseVtxColorSet`) |

`G_VTX` addresses are segment 1 offsets from the first vertex. `G_MOVEMEM` 14 addresses are offsets
from the start of the asset (`src/game/Level/LevelObjects/levelobjects.c:level_rebaseDlMatrices`).

- **Bank 03** holds the models of level objects (`level_spawnObjects`).
- **Bank 09** model assets are particle models (`modelparticle.c`), dynamic models (`dynmodel.c`) and
  the 30 code-entry keys 0x1C5-0x1E2 (`src/game/Hud/HudOverlay/hudoverlay.c`).

The decoder counts the triangle commands of the display list and accepts the `materials` section
only when it has one word per triangle (plus the two words of a level mesh); the US ROM has 200 such
sections and all of them match. It checks that every `VtxColorGroup` vertex index is below the vertex
count (`src/game/Env/VtxColourSetup/vtxcoloursetup.c` uses them to index the model's vertices).

## Bank 04: level geometry (`levelmodels`)

Indexed by `enum LevelId`. `level_loadModels` reads the file as a table of `LevelModelEntry`
(offset, size) pairs, as many as it takes to reach the end marker, each pointing to a `ModelAsset`
inside the file. Offsets inside an asset are from the asset's own start.

- Models 0 to 3 are the level's own display lists (`gLevelDisplayLists`). Model 0 carries the
  collision materials. Their vertex addresses are made absolute at load.
- Models 4 and up are object models that the level's object spawns place (`level_spawnObjects`,
  `displayList` 1 or 2). The viewer lists them as hidden parts at the origin; the level scene view
  (`lvl/<level>`, [levels.md](levels.md)) places them. The game draws models 0 to 2 only: model 3 is
  collision map 1 (`level_buildCollisionTris`) and `view_buildWorldDisplayList` never calls it.

Two files have blocks that no display list loads. The game reads a model's normals only through the
`G_MOVEMEM` 14 commands of its display list; `level_loadModels` (`src/game/Level/LevelModels/levelmodels.c`)
rebases `ModelAsset.unk8` and keeps it for models 0-3 in the static `D_800B0E20`, which nothing reads.

- `t/4/34`, models 4 and 5: each has a normals section (`unk8`, 64 bytes: one block, 2 bytes per vertex cache
  slot), but their display lists have no `G_MOVEMEM` 14 and do not set `G_LIGHTING`. Model 4 (8 vertices) has
  (0, 127), straight up, in its first 8 slots and zero in the rest. Model 5 (30 vertices) has 30 non-zero pairs
  of varied directions and lengths, one per vertex, and zero in the last 2 slots. The decoder reads both as
  normals and reports a field per model (the count of non-zero slots) that says the game never loads them
  (128 bytes, covered). It covers a section this way only when no `G_MOVEMEM` 14 read any byte of it and the
  model's own display list has no `G_MOVEMEM` 14; otherwise the section stays uncovered, with a warning.
- `t/4/58`, 0x5E20-0x6520 (0x700 bytes), between the display list of model 1 and the normals that model 1's
  `G_MOVEMEM` 14 commands load (0x6520 on): a byte-identical copy of model 0's normals (0x4300-0x4A00, 28
  blocks). No command points at it. It is counted as padding (checked unused) and named in a field.

## Bank 09: attachment models (`attachmodel`)

`AttachModelHeader` (`include/structs.h`): a table of 3 entries (0x18 bytes), then the vertices.
Loaded by `src/game/Attach/Attachment/attachment.c:attach_loadModel`.

| entry | field | contents |
|---|---|---|
| 0 (0x00) | `dlists` | `u32` offsets of the display lists |
| 1 (0x08) | `bones` | 16-byte bone records, as in bank 01; absent for a one-piece model |
| 2 (0x10) | `unk10` | the vertex normals |

Segment 1 is a copy of the vertices (`AttachModelHeader.data`), segment 3 the bone matrices or the
attachment's own matrix.

## Part sets and attachments (`partsets`, `game/data/partsets`)

Characters carry other models: held props, hats, guns, tails, hands. The game makes them from part sets.
Code: `viewer/src/runtime/partsets.ts` (the table), `viewer/src/runtime/attachments.ts` (the resolver and the
matrices), `viewer/src/formats/partsets/` (the asset, the posing and the export) and `viewer/src/render/parts.ts`
(the three.js side).

**The table.** `gPartSets` (`src/game/Collision/PartSets/partsets.c`) is a list of `PartSet {const PartDef *parts; u8
count;}` (8 bytes) in `.data`. The `PartDef` lists (16 bytes each, `include/conker/collision.h`) are in `.rodata`.
A part set id is 1-based: `collision_createPartSet(obj, id, speed, lifetime)` reads `gPartSets[id - 1]`. The viewer
reads the table from each ROM's `.data`, because the prototypes number their sets and their bank 09 models
differently. US takes the address from the linker map. The other versions record it in `versions.ts`; the shape
search `findPartSets` finds it (a run of records with a pointer into `.data`, a count of 1 to 4, three zero bytes,
and parts of type 0 to 2).

| ROM | gPartSets | sets |
|---|---|---|
| US | 0x80086CC4 | 175 (the C declares 175) |
| EU | 0x80087064 | 175 |
| debug | 0x8005F344 | 174 |
| ECTS | 0x8006CCC4 | 157 |

The asset `game/data/partsets` is the 8-byte records (coverage: the 1,400 bytes on US). Its decode also lists where
the ROM gives each set to a character, and the asset ids the viewers need.

| PartDef field | offset | meaning |
|---|---|---|
| `model` | 0x00 | bank 01 model of a child object, bank 09 model of an attachment |
| `bone` | 0x01 | the owner matrix slot (`Actor.ob_matrix_ptr` index) the part follows |
| `handler` | 0x02 | child object: its `Actor.type`; attachment: `ModelAttachment.handler`, an index into `gAttachHooks` |
| `type` | 0x03 | 0 child object, 1 attachment, 2 attachment with an `AnimInstance` |
| `unk4` | 0x04 | child: `modelLoadFlags` (bit 1: the anim holds its last frame); attachment: `unk15` |
| `unk5` | 0x05 | child: `inheritScale`, copied to `Actor.unk101`; attachment: `unk16` (4: own matrix rescaled to `scale`) |
| `unk6` | 0x06 | child: the anim it plays; type 2: the bank 0A animation set |
| `flags` | 0x07 | `ModelAttachment.flags`: 1 lit, 2 translucent pass, 4 own matrix, 8 duplicates allowed, 0x10 shared vertices |
| `data[3]` | 0x08 | `ownerStates`: when `[0]` is set, the attachment is kept only while the owner plays one of these anim ids |
| `parentSet`, `parentMtx` | 0x0E, 0x0F | the part follows matrix `parentMtx` of the first attachment of set `parentSet` |

**Where a character gets a set.** `collision_spawnObject` creates `SpawnRecord.partSet` after it starts anim 0. A
cutscene event of type 0xD creates (action 0) or removes (action 1) set `value + 1` on its track's actor, or sets
`seg6Id` / `seg7Id` of the set's first attachment to `D_80090214[texture]` (actions 2 and 3,
`src/game/Cutscene/SeqEvents/seqevents.c`). An anim's timed events `event_createPartSet` and `event_removePartSet`
(`src/game/Event/TimedEvent/timedevent.c`) do the same with the event's parameter. `collision_applyCharacterVariant`
gives the multiplayer characters 13 to 15 sets 0x76 to 0x78, and the player's actions (`actoractions.c`, its items) and
other code create sets by number. The asset lists the spawn records (157 on US) and the cutscene events (486); the
model view adds the model's own anim events. The code paths are not listed.

**Child objects** (type 0, `collision_createChildObject`): a second actor with the bank 01 model `model`. It plays
anim `unk6` of its own anim table, at the speed `collision_createPartSet` was given (1, or 0 from
`collision_applyCharacterVariant`). Its root matrix is the parent's bone matrix (`actor_buildRootMatrix`, the
`attach_char` branch): the bone's rows times the child's scale (1, or the parent's with `inheritScale`), rows
rescaled to the scale when `unk101 & 4`, or its own rotation at the bone's position when `unk101 & 0x10`.

**Attachments** (types 1 and 2, `attach_add`). Each frame `attach_updateAll` runs the hook and builds the matrix;
`attach_draw` binds segment 1 to the vertices and segment 3 to the matrices (`attach_getMatrices`):

| mode | when | segment 3 |
|---|---|---|
| `bone` | no matrix of its own | the owner's matrices from slot `bone` on: display list matrix k is owner slot `bone + k` |
| `own` | `flags & 4` | its own copy of the bone matrix (column 3 cleared), turned by `rotZ` |
| `unscaled` | `unk16 == 4` | its own copy with each row rescaled to length `scale` (1) |
| `follow` | `parentSet != 0` | the matrices of the first attachment of `parentSet` from `parentMtx` on (`attach_find(owner, parentSet, 0)`); without that set `attach_updateAll` frees it. A follower with a matrix of its own (`flags & 4`, `unk16 == 4`) or an `AnimInstance` builds on one matrix of the parent: `parentMtx` of a parent with an `AnimInstance`, else the parent's own (its `parentMtx` unused). On every ROM the parents in the table are type 2 and no follower has a matrix of its own |

A type 2 attachment gets an `AnimInstance` (`anim_createInstance`): the clips are `[0x0A][unk6][anim * 2]` (header)
and `+ 1` (frames), the bones are the model's own (bank 09 `bones`), and `anim_updateInstance` builds them on the
matrix above. `anim_createInstance` plays anim 0 at speed 1.

**Hooks.** The resolver ports what changes the drawing:

- `attach_hookHeldProp` (handler 5) picks the prop's anim (and for some models its bone and parent set) from the
  owner's model and anim id (`Actor.animseq.uh`), copies the owner's frame (held at the prop's last frame), and binds
  `D_800902D0` / `D_800902D4` for a Tediz. It returns at once for a prop without an `AnimInstance` (every handler 5
  part in the tables is type 2). `viewer/scripts/gen.ts` copies its switch from the C into
  `viewer/src/gen/heldprop.ts`, so the 1,200 lines of cases are the C's own.
- `attach_hookFollowAnim` (9): anim `taskint[0]` (0 by default) at the owner's frame. `attach_hookPlayOnce` (6):
  anim 0 once, then removed. `attach_hookFlashingLight` (8): dark, display lists 2 and 3 hidden.
  `attach_hookSpawnProjectile` (10), `func_1503378C` (14, model 0x11 in six owner anims only) and
  `attach_hookRemoveWhenHidden` (20): removed in the owner states they name. `func_15033440` (11): bone 0 on a
  drawtype 5 owner. The texture hooks are those of [runtime.md](runtime.md).
- `ownerStates`: kept only while the owner plays one of the anim ids.
- `attach_applyOwnerEffects`: models 0x8F, 0x90, 0x5E and 0x85 set `Actor.hiddenBones` (0xE00, 0x70, 0x6000):
  `bone_collapseMaskedBones` zeroes the 3x3 part of those owner matrices after the update pass, so the owner's hands
  or head collapse under the prop. The attachments were built from the full matrices before that.
- Not ported: the water and weapon-state hooks (7, 22, 23, 24: shown, as in a cutscene or while the item is out), the
  tile and texture scrolls (3, 13, 17, 21), the particle, light and sound side effects.

**`drawtype` 5: an object that only its parts draw.** `actor_updateObject` (`objectupdate.c`) builds only the root
matrix of a drawtype 5 object (`actor_buildRootMatrix`) and returns: it has no skeleton or mesh of its own, and its
part set is all that is drawn. The attachment hooks then use bone 0 (`attachment.c`), and `objectsize.c` and
`aimupdate.c` size and aim at it from its position. The C sets 5 only for projectiles: `event_spawnProjectile`
(`timedevent.c`, kinds 2 and up) and `event_spawnAnimProjectile` (an `ACTOR_TYPE_ANIM_PROJECTILE` that creates part
set `anim`). Scripts can set any drawtype (`objscript.c`, `gScriptArg0`). No `ModelDef.drawType` is 5 on any ROM
(`viewer/scripts/triage/drawtypes.ts`: US, EU and debug 155 × 0, 18 × 1, 11 × 2, 2 × 3; ECTS 152, 17, 11, 2), so no
spawn record or model view gets one.

The two hand models 0x8F (set 0x41, bone 9) and 0x90 (set 0x40, bone 4) are animated hands that replace Conker's:
they hide his hand bones, follow his anim through `attach_hookHeldProp` (about 60 anim ids map to their anims), and
most of his held items follow matrix 1 of set 0x41 or 0x40 (the sword 0x3A in set 0xA6, the shotgun 0x70 in set
0x96, and others).

**What the viewer shows.** The model view of a character has a Part sets list (the sets the ROM gives the model:
spawn records, cutscenes, the model's anim events; and every other set), a Show parts switch and the resolved parts.
The parts resolve for the anim that plays, and a set that an anim event creates appears at its frame. The link keeps
the sets (`ps`) and the switch (`pt`). The level scene draws the parts of every character with a set
([levels.md](levels.md)), and the cutscene playback the sets of its actors at each tick ([cutscene.md](cutscene.md)).

The export **glTF with its part sets (.glb, bind pose)** writes the character with every set the ROM gives it. Each
part is a node under the joint it follows (the joint its parent set follows, for a `follow` part), with its vertices
in that joint's space, so the parts move with the joints. The parts are posed in the bind pose with the owner in anim
0; an animated part is baked at that frame. Each part node's `extras` hold its set, model, mode, anim and notes. The
owner's mesh is not collapsed for `hiddenBones` in the file (`extras.hidesOwnerBones` says which).

| ROM | sets | parts | shown with the owner in anim 0 | uses (spawn, cutscene) |
|---|---|---|---|---|
| US | 175 | 254 | 236 | 643 (157, 486) |
| EU | 175 | 254 | 236 | 643 |
| debug | 174 | 256 | 238 | 627 |
| ECTS | 157 | 222 | 205 | 417 |

(`viewer/test/partsets.test.ts`: every set resolved on Conker and on every type the ROM gives it, with the sets it
follows. On every ROM every part has a model asset and every shown part poses to finite matrices.)

## Bank 09: swarm models (`swarmmodel`), US ids 0xAD-0xB7

`ModelResource` (`src/game/Swarm/ModelSlots/modelslots.c`): a table of 4 entries (0x20 bytes).

| entry | field | contents |
|---|---|---|
| 0 (0x00) | `unk0` | vertex set A |
| 1 (0x08) | `unk8` | vertex set B (a second shape for the same display list) |
| 2 (0x10) | `secondDisplayList` | material setup with the texture loads, called once for a batch |
| 3 (0x18) | `displayList` | draws one instance through segment 1 |

The decoder finds them by their layout (4 entries, the first section at 0x20), not by id.

## Bank 09: bone anchor sets (`anchorset`), US ids 0x1B0-0x1C4

Not models: lists of points on the bones of an actor, for effects that follow a bone
(`src/game/Effects/BoneFollower/bonefollower.c:effect_acquireAnchorSet`, which divides the file size
by 16). A record is `u8 bone`, three zero bytes, `f32 x, y, z`. Id 0x1BF is in no list of the C but
has the same layout. The decoder finds them by that layout (every record has the three zero bytes and
three finite floats of plausible size), which in the US ROM picks exactly the 21 files 0x1B0-0x1C4.

## Coverage (US)

Every byte of banks 01, 03, 04, 09 and 11 is accounted for (the two bank 04 blocks above: 128 bytes of
unloaded normals decoded, 1,792 bytes of a stale normals copy as padding). A byte counts as decoded only when a table, a vertex array or a display list command
that the interpreter ran reads it, or when it is a `materials` word or `VtxColorGroup` entry that
passed the checks above; zero fill between sections counts as padding. Two looser points: a vertex
array counts as a whole (in bank 01, 32 bytes of vertices and in the swarm models 1,280 bytes are in
the array but loaded by no `G_VTX`), and a `G_MOVEMEM` 14 counts its full 64-byte move, also for
cache slots that no `G_VTX` after it fills.

## Versions

EU decodes the same as US. The debug prototype has a few more files (995 in these banks) and the same
two undecoded blocks of bank 04. Its bank 09 ids are shifted: the swarm models are 0xAC-0xB6 and the
anchor sets 0x1AE-0x1C2, and 0x1C3-0x1C4 are model assets; the layout matching finds all of them. One
of its levels (`t/4/68`) has a level mesh `materials` section without the two leading words. The ECTS
prototype numbers its banks differently (every bank one higher); the modules match `asset.bank`, so they claim its
files too, with the same layouts: 182 character models, 182 model definitions, 69 level files, 75 object models and
422 bank 09 files (15 anchor sets, 11 swarm models). Six of its level files keep blocks of vertices that no display
list reads (levels 4, 34, 57, 58, 60 and 61: 35,264 bytes; US has two of these, 1,920 bytes). Its `.data` has no copy
of the two NoZ effect render mode tables.

## Export

glTF 2.0 binary from a small pure writer (`viewer/src/render/gltf.ts`, `gltfwriter.ts`; PNGs from
`core/png.ts`). It needs no canvas: the character models export in the worker (`formats/model/index.ts`), the
other model formats through `viewer/src/ui/exporters.ts`. One mesh per material and display list; base
colour texture from tile 0 (cropped to the tile, with its wrap modes); vertex colours in `COLOR_0`; the bones
as joint nodes under the model's root node and ONE skin that every skinned mesh shares (three's GLTFExporter
wrote one skin per mesh, 24 for Conker); the raw combiner and other-mode state of each material in
`extras.n64`. A character model also exports with all its animations (30 Hz, root motion on the root node) and,
for Conker and the fire imp, its vertex morph keyframes as morph targets: see [animation.md](animation.md).

## Open questions

- Part sets: `PartDef.unk4` and `unk5` of an attachment (`ModelAttachment.unk15` is never read; `unk16` only as 4),
  what `drawtype` 5 is (the hooks move props to bone 0 for it), and which code paths give which actor a set by number
  (the player's items in `actoractions.c`, `movement.c`) are not tabled.
- `ModelAsset.unk18`, the two leading `materials` words of a level mesh and the meaning of a material
  word.
- Bone record byte 3.
- The two undecoded blocks of bank 04.
