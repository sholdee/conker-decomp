# Level data

The data the game loads for a level besides its geometry and scripts: settings, object placements, trigger
zones, spawn and camera points, collision helpers, the sky and the quadtree node bitmap. Decoder:
`viewer/src/formats/leveldata/`. All layouts come from the decomp's headers (`include/structs.h`,
`include/conker/level.h`) and the loaders cited below. Big-endian throughout.

| bank | path | content | loader |
|---|---|---|---|
| 0x15 | `[level][0]` | `LevelHeader` (0x4C bytes) | `collision_loadMapSettings` (`Collision/QuadTree/quadtree.c`) |
| 0x15 | `[level][1]` | task ids, `u16[taskCount]` | same (`gLevelTaskIds`) |
| 0x0B | `[level]` | `ObjectSpawn[]` (the "ungrouped" objects) | `level_spawnObjects` (`Level/LevelObjects/levelobjects.c`) |
| 0x0C | `[level][2]` | `ObjectSpawn[]` (the "grouped" objects) | `level_spawnObjects` |
| 0x0C | `[level][3]` | `AimPointDef[]` | `aim_loadPoints` (`Aim/AimPoints/aimpoints.c`) |
| 0x0C | `[level][4]` | `ObjGroup[]` link groups | `player_loadLinkGroups` (`Player/LinkGroups/linkgroups.c`) |
| 0x0C | `[level][5]` | `TriggerZone[]` | `zone_loadObjects` (`Zone/ZoneBounds/zonebounds.c`) |
| 0x0C | `[level][6]` | `SpawnPoint[]` | `player_loadSpawnPoints` (`Player/SpawnLoad/spawnload.c`) |
| 0x0C | `[level][7]` | unread (see below) | none |
| 0x0C | `[level][8]` | `CamPose[]` | `camera_initViews` (`Camera/CameraViews/cameraviews.c`) |
| 0x0C | `[level][9]` | `BoundCylinderSet[]` + cylinders | `collision_loadCylinderSets` (`Collision/CylinderSets/cylindersets.c`) |
| 0x0C | `[level][10]` | `ParticleResource[15]` | `sprite_initParticleSlots` (`Sprite/LevelSpriteSetup/levelspritesetup.c`) |
| 0x0D | `[set]` | sky tile formats, 360 bytes | `collision_initMapBackground`, `env_setSky` |
| 0x05 | `[2 * level]` | quadtree node bitmap (Huffman coded) | `collision_loadQuadNodeBitmap` (quadtree.c) |
| 0x05 | `[2 * level + 1]` | its code table | same |

Every non-empty entry of these banks is decoded on all four ROMs: 100% of the bytes are covered or verified
padding. The bank numbers are retail numbers: the decoders match `asset.bank`, so the ECTS banks (one higher) are
claimed too. Bank 0x0C indices 0, 1 and 11 are empty in the retail and debug ROMs and no code reads them: every
`rom_load*` call on table 12 passes a constant index of 2, 3, 4, 5, 6, 8, 9 or 10, and no hand-written
assembly calls the loaders. ECTS has index 0 in three levels (see "Versions").

Records that the C reads by `size / sizeof` (bank 0x0B is compressed) can have trailing bytes: the packer rounds
unpacked sizes up to 16, and `level_spawnObjects` ignores the rest. They are zero and count as padding.

## LevelHeader (bank 0x15, entry 0)

`include/structs.h:LevelHeader`, 0x4C bytes. The level's settings table is a two-entry table (`rom_loadPathTable`,
`LevelSettingsAsset`): the header and the task id list.

| off | type | field | meaning (source) |
|---|---|---|---|
| 0x00 | u16 | farPlane | fog far plane, gDefaultFar |
| 0x02 | u16 | nearPlane | near plane |
| 0x04 | u8 | unk4 | unread (no `gLevelHeader->unk4` access; `collision_loadMapSettings` reads `LevelSettingsAsset.unk4`, another struct); the same non-zero value in every level |
| 0x05 | u8[3] | backgroundRed/Green/Blue | gBackgroundColour (`collision_initMapBackground`) |
| 0x08 | u8 | skyMode | index into gSkyDrawFuncs: 0 `env_drawBackgroundFill`, 1 `screen_drawStarSky`, 2 `env_drawSkyGradient`, 3 `env_drawMapBackgroundFill`, 4 `env_drawSkybox` |
| 0x09 | u8 | skyTextureSet | bank 0x0D entry and gSkyTextureSets row (mode 4) |
| 0x0A-0x0F | u8 | setupCallback, updateCallback, drawCallback1, drawCallback2, cameraSetupCallback, hookCallback | handler table indices, 0 = none |
| 0x10 | u8 | sunPosition | gSunPositions index |
| 0x11 | s8 | unk11 | added to 0xEB by `levelstart` |
| 0x12 | u8 | taskCount | entries of the task list (halved when the 0xB0000A5C ROM check fails) |
| 0x13 | u8 | unk13 | landing step |
| 0x14 | u8 | hasCameraLimit | |
| 0x15 | u8 | pad15 | unread |
| 0x16 | s16 | cameraLimitY | |
| 0x18 | u16 | maxParticles | level-triangle sprites |
| 0x1A | u16 | bonePoolSize | |
| 0x1C | u16 | gfxCount | display list length (+400) |
| 0x1E | u16 | unk1E | real-time shadows |
| 0x20 | u8 | pad20 | unread; not zero in 5 US levels |
| 0x21 | u8 | vtxColorFlags | |
| 0x22 | u8[7] | pad22 | unread; not zero in every level |
| 0x29 | u8 | tintPreset | gTintPresets |
| 0x2A | u8 | flags | bit 0: mix selector |
| 0x2B | u8 | ucode | |
| 0x2C | LevelMusic | music | song, volume, mutedChannels, song2, volume2, mutedChannels2, mode, unkD |
| 0x3A | s16 | fogStart | |
| 0x3C | s16 | unk3C | |
| 0x3E | s16 | fogEnd | |
| 0x40 | s16 | unk40 | |
| 0x42 | u8[4] | fogColour | |
| 0x46 | s8 | fogPreset | -1 = none |
| 0x47 | u8[2] | pad47 | unread |
| 0x49 | u8 | preUpdateCallback | |
| 0x4A | u8 | postUpdateCallback | |
| 0x4B | u8 | assetList | gLevelAssetLists index: texture ids that `level_loadModels` preloads (linked as `tex/N`) |

"Unread" fields were checked against every `gLevelHeader` access in `src/` (no `.s` file uses `gLevelHeader`);
they count as padding, and their bytes are shown in the decoded value (`unread`) when they are not zero. On US,
`unk4` and `pad22` are not zero in all 67 headers, `pad20` in 5 and `pad15` in 2; no US code reads them.

The task list (entry 1) is `u16` task ids, `LevelHeader.taskCount` of them; each is a bank 0x14 entry
(`script_loadTask`: `rom_loadPath(.., 2, 20, id)`).

## ObjectSpawn (bank 0x0B; bank 0x0C index 2)

`include/conker/level.h:ObjectSpawn`, 0x44 bytes. `level_spawnObjects` concatenates bank 0x0B (the ungrouped
list) and 0x0C/2 (the grouped list) into `db_Object_array`. The decoder outputs each object's settings as
`level_spawnObjects` leaves them in the `WorldObject`, not always the record's bytes; `settingsFrom` says where
they come from.

| off | type | field | notes |
|---|---|---|---|
| 0x00 | s16[3] | x, y, z | |
| 0x06 | s16[3] | rotX, rotY, rotZ | |
| 0x0C | u32 | displayList | 0: load object model `modelId` (bank 0x03, `t/3/modelId`); 1: level model `modelId` of the level's model table (bank 0x04); 2: the same, with viewFlags 0 instead of 0x80, so `level_prepareObjects` does not transform its collision triangles once; it is still drawn (`gfx_buildDrawLists` does not test viewFlags 0x80; see [levels.md](levels.md)) |
| 0x10 | s32 | modelId | |
| 0x14 | u32 | behavior | below 0xFFFF: index into gObjectBehaviors; otherwise a function address (no ROM uses one) |
| 0x18 | u32 | data | moveData.data |
| 0x1C | u8[4] | pad1C | unread |
| 0x20 | f32[3] | scaleX, scaleY, scaleZ | |
| 0x2C | u8 | hasShadow | (S) |
| 0x2D | u8 | shadowSize | (S) |
| 0x2E | u16 | cullRadiusXZ | (S); 0 = `level_setObjectCullRadius` computes both radii from the model's vertices |
| 0x30 | u16 | cullRadiusY | (S) |
| 0x32 | u8 | flags | (S) object_status |
| 0x33 | u8 | id | unique_id; on an ungrouped spawn 0 = `level_findFreeObjectId` picks one |
| 0x34 | u8 | inactive | |
| 0x35 | u8[3] | pad35 | unread |
| 0x38 | s32 | material | floorHitAttrib |
| 0x3C | u8 | state | (S) `state & ~8`, then `\| 4` for behaviors 0x28 and 0x42 |
| 0x3D | u8 | pad3D | unread |
| 0x3E | u16 | effectFlags | read only for level models (displayList 1/2); otherwise the object's effectFlags is 0 |
| 0x40 | u16 | drawDistance | (S) |
| 0x42 | u8[2] | pad42 | unread |

(S): the per-object settings. For a **grouped** spawn with displayList NULL (`i >= gUngroupedObjectCount`, every
grouped spawn on US, EU and debug) `level_spawnObjects` takes hasShadow, shadowSize, cullRadiusXZ, cullRadiusY,
object_status, state, effectFlags and drawDistance from `gGroupedObjectDefaults[modelId]`
(`include/conker/level.h:GroupedObjectDefaults`, 12 bytes x 114 in `Level/ObjectTables/objecttables.c`; US
from the linker map, the other versions from `versions.ts`, found with `findTable`). Only `id` comes from the record, and the record's bytes for
those fields count as unread padding (their non-zero values are in `unread`). The state is
`defaults.state & ~8`, `| 4` once any earlier object of the level (either list) had behavior 0x28 or 0x42: the C's
`setStateBit2` is never cleared, so the decoder carries it over from the level's bank 0x0B list. For grouped
spawns with displayList 1/2 and for all ungrouped spawns the settings come from the record. The decoder outputs
null for (S) fields only when the defaults table is missing (no local ROM).

## Placement table (bank 0x0C)

- **AimPointDef** (index 3, 0x18 bytes): `f32 x, y, z, radius, unk10, unk14`. `aim_loadPoints` converts them to
  `AimPoint` (s16 position, radius squared, x extent; `unk14` becomes `unk12`, which `Aim/AimUpdate/aimupdate.c`
  passes, minus one, to `func_1507E9E8` when it is not zero).
- **ObjGroup** (index 4, 0x18 bytes): `s16 unk0; u16 count; s32 unk4; u16 members[8]`. A member is
  `kind << 12 | index`: kind 2 is a grouped object (index into 0x0C/2; `player_offsetLinkGroupObjects` adds
  gUngroupedObjectCount), kind 3 an aim point (`mp_fireLinkGroup`). Slots after `count` are unread.
- **TriggerZone** (index 5, 0x34 bytes): `s16 x, y, z, xSize, ySize, zSize; f32 pitch, yaw; u8 inactive, kind,
  flags, subTypeData; u32 data1, data2, data3` and four f32 (sin/cos of pitch and yaw) that
  `zone_cacheAngles` overwrites on load (zero in ROM, counted as padding). `kind >> 2` is `enum ZoneType`
  (the October 2000 debugger's zone type names match it, `docs/original-names/enums.txt`), `kind & 3` is
  `enum ZoneAreaType`. Shapes (`zone_isOutside`): cylinder (radius xSize, height ySize above y, tilted by
  pitch/yaw), sphere (radius xSize), box (half extents xSize/zSize, height ySize, rotated), gate (half width
  xSize, height ySize, crossed from local z < 0 to z >= 0). The local frame is the offset rotated by yaw:
  `lx = dx cos - dz sin`, `lz = dx sin + dz cos`. `flags` bit 0: only near the ground; bits 2 and 3 select how
  `zone_computeAllBounds` tests the zone. data1-3 are per type (camera zones hand the zone to the camera as
  message 1). For `ZONE_TYPE_SOUND` (2) and `ZONE_TYPE_TUNE_CHANNEL` (7) zones `zone_loadObjects` sets data3 to 0
before anything reads it: the decoder outputs 0, counts the four bytes as padding and shows a non-zero record
value in `unread` (10 such zones on US).
- **SpawnPoint** (index 6, 0x18 bytes): `s16 pos[3]; u8 tilt, facing` (256 units per turn)`; f32 cameraEye[3];
  u8 unk14; s8 doorWalkTime, link; u8 pad17`.
- **CamPose** (index 8, 0x18 bytes): `s16 x, y, z; u8 pad6[6]; f32 pitch, yaw, roll` (degrees). `pad6` is not
  read by any CamPose reader (`cameracommands.c`, `cameracmd.c`) but is not zero in 337 of the US poses; it counts
  as padding and its bytes are shown.
- **Cylinder sets** (index 9): `BoundCylinderSet {u32 offset; u16 count; u16 id}` entries up to one with
  offset 0, then the `BoundCylinder {s16 x, z, y, h; u16 r}` records the offsets point at (relative to the
  file). `r` bit 15 marks a keep-out cylinder.
- **ParticleResource** (index 10, 60 bytes): 15 x `{u16 id; u16 flags}`. `id` is a bank 0x00 entry (particle
  sprite texture), 0xFF = unused; `flags & 0xFF7F` is the slot's kind rows, bit 0x80 its parity phase.
- **Index 7** is present in 10 US levels, always one 0x18-byte record, and nothing reads it. Its bytes have the
  AimPointDef shape (a position, then the same radius-like values in every level that has one, and a zero word);
  the decoder shows them that way and counts them as padding (dead data).

## Sky data (bank 0x0D)

One 360-byte file per sky texture set; `LevelHeader.skyTextureSet` selects it when `skyMode` is 4
(`collision_initMapBackground`, `env_setSky`). `env_drawSkybox` draws a cube of faces 360 x 360 (gSkyFaces),
each cut into 6 x 12 tiles of 60 x 30. Face f's tile (col, row) is texture `gSkyTextureSets[set][f] +
col * 12 + row` (a `.data` table: US from the linker map, EU and debug found by its shape), and byte
`f * 72 + col * 12 + row` of the file is the tile's format: 0 = CI8 (palette at +0x800), 1 = CI4 (palette at
+0x400). Faces 0-3 are the sides (z = -180, x = -180, z = 180, x = 180), face 4 the top; face 5, the bottom, is
drawn only in LEVEL_W1_BARN_OUTSIDE and reuses face 0's textures and format bytes of the same set
(`texSet = (i == 5) ? 0 : i` in `env_drawSkybox` is a face index, not a set). One run-time override: when
`D_800DBEAC` is set (task done bit 0x14 & 1 at load, or sequence event 0x7F), set 1 face 2 draws texture
`D_1673 + col * 3 + row - 10` (0x1673 is an undefined symbol) for rows 4-6 of columns 2-3 instead
(`env_drawSkyFace`). With an expansion pak the game preloads 360
textures from `gSkyTextureSets[set][0]`, which is not the lowest of the five.

## Quadtree node bitmap (bank 0x05)

The game builds a collision quadtree of map 0 (level model 0's triangles) at load: from the square of half size
0x8000 at the origin, a node becomes a leaf when it overlaps fewer than 10 triangles or its half size is below
512, else it gets four children (`collision_buildQuadNode`). Nodes are numbered in allocation (pre-)order,
leaves in the same order (`collision_getZoneLeafIndex`).

The bitmap has one row per leaf and one bit per node. When the camera enters leaf L
(`collision_updateCameraZone`), `func_150A6760` decodes row L and stores bit j in bit `view` of node j's first
halfword; `gfx_copyLevelDlCulled` skips a node, with its subtree, when that bit is set. So a set bit hides node
j from a camera in leaf L. The view bits of the nodes, the frustum test of their boxes and the zone culling of the
objects and actors that read them are in [levels.md](levels.md), "Visibility".

Code table, entry `2 * level + 1` (`zone_buildCodeTree`):

| off | type | content |
|---|---|---|
| 0x000 | u32 | bytes the game allocates for the decoding tree (6 per node) |
| 0x004 | 256 x {u32 code; u32 length} | the code of each byte value, MSB first; length 0 = unused |
| 0x804 | u32 | zero, unread |

Bitmap, entry `2 * level`: one bit stream, MSB first. Each row is `stride` Huffman-coded bytes with
`stride = roundup16(ceil(nodeCount / 8))` (`gQuadNodeBitmapStride`); in a decoded byte the node bits go LSB
first. `func_150183D0` records each row's start (byte and bit) so rows can be decoded on their own.

The node and leaf counts are not stored. The decoder takes the leaf count from the stream (every split makes
four children, so `nodeCount = (4 * leafCount - 1) / 3`, and only one leaf count uses up the stream) and
rebuilds the quadtree from the level geometry (`collision_addDlTris`, `collision_buildQuadNode`). The rebuild is
optional: the stream's counts are authoritative, and when the geometry is missing, fails to decode or gives other
counts the bitmap still decodes, with `tree` null and the reason in `treeError`. It reads level model 0 with the
level geometry decoder's accessor (`modelasset/index.ts:levelModel`: file table entry 0, then `ModelAsset`
+0/+0x28); the result is cached per ROM and level. The rebuilt
trees have exactly the leaf and node counts the bitmaps imply on every level of US, EU and debug. The overlap test
is an exact separating-axis test standing in for the game's hand-written Voorhies test
(`math_triBoxOverlap`); a triangle touching the box counts as overlapping in both.

Checks: the bits between the last node and the next byte boundary are zero in every row of every ROM. The
whole bytes after that are never read; in three US levels (12, 23, 29) some hold stale bits. After the last row
the stream is zero up to the 16-byte rounded size. Level 28 has a code table but no bitmap (the game then
loads the table and does not use it).

## Links

Each decoded piece links to the assets it refers to: object models `t/3/N` (displayList NULL), the level's model
table `t/4/L` (displayList 1/2), tasks `t/20/N`, particle textures `t/0/N`, sky textures `tex/N`, preloaded
textures `tex/N` (gLevelAssetLists), the sky data of the set, and the other pieces of the level. Links to level
pieces that a level does not have (a header's link to a placement table the level lacks, the shared
header/geometry links) are optional and dropped silently. A missing required target is dropped with a warning.
Known cases, the same on US, EU and debug:

- Levels 17 and 62 have bank 0x0B spawn files of level models (displayList 1 and 2) but no level model table
  (bank 0x04) and no level header: the spawns cannot load in those levels. They are leftover data.
- Level 28 has a code table (`5/57`) without its bitmap (`5/56`); see above.

No decoded field of these banks holds a `CharacterType` (characters come from the scripts and the level setup
code), so no level data links to `t/1/N`. TriggerZone data1-3 are per zone type and not decoded per type yet;
none of the handlers read so far uses them as a character type.

## Versions

- **US, EU**: identical layouts. The `.data` tables (gSkyTextureSets, gLevelAssetLists) come from the linker map
  on US and from `versions.ts` on EU (found by shape; see [containers.md](containers.md)).
- **Debug (Oct 2000)**: same banks and layouts except `LevelHeader`: it has no `unk11`, so taskCount, unk13 and
  hasCameraLimit are at 0x11-0x13 and 0x14-0x15 are pad (its taskCount at 0x11 equals every level's task list
  length).
- **ECTS (Aug 2000)**, prototype only (no C exists; layouts from ROM evidence, [proto.md](proto.md)): every bank
  is one higher (the extra bank `before00`), which `asset.bank` takes care of. `LevelHeader` is the debug layout
  without its last byte (0x4B bytes, no `assetList`, so there is no `gLevelAssetLists` either). `SpawnPoint` is
  0x10 bytes: s16 pos, s16 cameraEye, tilt, facing, doorWalkTime and a pad byte (no unk14, no link). Placement
  index 0 holds 0x24-byte records in levels 11, 19 and 23 (format `placement0`): each one the x, y, z (s16) of
  one of the level's aim points, and a flag of 1; what read them is unknown. The sky bank has
  9 files (US 7); `gSkyTextureSets` still has 7 sets. Every other layout is the retail one.
- **gGroupedObjectDefaults**: EU's table equals US's. The debug table (0x8007B930) has 113 records, 112 of them
  equal to the US record at the same index; the ECTS table (0x800892F0) has 104, 102 equal. A shape search alone
  puts the debug table one record lower (`.data` + 0x20834), where the zero word before it passes as a record:
  this was the address before, and every grouped spawn's defaults were then off by one model id.

## Open questions

- `LevelHeader.unk4`/`pad20`/`pad22` and `CamPose.pad6` hold data that no US code reads. The debug and ECTS builds may
  read them.
- The meaning of TriggerZone data1-3 per zone type, and of `unk*` fields, beyond what the readers above show.
- Placement index 7: written by the tools for 10 levels with identical contents, read by nothing.
