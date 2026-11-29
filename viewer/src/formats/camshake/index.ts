// Bank 0x1B: the camera shake tables. Four files; each is an array of CamOffset, one per frame.
//
// src: src/game/Camera/ViewMatrix/viewmatrix.c:camera_loadShakeTables - gCameraShakeTables[i] = rom_loadPath(&size,
//      2, 0x1B, i); gCameraShakeLengths[i] = size / sizeof(CamOffset)
// src: include/structs.h:CamOffset - { Vec3f pos; Vec3f rot; } (0x18 bytes)
// src: src/game/Camera/ViewMatrix/viewmatrix.c:camera_buildViewMatrix - while camera->DoingDeltas == 2 (and mv->SniperState) the
//      frame's rot.x/.y/.z are added to DeltaRoll/DeltaPitch/DeltaYaw and pos.x/.y/.z to DeltaX/DeltaY/DeltaZ;
//      camera_updateShake steps DeltaCurrentIndex (a u8) by gFrameTicks until it reaches the length.

import type { FormatModule } from '../../core/format.ts';
import { f32 } from '../../core/bytes.ts';
import { entryIndex, inBank } from '../datakit/bank.ts';
import { baseName, csvFile, jsonFile } from '../datakit/export.ts';

export interface CamOffset {
  pos: { x: number; y: number; z: number };
  rot: { x: number; y: number; z: number };
}

export interface CamShake {
  /** gCameraShakeTables index (camera_startShake's `index`). */
  index: number;
  frames: CamOffset[];
  /** The calls of camera_startShake that start this table (empty: no code starts it). */
  startedBy: string[];
}

// src: src/game/Actor/ActorActions/actoractions.c - the only callers of camera_startShake (a relocation scan of every
//      object of the US build finds these five calls and no other; nothing else writes Camera.DeltaPlaying):
//      actor_runPending (deferredActions & 2) and actor_updateContextB (Z with SniperState set).
export const SHAKE_CALLERS: Record<number, string[]> = {
  0: [
    'actor_runPending: action 0x23 (collision_applyRayHit type 8)',
    'actor_updateContextB: Z (reload) while SniperState is set',
  ],
  1: [
    'actor_runPending: actions 0x18 and 0x41 (actor_fireShot 6)',
    'actor_runPending: actions 0x14 (actor_fireShot 2) and 0x3F (actor_fireShot 0x12)',
    'actor_runPending: action 0x24 (collision_applyRayHit type 7)',
  ],
};

const SIZE = 0x18;

export const camshake: FormatModule<CamShake> = {
  id: 'camshake',
  label: 'Camera shake table (CamOffset[])',
  category: 'data',
  match: (a, ex) => inBank(a, ex, 0x1b, 1),
  describe: (a) => ({ label: `Camera shake tables · ${entryIndex(a)}`, name: `gCameraShakeTables[${entryIndex(a)}]` }),
  decode(b, a) {
    const n = Math.floor(b.length / SIZE);
    const frames: CamOffset[] = [];
    for (let i = 0; i < n; i++) {
      const o = i * SIZE;
      frames.push({
        pos: { x: f32(b, o), y: f32(b, o + 4), z: f32(b, o + 8) },
        rot: { x: f32(b, o + 12), y: f32(b, o + 16), z: f32(b, o + 20) },
      });
    }
    const warnings: string[] = [];
    if (b.length % SIZE) warnings.push(`${b.length % SIZE} bytes after the last CamOffset`);
    // DeltaCurrentIndex is a u8 (camera_updateShake), so frames past 255 are never reached.
    if (n > 256) warnings.push(`${n} frames; the u8 frame index reaches only 256`);
    return {
      value: { index: entryIndex(a), frames, startedBy: SHAKE_CALLERS[entryIndex(a)] ?? [] },
      covered: [{ start: 0, end: n * SIZE }],
      warnings: warnings.length ? warnings : undefined,
    };
  },
  exporters: [
    { id: 'json', label: 'JSON', run: (v, a) => [jsonFile(`${baseName(a)}_camshake.json`, v)] },
    {
      id: 'csv',
      label: 'CSV',
      run: (v, a) => [
        csvFile(
          `${baseName(a)}_camshake.csv`,
          v.frames.map((f, i) => ({ frame: i, x: f.pos.x, y: f.pos.y, z: f.pos.z, roll: f.rot.x, pitch: f.rot.y, yaw: f.rot.z })),
        ),
      ],
    },
  ],
};
