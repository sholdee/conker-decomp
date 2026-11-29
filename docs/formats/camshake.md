# Camera shake tables (bank 0x1B)

Decoder: `viewer/src/formats/camshake/index.ts`. Format `camshake`. Source:
`src/game/Camera/ViewMatrix/viewmatrix.c`.

`camera_loadShakeTables` loads four files: `gCameraShakeTables[i] = rom_loadPath(&size, 2, 0x1B, i)` and
`gCameraShakeLengths[i] = size / sizeof(CamOffset)`. Each file is an array of
`CamOffset {Vec3f pos; Vec3f rot;}` (0x18 bytes, `include/structs.h`), one per frame.

`camera_startShake(camera, index)` starts table `index`. While `camera->DoingDeltas` is 2 and
`camera->mv->SniperState` is nonzero (`camera_buildViewMatrix`), each frame adds the entry at `DeltaCurrentIndex` to the camera:
`rot.x` → `DeltaRoll`, `rot.y` → `DeltaPitch`, `rot.z` → `DeltaYaw`, `pos.x/y/z` → `DeltaX/Y/Z`.
`camera_updateShake` steps `DeltaCurrentIndex` (a `u8`) by `gFrameTicks` and stops at the table length.
Without a shake the deltas decay by 8% a frame.

## Views and exports

A line chart of the six channels over the frames (each channel can be hidden) and the table. Exports:
JSON, CSV.

## Versions

Four files on every ROM (debug: bank 0x1C, ECTS: bank 0x1D), every byte covered, every table at most
256 frames (the `u8` index).

## Which code starts each table

`camera_startShake` has five calls, all in `src/game/Actor/ActorActions/actoractions.c` (a relocation scan of every
object of the US build, `viewer/scripts/triage/xref.ts ../conker/build camera_startShake`, finds no other; nothing else
writes `Camera.DeltaPlaying`):

| table | started by |
|---|---|
| 0 | `actor_runPending`, action 0x23 (`collision_applyRayHit` type 8); `actor_updateContextB`, Z (reload) while `SniperState` is set |
| 1 | `actor_runPending`, actions 0x18 and 0x41 (`actor_fireShot` 6), 0x14 and 0x3F (`actor_fireShot` 2 and 0x12), 0x24 (`collision_applyRayHit` type 7) |
| 2, 3 | nothing: loaded, never started |

The decoder gives the list as `startedBy`, and the view shows it.
