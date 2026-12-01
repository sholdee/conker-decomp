// Tracers: the bullet streaks of the cutscene command 0x1A (beam_spawnTracer). Each is an effect object of type 0x0B
// that flies from where it starts towards a point and is drawn as a textured quad facing the camera.
// docs/formats/runtime.md, "Particles".
//
// src: src/game/Beam/Tracer/tracer.c (beam_spawnTracer, beam_updateTracer, beam_drawTracer, gTracerRenderSetupDl)
// src: src/game/Cutscene/SeqEvents/seqevents.c:cutscene_handleEvent1 (0x1A)

import { mathAtan2, mathCos, mathSin } from '../gamemath.ts';
import type { Tracer, Vec3 } from './objects.ts';
import type { ParticleWorld } from './world.ts';

const f = Math.fround;
const s16 = (x: number) => (x << 16) >> 16;

/** OBJ_TYPE_0B. */
export const TRACER_TYPE = 0x0b;

/** The arguments of beam_spawnTracer that a mode-0 tracer uses. */
export interface TracerArgs {
  from: Vec3;
  to: Vec3;
  speed: number;
  stopDist: number;
  halfWidth: number;
  length: number;
  lifetime: number;
  texture: number;
  impactEffect: number;
  hitsObjects: number;
}

/**
 * beam_spawnTracer with mode 0 (no owner): a tracer (effect_newObject(OBJ_TYPE_0B, 0, 0x100, 1, 0xFF, 1): list 0, owner
 * 0xFF) at `from`, turned towards `to` (yaw math_atan2(-dx, -dz), pitch math_atan2(dy, the horizontal distance)), with
 * timer 1. The modes that fire from an owner's bone are not ported (they need an owner; mode 0 is the cutscene's).
 */
export function spawnTracer(w: ParticleWorld, a: TracerArgs): Tracer {
  const [x0, y0, z0] = a.from.map(f);
  const [x1, y1, z1] = a.to.map(f);
  const ddx = f(x1 - x0);
  const ddz = f(z1 - z0);
  return w.link<Tracer>({
    kind: 'tracer',
    type: TRACER_TYPE,
    list: 0,
    owner: 0xff,
    dead: false,
    serial: 0,
    lifetime: s16(a.lifetime),
    x: x0,
    y: y0,
    z: z0,
    yaw: mathAtan2(-ddx, -ddz),
    pitch: mathAtan2(f(y1 - y0), f(Math.sqrt(f(f(ddx * ddx) + f(ddz * ddz))))),
    dx: 0,
    dy: 0,
    dz: 0,
    targetX: x1,
    targetY: y1,
    targetZ: z1,
    stopDist: f(a.stopDist),
    speed: f(a.speed),
    halfWidth: f(a.halfWidth),
    length: f(a.length),
    impactEffect: a.impactEffect,
    hitsObjects: a.hitsObjects,
    mode: 0,
    timer: 1,
    texture: a.texture,
    drawn: 0,
  });
}

/**
 * The cutscene command 0x1A with unk4 not 1: beam_spawnTracer(0, the track's first path key, the track's state
 * (x, y + yOffset, z), speed 40, stopDist 0, halfWidth 8, length 60, lifetime 600, texture 0x23).
 */
export function cutsceneTracer(w: ParticleWorld, from: Vec3, to: Vec3): Tracer {
  return spawnTracer(w, { from, to, speed: 40, stopDist: 0, halfWidth: 8, length: 60, lifetime: 0x258, texture: 0x23, impactEffect: 0, hitsObjects: 0 });
}

/**
 * beam_updateTracer for a mode-0 tracer: the lifetime counts down (below 0 it goes); while the timer is above 0 the
 * direction is (0, 0, -1) turned by the pitch then the yaw (math_sin, math_cos), halved before the first draw, and the
 * tracer moves `speed * gFrameTicks` along it. With stopDist it stops at the target (and spawns its impact effect,
 * effect_spawnMaterialImpact, not ported: no ported spawn has one). The ray test against the objects (hitsObjects 1)
 * is not ported either. Returns true when the tracer ends.
 */
export function updateTracer(w: ParticleWorld, t: Tracer): boolean {
  t.lifetime = s16(t.lifetime - w.ticks);
  if (t.lifetime < 0) return true;
  if (t.mode !== 0) {
    w.notPorted('beam_updateTracer (mode 1)');
    return true;
  }
  if (t.timer > 0) {
    const fwdY = 0;
    const fwdZ = -1;
    let sinA = mathSin(t.pitch);
    let cosA = mathCos(t.pitch);
    const rx = f(fwdY * cosA);
    const ry = f(f(fwdY * cosA) - f(sinA * fwdZ));
    const rz = f(f(fwdY * sinA) + f(cosA * fwdZ));
    sinA = mathSin(t.yaw);
    cosA = mathCos(t.yaw);
    let vx = f(f(cosA * rx) + f(sinA * rz));
    let vy = ry;
    let vz = f(f(f(-sinA) * rx) + f(cosA * rz));
    const toTarget = () => f(Math.sqrt(f(f(f(f(t.targetX - t.x) * f(t.targetX - t.x)) + f(f(t.targetY - t.y) * f(t.targetY - t.y))) + f(f(t.targetZ - t.z) * f(t.targetZ - t.z)))));
    const dist = t.stopDist !== 0 ? toTarget() : 0;
    if (t.drawn === 0) {
      vx = f(vx * 0.5);
      vy = f(vy * 0.5);
      vz = f(vz * 0.5);
    }
    t.dx = vx;
    t.dy = vy;
    t.dz = vz;
    const len = f(t.speed * w.ticks);
    const step = dist < len && t.stopDist !== 0 ? dist : len;
    if (dist < len && t.stopDist !== 0) t.length = dist;
    vx = f(vx * step);
    vy = f(vy * step);
    vz = f(vz * step);
    t.x = f(t.x + vx);
    t.y = f(t.y + vy);
    t.z = f(t.z + vz);
    if (t.stopDist !== 0) {
      const left = toTarget();
      if (left < t.stopDist || dist < left) {
        if (t.impactEffect !== 0) w.notPorted('effect_spawnMaterialImpact');
        return true;
      }
      if (left < t.length) t.length = left;
    }
  }
  // beam_drawTracer sets `drawn` after the update of its first frame (the playback takes every tracer as drawn).
  t.drawn = 1;
  return false;
}

/**
 * beam_drawTracer's quad for a camera at `eye`: from the head (position + length * direction) to the position, each end
 * widened by halfWidth along (end - eye) x direction. Corners 0 and 1 at the head, 2 and 3 at the position; the texture
 * coordinates (texels, before the 0x2000 offset that the tile wraps away) are corner 0 (sMax, 0), 1 (sMax, tMax),
 * 2 (0, 0), 3 (0, tMax); triangles 0 1 3 and 0 3 2. Null when a side vector has length 0 (the C draws nothing then)
 * or the timer is not above 0.
 */
export function tracerQuad(t: Tracer, eye: Vec3): Vec3[] | null {
  if (t.timer <= 0) return null;
  const head: Vec3 = [f(t.x + f(t.length * t.dx)), f(t.y + f(t.length * t.dy)), f(t.z + f(t.length * t.dz))];
  const corners: Vec3[] = [];
  for (const p of [head, [t.x, t.y, t.z] as Vec3]) {
    const d0 = f(p[0] - eye[0]);
    const d1 = f(p[1] - eye[1]);
    const d2 = f(p[2] - eye[2]);
    let n0 = f(f(d1 * t.dz) - f(d2 * t.dy));
    let n1 = f(f(d2 * t.dx) - f(d0 * t.dz));
    let n2 = f(f(d0 * t.dy) - f(d1 * t.dx));
    const length = f(Math.sqrt(f(f(f(n0 * n0) + f(n1 * n1)) + f(n2 * n2))));
    if (length === 0) return null;
    const scale = f(t.halfWidth / length);
    n0 = f(n0 * scale);
    n1 = f(n1 * scale);
    n2 = f(n2 * scale);
    corners.push([f(p[0] + n0), f(p[1] + n1), f(p[2] + n2)], [f(p[0] - n0), f(p[1] - n1), f(p[2] - n2)]);
  }
  return corners;
}
