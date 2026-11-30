# Level scenes

A level scene shows a level as the game puts it together when the level loads: the level meshes with their
run-time state, the objects of the object spawns, the characters of the spawn table, the sky, the collision and
the markers of the placement table. Code: `viewer/src/formats/level/`. Paths in backticks are relative to
`conker/` unless they start with `viewer/`.

## The asset

There is one scene per `LevelId`: asset `lvl/<level>`, format `levelscene`. The scene is a derived asset of the
level's settings header (bank 0x15, entry `<level>/0`). Every level that the game can load has this header, and
the header is stored uncompressed, which `FormatModule.derive` needs. The scene has an empty ROM range, so it owns
no bytes. Every byte that it shows is decoded and counted by the format of the bank that holds it. Its decode
reads the other banks (`assemble.ts`) and returns plain data. The geometry is not in the scene: the view decodes
each model asset that the scene names (`t/4/<level>`, `t/3/<id>`, `t/1/<type>`) one at a time in the worker.

The US and EU ROMs have 67 scenes, and the debug ROM has 67 too. Levels 17 and 62 have no header
(see [leveldata.md](leveldata.md)), so they have no scene. ECTS has 69 scenes through its bank map
([containers.md](containers.md)); six of its levels name a sky set that its sky bank does not hold.

| piece | banks | read by |
|---|---|---|
| level meshes and level object models | 0x04 | `level_loadModels` (`src/game/Level/LevelModels/levelmodels.c`) |
| settings, fog, sky mode | 0x15 | `collision_loadMapSettings`, `env_initFog`, `collision_initMapBackground` |
| objects | 0x0B, 0x0C/2, 0x03 | `level_spawnObjects` (`src/game/Level/LevelObjects/levelobjects.c`) |
| characters | 0x0E, 0x01, 0x0F, 0x02, 0x11 | `level_loadSpawnTable`, `collision_spawnObject` (`src/game/Collision/Spawn/spawn.c`) |
| sky | 0x0D, texture pool | `env_drawSkybox` (`src/game/Env/Sky/sky.c`) |
| lights | 0x0C/5 | `light_applyZone` ([runtime.md](runtime.md)) |
| markers | 0x0C/3-9, 0x10, 0x19 | see [leveldata.md](leveldata.md), [spawn.md](spawn.md), [pathgraph.md](pathgraph.md) |
| collision | 0x04, 0x05 | `level_buildCollisionTris`, `collision_buildQuadNode` |

## Level meshes

`level_loadModels` makes models 0 to 3 of the level's model table the four level display lists
(`gLevelDisplayLists`). `view_buildWorldDisplayList` (`src/game/View/Projection/projection.c`) draws list 0, then
list 1, then list 2. It never draws list 3. `level_buildCollisionTris` makes list 0's triangles collision map 0 and
list 3's triangles collision map 1. So list 3 is collision that the player never sees. The view draws lists 0 to 2,
and shows list 3 only as the "Collision map 1" overlay.

One level is different. In `LEVEL_INTRO_CUTSCENE` (level 5), `view_buildWorldDisplayList` puts lists 0 and 1 inside
`if (level != LEVEL_INTRO_CUTSCENE)`, so the game draws only list 2. Level 5 has only list 0, so the game draws no level
geometry there. The scene marks lists 0 and 1 of level 5 as not drawn (`meshes[].drawn`), and the view and the .glb
export leave them out. List 0 is still collision map 0.

The run-time state of the meshes is the state that the model view shows ([runtime.md](runtime.md)): the level's
texture binds, texture scrolls and tile sizes. The Play button runs the level's clock.

## Objects

`level_spawnObjects` fills `db_Object_array` with the bank 0x0B list (the "ungrouped" objects) and then the
bank 0x0C entry 2 list (the "grouped" objects). The scene has one entry per record, in this order.

- **Model.** `displayList` 0 loads model `modelId` of bank 0x03. `displayList` 1 or 2 uses model `modelId` of the
  level's own model table (bank 0x04 entries 4 and up). On the local ROMs every grouped object uses bank 0x03 and
  every ungrouped object uses the level's model table.
- **Transform.** `gfx_getObjectModelMtx` (`src/game/Gfx/WorldObject/worldobject.c`): the rotation is
  `RPY(t, 0, v) * RPY(0, u, 0)` (`math_mtxRotateRPYF`, degrees), the translation is `(x, y + yOffset, z)` and
  the scale is applied first. `yOffset` is 0 at load. The scene keeps the matrix in the game's order (row vectors,
  `m[row * 4 + col]`); three.js reads it unchanged.
- **Drawn or hidden.** `gfx_buildDrawLists` skips an object when `inactive` is 1 or when `object_status` bit 0 is
  clear. Such objects are "hidden at load". The view shows them with the "Hidden objects" toggle. (It also skips
  an object with `state` bit 3 set or `alpha` 0. But `level_spawnObjects` clears bit 3 and sets `alpha` to 0xFF, so
  no object has them at load.)
- **Zone culling.** An object with `effectFlags & 0x100` is also left out of a view when
  `zone_isPointHiddenFromView(x, z, view)` finds that the zone-tree leaf at the object lacks the view's bit. This is a
  visibility test for each view, like a PVS (a potentially visible set). It is skipped when a cutscene binds the
  object. The scene marks these objects `zoneCulled`; the view's "Zone culling" option applies the test for its
  camera ("Visibility" below). On US, 238 of the 672 objects that are drawn at load have this flag.
- **Vertices moved on the CPU.** For an object with `state` bit 0, `level_prepareObjects` moves the vertex positions
  by `gfx_getObjectModelMtx` once, into the s16 vertices, so the positions are truncated. It does not change the
  normals. `gfx_updateObjectMatrices` then gives the object an identity matrix. The scene draws these objects with
  the model matrix (`cpuTransformed`). The placement is the same, except for the truncation. Only the normals
  differ, and world objects get the ambient colour only (below), so they look the same. On US, 21 drawn objects have
  this bit. Of the 1,197 objects of the US scenes, 672 are drawn at load and 525 are hidden (no object is skipped).
  Most hidden objects have `inactive = 1`: a script activates them later. (For example, all 25 objects of
  `LEVEL_WMP_RAPTOR` and 68 of the 83 objects of `LEVEL_W5_BANK`.)
- **`displayList` 2** is drawn like 1. Its `viewFlags` start at 0, not 0x80, so `level_prepareObjects` does not
  transform its collision triangles once (`collision_transformPropTris`). (The level data spec said earlier that
  such objects are not drawn. `gfx_buildDrawLists` does not test `viewFlags` 0x80, so that was not correct.)
- **Collision.** `level_buildCollisionTris` puts an object's triangles in collision map 2 unless
  `(object_status & 0x60) == 0x20`. This includes hidden objects. The "Collision map 2" overlay shows these
  triangles, moved by each object's matrix. `level_prepareObjects` moves the triangles of static objects (`viewFlags`
  0x80) once at load (`collision_transformPropTris`). The behaviours of the other objects move theirs later, so the
  overlay shows them at the spawn position. Objects that use the same model share its display list. On US, the 67
  scenes have 27,358 such triangles.
- **Draw distance.** `drawDistance` 0 means `gDefaultFar`, 1 means 40000. The distance is the view depth of the
  object's position, not the distance to the eye ("Visibility" below). The view's "Game draw distance" option applies
  it.
- **Cull radius.** `level_setObjectCullRadius` gives an object whose record has no cull radius the distance of its
  farthest vertex, times the object's scale, as `cullRadiusXZ` and `cullRadiusY` (truncated: the squared distance is
  an s32 and the root an s32). The vertices are the model's, from +0x28 up to its display list. The scene does the
  same; the radii match the game's `db_Object_array` in every object of the fidelity captures.
- **Behaviour.** `behavior.index` selects a row of `gObjectBehaviors`
  (`src/game/Level/ObjectTables/objecttables.c`). `scripts/gen.ts` copies the handler names into
  `viewer/src/gen/levelscene.ts`. The behaviours do not run: every object stays where its record puts it.
- **Lights and colours.** World objects get the level's ambient colour, no directional light (`light_pickLights`
  without flag 2) and the ten point lights of the world pick, which the level meshes get too (`gfx_drawObjectList`
  re-emits it). The pick follows the view's camera and the level clock (`viewer/src/formats/level/lights3d.ts`,
  [runtime.md](runtime.md), "Lights"). Colours: the world object colours of runtime.md.

Not shown: the empty effect hooks of `effectFlags` bits 0, 4 and 5 (`prop_emptyDrawEffect*` draw nothing), the
scrolled tile sizes of `effectFlags` bit 0x200, and the alpha fades of `gfx_buildDrawLists` (the last 200 units before
the draw distance; the view draws such an object opaque).

## Characters

`level_loadSpawnTable` reads a base table from the ROM into the start of `gSpawnRecords`, and then adds the
level's bank 0x0E records after it. The two base tables are in `src/debugger/Level/BaseSpawns/basespawns.c`. In
the ROM they are the last 0x3F0 bytes before `compressed_ROM_START`, the start of the texture pool, on all four ROMs:

- `D_1A33F0` to `D_1A34E0`: 5 records for most levels. Records 0 to 3 are the slots for players 1 to 4. Record 4
  is a scripted actor of type 0x35, with `interaction_state` 2 and `removed = 1`.
- `D_1A34E0` to `compressed_ROM_START`: 16 player slots for the 8 WMP levels that the switch names (26, 36, 43,
  45, 48, 51, 52 and 63).

Every base record has `xz_scale = y_scale = 0.5`. The scene reads both tables from the ROM with the bank 0x0E
record reader. `baseSpawnRecords` in `assemble.ts` does this. A player slot is used only when its player is in the
match (`gPlayerCount`, `gMatchState.playerMask`). The scene shows player 1 only (below). It lists the base
records that are not player slots as scripted characters, with "base" and the record number in the table.

`collision_trySpawnRecords` then spawns each record when the level loads, except:

- a record with `removed = 1`: a task spawns it later (`script_spawnActor`). The view calls these "scripted" and
  shows them with the "Scripted characters" toggle. Of the 955 records of the US scenes, 854 are scripted and 101 spawn at load (14 of all records have type 0xFF).
- a record with `x = 0x7FFF` (none on the local ROMs).

Records with `flags & 6` spawn only when a player is within 650, 1300 or 2750 units in x and z, and records with
`flags & 8` spawn only off-screen. The view shows them as spawned at load and gives the condition. Type 0xFF has no
model (`drawtype` 3): the scene lists the record but has nothing to draw.

- **Transform.** `actor_buildRootMatrix`: `math_mtxRotScaleF(vtilt, theta, lean, scale_xz, scale_y, scale_xz)` at
  `(x, y + scale_y * rootOffsetY, z)`. `collision_spawnObject` sets `theta = ((angle << 8) + 0x4000) * 360 / 65536`
  degrees; `vtilt` and `lean` are 0 at spawn. `rootOffsetY` is `ModelDef.rootOffsetY` (bank 0x11, s16 at 0x06).
  `math_mtxRotScaleF` (`src/game/Math/MtxRotScaleF/mtxrotscalef.s`) is not `math_mtxRotateRPYF`: with one angle
  they agree, but with more than one the asm composes them in another order. The port follows the asm.
- **Pose.** `collision_allocAnimState` plays anim 0 of the actor's table when it spawns. The scene evaluates that
  anim at frame 0 (`pose`, the spawn frame) and at the end of its run (`gamePose`, "Poses" below) with the animation code ([anim.md](anim.md), `buildBoneMatrices`): the table is bank 0x0F at
  `model_getAnimGroupLeader(type)`, the clip is bank 0x02 at `player_getBaseCharacterType(type)` (the
  `gCharacterTypeGroups` rows, copied by `gen.ts`). The view poses the model's vertices with these matrices: each
  vertex is relative to the bone of the matrix slot that it is loaded under (`viewer/src/formats/level/pose.ts`). On
  the US ROM 1,040 characters get the anim pose and 23 get the bind pose (59 of the anim poses are base record 4), each with a reason (anim 0 stops the
  animation, no anim table, or a 1-bone model).
- **Player 1** is base record 0. `level_loadSpawnTable` gives player type 0 Conker's model (or the Matrix outfit
  in the three levels where it picks it) and clears `removed`. The other fields are not changed. So
  `collision_spawnObject` gives player 1 the record's scale, 0.5 in x/z and in y. The root offset is
  `0.5 * rootOffsetY`. `player_moveToSpawn` then moves the player to spawn point 0 and sets `theta` and `vtilt`
  from it. The spawn point that the game uses depends on how the level is entered. Other player types (from
  `player_getStat(i, 1)` in multiplayer) set other models, and types 37 and 38 set the scale to 0.6. The scene
  always shows player type 0.
- **Lights.** Actors get `light_pickLights`'s ambient and directional colours from the level's light zones, the
  directional light from the camera, and their own point lights: the `Actor.maxLights - 1` nearest to the placement
  (`maxLights` from the spawn record; 0: 5 for player 0, 3 for the others), of the lights the world pick took this
  frame or whose mask has no bit 0. The instances of a type share their materials, so each sets its lights before it
  draws (`onBeforeRender`); a character's parts take its lights.

Not shown: the behaviours (`intelwalk`), and the spawn paths' movement. The spawn paths are an overlay.

### Poses

The view has three poses for its characters (the "After spawn", "Spawn frame" and "Bind pose" buttons, link key
`lp`). The .glb export uses the first.

- **After spawn** (the default, `gamePose`): the pose the actor settles in once its spawn animation has run. Anim 0
  plays from frame 0; at its last frame `anim_advance` (`src/game/Anim/AnimPlayback/animplayback.c`) calls the state
  handler of its table entry (`gAnimStateProcs`, `src/game/Event/TimedEvent/timedevent.c`). The handlers that start
  another anim are followed: `event_playNextAnim` (8), `event_playNextAnimHoldLastFrame` (9) and
  `event_playNextAnimDefaultSpeed` (16) start the next anim, `event_playDefaultIdleAnim` (12) anim 0xF, and the
  player's handlers 2, 3, 4, 6, 10, 11 and 13 their fixed anims. The pose is the last anim of that chain at its last
  frame. Player 1 stands in the default idle, anim 0xF at frame 0 (`event_playDefaultIdleAnim`; `anim_updateIdle`
  falls back to it). On US, 977 characters get the end of anim 0, 63 player slots the idle, and 23 have no anim pose
  (the bind pose, as before). No table of a level character chains anim 0 to another anim: every one ends with a
  handler that does nothing, so the actor's behaviour (`script_runActor` with its `intelwalk` script) decides what
  comes next.
- **Spawn frame** (`pose`): anim 0 at frame 0, the instant `collision_allocAnimState` starts it. Spawns that rise out
  of the ground start below it: the W2 Tediz (`MODEL_TEDIZ`, anim 0 is clip 4) have their root 177 units under the
  actor at frame 0 and 12 under it at the last frame (`viewer/test/levelvisibility.test.ts`).
- **Bind pose**: the model as stored.

What the behaviour does after the spawn animation is not modelled. For the common actors (`ACTOR_TYPE_COMMON`) the
first object script (`script_getScript(0, intelwalk)`) runs move commands whose fourth argument is the anim to play
(`script_applyMoveFlags`: `intel_animseq`); the Tediz of W2 Outside Molehole start with `script_startChase` and anim
0 again.

**Parts.** `collision_spawnObject` calls `collision_createPartSet(obj, spawn->partSet, 1.0f, 0)` when a record has a
part set, after `collision_allocAnimState` started anim 0: held props, hats and guns. The scene resolves each
character's set with the owner in anim 0 (`PlacedCharacter.parts`, `viewer/src/runtime/attachments.ts`;
[models.md](models.md), "Part sets and attachments"): bank 09 attachments (`attach_add`) and bank 01 child objects
(`collision_createChildObject`), the bone each follows, its matrix mode, its anim and whether a hook or `ownerStates`
removes it. The view poses them once on the character's spawn pose in world space (the pose times the character's
matrix: `attach_updateAll` builds them from `ob_matrix_ptr`), with an animated part at the owner's frame 0
(`attach_hookHeldProp`) or its own frame 0. A part that hides owner bones (`attach_applyOwnerEffects`) gets its owner
posed with those bones collapsed. The **Parts** layer shows them with their characters (and with the scripted
characters for theirs); a click on a part selects its character, whose panel lists the parts, and its outline holds the
parts. The parts belong to `LevelContent` (`scene3d.ts`), so the cutscene backdrop draws them too, with the level
characters that command 8 shows. The assembled level .glb has each character's parts as child nodes of the
character, and its owner mesh collapsed for the bones the parts hide. ECTS gets its parts the same way (158 shown on
its level characters).

| level (US) | characters with a set | attachments | child objects |
|---|---|---|---|
| 1 W1 Barn Inside | 1 | 0 | 1 |
| 2 W1 Bronto Cavern | 15 | 14 | 1 |
| 4 W2 Outside Molehole | 19 | 19 | 0 |
| 6 The Windmill | 1 | 1 | 0 |
| 19 W2 Harbour | 2 | 2 | 0 |
| 20 W1 Dino Arena | 1 | 1 | 0 |
| 27 W2 Lifttunnel | 22 | 22 | 0 |
| 28 W2 Canyon | 19 | 19 | 0 |
| 29 Frontend | 10 | 9 | 1 |
| 30 W2 Flametunnel | 21 | 21 | 0 |
| 34 WFrontend Hell | 1 | 1 | 0 |
| 38 W2 Machinegunnest | 17 | 17 | 0 |
| 49 W1 Rock Solid | 3 | 3 | 0 |
| 50 W1 Volcano Race | 3 | 3 | 0 |
| 54 W5 Bank | 13 | 13 | 0 |
| 60 W3 Haunted House | 2 | 2 | 0 |
| 67 W1 Raptor Nest | 7 | 6 | 1 |

157 parts on US (EU: the same). No part is removed in the spawn state: every hook keeps its part in anim 0. Most of
these characters are scripted (`removed = 1`); the Frontend and the Raptor Nest have the most at load. The armed
Tediz carry model 0x93 (set 0x46, an animated gun at bone 14) or 0x20 (set 0x92), the SHC soldiers 0x92 (set 0x43).
`viewer/test/partsets.test.ts` prints the table for each ROM, checks that every character with a set has its parts
and that the parts pose to finite matrices.

## Visibility

What the game draws of the placements from one camera depends on the camera. The view applies the game's rules for
its own camera with two options: "Game draw distance" (link key `ld`) and "Zone culling" (`lz`). Both are off by
default. Code: `viewer/src/formats/level/visibility.ts` (pure); `scene3d.ts` calls it once per frame.

**The zone tree** is the map-0 collision quadtree (`gMapQuadTrees[0]`, `gCurMapQuadTree` while map 0 is selected),
which the game builds at load ([leveldata.md](leveldata.md), "Quadtree node bitmap"). A `ZoneNode`'s first two
halfwords are the node's y range from `collision_collectBoxTris`, widened so that their low bits are free: one bit per
view. `collision_threadQuadTree` points the last child's `next` at the node after its parent, so a walk by `child`,
then `next`, visits the nodes in pre-order.

**The view bits.** Each frame, for each view:

1. `collision_updateCameraZone` finds the leaf under the camera eye (`collision_findZoneLeaf`, bounds included, the eye
   truncated to s32) and numbers it with `collision_getZoneLeafIndex`. When the leaf changes, `collision_applyCameraZoneVisibility`
   (`src/game/Collision/PropBoxQuery/propboxquery.s`, 0x150A6760) decodes that leaf's row of the quadtree node bitmap
   (bank 0x05) and stores node j's bit in bit `view` of its first halfword. A set bit hides the node from the camera's
   leaf. A level without a bitmap (48 of the 67 US level scenes) has `D_800BE5D0` = 0 and stores nothing.
2. `gfx_copyLevelDlCulled` (`src/game/Gfx/CullLevelDl/cullleveldl.s`, 0x150A5378), which draws level list 0, walks the
   tree. It clears the node's view bit (second halfword). A node whose bitmap bit is set is skipped with its subtree.
   Otherwise `gfx_clipCodePoint` (0x150A5AB8) gives the 8 corners of the node's box (x and z +- halfSize, y from the
   two halfwords) a clip code against the view: 0x10 beyond `gCullFarZ` (100 - `gDefaultFar`), 0x20 behind the eye,
   2 or 8 when `|x'| * gFrustumSlopeX` is past the view depth, 1 or 4 the same in y with the next word. When all 8
   codes share a bit, the node and its subtree are skipped. Otherwise the node gets its view bit; when all 8 codes
   are 0, its subtree gets the bit without a test. The slopes are `view_setFrustumSlopes`'s: `RenderView.frustumSlopeX` (1.66 for one
   view) and `frustumSlopeY` (2.0), moved by `1 - frustumFov / fov` when a view widens its field of view.
3. `view_buildWorldDisplayList` does not call `gfx_copyLevelDlCulled` in `LEVEL_W1_DINO_ARENA`,
   `LEVEL_WMP_VOLCANO_RACE`, `LEVEL_W1_VOLCANO_RACE` (it draws list 0 whole) or `LEVEL_INTRO_CUTSCENE`. There the view
   bits stay as `collision_collectBoxTris` left them: set, except in nodes without triangles (y range 0, 0).

`zone_isPointHiddenFromView(x, z, view)` walks the tree down through the squares that hold (x, z): it returns 1 at
the first node without the view bit, 0 at a leaf with it, and 1 when no leaf holds the point. The same view bits
decide which triangles of list 0 the game draws: the view does not cull the level mesh (see "Open questions").

**Objects** (`gfx_buildDrawLists`): an object that is drawn at load, and whose zone test passes when it has
`effectFlags & 0x100`, gets `view_testCylinderInView(view, gViewMatrices[view], x, y + yOffset, z, cullRadiusXZ,
cullRadiusY, drawDistance)` (`src/game/View/CylinderInView/cylinderinview.s`, 0x150A6360). That test returns 0 when
the cylinder is past the near plane (`gDefaultNear`), past `drawDistance` in depth, or outside one of the four side
planes of `view_buildFrustumPlanes` (radius for the x planes, height for the y planes); otherwise the view depth,
rounded to the nearest integer (`cvt.w.s` in the FPU's default mode, ties to even; 1 when that is 0). The object is out when the test gives 0 or a depth past the draw distance; it fades in the last 200 units
(`dst_fade_alpha = (drawDistance - depth) * 255 / 200`). A group (`state >> 4` more objects) goes into the draw list
whole when any member passed, so a member that failed its own test is listed too, with the `dst_fade_alpha` it had.
`gfx_drawObject` draws a listed object when its alpha is not 0.

**Characters** (`actor_updateCulling`, `src/game/Actor/ObjectUpdate/objectupdate.c`): the cylinder is
`ModelDef.bodyRadius * scale_xz` wide and `bodyRadius * scale_y` high at `y + (bodyHeight + heightOffset) * scale_y`,
with a far limit of 20000. An actor is culled outside the view, and closer than its near cull (`ModelDef.cullDistance`:
0 `Actor.bodyRadius`, 1 none, else times `scale_xz`). Past `Actor.cullDistance` (`SpawnRecord.cullDistance`, 1 for
none, 0 for `ModelDef.defaultCullDistance`; 1000 in the frontend) `actor_fadeCommand` 8 fades it out, and it is culled
once its alpha is 0 (the view uses the end of the fade). An actor with `objFlags & 0x800000` is also zone-culled
(`zone_isActorHiddenFromView`).

**LOD.** `actor_selectLod` picks `Actor.modelIds[lod]` (`gSubModelLists[ModelDef.subModelList]`, the first
`subModelCount` models; `viewer/src/gen/levelscene.ts:SUB_MODEL_LISTS`) by the eye's distance: 0 within 500, 1 within
730, 2 within 1500, 3 within 2000, else 4; one less from 2 up while the actor is slower than 3; never 0 for
`MODEL_TEDIZ`; capped at `lodCount - 1`. Only Conker's list has different models (`MODEL_CONKER` and its four LODs).
The scene lists them (`cull.lods`, the panel's "LOD models") with each LOD model's root matrix (its own `rootOffsetY`)
and poses (`lodModels`); with "Game draw distance" on, the view draws the LOD the eye's distance picks (the actor
stands, so it takes the slower branch), otherwise the base model.

**The check against the game.** `viewer/scripts/fidelity/objects.ts` reads the RDRAM copies of the fidelity captures
(`tools/fidelity/README.md`) and compares, for the 32 captures of the 8 runs (levels 1, 4, 6, 7, 12, 39, 47, 54):

| what | game | port | differences |
|---|---|---|---|
| zone tree nodes (box, y range) | `gMapQuadTrees[0]` | rebuilt from the ROM | 0 (2,648 nodes in the 8 levels) |
| the camera's leaf row | `gViewCameraZones[0]` | from `Camera.eye` | 0 |
| view bits | second halfword, bit 0 | `zoneViews` | 0 |
| objects in view 0's draw list | `viewFlags` bit 0 | `objectVisibility` with the RAM's objects | 0 of 1,136 |
| their depths | `DrawEntry.distance` of `gViewDrawLists[0]` | `testCylinderInView` | 0 of 192 (a truncating port gets 108 wrong) |
| the same, from the assembled scene | | `objectVisibility` with the scene's objects | 0 (left out: 14 cases of an object that a script moved or activated after the level loaded) |
| cull radii | `db_Object_array` | `level_setObjectCullRadius` port | 0 |
| actors culled (`cullMask` bit 0) | `movement_obj` | `actorVisibility` | 0 of 136 |
| LOD of actors with more than one | `current_lod` | `actorLod` | 0 of 28 |

The zone test hides one object in these captures (object 27 of `LEVEL_THE_WINDMILL` from the orbit camera), and the
port hides the same one. `viewer/scripts/fidelity/silhouette.ts` renders the level through the view's own content and
culling with each level scene's camera and compares the pixels where an object is nearest with the pixels where the
game drew something in front of its level mesh (which also holds the actors, their shadows and the effects):

| scene | game px | explorer px | precision | recall | objects drawn, view → game rules | drawn but not listed by the game, view → game rules |
|---|---|---|---|---|---|---|
| L6-level | 841 | 123 | 0.837 | 0.122 | 1 → 1 | - |
| L6-orbit | 688 | 139 | 0.755 | 0.153 | 2 → 1 | 27 → none |
| L12-level | 6479 | 4 → 0 | 0 | 0 | 11 → 4 | 1, 2, 3, 4, 7, 40, 41 → none |
| L12-orbit | 858 | 0 | 0 | 0 | 6 → 2 | 2, 3, 4, 32 → none |
| L1-level | 41460 | 41496 | 0.994 | 0.995 | 5 → 5 | - |
| L1-orbit | 31431 | 30627 | 0.999 | 0.973 | 5 → 5 | - |
| L4-level | 3077 | 196 | 0.964 | 0.061 | 7 → 7 | 6, 15 (moved by the game) |
| L4-orbit | 1718 | 765 | 0.954 | 0.425 | 18 → 13 | 9, 12, 15, 34-38 → 9, 12, 15 (moved by the game) |
| L47-level | 4075 | 534 | 0.963 | 0.126 | 5 → 5 | - |
| L47-orbit | 2826 | 545 | 0.930 | 0.179 | 5 → 5 | - |
| L54-level | 10523 | 9296 | 0.873 | 0.771 | 1 → 1 | - |
| L54-orbit | 7651 | 6593 | 0.874 | 0.753 | 1 → 1 | - |
| L7-level | 3987 | 1050 | 0.916 | 0.241 | 9 → 7 | 3, 20 → none |
| L7-orbit | 2229 | 1659 | 0.805 | 0.599 | 2 → 2 | - |

"view" is the view with both options off (three.js frustum culling only), "game rules" with both on. With the game's
rules every object that the explorer draws is in the game's draw list, except the objects the game's scripts moved
after the level loaded. The objects that the game lists but the explorer does not draw are outside the view (the
game's cylinder test is looser than the explorer's bounding spheres). The hidden objects had few or no pixels on
screen (they were behind the level mesh or at the edge), so the pixel numbers move little: L12-level from 4 to 0.
The low recall comes from the actors (Conker and the characters, at their run-time places) and their shadows.

## Sky

`LevelHeader.skyMode` selects the routine of `gSkyDrawFuncs`. The view draws the sky in its own pass before the
level, with the camera's rotation and no translation (the game uses a rotation-only matrix).

| mode | routine | what the view draws |
|---|---|---|
| 0 | `env_drawBackgroundFill` | the background colour |
| 1 | `screen_drawStarSky` | 8000 stars from `env_initStars` with the game's random generator (from its initial state), over black. The star colours of `effect_drawStarField` are not ported (white) |
| 2 | `env_drawSkyGradient` | the 256-row gradient of `collision_initMapBackground` (four bands, chosen by level). The game draws a quad at view z = -1000 from y = -1750 to 1750; its t runs from row `top` to row `bottom + 255`, plus `pitch * 81 / 32` rows. The view computes the row per pixel from the ray direction, and clamps it to 0..255 (`G_TX_CLAMP`) |
| 3 | `env_drawMapBackgroundFill` | it fills only in `LEVEL_W2_LIFTTUNNEL`, `LEVEL_W2_FLAMETUNNEL` and, in one context, `LEVEL_W1_ROCK_SOLID`. Elsewhere the game draws nothing behind the level; the view fills the background colour |
| 4 | `env_drawSkybox` | below |

**Skybox.** Each face of `gSkyFaces` is a grid of 6 x 12 tiles of 60 x 30 units (times 8 in the vertex
coordinates). Tile (col, row) of face f is texture `gSkyTextureSets[set][f] + col * 12 + row`, a 64 x 32 CI8 or
CI4 texture (the format byte of bank 0x0D, [leveldata.md](leveldata.md)). The tiles are loaded with one
`G_LOADBLOCK` each, so their odd rows are word-swapped. The worker decodes a face's 72 tiles into one 384 x 384
image. The quads, their vertex order and their texture coordinates (0.5 to 60.5 and 0.5 to 30.5 texels) are those
of `env_drawSkyFace`. When the background colour is not white, the combiner is `TEXEL0 * ENVIRONMENT` with the
background colour; otherwise `G_CC_DECALRGBA`. `env_getSkyExtent` cuts the rows of the side faces by camera
height in some levels (the view evaluates it each frame). Only `LEVEL_W1_BARN_OUTSIDE` draws the bottom face, and
only with an extent of 300 or more. `LEVEL_W1_VOLCANO_INSIDE` draws only the top face, and
`LEVEL_W3_HORROR_INTRO` turns the sky by 119 degrees.

Not shown: the yaw culling of the faces (the GPU culls them), the `COG_LAND` zone tests of `env_getSkyExtent`
(the view uses its height branch), and the black fill of the haunted house and the harbour cutscenes.

## Fog and planes

`env_initFog` copies the header's fog fields into preset 0 of `gFogPresets` (`src/game/Env/Fog/fog.c`, copied by
`gen.ts`). It then applies preset `LevelHeader.fogPreset`, or preset 0 when that is -1. The preset gives the fog
colour, the actor fog range and the near and far planes. `view_initDefaultProjection` makes the planes
`gDefaultNear` and `gDefaultFar`. Every US, EU and debug level has `fogPreset` -1 (one has 0) and `fogEnd` 0. So:

- actors are not fogged: `actor_getFogAlpha` runs only when `LevelHeader.fogEnd` is not 0;
- no C sets a fog position (`G_MW_FOG`) for the level meshes and the world objects, although `gfx_drawObject`
  sets `G_FOG`. The render mode tables blend with the fog colour's alpha, which the object draw code does not set.
  The view draws no distance fog.

The level view does not cut the game's own materials at the near plane, because the game's microcodes do not:
a surface between the camera and the near plane is drawn, and a triangle that reaches behind the camera is cut
and shaded the way the microcode does it ([gfx-ucode.md](gfx-ucode.md), "The clipper";
`viewer/src/render/n64clip.ts`).
The far plane is the level header's `farPlane`. With "Game draw distance" on, the view clips at it and hides objects
past their draw distance.

## Overlays

| overlay | source | drawn as |
|---|---|---|
| Collision | collision map 0: level list 0's triangles (`collision_addDlTris`) | coloured by surface type (`material & 0x1F`, `collision_getSurfaceType`); the material words are `gMeshTriMaterials`, the materials section after its two header words |
| Collision map 1 | level list 3 | grey |
| Collision map 2 | the objects' triangles (`level_buildCollisionTris`, `object_status & 0x60 != 0x20`) | one colour per object (grey when hidden at load), moved by the object's matrix. A click selects the object |
| Quadtree | the map 0 quadtree leaves, rebuilt as the game builds it ([leveldata.md](leveldata.md)) | one box per leaf over the y range of its triangles |
| Zones | `TriggerZone` (0x0C/5) | cylinder, sphere, box or gate (`zone_isOutside`), coloured by `ZoneType`; turned by yaw, then pitch about the local x axis |
| Aim points | `AimPointDef` (0x0C/3) | a sphere of the radius |
| Link groups | `ObjGroup` (0x0C/4) | lines from the first member to the others (kind 2: grouped object `gUngroupedObjectCount + index`; kind 3: aim point) |
| Spawn points | `SpawnPoint` (0x0C/6) | a cone, the facing, and a dashed line to the camera eye |
| Camera poses | `CamPose` (0x0C/8) | a camera glyph turned by yaw about +Y and pitch about local x. The angle convention of `gCamShot.at.aim` is not checked |
| Cylinders | `BoundCylinder` (0x0C/9) | the cylinder; keep-out cylinders red |
| Path graph | bank 0x19 | nodes coloured by layer, and the links |
| Spawn paths | bank 0x10 | each record's waypoints; point 0 (the area centre) as a diamond |

Hovering shows what is under the cursor. A click selects it: the panel shows its record and buttons that open the
assets behind it (the model, the spawn table, the clip, the placement table). Overlays win over objects, objects and
characters over the level mesh.

## View

- Layers: the level, objects, hidden objects, characters, scripted characters, the sky and the characters' parts.
- The characters' pose: after spawn, spawn frame or bind pose ("Poses" above).
- "Game draw distance" and "Zone culling": the game's own culling of the objects and characters ("Visibility"
  above). With the draw distances off, the zone culling hides only what the zone test hides.
- The camera is the shared `CameraRig` (orbit, presets, ortho, fly mode). The first view looks down on the area that
  the collision and the placements cover; Fit frames all meshes, which in outdoor levels include distant
  backdrops. "Start view" puts the camera at spawn point 0's camera eye.
- Each placed object and character is one three.js mesh per material group, sharing its model's geometry and
  materials. Three.js culls by the frustum. A draw budget (500 to 4000 meshes, or none) hides the farthest meshes
  when more would be drawn.
- The link keeps the camera (`cam`), the layers (`ll`), the overlays (`lo`), the selection (`ls`), the pose (`lp`), the
  zone culling (`lz`), the draw
  distance (`ld`), the budget (`lb`), the filter (`f`) and the lighting (`l`).

## Exports

- **Placements (JSON)**, in the worker: the scene without its images and triangle arrays.
- **Assembled level (.glb)**, in the UI (`viewer/src/formats/level/glb.ts`): the level meshes that the game draws
  (0 to 2, but not 0 and 1 in level 5), each drawn
  object and character at load as a node with the game's matrix (a clone of its model's node tree, so each model is
  written once), the characters in their spawn pose (no skin) with their parts as child nodes (posed with them, in
  the character's space; `extras.part` holds the set, model, mode and anim), and the markers as empty nodes. The scene's settings
  and each node's record are in `extras`. The materials are those of the model .glb export ([models.md](models.md)).

## Per level (US)

`viewer/test/level.test.ts` prints this table for each ROM. Objects drawn / total, then hidden at load; characters
spawned at load, scripted, and without a model (type 0xFF). The characters are the level's own records (bank 0x0E).
Player 1 and base record 4 are not in these counts. No object is skipped on any ROM: every bank 0x03 and
level model that a record names exists.

| level | objects | characters | sky |
|---|---|---|---|
| 0 W1 Bull Paddock | 18/29 (11 hidden) | 0, 8 scripted | 2 |
| 1 W1 Barn Inside | 15/35 (20 hidden) | 0, 21 scripted | 3 |
| 2 W1 Bronto Cavern | 37/52 (15 hidden) | 0, 41 scripted, 2 no model | 3 |
| 3 W2 Molehole (no geometry) | 0/0 | 4, 2 scripted | 0 |
| 4 W2 Outside Molehole | 27/39 (12 hidden) | 4, 37 scripted | 4 |
| 6 The Windmill | 29/47 (18 hidden) | 6, 40 scripted, 2 no model | 4 |
| 7 W1 Dog Fish | 17/24 (7 hidden) | 0, 20 scripted | 4 |
| 10 W2 Boilerroom | 9/26 (17 hidden) | 0, 13 scripted | 3 |
| 11 W1 Cog Land | 11/22 (11 hidden) | 2, 12 scripted | 4 |
| 12 W1 Barn Outside | 26/46 (20 hidden) | 1, 35 scripted | 4 |
| 14 W2 Tank Factory | 10/29 (19 hidden) | 1, 23 scripted | 4 |
| 16 W1 Barn Arena | 12/21 (9 hidden) | 6, 7 scripted | 3 |
| 18 W1 Inside Safe | 7/16 (9 hidden) | 0, 4 scripted | 3 |
| 19 W2 Harbour | 19/30 (11 hidden) | 4, 27 scripted | 4 |
| 20 W1 Dino Arena | 15/19 (4 hidden) | 0, 25 scripted | 2 |
| 23 W1 Dog Fish Nursery Part1 | 5/18 (13 hidden) | 5, 2 scripted | 3 |
| 24 W5 Throne Room | 3/13 (10 hidden) | 0, 20 scripted | 3 |
| 25 W1 Volcano Inside | 7/10 (3 hidden) | 4, 1 scripted | 4 |
| 26 WMP Heist | 6/14 (8 hidden) | 0, 7 scripted | 3 |
| 27 W2 Lifttunnel | 18/23 (5 hidden) | 0, 28 scripted | 3 |
| 28 W2 Canyon | 15/37 (22 hidden) | 0, 32 scripted | 4 |
| 29 Frontend | 16/20 (4 hidden) | 16, 10 scripted | 3 |
| 30 W2 Flametunnel | 22/22 | 0, 28 scripted | 3 |
| 33 WFrontend Table | 0/4 (4 hidden) | 0, 5 scripted | 0 |
| 34 WFrontend Hell | 1/2 (1 hidden) | 0, 3 scripted | 0 |
| 35 W2 Warboss | 10/17 (7 hidden) | 0, 18 scripted | 4 |
| 36 WMP Tank | 12/34 (22 hidden) | 0, 7 scripted | 4 |
| 38 W2 Machinegunnest | 5/5 | 1, 18 scripted | 3 |
| 39 W1 Bee Cavern | 0/0 | 0, 25 scripted | 0 |
| 40 W2 Tanktunnel | 1/4 (3 hidden) | 0, 3 scripted | 3 |
| 41 W1 Training | 14/22 (8 hidden) | 2, 7 scripted, 4 no model | 2 |
| 42 WMP Arena (no geometry) | 0/0 | 8 | 0 |
| 43 WMP Beach | 5/8 (3 hidden) | 1, 12 scripted, 1 no model | 4 |
| 44 W1 Poo Cabin | 16/23 (7 hidden) | 0, 3 scripted | 3 |
| 45 WMP Main War | 35/46 (11 hidden) | 0, 12 scripted | 2 |
| 46 W1 Training Cave | 2/2 | 0, 1 scripted | 3 |
| 47 W2 Lab | 9/10 (1 hidden) | 0, 16 scripted | 3 |
| 48 WMP Beach War | 17/20 (3 hidden) | 2, 24 scripted | 2 |
| 49 W1 Rock Solid | 15/20 (5 hidden) | 0, 22 scripted | 3 |
| 50 W1 Volcano Race | 9/17 (8 hidden) | 0, 17 scripted | 2 |
| 51 WMP Volcano Race | 7/11 (4 hidden) | 0, 2 scripted, 2 no model | 2 |
| 52 WMP Tunnels | 26/33 (7 hidden) | 1, 2 scripted | 3 |
| 53 W1 Poo Boss | 16/28 (12 hidden) | 8, 24 scripted | 3 |
| 54 W5 Bank | 15/83 (68 hidden) | 0, 13 scripted | 3 |
| 55 W1 U Bend | 20/21 (1 hidden) | 4, 10 scripted | 2 |
| 56 W5 Blade Boardroom | 1/9 (8 hidden) | 0, 9 scripted | 0 |
| 57 W5 Bank Entrance | 3/10 (7 hidden) | 0, 3 scripted | 4 |
| 58 W5 Bank End | 7/13 (6 hidden) | 1, 1 scripted | 0 |
| 59 W1 Windmill Exploded | 29/38 (9 hidden) | 1, 4 scripted, 1 no model | 4 |
| 60 W3 Haunted House | 12/26 (14 hidden) | 1, 66 scripted | 4 |
| 61 W3 Haunted Outhouse | 0/0 | 0, 8 scripted | 4 |
| 63 WMP Raptor | 0/25 (25 hidden) | 0, 12 scripted | 2 |
| 64 W5 End Arena | 15/28 (13 hidden) | 0, 24 scripted | 1 |
| 65 W3 Horror Intro | 19/33 (14 hidden) | 3, 20 scripted, 2 no model | 4 |
| 66 W1 Bronto Throat | 0/0 | 4, 1 scripted | 0 |
| 67 W1 Raptor Nest | 2/8 (6 hidden) | 6, 5 scripted | 0 |
| 68 W1 Raptor Nest Flooded | 5/5 | 0 | 0 |

The other levels with a header have no objects and no level-load characters: 5 Intro Cutscene, 8 Animtest,
9 Hits Test, 13 W2 Warzone (1 character), 15 W2 Missile Silo (1, 13 scripted), 21 W3 Ed Test, 22 Mark Test
(1 character), 31 Present Cutscene, 32 Frontend Cutscene, 37 Generic Cutscenes (1 scripted). 3, 9, 13, 15, 21, 22,
31 and 42 have no geometry (bank 0x04 is empty), so their scenes show markers and characters only.

## Versions

US, EU and the debug ROM assemble every level with no errors and with finite transforms. The scenes of all three
carry one warning: level 28's quadtree code table without its bitmap ([leveldata.md](leveldata.md)). The test fails
on any other warning. ECTS has 69 scenes through its bank map (above). The base spawn tables are the same on all
four ROMs.

The placements are not the same on every ROM. The test prints each ROM's table.

- **EU** places the same objects and characters as US in every level except two. In both, the bank 0x0C entry 2
  grouped list is longer, and all the added objects are hidden at load (`inactive = 1`):
  - 11 W1 Cog Land: 11/30 objects (19 hidden), against 11/22 on US. The list is 1156 bytes, against 612.
  - 63 WMP Raptor: 0/31 objects (31 hidden), against 0/25 on US. The list is 1836 bytes, against 1428.
- **Debug** has different spawn data in 27 levels. Some examples:
  - 0 W1 Bull Paddock: 18/21 objects, against 18/29.
  - 11 W1 Cog Land: 17/19 objects.
  - 52 WMP Tunnels: 26/26 objects, and sky mode 0.
  - 60 W3 Haunted House: 15/20 objects and 65 scripted characters.

  Its object models also differ, so collision map 2 has a different number of triangles in most levels. Its
  objects almost never have the zone-culling flag (`effectFlags` 0x100), except in the WMP levels. It has 1,032 anim
  poses, against 1,040 on US.

## Open questions

See [open-questions.md](open-questions.md#l1-angle-conventions) (pose and sky angles), [open-questions.md](open-questions.md#r2-world-fog) (world fog) and [open-questions.md](open-questions.md#l2-other-level-questions).
