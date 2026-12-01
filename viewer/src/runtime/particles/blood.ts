// Blood sprays: the cutscene command 0x10 sprays blood from a point on an actor's bone (blood_sprayFromBone). The spray
// is splashes (motion trails) and steam particles of effect kind 0. docs/formats/runtime.md, "Particles".
//
// src: src/game/Effects/BloodSpray/bloodspray.c (gBloodBonePoints, blood_sprayFromBone)
// src: src/game/Effects/Blood/blood.c (blood_spray, blood_spawnTrail, blood_updateTrail, gBloodTrailEmitters)

import { BLOOD_BONE_POINTS } from '../../gen/particles.ts';
import type { BloodTrail, Vec3 } from './objects.ts';
import { emitDebrisDrop } from './blooddebris.ts';
import { transformOffset } from './dust.ts';
import { dirFromBinAngles } from './splash.ts';
import { spawnSplash, spawnSteamParticle } from './steam.ts';
import type { ParticleWorld } from './world.ts';

const f = Math.fround;

/**
 * blood_sprayFromBone(obj, type, owner, list): blood_spray from point `from` to point `to` of gBloodBonePoints[type],
 * both in the space of the entry's bone matrix, with a radius of 0.71 to 2.41 (one random float). `bones` are the
 * actor's matrices (row-major MtxF, ActorHost.actorBones); without them (or without the actor) nothing happens. The C
 * also skips an actor culled in every view (cullMask & 0xF == 0xF): the playback takes the actor as drawn.
 * Returns whether it sprayed.
 */
export function sprayFromBone(w: ParticleWorld, bones: Float32Array | null | undefined, type: number, owner: number, list: number): boolean {
  if (!bones) return false;
  const e = BLOOD_BONE_POINTS[type];
  if (!e || bones.length < (e[0] + 1) * 16) return false;
  const from = transformOffset([e[1], e[2], e[3]], bones, e[0] * 16);
  const to = transformOffset([e[4], e[5], e[6]], bones, e[0] * 16);
  bloodSpray(w, from, to, f(f(f(w.randomFloat() * 170) + 71) * f(0.01)), owner, list);
  return true;
}

/**
 * blood_spray: blood thrown from `from` towards `to`. 3 to 7 splashes (particle_spawnSplash, kind 0: 20 to 40 ticks, alpha
 * 100 to 200, half width 1.9 to 6.1, 3 to 5 point slots, no ground test), each at 0.201 to 0.819 of the way to `to`
 * plus a random direction of length `radius`; then 10 to 20 steam particles (particle_spawnSteamParticle, kind 0: 31 to
 * 82 ticks, alpha 155 to 255, size 50 to 100, gravity -0.302 to -0.155, no floor test), each at up to 0.2 of the way
 * plus a random direction. The random numbers in the C's order: for each splash, its share of the way, yaw, pitch,
 * gravity, life, alpha, half width and point count; for each steam particle its share, yaw, pitch, gravity, life, alpha
 * and size, then the particle's own.
 * Where the floor under `from` is collision set 3 (water) the C throws kind sprites instead (particle_spawnKindSprite):
 * the playback has no set 3, so it always takes the branch above.
 */
export function bloodSpray(w: ParticleWorld, from: Vec3, to: Vec3, radius: number, owner: number, list: number): void {
  const direction: Vec3 = [f(to[0] - from[0]), f(to[1] - from[1]), f(to[2] - from[2])];
  const along = (v: Vec3, scale: number): Vec3 => [f(v[0] + f(direction[0] * scale)), f(v[1] + f(direction[1] * scale)), f(v[2] + f(direction[2] * scale))];
  for (let count = (w.random() % 5) + 3; count > 0; count--) {
    const scale = f(f(f(w.randomFloat() * 618) + 201) * f(0.001000000047));
    const yaw = w.random() & 0xff;
    const pitch = (w.random() & 0x7f) - 0x3f;
    const offset = along(dirFromBinAngles(w, yaw, pitch, radius), scale);
    const speed = w.randomFloat();
    const randA = w.random();
    const life = w.random();
    const width = w.randomFloat();
    const items = (w.random() % 3) + 3;
    spawnSplash(w, from, offset, f(speed * f(1.013000011)), (randA % 21) + 20, (life % 101) + 100, f(f(width * f(4.200000286)) + f(1.899999976)), items, 0, 1, 1, 0, 0, null, 16, 15, 0, owner, list);
  }
  for (let count = (w.random() % 11) + 10; count > 0; count--) {
    const scale = f(f(w.randomFloat() * 200) * f(0.001000000047));
    const yaw = w.random() & 0xff;
    const pitch = (w.random() & 0x7f) - 0x3f;
    const spread = along(dirFromBinAngles(w, yaw, pitch, radius), scale);
    const speed = w.randomFloat();
    const randA = w.random();
    const randB = w.random();
    const size = f(f(w.randomFloat() * 50) + 50);
    spawnSteamParticle(w, from, spread, 0, f(f(speed * f(0.1469999999)) + f(-0.302000016)), (randA % 52) + 31, (randB % 101) + 155, size, 0, 1, 1, 0, null, 1, 0, owner, list);
  }
}

/** BloodTrail.flags (blood.c). */
export const BLOOD_TRAIL = { LIFETIME: 1, SKIP_FRAME: 2, CALLBACK: 4 } as const;

/** BloodTrailDesc (include/effects.h): what blood_spawnTrail copies into the trail. */
export type BloodTrailDesc = Pick<BloodTrail, 'point' | 'radius' | 'rate' | 'lifetime' | 'flags' | 'emitter' | 'callback'>;

/**
 * blood_spawnTrail: a blood trail (type 0x2A) that follows `desc.point` (the same array: it sees every move of the
 * followed object), starting from where the point is now and skipping its first update's drops.
 */
export function spawnBloodTrail(w: ParticleWorld, desc: BloodTrailDesc, owner: number, list: number): BloodTrail {
  return w.link<BloodTrail>({
    kind: 'bloodTrail',
    type: 0x2a,
    list,
    owner,
    dead: false,
    serial: 0,
    ...desc,
    flags: desc.flags | BLOOD_TRAIL.SKIP_FRAME,
    previous: [desc.point[0], desc.point[1], desc.point[2]],
    inverseDiameter: f(1 / f(desc.radius + desc.radius)),
    accumulator: 0,
    size: 0,
  });
}

/**
 * blood_updateTrail: unless it skips this update, the accumulator grows by (1 + distance / diameter) * gFrameDelta *
 * rate, where distance is how far the point moved since the last update (at most 7). For each whole unit above 1 it
 * emits a drop through gBloodTrailEmitters[emitter] at a random point of the move (fraction), offset by a random amount
 * in [-radius, radius] on each axis, with the move (previous minus current). Then the point becomes the previous one,
 * and with flag 1 the lifetime counts down (the trail ends below 0). The random numbers for each drop: the fraction, the
 * x, y and z offsets, then the emitter's. The owner callback (flag 4, effect_isBloodTrailOwnerActive) and the emitters
 * other than 1 (blood_emitDebrisDrop) are counted, not run. Returns true when the trail ends.
 */
export function updateBloodTrail(w: ParticleWorld, t: BloodTrail): boolean {
  const pos: Vec3 = [t.point[0], t.point[1], t.point[2]];
  if (t.flags & BLOOD_TRAIL.CALLBACK && t.callback !== -1) w.notPorted(`gBloodTrailCallbacks[${t.callback}]`);
  if (t.flags & BLOOD_TRAIL.SKIP_FRAME) t.flags &= ~BLOOD_TRAIL.SKIP_FRAME;
  else {
    const dx = f(t.previous[0] - pos[0]);
    const dy = f(t.previous[1] - pos[1]);
    const dz = f(t.previous[2] - pos[2]);
    const distance = f(Math.sqrt(f(f(f(dx * dx) + f(dy * dy)) + f(dz * dz))));
    const scale = f(f(t.inverseDiameter * distance) + 1);
    t.accumulator = f(t.accumulator + f(f(scale * w.delta) * t.rate));
    if (t.accumulator > 7) t.accumulator = 7;
    while (t.accumulator > 1) {
      const diameter = f(t.radius + t.radius);
      const fraction = w.randomFloat();
      // every gBloodTrailEmitters entry is a function (0 is the empty blood_emitNoTrailDrop)
      const rx = w.randomFloat();
      const ry = w.randomFloat();
      const x = f(f(f(pos[0] + f(dx * fraction)) + t.radius) - f(rx * diameter));
      const y = f(f(f(pos[1] + f(dy * fraction)) + t.radius) - f(ry * diameter));
      const z = f(f(f(pos[2] + f(dz * fraction)) + t.radius) - f(w.randomFloat() * diameter));
      if (t.emitter === 1) emitDebrisDrop(w, x, y, z, dx, dy, dz, t);
      else if (t.emitter !== 0) w.notPorted(`gBloodTrailEmitters[${t.emitter}]`);
      t.accumulator = f(t.accumulator - 1);
    }
  }
  t.previous = pos;
  if (t.flags & BLOOD_TRAIL.LIFETIME) {
    t.lifetime = s16(t.lifetime - w.ticks);
    if (t.lifetime < 0) return true;
  }
  return false;
}

const s16 = (x: number) => (x << 16) >> 16;
