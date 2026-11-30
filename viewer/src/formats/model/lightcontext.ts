// What runtime/lights.ts:levelLightSetup needs besides the light zones: the level's world objects as level_spawnObjects
// puts them in db_Object_array (for the lights that hang under one) and collision map 0 (for the lights that cast a
// ray). The level geometry view (model/runtime.ts) and the assembled level (level/assemble.ts) use the same context.
//
// src: src/game/Level/LevelObjects/levelobjects.c:level_spawnObjects (bank 0x0B, then bank 0x0C entry 2)
// src: src/game/Collision/QuadTree/quadtree.c:collision_addDlTris (collision map 0 is level display list 0's triangles)

import type { Explorer } from '../../core/explorer.ts';
import { OBJECT_BEHAVIORS } from '../../gen/levelscene.ts';
import type { LightContext, LightObject } from '../../runtime/lights.ts';
import { levelDataTables } from '../leveldata/datatables.ts';
import { collectDlTris } from '../leveldata/quadtree.ts';
import { newParts, readObjectSpawns, spawnsSetStateBit2, type ObjectSpawn } from '../leveldata/structs.ts';
import { levelModelBytes } from '../modelasset/index.ts';

const unpacked = (ex: Explorer, path: [number, ...number[]]): Uint8Array | undefined => {
  const a = ex.retailAsset(path);
  if (!a) return undefined;
  try {
    return ex.unpacked(a);
  } catch {
    return undefined;
  }
};

/** The world objects with a unique_id in the spawn record (an id of 0 gets a free one at load, never one a light names). */
function lightObjects(ex: Explorer, level: number): LightObject[] {
  const ungrouped = unpacked(ex, [0x0b, level]);
  const grouped = unpacked(ex, [0x0c, level, 2]);
  const spawns: ObjectSpawn[] = [];
  try {
    if (ungrouped) spawns.push(...readObjectSpawns(ungrouped, newParts(), 'ObjectSpawn'));
    if (grouped) spawns.push(...readObjectSpawns(grouped, newParts(), 'grouped ObjectSpawn', { defaults: levelDataTables(ex).groupedObjectDefaults, stateBit2: ungrouped ? spawnsSetStateBit2(ungrouped) : false }));
  } catch {
    return [];
  }
  const out: LightObject[] = [];
  spawns.forEach((s, index) => {
    if (!s.id) return;
    const moveProc = s.behaviorIndex !== null ? (OBJECT_BEHAVIORS[s.behaviorIndex]?.moveProc ?? '') : s.behaviorFunc ? `0x${s.behaviorFunc.toString(16)}` : '';
    out.push({ id: s.id, index, pos: [s.x, s.y, s.z], rot: [s.rotX, s.rotY, s.rotZ], moveProc, data: s.data >>> 0, alwaysUpdates: ((s.state ?? 0) & 4) !== 0 });
  });
  return out;
}

/** Collision map 0 of the level: the triangles of level display list 0, 9 numbers each. */
function mapTris(ex: Explorer, level: number): Float32Array | undefined {
  const geo = unpacked(ex, [0x04, level]);
  const model = geo ? levelModelBytes(geo, 0) : null;
  if (!model || model.length < 0x28) return undefined;
  const tris = collectDlTris(model);
  const out = new Float32Array(tris.length * 9);
  tris.forEach((t, i) => t.v.forEach((v, k) => out.set(v, i * 9 + k * 3)));
  return out;
}

export function levelLightContext(ex: Explorer, level: number): LightContext {
  return ex.memo(`lights:context:${level}`, () => ({ level, objects: lightObjects(ex, level), rayTris: () => mapTris(ex, level) }));
}
