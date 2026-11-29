# Spawn records, spawn paths and model sound tables (banks 0x0E, 0x10, 0x12)

Decoder: `viewer/src/formats/spawn/` (`decode.ts`, `index.ts`). Formats `spawnrecords`, `spawnpaths`,
`spawnsounds`. Source: `src/game/Level/SpawnTable/spawntable.c`.

## How the game builds the spawn table

`level_loadSpawnTable(levelId)` allocates `gSpawnRecords`, reads the *base* records from the debugger
segment (`D_1A33F0..D_1A34E0`, or `D_1A34E0..compressed_ROM_START` for the multiplayer levels), and
appends the level's own records from bank 0x0E with `rom_loadPathInto(..., 2, 0xE, levelId)`.
`gSpawnFirstCount` is the number of base records. The first `gPlayerCount` records are then rewritten
for the players (type, position and angle from `movement_obj`). The base records are not part of this
format (they are in the debugger segment).

## Bank 0x0E: `SpawnRecord[]`, one file per level

`include/structs.h:SpawnRecord`, 0x30 bytes. Field names as in the header:

| offset | field | notes |
|---|---|---|
| 0x00 | `u16 flags` | |
| 0x02 | `u8 removed` | 1: `collision_trySpawnRecord` does not spawn it. `script_spawnActor` clears it and spawns the record on a task's request |
| 0x03 | `u8 interaction_state` | first `Actor.type` (`enum ActorType`) |
| 0x04 | `u8 type` | model id, `enum CharacterType` (0xFF = none) |
| 0x05 | `u8 unk5` | 0 in every file |
| 0x06 | `s16 x, y, z` | position |
| 0x0C | `u8 angle` | high byte of the facing angle (×360/256 = degrees) |
| 0x0D | `u8 intelwalk` | |
| 0x0E | `u8 unkE` | low nibble: starting energy; 0x80: no fall damage |
| 0x0F | `u8 turnRate` | |
| 0x10 | `u8 unk10` | |
| 0x11 | `u8 family` | |
| 0x12 | `u8 unk12` | |
| 0x13 | `u8 attachedObject` | packed `Actor.attachedObject` |
| 0x14 | `s16 unk14` | |
| 0x16 | `u8 pad16[2]` | 0 in every file |
| 0x18 | `s32 objFlags` | copied to the object's `noshove` |
| 0x1C | `u8 nearRangeDefault`, `u8 sightRange` | |
| 0x1E | `u8 pad1E[2]` | 0 in every file |
| 0x20 | `f32 xz_scale`, `f32 y_scale` | |
| 0x28 | `u8 unique_id` | the script id: `script_spawnActor(id)` finds the record by it (`collision_findSpawnById`); 0 gets a free id at load |
| 0x29 | `u8 partSet` | 1-based `enum PartSetId`, 0 = none |
| 0x2A | `u16 cullRadius`, `u16 cullDistance` | |
| 0x2E | `u8 keepTime`, `u8 maxLights` | |

The file is a whole number of records (`size / sizeof(SpawnRecord)`); every byte is covered. Empty
levels have an empty file.

## Bank 0x10: spawn paths, one file per level

`level_allocSpawnPaths(levelId)` loads `rom_loadPathTo(&table, 2, 0x10, levelId)`. The file starts with
one `PathTableEntry {s32 offset; s32 count;}` (spawntable.c) per *level* record of bank 0x0E, in order.
For level record `i`, an entry with `offset != 0` gives `gSpawnPathCounts[gSpawnFirstCount + i] = count`
and `gSpawnPaths[...] = table + offset`. The table length is not stored: the decoder uses the record
count of bank 0x0E (on every ROM the first path starts right after the table, at `records * 8`).

A path is `count` `PathPoint {s16 x, y, z; u16 param;}` (`include/structs.h`): point 0 is the centre of
the path's area (`param` = radius / 8), the next points are waypoints (`param` = speed). Several records
may share one path (the same offset). The file is zero-padded to 16 bytes. The decoder counts as padding
only the zero run after the last referenced byte, when it is shorter than 16 bytes and ends at the file end.
It reports any other unreferenced range (zero or not) as a warning. On the local ROMs no such range exists.

## Bank 0x12: model sound tables, one file per model type

`level_collectSpawnModelTypes` loads `rom_loadPathTo(&data, 2, 0x12, id)` for each distinct record type
below 0xBB, into `gSpawnModelData[n]`. The index is the model type (`enum CharacterType`). Each file is
an array of `u32` sound commands. `event_resolveSoundCommand`
(`src/game/Event/TimedEvent/timedevent.c`) uses it: an event sound id (bits 0-14 of the event's command)
of 2000 or more is replaced by entry `id - 2000` of the actor's table. An entry of 0 plays nothing.

| bits | meaning |
|---|---|
| 0-14 | sound id |
| 16-20 | number of random variants (`sound_pickVariant`) |
| 21 | skip while the actor's sound is playing. The test runs on the event's own word before the lookup, so this bit has no effect in an entry |
| 24-31 | play chance: plays when it is ≥ a random byte. Only checked when bits 16-31 are not all zero |

When the event's own word has flags (bit 21 or bits 24-31), only the entry's low 24 bits are used.

## Views and exports

The records view plots the records top-down (X right, Z down) coloured by model type, with a heading
tick and the bank 0x10 waypoint routes, and lists every field. The paths view plots centres, area
circles and routes. Exports: JSON, CSV, and OBJ (points for records, line strips for routes).

## Versions

All four ROMs decode with full coverage and no warnings (69 + 69 + 17 files). ECTS keeps these banks at
0x0F, 0x11 and 0x13.

## Open questions

- `removed` is 1 in most records of the files (861 of 962 on US). It seems to mean "spawned only when a
  task asks" (`script_spawnActor` clears it). Not confirmed at run time.
- `flags`, `unk10`, `unk12`, `unk14`, `family`, `intelwalk` meanings beyond the header notes.
- The heading tick assumes angle 0 faces +Z and grows towards +X; not checked against the movement code.
- The base records in the debugger segment (`D_1A33F0`) are not decoded here.
