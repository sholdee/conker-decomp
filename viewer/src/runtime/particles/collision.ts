// The floor probes of the particle code: the CollisionHit an effect keeps, the probe with the cached-triangle fast path,
// and the triangle helpers the marks are laid with. The level's triangles come from the host (ParticleHost.floorUnder).
// docs/formats/runtime.md, "Particles".
//
// src: src/game/Collision/Probe/probe.c (collision_probeFloorSet0, collision_probeFloorSurfABSet0Cached,
//      collision_probeFloorWithSet3Cached, collision_retestCachedFloor)
// src: src/game/Math/MathUtil/mathutil.c (math_getTriEdges, math_vec3Cross, math_vec3Normalize)

import type { ParticleHost, Vec3 } from './objects.ts';

const f = Math.fround;

/** CollisionTri: three s16 vertices, x y z each. */
export type CollisionTri = number[];

/** What the particle code keeps of a CollisionHit (include/structs.h). */
export interface FloorHit {
  height: number;
  /** The triangle of the last hit or miss (valid with flags & 4); null where none was ever set. */
  tri: CollisionTri | null;
  /** 1 solid, 2 the height is within the probe's limit, 4 tri is valid. */
  flags: number;
  /** The collision set of the hit: 1 the level mesh (the only set the playback has). */
  source: number;
}

/** A CollisionHit with flags 0 (effect_newEffectObj without a hit: the first probe searches). */
export const newFloorHit = (): FloorHit => ({ height: -10000, tri: null, flags: 0, source: 0 });

/**
 * collision_getTriHeightAt (groundquery.s, hand-written): the height of the triangle's plane at (x, z), or null when
 * (x, z) is outside its ground plan (or the triangle has none).
 */
export function triHeightAt(x: number, z: number, t: CollisionTri): number | null {
  const ax = t[0], az = t[2], bx = t[3], bz = t[5], cx = t[6], cz = t[8];
  const d = (bz - cz) * (ax - cx) + (cx - bx) * (az - cz);
  if (!d) return null;
  const u = ((bz - cz) * (x - cx) + (cx - bx) * (z - cz)) / d;
  const v = ((cz - az) * (x - cx) + (ax - cx) * (z - cz)) / d;
  if (u < 0 || v < 0 || u + v > 1) return null;
  return f(u * t[1] + v * t[4] + (1 - u - v) * t[7]);
}

/**
 * The cached floor probes the particles use (collision_probeFloorSurfABSet0Cached, collision_probeFloorWithSet3Cached)
 * on the level mesh: returns whether a floor lies between `bottom` and pos.y, and updates `hit` as the C does.
 * - collision_retestCachedFloor: with a valid triangle (flags & 4) over whose ground plan the point lies, only that
 *   triangle is measured: a hit when its height is within [bottom, pos.y], else a miss without a search.
 * - Otherwise collision_probeFloorSet0: the highest triangle at or below pos.y (ParticleHost.floorUnder) becomes the
 *   cached triangle (flags |= 7, source 1), and it is a hit when it is not below `bottom`. Without one the height is
 *   -10000 and the old triangle stays.
 * The object surface sets (A, B) and collision set 3 are not in the playback: their hits are never found.
 */
export function probeFloor(host: ParticleHost, pos: Vec3, bottom: number, hit: FloorHit): boolean {
  if (hit.flags & 4 && hit.tri) {
    const h = triHeightAt(pos[0], pos[2], hit.tri);
    if (h !== null) {
      if (bottom <= h && h <= pos[1]) {
        hit.height = h;
        hit.flags |= 2;
        return true;
      }
      return false;
    }
  }
  if (pos[1] < bottom) {
    hit.flags &= ~2;
    return false;
  }
  const c = host.floorUnder(pos);
  if (!c) {
    hit.height = -10000;
    hit.flags &= ~2;
    return false;
  }
  hit.height = f(c.height);
  hit.tri = c.tri.slice();
  hit.flags |= 7;
  hit.source = 1;
  if (bottom <= hit.height) {
    hit.flags |= 2;
    return true;
  }
  // collision_probeFloorSet0 keeps flag 2 as it was here; the merge in collision_probeFloorSurfABSet0 clears it.
  hit.flags &= ~2;
  return false;
}

const cross = (a: Vec3, b: Vec3): Vec3 => [f(f(a[1] * b[2]) - f(a[2] * b[1])), f(f(a[2] * b[0]) - f(a[0] * b[2])), f(f(a[0] * b[1]) - f(a[1] * b[0]))];

/**
 * math_getTriEdges: edge = v0 - v1, normal = edge x (v2 - v1), binormal = edge x normal. Null for a degenerate triangle
 * (two equal vertices) or no triangle.
 */
export function triEdges(t: CollisionTri | null): { binormal: Vec3; edge: Vec3; normal: Vec3 } | null {
  if (!t) return null;
  const same = (i: number, j: number) => t[i * 3] === t[j * 3] && t[i * 3 + 1] === t[j * 3 + 1] && t[i * 3 + 2] === t[j * 3 + 2];
  if (same(0, 1) || same(0, 2) || same(1, 2)) return null;
  const edge: Vec3 = [f(t[0] - t[3]), f(t[1] - t[4]), f(t[2] - t[5])];
  const edge1: Vec3 = [f(t[6] - t[3]), f(t[7] - t[4]), f(t[8] - t[5])];
  const normal = cross(edge, edge1);
  return { binormal: cross(edge, normal), edge, normal };
}

/** math_vec3Normalize: the vector times 1 / sqrtf(length squared); null for a zero vector. */
export function normalize(v: Vec3): Vec3 | null {
  const sq = f(f(f(v[0] * v[0]) + f(v[1] * v[1])) + f(v[2] * v[2]));
  if (sq === 0) return null;
  const inv = f(1 / f(Math.sqrt(sq)));
  return [f(inv * v[0]), f(inv * v[1]), f(inv * v[2])];
}
