// The point lights that follow something: a world object that sways or swings (light callbacks 7, 73-75 and 80-85),
// a swinging lamp particle (17, 18, 51-54), the two swinging lamp models (19) and the disco ball zone (type 22).
// runtime/pointlights.ts runs them with the other light effects; docs/formats/runtime.md, "Lights".
//
// src: src/game/Lighting/LevelLights/levellights.c (light_cbMounted, light_cbSwingOnObjectByLevel, light_cbSwingOnObject, the lamp callbacks)
// src: src/game/Effects/Light/light.c:light_createMounted, light_updateMounted, light_updateSwing, light_placeSwing
// src: src/game/Prop/PropUpdates/propupdates.c:prop_sway, prop_swingHinge (the objects' rotations)
// src: src/game/Effects/LampParticle/lampparticle.c, src/game/Effects/SwingingLamp/swinginglamp.c
// src: src/game/Level/ZoneSpawn/zonespawn.c:level_spawnDiscoBallZone, src/game/Effects/RaySpinner/rayspinner.c
// src: src/game/Collision/RayWorld/rayworld.s:collision_castRayWorld (the triangle test, collision_testRayMapTri)

import { LIGHT_ATTACH } from '../gen/lighttables.ts';
import { mathCos, mathSin, sinf } from './gamemath.ts';
import type { GameRandom } from './random.ts';

export type Vec3 = [number, number, number];

const f = Math.fround;
const TWO_PI = f(6.2831855);
/** f32 to s16: trunc.w.s, then the low half (a PointLight coordinate). */
export const toS16 = (x: number) => (Math.trunc(x) << 16) >> 16;
/** f32 to u8 the way IDO stores it: trunc.w.s, then the low byte. */
export const toU8 = (x: number) => Math.trunc(x) & 0xff;

/** math_wrapRadians. src: src/game/Math/MathUtil/mathutil.c */
export function wrapRadians(a: number): number {
  let v = f(a);
  while (TWO_PI < v) v = f(v - TWO_PI);
  while (v < 0) v = f(v + TWO_PI);
  return v;
}

/** math_randomFloat: the low 16 bits of the next math_random value times 1/65535. src: src/game/Math/Rand64/rand64.s */
export const randomFloat = (rng: GameRandom) => f((rng.next() & 0xffff) * f(1.5259022e-5));

/**
 * math_mtxRotateRPYF(x, y, z) in degrees (src/game/Math/MtxRotateRPYF/mtxrotaterpyf.s): the three rows of the rotation.
 * Rows (row vectors, as math_transformPoint takes them): (cy cz, cy sz, -sy), (sx sy cz - cx sz, sx sy sz + cx cz, sx cy),
 * (cx sy cz + sx sz, cx sy sz - sx cz, cx cy).
 */
export function rotateRPY(x: number, y: number, z: number): [Vec3, Vec3, Vec3] {
  const d2r = f(0.017453292);
  const ax = f(x * d2r);
  const ay = f(y * d2r);
  const az = f(z * d2r);
  const cx = mathCos(ax), sx = mathSin(ax);
  const cy = mathCos(ay), sy = mathSin(ay);
  const cz = mathCos(az), sz = mathSin(az);
  const sxsy = f(sx * sy);
  const cxsy = f(cx * sy);
  return [
    [f(cy * cz), f(cy * sz), -sy],
    [f(f(sxsy * cz) - f(cx * sz)), f(f(sxsy * sz) + f(cx * cz)), f(sx * cy)],
    [f(f(cxsy * cz) + f(sx * sz)), f(f(cxsy * sz) - f(sx * cz)), f(cx * cy)],
  ];
}

/**
 * math_transformPoint of (x, y, z) by the rows `m` and the translation `t`: (x m0 + y m1) + (z m2 + t), in the order
 * of the f32 adds of src/game/Math/TransformPoint/transformpoint.s.
 */
export function transformPoint(m: [Vec3, Vec3, Vec3], t: Vec3, x: number, y: number, z: number): Vec3 {
  const out: Vec3 = [0, 0, 0];
  for (let k = 0; k < 3; k++) out[k] = f(f(f(m[0][k] * x) + f(m[1][k] * y)) + f(f(m[2][k] * z) + t[k]));
  return out;
}

// ---- world objects ---------------------------------------------------------------------------------------------------

/** A world object (db_Object_array) that a light follows. */
export interface LightObject {
  /** WorldObject.unique_id. */
  id: number;
  /** The index in db_Object_array (the ungrouped list, then the grouped list). */
  index: number;
  /** WorldObject x, y, z (s16). */
  pos: Vec3;
  /** WorldObject t, u, v at spawn (degrees). */
  rot: Vec3;
  /** The moveProc of its behaviour ('' for none). */
  moveProc: string;
  /** WorldObject.moveData.word (the spawn's data word). */
  data: number;
  /** WorldObject.state bit 2: updated every frame; else only while some view draws it (gfx_flagObjectUpdates). */
  alwaysUpdates: boolean;
}

/** What the viewer runs of an object's moveProc (the rotation a light reads). */
export function objectMotion(o: LightObject): { ported: boolean; note: string } {
  if (o.moveProc === 'prop_sway')
    return { ported: true, note: `prop_sway: t and v swing by 16 degrees${o.alwaysUpdates ? '' : ' (the game updates it only while a view draws it; the viewer always)'}` };
  if (o.moveProc === 'prop_swingHinge') {
    const variant = o.data >>> 16;
    if (variant >= 10 && variant <= 13) return { ported: true, note: `prop_swingHinge variant ${variant}: v rocks on a sine of 10 degrees` };
    return { ported: true, note: `prop_swingHinge variant ${variant}: stays at its home rotation until triggered (no trigger is sent)` };
  }
  return { ported: false, note: `${o.moveProc || 'no moveProc'}: not ported, the object keeps its spawn rotation` };
}

/** The WorldObject fields the moveProcs change, and their work state (PropUpdateWork, WorldObject.touch, zero at spawn). */
export interface ObjectRecord {
  t: number;
  u: number;
  v: number;
  /** prop_sway: sway.phaseX, sway.phaseZ (touch + 4, + 8). prop_swingHinge 10-13: wobble.phase (touch + 8). */
  phaseX: number;
  phaseZ: number;
}

export const initialObject = (o: LightObject): ObjectRecord => ({ t: o.rot[0], u: o.rot[1], v: o.rot[2], phaseX: 0, phaseZ: 0 });

/** One frame of the object's moveProc (gfx_runObjectUpdates runs them before the effects update). */
export function stepObject(o: LightObject, r: ObjectRecord, frameTicks: number, rng: GameRandom) {
  const delta = f(frameTicks * 0.5); // gFrameDelta
  if (o.moveProc === 'prop_sway') {
    // src: propupdates.c:prop_sway
    r.t = f(f(sinf(r.phaseX)) * 16);
    r.v = f(f(sinf(r.phaseZ)) * 16);
    r.phaseX = wrapRadians(f(r.phaseX + f(f(0.07299999893) * delta)));
    r.phaseZ = wrapRadians(f(r.phaseZ + f(f(0.06499999762) * delta)));
    if (r.v === 0 && r.phaseZ === 0) {
      r.t = 7.5;
      r.v = 8;
    }
  } else if (o.moveProc === 'prop_swingHinge') {
    // src: propupdates.c:prop_swingHinge, the cases of moveData.word >> 16 that rock v on a sine (wobble.phase)
    const variant = o.data >>> 16;
    if (variant < 10 || variant > 13) return;
    if (variant === 10 || variant === 12) r.phaseZ = f(r.phaseZ + f(0.00999999977648));
    r.phaseZ = f(r.phaseZ + f(f(0.0399999991059) * frameTicks));
    if (variant <= 11) {
      r.v = f(f(sinf(r.phaseZ)) * 10);
      if (r.phaseZ > f(12.5663709641)) r.phaseZ = f(r.phaseZ - f(f(12.5663709641) * (((rng.next() >>> 0) & 4) + 1)));
    } else r.v = f(180.0 - f(f(sinf(r.phaseZ)) * 10)); // (computed in double: 180.0, not 180.0f)
  }
}

// ---- the ray cast --------------------------------------------------------------------------------------------------

/**
 * collision_castRayWorld against collision map 0 (the level mesh's triangles, 9 numbers each): the ray from `o` along
 * `d` (any length: the routine scales it to 65536 units), the nearest hit and its distance, with the routine's triangle
 * test (collision_testRayMapTri). Two differences from the routine, src/game/Collision/RayWorld/rayworld.s:
 * - It walks the quadtree cells of map 0 along the ray's ground plan and stops after the first cell that has a hit
 *   (`bnez s0` at .L150ACD0C), keeping the nearest hit of that cell's triangles. A triangle of that cell hit beyond
 *   the cell can then win over a nearer hit whose triangle is only in a later cell; the viewer takes the nearest hit of
 *   all of map 0.
 * - It then tests the objects of map 2 (collision_transformPropTris); the viewer leaves them out.
 */
export function castRayWorld(tris: Float32Array, o: Vec3, d: Vec3): { hit: Vec3; dist: number } | null {
  const len = f(Math.sqrt(f(f(f(d[0] * d[0]) + f(d[1] * d[1])) + f(d[2] * d[2]))));
  if (!len) return null;
  const s = f(65536 / len);
  const dx = f(d[0] * s), dy = f(d[1] * s), dz = f(d[2] * s);
  let best = f(65536 * 65536 * 65536);
  let out: Vec3 | null = null;
  for (let i = 0; i + 9 <= tris.length; i += 9) {
    const x0 = tris[i], y0 = tris[i + 1], z0 = tris[i + 2];
    const x1 = tris[i + 3], y1 = tris[i + 4], z1 = tris[i + 5];
    const x2 = tris[i + 6], y2 = tris[i + 7], z2 = tris[i + 8];
    const ax = f(x1 - x0), ay = f(y1 - y0), az = f(z1 - z0);
    const bx = f(x2 - x0), by = f(y2 - y0), bz = f(z2 - z0);
    const nx = f(f(ay * bz) - f(az * by));
    const ny = f(f(az * bx) - f(ax * bz));
    const nz = f(f(ax * by) - f(ay * bx));
    const dd = f(f(f(-f(nx * x0)) - f(ny * y0)) - f(nz * z0));
    const den = f(f(f(nx * dx) + f(ny * dy)) + f(nz * dz));
    if (den === 0) continue;
    const t = f(f(f(f(f(-f(nx * o[0])) - f(ny * o[1])) - f(nz * o[2])) - dd) / den);
    if (t < 0) continue;
    const hx = f(o[0] + f(t * dx)), hy = f(o[1] + f(t * dy)), hz = f(o[2] + f(t * dz));
    // the triangle's bounds (gCurMapTriXZBounds, gCurMapTriYBounds), one unit wider
    if (!(Math.min(x0, x1, x2) - 1 <= hx) || Math.max(x0, x1, x2) + 1 < hx) continue;
    if (!(Math.min(z0, z1, z2) - 1 <= hz) || Math.max(z0, z1, z2) + 1 < hz) continue;
    if (!(Math.min(y0, y1, y2) - 1 <= hy) || Math.max(y0, y1, y2) + 1 < hy) continue;
    const dist = f(Math.sqrt(f(f(f(f(hx - o[0]) ** 2) + f(f(hy - o[1]) ** 2)) + f(f(hz - o[2]) ** 2))));
    if (!(dist < best)) continue;
    // Inside: the component of the three edge cross products (edge x (hit - its start)) on the axis where the first
    // one is largest; all of one sign (none or all three negative).
    const c0: Vec3 = [f(f(ay * f(hz - z0)) - f(az * f(hy - y0))), f(f(az * f(hx - x0)) - f(ax * f(hz - z0))), f(f(ax * f(hy - y0)) - f(ay * f(hx - x0)))];
    const k = Math.abs(c0[0]) <= Math.abs(c0[1]) ? (Math.abs(c0[2]) <= Math.abs(c0[1]) ? 1 : 2) : Math.abs(c0[2]) <= Math.abs(c0[0]) ? 0 : 2;
    const comp = (sx: number, sy: number, sz: number, ex: number, ey: number, ez: number) => {
      const wx = f(hx - sx), wy = f(hy - sy), wz = f(hz - sz);
      return k === 0 ? f(f(ey * wz) - f(ez * wy)) : k === 1 ? f(f(ez * wx) - f(ex * wz)) : f(f(ex * wy) - f(ey * wx));
    };
    const c1 = comp(x1, y1, z1, f(x2 - x1), f(y2 - y1), f(z2 - z1));
    const c2 = comp(x2, y2, z2, f(x0 - x2), f(y0 - y2), f(z0 - z2));
    const neg = (c0[k] < 0 ? 1 : 0) + (c1 < 0 ? 1 : 0) + (c2 < 0 ? 1 : 0);
    if (neg !== 0 && neg !== 3) continue;
    best = dist;
    out = [hx, hy, hz];
  }
  return out ? { hit: out, dist: best } : null;
}

// ---- the effects ---------------------------------------------------------------------------------------------------

/** What makes a light follow something (LevelPointLight.attach). */
export type LightAttach =
  /** Callback 7 (light_createMounted): under the world object with id 249, at gLightMountOffset in its frame. */
  | { kind: 'mount'; object: number; offset: Vec3 }
  /** Callbacks 73-75 (particle_initLightSwingOnObject) and 80-85 (light_cbSwingOnObject): light_updateSwing. */
  | { kind: 'swing'; object: number; offset: number; scale: number; pivot: Vec3 }
  /** Callbacks 17, 18 and 51-54 (light_spawnLampParticle): a lamp of kind `lamp` swings at gLampPositions[lamp]. */
  | { kind: 'lamp'; lamp: number }
  /** Callback 19 (light_spawnSwingingLamps): where a ray down the first lamp model's swing meets the floor. */
  | { kind: 'swingLamp' }
  /** The disco ball zone (type 22): light `child` of six, where ray `child` of the spinning ball meets a wall. */
  | { kind: 'disco'; zone: number; child: number; position: Vec3; angularVelocity: Vec3; intensity: number };

/** The run-time state of a following light (part of pointlights.ts:LightFx). */
export type AttachFx =
  | { kind: 'mount'; object: number; offset: Vec3 }
  | { kind: 'swing'; object: number; offset: number; scale: number; pivot: Vec3 }
  | {
      kind: 'lamp'; pos: Vec3; sizeXZ: number; sizeY: number;
      /** LampSwing: out (the roll, degrees), amp, targetAmp, phase, speed, targetSpeed, timer, ampRate, speedRate. */
      out: number; amp: number; targetAmp: number; phase: number; speed: number; targetSpeed: number; timer: number; ampRate: number; speedRate: number;
    }
  | { kind: 'swingLamp'; phaseX: number; phaseZ: number; swingX: number; swingZ: number; height: number }
  | { kind: 'disco'; child: number; position: Vec3; rotation: Vec3; angularVelocity: Vec3; intensity: number };

/** The effect a following light gets at level start, drawing what its creator draws from the random generator. */
export function createAttachFx(a: LightAttach, rng: GameRandom, discoRotation?: Vec3): AttachFx {
  switch (a.kind) {
    case 'mount':
    case 'swing':
      return { ...a };
    case 'lamp': {
      // src: lampparticle.c:light_spawnLampParticle
      const size = LIGHT_ATTACH.lampSizes[a.lamp];
      const p = LIGHT_ATTACH.lampPositions[a.lamp];
      const amp = f(17.31599998);
      const speed = f(0.08799999952);
      return { kind: 'lamp', pos: [p[0], p[1], p[2]], sizeXZ: size, sizeY: size, out: 0, amp, targetAmp: amp, phase: f(randomFloat(rng) * f(6.283185482)), speed, targetSpeed: speed, timer: 0, ampRate: 0, speedRate: 0 };
    }
    case 'swingLamp':
      // src: swinginglamp.c:light_spawnSwingingLamps (LampData: height 226, no track, swing and phases 0)
      return { kind: 'swingLamp', phaseX: 0, phaseZ: 0, swingX: 0, swingZ: 0, height: 226 };
    case 'disco':
      return { kind: 'disco', child: a.child, position: [...a.position], rotation: [...(discoRotation ?? [0, 0, 0])], angularVelocity: [...a.angularVelocity], intensity: a.intensity };
  }
}

/**
 * level_spawnDiscoBallZone's random start rotation: three draws of ((math_random() * osGetCount()) & 0xFFFF) / 65535
 * * 360 degrees (osGetCount is the CPU clock: the viewer's own generator stands for the product, as for the lab).
 */
export function discoRotation(rng: GameRandom): Vec3 {
  const draw = () => f(f(f((rng.next() & 0xffff) * f(1.525902189e-5)) * 360));
  return [draw(), draw(), draw()];
}

/** The PointLight fields a following light changes. */
export interface AttachTarget {
  pos: Vec3;
  radius: number;
  disabled: boolean;
}

/** One game frame of a following light. `objects` are the world objects' records after this frame's moveProcs. */
export function stepAttachFx(fx: AttachFx, l: AttachTarget, frameTicks: number, objects: readonly ObjectRecord[], objectPos: (i: number) => Vec3, rayTris: Float32Array | undefined) {
  const delta = f(frameTicks * 0.5); // gFrameDelta
  switch (fx.kind) {
    case 'mount': {
      // src: light.c:light_updateMounted: math_mtxRotateRPYF(t, u, v), translated to the object, applied to (0, -415, 0)
      const o = objects[fx.object];
      const p = objectPos(fx.object);
      const q = transformPoint(rotateRPY(o.t, o.u, o.v), p, fx.offset[0], fx.offset[1], fx.offset[2]);
      l.pos = [toS16(q[0]), toS16(q[1]), toS16(q[2])];
      return;
    }
    case 'swing': {
      // src: light.c:light_updateSwing, light_placeSwing: (0, offset, 0) rotated by (t * scale, 0, v * scale) about the pivot
      const o = objects[fx.object];
      const q = transformPoint(rotateRPY(f(o.t * fx.scale), 0, f(o.v * fx.scale)), fx.pivot, 0, fx.offset, 0);
      l.pos = [toS16(q[0]), toS16(q[1]), toS16(q[2])];
      return;
    }
    case 'lamp': {
      // The lamp first (a model particle, object type 25, updates before the light effects, type 53, in the same list):
      // src: lampparticle.c:light_updateLampParticle
      fx.phase = wrapRadians(f(fx.phase + f(fx.speed * delta)));
      fx.out = f(f(sinf(fx.phase)) * fx.amp);
      if (fx.timer > 0) {
        fx.timer = f(fx.timer - delta);
        fx.speed = f(fx.speed + f(fx.speedRate * delta));
        fx.amp = f(fx.amp + f(fx.ampRate * delta));
      } else {
        fx.speed = f(fx.speed + f(f(fx.targetSpeed - fx.speed) * f(0.0234)));
        fx.amp = f(fx.amp + f(f(fx.targetAmp - fx.amp) * f(0.0234)));
      }
      // src: lampparticle.c:light_updateLampParticleLight: (0, -150, 0) in the lamp's frame (rolled by `out`, rows scaled
      // by sizeXZ, sizeY, sizeXZ)
      const m = rotateRPY(0, 0, fx.out);
      const s: Vec3 = [fx.sizeXZ, fx.sizeY, fx.sizeXZ];
      const q = transformPoint([m[0].map((x) => f(x * s[0])) as Vec3, m[1].map((x) => f(x * s[1])) as Vec3, m[2].map((x) => f(x * s[2])) as Vec3], fx.pos, 0, -150, 0);
      l.pos = [toS16(q[0]), toS16(q[1]), toS16(q[2])];
      return;
    }
    case 'swingLamp': {
      // The light first: the lamp models (object type 84) update after the light effects (type 53), so the light reads
      // the swing of the frame before. src: swinginglamp.c:light_updateLampLight
      const m = rotateRPY(fx.swingX, 0, fx.swingZ).map((r) => r.map((x) => f(x * f(0.157)))) as [Vec3, Vec3, Vec3];
      const end = transformPoint(m, [0, fx.height, 0], 0, -1108, 0);
      const hit = rayTris ? castRayWorld(rayTris, [0, fx.height, 0], [end[0], f(end[1] - fx.height), end[2]]) : null;
      const q = hit ? hit.hit : end;
      l.pos = [toS16(q[0]), toS16(q[1]), toS16(q[2])];
      l.disabled = false; // LampData.lightOn stays TRUE (message 0x1E toggles it)
      // src: swinginglamp.c:light_updateLampModel (update function 0 of the first lamp model)
      fx.phaseX = wrapRadians(f(fx.phaseX + f(f(0.0857) * delta)));
      fx.phaseZ = wrapRadians(f(fx.phaseZ + f(f(0.0783) * delta)));
      fx.swingX = f(f(sinf(fx.phaseX)) * f(7.1050005));
      fx.swingZ = f(f(sinf(fx.phaseZ)) * f(7.1050005));
      fx.height = 226; // light_updateLampHeight: no sequence track
      return;
    }
    case 'disco': {
      // src: rayspinner.c:effect_updateRaySpinner (flags bit 0 is set at spawn; messages 0x30/0x31 switch it)
      for (let k = 0; k < 3; k++) fx.rotation[k] = f(fx.rotation[k] + f(fx.angularVelocity[k] * delta));
      const m = rotateRPY(fx.rotation[0], fx.rotation[1], fx.rotation[2]);
      const d = LIGHT_ATTACH.rayDirections[fx.child];
      const target = transformPoint(m, [0, 0, 0], d[0], d[1], d[2]);
      const hit = rayTris ? castRayWorld(rayTris, fx.position, target) : null;
      if (hit) {
        l.disabled = false;
        l.pos = [toS16(hit.hit[0]), toS16(hit.hit[1]), toS16(hit.hit[2])];
        l.radius = toU8(f(fx.intensity * hit.dist));
      } else l.disabled = true;
      return;
    }
  }
}
