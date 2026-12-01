// The floor under an actor, for light_getAmbientAt's dimming (bits 5-6 of Actor.floorMaterial dim the ambient by a
// quarter each): which actors run the floor probe, and the material of the collision map 0 triangle under a point.
//
// src: src/game/Actor/ActorMotion/actormotion.c:actor_updateFloorAndWalls, src/game/Actor/Movement/movement.c
//      (actor_updatePlayer, gActorUpdateHandlers), src/game/Cutscene/Sequence/sequence.c:cutscene_applyObjectTrack,
//      src/game/Collision/Floor/floor.c:collision_findFloorCore, src/game/Collision/QuadTree/quadtree.c:collision_setFloorReach

/** The 9-numbers-a-triangle map with its material words (CollisionMap of types.ts). */
export interface FloorMap {
  triangles: Float32Array;
  materials: Uint32Array | null;
}

/**
 * The material word of the collision map 0 triangle under `pos`: of the triangles whose ground plan holds (x, z), the
 * highest at most `reach` above the position (gFloorQueryReach: floor.ts callers take runtime/lights.ts:floorReach).
 * The game's probe (collision_findFloorCore) also tests the objects of map 2; this takes map 0. 0 when no triangle is
 * under it.
 */
export function floorMaterialAt(map: FloorMap, pos: readonly number[], reach = 50): number {
  const t = map.triangles;
  const [x, y, z] = pos;
  let best = -Infinity;
  let material = 0;
  for (let i = 0, k = 0; i + 9 <= t.length; i += 9, k++) {
    const ax = t[i], az = t[i + 2], bx = t[i + 3], bz = t[i + 5], cx = t[i + 6], cz = t[i + 8];
    const d = (bz - cz) * (ax - cx) + (cx - bx) * (az - cz);
    if (!d) continue;
    const u = ((bz - cz) * (x - cx) + (cx - bx) * (z - cz)) / d;
    const v = ((cz - az) * (x - cx) + (ax - cx) * (z - cz)) / d;
    if (u < 0 || v < 0 || u + v > 1) continue;
    const fy = u * t[i + 1] + v * t[i + 4] + (1 - u - v) * t[i + 7];
    if (fy <= y + reach && fy > best) {
      best = fy;
      material = map.materials?.[k] ?? 0;
    }
  }
  return material;
}

/**
 * The highest collision map 0 triangle under (x, z) at or below the point's y, with its height there, or null: the pick of
 * collision_probeFloorSet0 (the highest candidate whose height is at most pos.y), on which the particle playback builds
 * the game's floor probes (runtime/particles/collision.ts:probeFloor). The game's probes also test the object surfaces
 * (map 2) and collision set 3; this takes map 0.
 * src: src/game/Collision/Probe/probe.c:collision_probeFloorSet0
 */
export function floorUnder(map: FloorMap, pos: readonly number[]): { height: number; tri: number[] } | null {
  const t = map.triangles;
  const [x, y, z] = pos;
  let best: { height: number; at: number } | null = null;
  for (let i = 0; i + 9 <= t.length; i += 9) {
    const ax = t[i], az = t[i + 2], bx = t[i + 3], bz = t[i + 5], cx = t[i + 6], cz = t[i + 8];
    const d = (bz - cz) * (ax - cx) + (cx - bx) * (az - cz);
    if (!d) continue;
    const u = ((bz - cz) * (x - cx) + (cx - bx) * (z - cz)) / d;
    const v = ((cz - az) * (x - cx) + (ax - cx) * (z - cz)) / d;
    if (u < 0 || v < 0 || u + v > 1) continue;
    const fy = u * t[i + 1] + v * t[i + 4] + (1 - u - v) * t[i + 7];
    if (fy <= y && (best === null || fy > best.height)) best = { height: fy, at: i };
  }
  return best && { height: best.height, tri: Array.from(t.subarray(best.at, best.at + 9)) };
}

/** enum ActorType values whose gActorUpdateHandlers entry reaches the floor probe (traced in the C). */
const PROBING_TYPES: Record<number, string> = {
  1: 'actor_updatePlayer (movement.c: collision_findFloorEx unless noshove & 0x8000)',
  2: 'actor_updateCommon -> actor_updatePhysics -> actor_updateFloorAndWalls',
  4: 'actor_updateProjectile -> actor_updateFloorAndWalls',
  12: 'actor_updatePathFollower -> actor_updatePhysics -> actor_updateFloorAndWalls',
  17: 'actor_updateCommon -> actor_updatePhysics -> actor_updateFloorAndWalls',
  33: 'actor_updateAnimProjectile -> actor_updateFloorAndWalls',
  // traced in the review of the light port (2026-11-29): these handlers reach the probe as well
  7: 'func_150B12FC (hoverupdates.c) -> actor_updatePhysics -> actor_updateFloorAndWalls',
  9: 'actor_updateFlyer (hoverupdates.c) -> actor_updatePhysics -> actor_updateFloorAndWalls',
  10: 'func_150B19E0 (hoverupdates.c) -> actor_updatePhysics -> actor_updateFloorAndWalls',
  19: 'func_150C3994 (sprayobjects.c) -> actor_updatePhysics -> actor_updateFloorAndWalls',
  20: 'func_150C3994 (sprayobjects.c) -> actor_updatePhysics -> actor_updateFloorAndWalls',
  21: 'player_updateFlying (flycontrol.c) -> actor_updatePhysics -> actor_updateFloorAndWalls',
  24: 'particle_updateRolling (sprayobjects.c) -> actor_updatePhysics -> actor_updateFloorAndWalls',
  26: 'effect_updatePushableActor (pushableactor.c) -> actor_updatePhysics -> actor_updateFloorAndWalls',
  32: 'effect_updateRideableActor (tintedobject.c) -> actor_updatePhysics -> actor_updateFloorAndWalls',
  38: 'particle_updateBomb (sprayobjects.c) -> actor_updateFloorAndWalls',
};

/**
 * Whether the game sets Actor.floorMaterial from a floor probe for an actor of enum ActorType `actorType`
 * (SpawnRecord.interaction_state) and Actor.noshove `objFlags` (SpawnRecord.objFlags). Actor.floorMaterial is 0 at
 * spawn (actor_clearSlot) and only collision_findFloorEx and collision_findFloorInRange write it: actor_updateFloorAndWalls
 * returns before the probe with noshove 0x8000 (no floor) or 0x200000 (a fixed floor height), actor_updatePlayer
 * skips it with 0x8000. The other update handlers do not reach the probe as far as traced: their actors are taken as not probing (labelled).
 */
export function floorProbe(actorType: number, objFlags: number): { runs: boolean; why: string } {
  const path = PROBING_TYPES[actorType];
  if (!path) return { runs: false, why: `Actor.type ${actorType}: its update handler is not known to probe the floor (not traced); floorMaterial taken as 0` };
  if (objFlags & 0x8000) return { runs: false, why: 'noshove 0x8000: no floor probe, floorMaterial stays 0' };
  if (actorType !== 1 && objFlags & 0x200000) return { runs: false, why: 'noshove 0x200000: a fixed floor height, no probe, floorMaterial stays 0' };
  return { runs: true, why: path };
}
