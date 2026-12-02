// Model particles: the effect objects of types 0x19 and 0x48 (particle_newModelParticle) that draw a particle model (a
// bank 09 model, gParticleModelIds) at their own position, rotation and size: debris, for example. Their update runs an
// update function, counts the lifetime down and fades the alpha. docs/formats/runtime.md, "Particles".
//
// src: src/game/Particle/ModelParticle/modelparticle.c (particle_newModelParticleWithFloor, particle_updateModelParticle,
//      particle_movePhysics, particle_moveBallistic, particle_buildScaledMatrix, particle_buildUniformMatrix,
//      gModelParticleUpdateFuncs, gModelParticleUpdate2Funcs, gModelParticleFloorFuncs, gModelParticleDestroyFuncs,
//      gModelParticleMatrixFuncs)
// src: src/game/Math/MathUtil/mathutil.c (math_mtxRotScaleXZ, math_mtxRotScaleAxes)
// src: src/game/Particle/BurstConfigs/burstconfigs.c (particle_spawnDebrisBurst, particle_spawnGrowFade, particle_updateGrowFade)
// src: src/game/Cutscene/EventEffects/eventeffects.c (cutscene_spawnDebrisBurst, cutscene_spawnTrackEffect,
//      cutscene_updateTrackEffect)
// src: src/game/Particle/Droplets/droplets.c (gModelParticleUpdate2Funcs 2, 3, 4: droplets.ts)

import type { ModelParticle, TrackStateView, Vec3 } from './objects.ts';
import { newFloorHit, probeFloor } from './collision.ts';
import { destroyDebris, dropDebrisTrail, onDebrisFloorHit } from './blooddebris.ts';
import { dropletUpdate2 } from './droplets.ts';
import { inWorldBounds } from './dust.ts';
import { dirFromBinAngles } from './splash.ts';
import type { ParticleWorld } from './world.ts';
import { rotateRPY } from '../../formats/level/transforms.ts';

const f = Math.fround;
const s16 = (x: number) => (x << 16) >> 16;

/** ModelParticle.flags (modelparticle.c) that the ported code reads. */
export const MODEL = {
  /** Counts `lifetime` down by gFrameTicks; it dies below 0. */
  LIFETIME: 0x80,
  /** Drawn lit (G_LIGHTING) with point lights picked at its position (math_emitPointLights). */
  LIT: 0x800,
  /** particle_movePhysics: probe the floor (1, 2 or 4; flags & 7), test the walls (4). */
  FLOOR: 0x1,
  WALLS: 0x4,
  /** particle_movePhysics: gravity on vel.y, then the move, then the spin. */
  GRAVITY: 0x8,
  /** Squash and stretch after a fast hit (gModelParticleSquashFuncs). */
  SQUASH: 0x10,
  MOVE: 0x20,
  SPIN: 0x40,
  /** The point lights' direction (geometry mode 0x400000). */
  LIGHT_DIR: 0x1000,
  /** The alpha falls to lifetime * fadeRate below fadeStart. */
  FADE: 0x2000,
  /** Type 0x48 instead of 0x19. */
  TYPE_48: 0x4000,
  /** No world bounds test. */
  NO_BOUNDS: 0x80000,
} as const;

/** gModelParticleUpdateFuncs, gModelParticleUpdate2Funcs, gModelParticleFloorFuncs, gModelParticleDestroyFuncs and
 *  gModelParticleMatrixFuncs indices that the playback ports. */
export const MODEL_UPDATE = { PHYSICS: 1, BALLISTIC: 8, GROW_FADE: 15, TRACK: 0x15 } as const;
export const MODEL_UPDATE2 = { SPLASH: 2, DIE_BELOW_FLOOR: 3, FADE_IN: 4, DROP_DEBRIS_TRAIL: 5 } as const;
export const MODEL_FLOOR = { DEBRIS: 4 } as const;
export const MODEL_DESTROY = { DEBRIS: 1 } as const;
export const MODEL_MATRIX = { SCALED: 0, UNIFORM: 2 } as const;

/** gModelParticleCount's limit: particle_newModelParticleWithFloor makes none while more than 300 are live. */
export const MAX_MODEL_PARTICLES = 300;

/** ParticleSpawn (include/effects.h): the template of a model particle. */
export type ModelSpawn = Omit<ModelParticle, 'kind' | 'type' | 'list' | 'owner' | 'dead' | 'serial' | 'speed' | 'maxLights' | 'lightMask' | 'floor' | 'hitFlags'>;

/** The live model particles (gModelParticleCount). */
export function modelParticleCount(w: ParticleWorld): number {
  let n = 0;
  for (const l of w.lists) for (const t of [0x19, 0x48]) for (const o of l[t]) if (!o.dead) n++;
  return n;
}

/**
 * particle_newModelParticle: a model particle of type 0x48 (flag 0x4000) or 0x19 with a copy of the template, its speed
 * |vel| and no floor; null while more than 300 are live. (The C also fails when the model does not load: the playback
 * takes every particle model as loaded.)
 */
export function newModelParticle(w: ParticleWorld, spawn: ModelSpawn, maxLights: number, lightMask: number, owner: number, list: number): ModelParticle | null {
  if (modelParticleCount(w) > MAX_MODEL_PARTICLES) return null;
  const v = spawn.vel;
  return w.link<ModelParticle>({
    ...structuredClone(spawn),
    kind: 'model',
    type: spawn.flags & MODEL.TYPE_48 ? 0x48 : 0x19,
    list,
    owner,
    dead: false,
    serial: 0,
    speed: f(Math.sqrt(f(f(f(v[0] * v[0]) + f(v[1] * v[1])) + f(v[2] * v[2])))),
    maxLights,
    lightMask,
    floor: newFloorHit(),
    hitFlags: 0,
  });
}

/**
 * particle_movePhysics (update function 1): with flag 8, vel.y += gravity * dt; with 0x20, pos += vel * dt; with 0x40,
 * rot += rotVel * dt. With any of flags 7 it probes the floor (collision_probeFloorSurfABSet0Cached on the particle's
 * own CollisionHit) from the new x and z at the old height down to y - radius. A hit on the level mesh sets hitFlags 1
 * and runs the floor handler with the old position and the floor height; a handler that returns false ends the
 * particle. The wall test (flag 4, collision_resolveActorWalls) and the squash's speed (flag 0x10) are counted, not run:
 * no ported spawn sets them. The playback has no collision set 3, so the set 3 handlers never run.
 */
export function movePhysics(w: ParticleWorld, p: ModelParticle): boolean {
  const dt = w.delta;
  const prev: Vec3 = [p.pos[0], p.pos[1], p.pos[2]];
  if (p.flags & MODEL.GRAVITY) p.vel[1] = f(p.vel[1] + f(p.gravity * dt));
  if (p.flags & MODEL.MOVE) for (let i = 0; i < 3; i++) p.pos[i] = f(p.pos[i] + f(p.vel[i] * dt));
  if (p.flags & MODEL.SPIN) for (let i = 0; i < 3; i++) p.rot[i] = f(p.rot[i] + f(p.rotVel[i] * dt));
  if (!(p.flags & 7)) return true;
  const test: Vec3 = [p.pos[0], prev[1], p.pos[2]];
  if (probeFloor(w.host, test, f(p.pos[1] - p.radius), p.floor)) {
    if (p.floor.source === 1 || (p.floor.source === 2 && p.floor.flags & 1)) {
      p.hitFlags |= 1;
      if (p.flags & MODEL.SQUASH) w.notPorted('particle_movePhysics (squash)');
      if (p.floorHitFn !== 0 && !modelFloorHit(w, p, prev, p.floor.height)) return false;
    }
  }
  if (p.flags & MODEL.WALLS) w.notPorted('collision_resolveActorWalls');
  return true;
}

/** gModelParticleFloorFuncs[floorHitFn] with the position before the move and the floor height: false ends the particle. */
function modelFloorHit(w: ParticleWorld, p: ModelParticle, prev: Vec3, floorY: number): boolean {
  if (p.floorHitFn === MODEL_FLOOR.DEBRIS) return onDebrisFloorHit(w, p, prev, floorY);
  w.notPorted(`gModelParticleFloorFuncs[${p.floorHitFn}]`);
  return true;
}

/** gModelParticleUpdate2Funcs[update2Fn]: false ends the particle. */
function modelUpdate2(w: ParticleWorld, p: ModelParticle): boolean {
  if (p.update2Fn === MODEL_UPDATE2.DROP_DEBRIS_TRAIL) return dropDebrisTrail(w, p);
  if (p.update2Fn >= MODEL_UPDATE2.SPLASH && p.update2Fn <= MODEL_UPDATE2.FADE_IN) return dropletUpdate2(w, p);
  w.notPorted(`gModelParticleUpdate2Funcs[${p.update2Fn}]`);
  return true;
}

/** particle_moveBallistic (update function 8): y moves by vel.y * dt + gravity * dt * dt / 2, then vel.y and the spin. */
export function moveBallistic(w: ParticleWorld, p: ModelParticle): boolean {
  const dt = w.delta;
  p.pos[0] = f(p.pos[0] + f(p.vel[0] * dt));
  p.pos[1] = f(p.pos[1] + f(f(p.vel[1] * dt) + f(f(f(p.gravity * dt) * dt) * 0.5)));
  p.pos[2] = f(p.pos[2] + f(p.vel[2] * dt));
  p.vel[1] = f(p.vel[1] + f(p.gravity * dt));
  for (let i = 0; i < 3; i++) p.rot[i] = f(p.rot[i] + f(p.rotVel[i] * dt));
  return true;
}

/**
 * particle_updateModelParticle: the update function (the squash function instead, with flag 0x10 after a fast hit: not
 * ported, counted), then the second update function, then (flag 0x80) the lifetime by gFrameTicks, then (flag 0x2000)
 * the fade below fadeStart, then the world bounds (unless flag 0x80000). A dying particle runs its destroy function.
 * Returns true when the particle dies.
 */
export function updateModelParticle(w: ParticleWorld, p: ModelParticle): boolean {
  let dead = false;
  p.flags &= ~0x200000;
  if (p.flags & MODEL.SQUASH && p.hitFlags & 0x18) w.notPorted('gModelParticleSquashFuncs[0]');
  else if (p.updateFn !== 0) {
    if (p.updateFn === MODEL_UPDATE.PHYSICS) dead = !movePhysics(w, p);
    else if (p.updateFn === MODEL_UPDATE.BALLISTIC) dead = !moveBallistic(w, p);
    else if (p.updateFn === MODEL_UPDATE.GROW_FADE) dead = !updateGrowFade(w, p);
    else if (p.updateFn === MODEL_UPDATE.TRACK) dead = !updateTrackEffect(w, p);
    else w.notPorted(`gModelParticleUpdateFuncs[${p.updateFn}]`);
  }
  if (p.update2Fn !== 0 && !dead) dead = !modelUpdate2(w, p);
  if (p.flags & MODEL.LIFETIME && !dead) {
    p.lifetime = s16(p.lifetime - w.ticks);
    if (p.lifetime < 0) dead = true;
  }
  if (p.flags & MODEL.FADE && !dead && p.lifetime < p.fadeStart) {
    const a = p.lifetime * p.fadeRate;
    if (a < p.alpha) p.alpha = a & 0xff;
  }
  if (!dead && !(p.flags & MODEL.NO_BOUNDS)) dead = !inWorldBounds(p.pos);
  if (dead && p.destroyFn !== 0) {
    if (p.destroyFn === MODEL_DESTROY.DEBRIS) destroyDebris(w, p);
    else w.notPorted(`gModelParticleDestroyFuncs[${p.destroyFn}]`);
  }
  return dead;
}

/**
 * gModelParticleMatrixFuncs[matrixFn] for the draw, as a row-major MtxF (points are row vectors: three.js reads it with
 * Matrix4.fromArray), the rotation math_mtxRotateRPYF of `rot` in degrees at `pos`:
 * - particle_buildScaledMatrix (0: math_mtxRotScaleAxes): column c times scale[c], rows 0 and 2 times sizeXZ and row 1
 *   times sizeY;
 * - particle_buildUniformMatrix (2: math_mtxRotScaleXZ): rows 0 and 2 times sizeXZ and row 1 times sizeY.
 * Null for a matrix function that is not ported.
 */
export function modelParticleMatrix(p: ModelParticle): number[] | null {
  if (p.matrixFn !== MODEL_MATRIX.UNIFORM && p.matrixFn !== MODEL_MATRIX.SCALED) return null;
  const m = rotateRPY(p.rot[0], p.rot[1], p.rot[2]);
  const s = p.matrixFn === MODEL_MATRIX.SCALED ? p.scale : [1, 1, 1];
  for (let c = 0; c < 3; c++) {
    m[c] *= s[c] * p.sizeXZ;
    m[4 + c] *= s[c] * p.sizeY;
    m[8 + c] *= s[c] * p.sizeXZ;
  }
  m[12] = p.pos[0];
  m[13] = p.pos[1];
  m[14] = p.pos[2];
  return m;
}

/** DebrisBurst and AngleRange (include/effects.h): the ranges of a burst of model pieces. */
export interface DebrisBurst {
  countBase: number;
  countRange: number;
  pos: Vec3;
  yawBase: number;
  yawRange: number;
  pitchBase: number;
  pitchRange: number;
  speedBase: number;
  speedRange: number;
  gravityBase: number;
  gravityRange: number;
  lifeBase: number;
  lifeRange: number;
  /** Times the variant's scale. */
  scaleBase: number;
  scaleRange: number;
  /** rotVel.x and rotVel.z are random in [-spin, spin]. */
  spin: number;
}

/**
 * particle_spawnDebrisBurst (US): countBase + random % (countRange + 1) pieces (particle_newModelParticle, three point
 * lights, mask 0xFF), each with a random yaw and pitch (binary angles), `radius` out from `pos` that way and moving that
 * way at a random speed, a random rotation (0 to 360 degrees on each axis) and spin, gravity, lifetime, and a random
 * entry of the variant tables for its model and size. Ballistic (update function 8), lit, fading over the last 12 ticks
 * by 21 a tick; `flag100000` (the C's arg5) adds flag 0x100000 (keep the model loaded).
 * The random numbers: the count, then for each piece yaw, pitch, the three rotations, speed, the two spins, gravity,
 * lifetime, variant, size.
 */
export function spawnDebrisBurst(
  w: ParticleWorld,
  c: DebrisBurst,
  variantIds: readonly number[],
  variantScales: readonly number[],
  radius: number,
  flag100000: number,
  owner: number,
  list: number,
): ModelParticle[] {
  const out: ModelParticle[] = [];
  const spawn: ModelSpawn = {
    radius: 1,
    elasticity: 1,
    sizeXZ: 0,
    sizeY: 0,
    rot: [0, 0, 0],
    scale: [1, 1, 1],
    pos: [0, 0, 0],
    vel: [0, 0, 0],
    rotVel: [0, 0, 0],
    gravity: 0,
    flags: (flag100000 ? 0x100000 : 0) | 0x29e8,
    lifetime: 0,
    model: 0,
    variant: 0,
    alpha: 0xff,
    updateFn: MODEL_UPDATE.BALLISTIC,
    update2Fn: 0,
    floorHitFn: 0,
    destroyFn: 0,
    matrixFn: MODEL_MATRIX.UNIFORM,
    drawFn: -1,
    lightMode: 0,
    fadeStart: 12,
    fadeRate: 21,
  };
  let count = (w.random() % (c.countRange + 1)) + c.countBase;
  while (count !== 0) {
    const yaw = s16((w.random() % (c.yawRange + 1)) + c.yawBase);
    const pitch = s16((w.random() % (c.pitchRange + 1)) + c.pitchBase);
    spawn.rot = [f(w.randomFloat() * 360), 0, 0];
    spawn.rot[1] = f(w.randomFloat() * 360);
    spawn.rot[2] = f(w.randomFloat() * 360);
    spawn.vel = dirFromBinAngles(w, yaw, pitch, f(f(w.randomFloat() * c.speedRange) + c.speedBase));
    const spin2 = f(c.spin + c.spin);
    spawn.rotVel = [f(f(w.randomFloat() * spin2) - c.spin), 0, 0];
    spawn.rotVel[2] = f(f(w.randomFloat() * spin2) - c.spin);
    spawn.gravity = f(f(w.randomFloat() * c.gravityRange) + c.gravityBase);
    spawn.lifetime = s16((w.random() % (c.lifeRange + 1)) + c.lifeBase);
    const at = dirFromBinAngles(w, yaw, pitch, radius);
    spawn.pos = [f(at[0] + c.pos[0]), f(at[1] + c.pos[1]), f(at[2] + c.pos[2])];
    const variant = w.random() % variantIds.length;
    spawn.model = variantIds[variant];
    spawn.sizeY = f(f(c.scaleBase + f(w.randomFloat() * c.scaleRange)) * variantScales[variant]);
    spawn.sizeXZ = spawn.sizeY;
    const p = newModelParticle(w, spawn, 3, 0xff, owner, list);
    if (p) out.push(p);
    count = (count - 1) | 0;
  }
  return out;
}

/**
 * cutscene_spawnDebrisBurst (command 0x5F case 14): 10 to 17 pieces of particle model `id` all round, pitched up by 29
 * to 53 binary degrees at a speed of 10 to 18, gravity -1.324 to -0.58, 50 to 70 ticks, size 0.6 to 1.4 times `scale`,
 * spinning by up to 26.2 degrees a tick about x and z.
 */
export function cutsceneDebrisBurst(w: ParticleWorld, pos: Vec3, id: number, scale: number, owner: number, list: number): ModelParticle[] {
  return spawnDebrisBurst(
    w,
    {
      countBase: 10,
      countRange: 7,
      pos: [pos[0], pos[1], pos[2]],
      yawBase: 0,
      yawRange: 0xff,
      pitchBase: -0x35,
      pitchRange: 0x18,
      speedBase: 10,
      speedRange: 8,
      gravityBase: f(-1.32400012),
      gravityRange: f(0.7440000176),
      lifeBase: 50,
      lifeRange: 20,
      scaleBase: f(0.6000000238),
      scaleRange: f(0.8000000119),
      spin: f(26.18200111),
    },
    [id],
    [f(scale)],
    0,
    0,
    owner,
    list,
  );
}

/**
 * particle_spawnGrowFade: model particle 84 at `pos` (update function 15, particle_updateGrowFade) that grows to
 * growth * sqrt(elapsed) and fades from `alpha` by alpha / duration^2 * elapsed^2 for `duration` ticks. With sizeY 0 it
 * turns at random on all three axes and spins about x and z by up to 4.256 degrees a tick; else it turns about y only
 * and grows along xz. Flags 0x100140: not lit, no lifetime count. Null for a duration of 0 or less. The random numbers
 * (sizeY 0): the three rotations, then the x and z spins.
 */
export function spawnGrowFade(w: ParticleWorld, pos: Vec3, duration: number, growth: number, alpha: number, sizeY: number, owner: number, list: number): ModelParticle | null {
  if (duration <= 0) return null;
  const oneAxis = sizeY !== 0;
  const rx = oneAxis ? 0 : f(w.randomFloat() * 360);
  const ry = f(w.randomFloat() * 360);
  const rz = oneAxis ? 0 : f(w.randomFloat() * 360);
  const spin = () => f(f(w.randomFloat() * f(8.512000084)) + f(-4.256000042));
  const vx = oneAxis ? 0 : spin();
  const vy = oneAxis ? spin() : 0;
  const vz = oneAxis ? 0 : spin();
  const p = newModelParticle(
    w,
    {
      radius: 1, elasticity: 1, sizeXZ: 0, sizeY, rot: [rx, ry, rz], scale: [1, 1, 1], pos: [pos[0], pos[1], pos[2]], vel: [0, 0, 0],
      rotVel: [vx, vy, vz], gravity: 0, flags: 0x100140, lifetime: 300, model: 84, variant: 0, alpha: Math.trunc(alpha) & 0xff,
      updateFn: MODEL_UPDATE.GROW_FADE, update2Fn: 0, floorHitFn: 0, destroyFn: 0, matrixFn: MODEL_MATRIX.UNIFORM, drawFn: -1, lightMode: 0,
      fadeStart: 1, fadeRate: 0xff,
    },
    0,
    0,
    owner,
    list,
  );
  if (p) p.grow = { elapsed: 0, duration: f(duration), growth: f(growth), alpha: f(alpha), fade: f(f(alpha) / f(f(duration) * f(duration))), oneAxis };
  return p;
}

/** particle_updateGrowFade (update function 15): false once `elapsed` passes the duration. */
export function updateGrowFade(w: ParticleWorld, p: ModelParticle): boolean {
  const g = p.grow!;
  const size = f(g.growth * f(Math.sqrt(g.elapsed)));
  p.sizeXZ = size;
  if (!g.oneAxis) p.sizeY = size;
  // (s8)(u32)(alpha - fade * elapsed^2): the value stays in 0..255 while the particle lives.
  p.alpha = Math.trunc(f(g.alpha - f(f(g.fade * g.elapsed) * g.elapsed))) & 0xff;
  g.elapsed = f(g.elapsed + w.delta);
  if (g.duration < g.elapsed) return false;
  for (let i = 0; i < 3; i++) p.rot[i] = f(p.rot[i] + f(p.rotVel[i] * w.delta));
  return true;
}

/** The track-copied fields of a track effect: sizes unk18 * 0.1 and unk1C * 0.1, the angles, the position. */
function trackFields(s: TrackStateView): Pick<ModelParticle, 'sizeXZ' | 'sizeY' | 'rot' | 'pos'> {
  return { sizeXZ: f(s.unk18 * f(0.1)), sizeY: f(s.unk1C * f(0.1)), rot: [f(s.pitch), f(s.yaw), f(s.roll)], pos: [f(s.x), f(s.y), f(s.z)] };
}

/**
 * cutscene_spawnTrackEffect (command 0x65 sub-command 13): particle model `id` (unk6, 0 from 0xE9 on) placed by cutscene
 * track `track` (`state`: gSeqTrackStates now), lit (flags 0x980) with three point lights, for `duration` ticks; its
 * update (0x15, cutscene_updateTrackEffect) copies the track's state every frame. Uniform matrix (2). The C leaves
 * the template's drawFn unset (a stack byte): -1 (none) here.
 */
export function cutsceneTrackEffect(w: ParticleWorld, track: number, state: TrackStateView, id: number, duration: number, owner: number, list: number): ModelParticle | null {
  const spawn: ModelSpawn = {
    radius: 1, elasticity: 1, ...trackFields(state), scale: [1, 1, 1], vel: [0, 0, 0], rotVel: [0, 0, 0], gravity: 0, flags: 0x980,
    lifetime: s16(duration), model: id, variant: 0, alpha: 0xff, updateFn: MODEL_UPDATE.TRACK, update2Fn: 0, floorHitFn: 0, destroyFn: 0,
    matrixFn: MODEL_MATRIX.UNIFORM, drawFn: -1, lightMode: 0, fadeStart: 1, fadeRate: 0xff,
  };
  const p = newModelParticle(w, spawn, 3, 0xff, owner, list);
  if (p) p.track = track;
  return p;
}

/** cutscene_updateTrackEffect (update function 0x15): the sizes, angles and position of the track's state now. */
export function updateTrackEffect(w: ParticleWorld, p: ModelParticle): boolean {
  const s = p.track !== undefined ? w.host.trackState?.(p.track) : undefined;
  if (s) Object.assign(p, trackFields(s));
  return true;
}
