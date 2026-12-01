// Blood debris: model particles thrown out of a point, each trailing blood drops until it lands or starts to fade
// (blood_spawnDebris). docs/formats/runtime.md, "Particles".
//
// src: src/game/Effects/BloodDebris/blooddebris.c (blood_spawnDebris, blood_dropDebrisTrail, blood_onDebrisFloorHit,
//      blood_emitDebrisDrop, blood_destroyDebris)
// src: src/game/Cutscene/SeqEvents/seqevents.c:cutscene_handleEvent2 (commands 0x4D and 0x4E)

import type { BloodTrail, DebrisData, ModelParticle, Vec3 } from './objects.ts';
import { MODEL_DESTROY, MODEL_FLOOR, MODEL_MATRIX, MODEL_UPDATE, MODEL_UPDATE2, newModelParticle, type ModelSpawn } from './model.ts';
import { spawnBloodTrail } from './blood.ts';
import { spawnDragFadeSprite } from './blast.ts';
import type { ParticleWorld } from './world.ts';

const f = Math.fround;
const s16 = (x: number) => (x << 16) >> 16;

/** gParticleModelIds index of the debris pieces. */
export const BLOOD_DEBRIS_MODEL = 0x1b;

/** DebrisEmitter (include/effects.h): the ranges of blood_spawnDebris. The angles are binary (0 to 255). */
export interface DebrisEmitter {
  /** s16. */
  count: number;
  pos: Vec3;
  /** s16. */
  lifetime: number;
  /** The pieces start within this distance of pos. */
  radius: number;
  yawBase: number;
  yawRange: number;
  pitchBase: number;
  pitchRange: number;
  speedBase: number;
  speedRange: number;
  /** Mode 0 only. */
  velYBase: number;
  velYRange: number;
  /** Modes 2 and 3. */
  dir: Vec3;
  sizeBase: number;
  sizeRange: number;
  gravityBase: number;
  gravityRange: number;
  spinBase: number;
  spinRange: number;
  landPuffs: number;
  landPuffFlag: number;
  landPuffLifeBase: number;
  landPuffLifeRange: number;
}

/**
 * blood_spawnDebris (US flags 0x21E9: floor probe, gravity, move, spin, lifetime, fade): `count` pieces of particle model
 * 0x1B, each at a random point within `radius` of pos along a random yaw and pitch, with the velocity of `mode` (0: a
 * horizontal speed along the yaw and a separate vel.y; 1: a speed along the direction; 2: dir; 3: dir times a speed), a
 * random size (sizeXZ = sizeY, radius 30 times it), gravity and spin about x and z. They move by particle_movePhysics
 * (update function 1), drop their trail below 32 ticks (blood_dropDebrisTrail, 5), land by blood_onDebrisFloorHit (4)
 * and fade over their last 32 ticks by 7 a tick. Each takes a blood trail (blood_spawnTrail: radius 15 times the size,
 * rate 0.358, emitter 1, blood_emitDebrisDrop) that follows its position.
 * The random numbers for each piece: yaw, pitch, distance, the mode's (mode 0: speed, vel.y; 1 and 3: speed), size,
 * gravity, the x spin, the z spin.
 */
export function spawnDebris(w: ParticleWorld, e: DebrisEmitter, mode: number, owner: number, list: number): ModelParticle[] {
  const out: ModelParticle[] = [];
  let count = s16(e.count);
  const spawn: ModelSpawn = {
    radius: 0,
    elasticity: f(0.200000003),
    sizeXZ: 0,
    sizeY: 0,
    rot: [0, 0, 0],
    scale: [1, 1, 1],
    pos: [0, 0, 0],
    vel: [0, 0, 0],
    rotVel: [0, 0, 0],
    gravity: 0,
    flags: 0x21e9,
    lifetime: s16(e.lifetime),
    model: BLOOD_DEBRIS_MODEL,
    variant: 0,
    alpha: 0xff,
    updateFn: MODEL_UPDATE.PHYSICS,
    update2Fn: MODEL_UPDATE2.DROP_DEBRIS_TRAIL,
    floorHitFn: MODEL_FLOOR.DEBRIS,
    destroyFn: MODEL_DESTROY.DEBRIS,
    matrixFn: MODEL_MATRIX.SCALED,
    drawFn: -1,
    lightMode: 0,
    fadeStart: 32,
    fadeRate: 7,
  };
  while (count-- !== 0) {
    // u8 angles: random % (range + 1) + base
    const yaw = ((w.random() % (e.yawRange + 1)) + e.yawBase) & 0xff;
    const pitch = ((w.random() % (e.pitchRange + 1)) + e.pitchBase) & 0xff;
    // math_cosBinAngleMasked is a cosine, so cos(a - 64) is sin(a)
    const sinYaw = w.cosBin(yaw - 64);
    const cosYaw = w.cosBin(yaw);
    const sinPitch = w.cosBin(pitch - 64);
    const cosPitch = w.cosBin(pitch);
    const dist = f(w.randomFloat() * e.radius);
    spawn.pos = [
      f(e.pos[0] + f(f(dist * cosPitch) * sinYaw)),
      f(e.pos[1] - f(dist * sinPitch)),
      f(e.pos[2] + f(f(dist * cosPitch) * cosYaw)),
    ];
    switch (mode) {
      case 0: {
        const speed = f(f(w.randomFloat() * e.speedRange) + e.speedBase);
        const velY = f(f(w.randomFloat() * e.velYRange) + e.velYBase);
        spawn.vel = [f(speed * sinYaw), velY, f(speed * cosYaw)];
        break;
      }
      case 1: {
        const speed = f(f(w.randomFloat() * e.speedRange) + e.speedBase);
        spawn.vel = [f(f(speed * cosPitch) * sinYaw), f(-speed * sinPitch), f(f(speed * cosPitch) * cosYaw)];
        break;
      }
      case 2:
        spawn.vel = [e.dir[0], e.dir[1], e.dir[2]];
        break;
      case 3: {
        const speed = f(f(w.randomFloat() * e.speedRange) + e.speedBase);
        spawn.vel = [f(e.dir[0] * speed), f(e.dir[1] * speed), f(e.dir[2] * speed)];
        break;
      }
    }
    const size = f(f(w.randomFloat() * e.sizeRange) + e.sizeBase);
    spawn.sizeXZ = spawn.sizeY = size;
    spawn.radius = f(size * 30);
    spawn.gravity = f(f(w.randomFloat() * e.gravityRange) + e.gravityBase);
    spawn.rotVel = [f(f(w.randomFloat() * e.spinRange) + e.spinBase), 0, 0];
    spawn.rotVel[2] = f(f(w.randomFloat() * e.spinRange) + e.spinBase);
    const p = newModelParticle(w, spawn, 0, 0, owner, list);
    if (!p) continue;
    const data: DebrisData = {
      stopSpeed: -18,
      trail: null,
      landPuffs: e.landPuffs,
      landPuffFlag: e.landPuffFlag,
      landPuffLifeBase: e.landPuffLifeBase,
      landPuffLifeRange: e.landPuffLifeRange,
    };
    p.debris = data;
    // BloodTrailDesc18: blood_spawnTrail copies 0x1C bytes, so mode and callback are stack bytes; flags 0 leaves both unused.
    const trail = spawnBloodTrail(w, { point: p.pos, radius: f(15 * spawn.sizeY), lifetime: 300, flags: 0, emitter: 1, rate: f(0.3580000103), callback: -1 }, owner, list);
    data.trail = trail;
    if (trail) trail.size = size;
    out.push(p);
  }
  return out;
}

/** blood_dropDebrisTrail (second update function 5): below 32 ticks the piece drops its blood trail. */
export function dropDebrisTrail(w: ParticleWorld, p: ModelParticle): boolean {
  const d = p.debris!;
  if (p.lifetime < 32 && d.trail) {
    w.destroy(d.trail);
    d.trail = null;
  }
  return true;
}

/**
 * blood_onDebrisFloorHit (floor function 4): the piece sits on the floor (y = floor + radius) and drops its trail. Landing
 * slower than stopSpeed (vel.y above -18) stops it: no more floor probe, gravity, spin or move, no velocity, at most 32
 * ticks left. A faster landing bounces it: vel.x, vel.z and the spins times the elasticity (0.2), vel.y reversed times
 * it. The landing puffs (particle_scatterChannelParticles) are counted, not run: no cutscene event asks for them.
 */
export function onDebrisFloorHit(w: ParticleWorld, p: ModelParticle, prev: Vec3, floorY: number): boolean {
  void prev;
  const d = p.debris!;
  p.pos[1] = f(p.radius + floorY);
  if (d.trail) {
    w.destroy(d.trail);
    d.trail = null;
  }
  if (d.stopSpeed < p.vel[1]) {
    p.flags &= ~(7 | 8 | 0x40 | 0x20);
    p.vel[0] = p.vel[1] = p.vel[2] = 0;
    if (p.lifetime > 32) p.lifetime = 32;
    if (d.landPuffs) w.notPorted('particle_scatterChannelParticles');
  } else {
    const e = p.elasticity;
    p.vel[0] = f(p.vel[0] * e);
    p.vel[1] = f(-p.vel[1] * e);
    p.vel[2] = f(p.vel[2] * e);
    for (let i = 0; i < 3; i++) p.rotVel[i] = f(p.rotVel[i] * e);
  }
  return true;
}

/** blood_destroyDebris (destroy function 1): the blood trail goes with the piece. */
export function destroyDebris(w: ParticleWorld, p: ModelParticle): void {
  const d = p.debris;
  if (d?.trail) {
    w.destroy(d.trail);
    d.trail = null;
  }
}

/**
 * blood_emitDebrisDrop (gBloodTrailEmitters[1]): one drag-fade sprite (particle_spawnDragFadeSprite, no drag) at (x, y, z)
 * with the velocity -(dx, dy, dz) * gFrameDeltaInv * (0.16 to 0.326), (dx, dy, dz) being the previous minus the current
 * point: it goes the piece's way at about a quarter of its speed, so it falls behind. Gravity -0.6 to -0.009, size 400
 * to 900 times the piece's size, 15 to 35 ticks, alpha 100 to 200, fading over the last 15 ticks and darkening over the
 * last 20, colour (86, 39, 0). The random numbers: the speed, the gravity, the size, the timer, the alpha, then the
 * sprite's two flip bits.
 */
export function emitDebrisDrop(w: ParticleWorld, x: number, y: number, z: number, dx: number, dy: number, dz: number, t: BloodTrail): void {
  const size = t.size;
  let speed = w.randomFloat();
  const dt = f(1 / w.delta);
  speed = f(f(speed * 166) + 160);
  speed = f(speed * f(0.001000000047));
  const vel: Vec3 = [f(f(-dx * dt) * speed), f(f(-dy * dt) * speed), f(f(-dz * dt) * speed)];
  const gravity = w.randomFloat();
  const sizeR = w.randomFloat();
  const timer = w.random();
  spawnDragFadeSprite(
    w,
    [x, y, z],
    [0, 0, 0],
    vel,
    1,
    f(f(f(gravity * 591) + -600) * f(0.001000000047)),
    f(f(f(sizeR * 500) + 400) * size),
    (timer % 21) + 15,
    (w.random() % 101) + 100,
    15,
    20,
    0,
    -1,
    86,
    39,
    0,
    t.owner,
    t.list,
  );
}

/**
 * The debris of cutscene_handleEvent2: command 0x4D, 5 to 9 pieces within 4.7 of pos, yaw -7 to 38, pitched up by 20 to
 * 52 binary degrees, speed 24.8 to 40.3, size 0.267 to 0.51, gravity -2.041, spin -3 to 3 degrees a tick; command 0x4E,
 * 6 to 11 pieces within 151.5, all round, pitched up by 24 to 64, speed 15.1 to 40.3, size 0.388 to 0.631, gravity -1.02,
 * spin -4 to 4. Both 90 ticks, mode 1, no landing puffs. The count's random number comes first.
 */
export function cutsceneBloodDebris(w: ParticleWorld, command: number, pos: Vec3, owner: number, list: number): ModelParticle[] {
  const e: DebrisEmitter =
    command === 0x4d
      ? {
          count: (w.random() % 5) + 5, pos, lifetime: 0x5a, radius: f(4.700000286), yawBase: -7, yawRange: 0x2d, pitchBase: -0x34, pitchRange: 0x20,
          speedBase: f(24.80000114), speedRange: 15.5, velYBase: 0, velYRange: 0, dir: [0, 0, 0], sizeBase: f(0.2670000196), sizeRange: f(0.2430000156),
          gravityBase: f(-2.041000128), gravityRange: 0, spinBase: -3, spinRange: 6, landPuffs: 0, landPuffFlag: 0, landPuffLifeBase: 0x32, landPuffLifeRange: 0x19,
        }
      : {
          count: (w.random() % 6) + 6, pos, lifetime: 0x5a, radius: 151.5, yawBase: 0, yawRange: 0xff, pitchBase: -0x40, pitchRange: 0x28,
          speedBase: f(15.10000038), speedRange: f(25.20000076), velYBase: 0, velYRange: 0, dir: [0, 0, 0], sizeBase: f(0.3880000114), sizeRange: f(0.2430000156),
          gravityBase: f(-1.0200001), gravityRange: 0, spinBase: -4, spinRange: 8, landPuffs: 0, landPuffFlag: 0, landPuffLifeBase: 0x32, landPuffLifeRange: 0x19,
        };
  return spawnDebris(w, e, 1, owner, list);
}
