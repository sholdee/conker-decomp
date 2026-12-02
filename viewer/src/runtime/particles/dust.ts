// The dust emitter: a timed effect on an actor's bone that drops dust particles at a random rate. The cutscenes use it
// for the cow's poop in W1 Bull Paddock (commands 0x47 and 0x65 sub-command 20). docs/formats/runtime.md, "Particles".
//
// src: src/game/Particle/DustEmitter/dustemitter.c (particle_startObjDustEmitter, particle_spawnDustEmitter,
//      particle_updateDustEmitter, particle_spawnDustParticle, particle_pulseDust, particle_landDust)
// src: src/game/Particle/SpriteParticle/spriteparticle.c:particle_wobblePair
// src: src/game/Math/MathUtil/mathutil.c:math_transformOffset, math_isInWorldBounds

import { DUST_PRESETS } from '../../gen/particles.ts';
import { CHARACTER_TYPE } from '../../gen/names.ts';
import { pickKindTexture } from './kinds.ts';
import type { DustData, DustEmitterData, SpriteParticle, TimedEffect, Vec3 } from './objects.ts';
import { newFloorHit, probeFloor, type CollisionTri } from './collision.ts';
import { spawnKindEmitter, spawnSplash } from './steam.ts';
import { PARTICLE, emptyDesc } from './sprite.ts';
import { SPRITE_UPDATE, TICK, type ParticleWorld } from './world.ts';

const f = Math.fround;

const TYPE_IDS = new Map(Object.entries(CHARACTER_TYPE).map(([k, v]) => [v, Number(k)]));
/** The dust presets by enum CharacterType name (particle_startObjDustEmitter's switch). */
const DUST_PRESET_TYPES: [string, number][] = [
  ['MODEL_CONKER', 0],
  ['MODEL_CONKER_LOD1', 0],
  ['MODEL_CONKER_LOD2', 0],
  ['MODEL_CONKER_LOD3', 0],
  ['MODEL_CONKER_LOD4', 0],
  ['MODEL_ROCKMAN', 1],
  ['MODEL_SHC_SOLDIER', 2],
  ['MODEL_COW', 3],
];
const DUST_PRESET_BY_TYPE = new Map(DUST_PRESET_TYPES.map(([name, k]) => [TYPE_IDS.get(name)!, k]));

/** particle_startObjDustEmitter: the preset of a character type, or -1. */
export function dustPreset(characterType: number): number {
  return DUST_PRESET_BY_TYPE.get(characterType) ?? -1;
}

/**
 * particle_startObjDustEmitter(obj, duration, owner, list): the preset of the actor's character type, for `duration`
 * ticks (-1: 300 ticks, untimed). Null without a preset.
 */
export function startObjDustEmitter(w: ParticleWorld, actorId: number, characterType: number, duration: number, owner: number, list: number): TimedEffect<DustEmitterData> | null {
  const k = dustPreset(characterType);
  if (k < 0) return null;
  const P = DUST_PRESETS;
  return spawnDustEmitter(w, {
    ownerId: actorId,
    offset: [P.offsets[k * 3], P.offsets[k * 3 + 1], P.offsets[k * 3 + 2]],
    bone: P.bones[k],
    rateBase: f(P.rateBases[k]),
    rateRandom: f(P.rateRandoms[k]),
    duration,
    gravityBase: f(P.gravityBases[k]),
    gravityRandom: f(P.gravityRandoms[k]),
    lifetimeBase: P.lifetimeBases[k],
    lifetimeRandom: P.lifetimeRandoms[k],
    alphaBase: 100,
    alphaRandom: 155,
    sizeBase: f(P.sizeBases[k]),
    sizeRandom: f(P.sizeRandoms[k]),
    landChance: f(P.landChances[k]),
    kind: P.kinds[k],
    owner,
    list,
  });
}

/** particle_spawnDustEmitter: a timed effect (tick 0x1D, callback set 0x1D) of `duration` ticks (-1: 300, untimed). */
export function spawnDustEmitter(
  w: ParticleWorld,
  o: Omit<DustEmitterData, 'accum' | 'floor'> & { duration: number; owner: number; list: number },
): TimedEffect<DustEmitterData> {
  const { duration, owner, list, ...rest } = o;
  // collision_initHitFromObject copies the owner's floor triangle (Actor.floorTri, flags 6). The stage has no actor
  // floors: the first probe searches.
  const data: DustEmitterData = { ...rest, accum: 0, floor: newFloorHit() };
  return w.newTimedEffect(duration === -1 ? 300 : duration, TICK.DUST_EMITTER, duration === -1 ? 0 : 1, 0x1d, data, owner, list) as TimedEffect<DustEmitterData>;
}

/** math_transformOffset: the offset through a row-major bone matrix (row vectors), or the bone's translation for a zero offset. */
export function transformOffset(offset: Vec3, m: Float32Array, at: number): Vec3 {
  const [x, y, z] = offset;
  if (x === 0 && y === 0 && z === 0) return [m[at + 12], m[at + 13], m[at + 14]];
  return [
    f(f(f(f(x * m[at]) + f(y * m[at + 4])) + f(z * m[at + 8])) + m[at + 12]),
    f(f(f(f(x * m[at + 1]) + f(y * m[at + 5])) + f(z * m[at + 9])) + m[at + 13]),
    f(f(f(f(x * m[at + 2]) + f(y * m[at + 6])) + f(z * m[at + 10])) + m[at + 14]),
  ];
}

/** math_isInWorldBounds. */
export function inWorldBounds(p: Vec3): boolean {
  const limit = 19500;
  return !(limit < Math.abs(p[0]) || limit < Math.abs(p[2]) || limit < p[1] || p[1] < -9500);
}

/**
 * particle_updateDustEmitter: frees the effect once its owner is gone; else adds (rateBase + random * rateRandom) *
 * gFrameDelta to the accumulator and drops one particle (particle_spawnDustParticle) for each whole unit above 1 at the
 * bone. Without bone matrices it only drains the accumulator.
 */
export function updateDustEmitter(w: ParticleWorld, e: TimedEffect): void {
  const d = e.data as DustEmitterData;
  const bones = w.host.actorBones(d.ownerId);
  if (bones === undefined) {
    e.state = -1;
    return;
  }
  d.accum = f(d.accum + f(f(d.rateBase + f(w.randomFloat() * d.rateRandom)) * w.delta));
  if (!(d.accum > 1)) return;
  if (!bones || bones.length < (d.bone + 1) * 16) {
    while (d.accum > 1) d.accum = f(d.accum - 1);
    return;
  }
  const position = transformOffset(d.offset, bones, d.bone * 16);
  let floorY = -9500;
  if (d.landChance > 0 && inWorldBounds(position)) floorY = probeFloor(w.host, position, -9500, d.floor) ? d.floor.height : -9500;
  do {
    // `hit` goes to an unused parameter (dustemitter.c); the draw still uses the random number.
    w.randomFloat();
    // The arguments in order: gravity, lifetime, alpha, size (IDO evaluates the calls left to right).
    const gravity = f(f(w.randomFloat() * d.gravityRandom) + d.gravityBase);
    const lifetime = ((w.random() % (d.lifetimeRandom + 1)) + d.lifetimeBase) << 16 >> 16;
    const alpha = ((w.random() % (d.alphaRandom + 1)) + d.alphaBase) & 0xff;
    const size = f(f(w.randomFloat() * d.sizeRandom) + d.sizeBase);
    spawnDustParticle(w, position, [0, 0, 0], gravity, lifetime, alpha, 0xff, size, floorY, d.floor.tri, d.kind, e.owner, e.list);
    d.accum = f(d.accum - 1);
  } while (d.accum > 1);
}

/**
 * particle_spawnDustParticle: a lit sprite particle (kind 1: type 0x52) of the kind's texture that falls with `gravity`,
 * pulses in size (particle_pulseDust) and splashes when it falls below floorY (particle_landDust).
 */
export function spawnDustParticle(
  w: ParticleWorld,
  pos: Vec3,
  vel: Vec3,
  gravity: number,
  lifetime: number,
  alpha: number,
  brightness: number,
  size: number,
  floorY: number,
  floor: CollisionTri | null,
  kind: number,
  owner: number,
  list: number,
): SpriteParticle | null {
  const desc = emptyDesc();
  desc.renderMode = 0x4401;
  desc.setGeometryMode = 0x200005;
  desc.a = 0xff;
  desc.alpha = alpha;
  desc.brightness = brightness;
  desc.pos = [pos[0], pos[1], pos[2]];
  desc.vel = [vel[0], vel[1], vel[2]];
  desc.gravity = gravity;
  desc.scaleStart = 1;
  desc.scaleRate = 1;
  const flipS = w.random() & 1 ? PARTICLE.FLIP_S : 0;
  const flipT = w.random() & 1 ? PARTICLE.FLIP_T : 0;
  desc.flags = flipT | PARTICLE.LIFETIME | PARTICLE.GRAVITY | PARTICLE.MOVE | PARTICLE.FADE | PARTICLE.HANDLERS | PARTICLE.DRAW_FUNC | flipS | PARTICLE.LIT;
  desc.timer = (lifetime + 18) << 16 >> 16;
  desc.fadeStart = 18;
  desc.fadeRate = 14;
  desc.primColorMode = 6;
  desc.envColorMode = 8;
  desc.updateFunc = SPRITE_UPDATE.DUST_PARTICLE;
  desc.handlerSet = 3;
  const phase: [number, number] = [w.random() & 0xff, w.random() & 0xff];
  const texture = pickKindTexture(kind, () => w.random());
  if (texture === undefined) return null;
  desc.texture = texture;
  desc.width = desc.height = size;
  const phaseStep: [number, number] = [(w.random() % 6) + 5, 0];
  phaseStep[1] = (w.random() % 6) + 5;
  const amplitude: [number, number] = [f(f(f(w.randomFloat() * 0.25) + 0.2) * size), 0];
  amplitude[1] = f(f(f(w.randomFloat() * 0.25) + 0.2) * size);
  return w.newSpriteParticle(desc, 1, { baseSize: size, phase, phaseStep, amplitude, floorY, floor: floor && floor.slice(), kind }, owner, list);
}

/** particle_pulseDust: particle_wobblePair on the width and height around the base size. */
export function pulseDust(w: ParticleWorld, p: SpriteParticle): boolean {
  const d = p.data as DustData;
  d.phase[0] = (d.phase[0] + d.phaseStep[0] * w.ticks) & 0xff;
  d.phase[1] = (d.phase[1] + d.phaseStep[1] * w.ticks) & 0xff;
  p.desc.width = f(f(d.amplitude[0] * w.cosBin(d.phase[0] - 0x40)) + d.baseSize);
  p.desc.height = f(f(d.amplitude[1] * w.cosBin(d.phase[1] - 0x40)) + d.baseSize);
  return true;
}

/**
 * particle_landDust: once the particle is below its floor it dies there. 2 units above the floor it leaves a mark of its
 * kind on the floor triangle the emitter found (particle_spawnKindEmitter: half size baseSize * 0.08308, its alpha, 100
 * ticks, lit) and throws a splash (particle_spawnSplash): a random direction (yaw 0 to 2 pi, pitch -1.207 to -0.207
 * radians, speed 5.336 to 8.893), gravity 0.206 to 0.412, 35 to 55 ticks, 5 to 11 point slots, half width
 * baseSize * 0.02495, lit, no ground test.
 */
export function landDust(w: ParticleWorld, p: SpriteParticle): boolean {
  const d = p.data as DustData;
  if (!(p.desc.pos[1] < d.floorY)) return true;
  const position: Vec3 = [p.desc.pos[0], f(d.floorY + 2), p.desc.pos[2]];
  spawnKindEmitter(w, d.kind, f(d.baseSize * 0.08308), p.desc.alpha, d.floor, position, 100, 0, 1, p.owner, p.list);
  const angleRandom = w.randomFloat();
  const speedRandom = w.randomFloat();
  const sizeRandom = w.randomFloat();
  const velocity = dirFromAngles(f(angleRandom * 6.2831855), f(f(f(speedRandom * 1000) + -1207) * 0.001), f(f(f(sizeRandom * 3557) + 5336) * 0.001));
  const size = w.randomFloat();
  const durationRandom = w.random();
  const countRandom = w.random();
  spawnSplash(
    w,
    position,
    velocity,
    f(f(size * 0.20600002) + 0.20600002),
    (durationRandom % 21) + 35,
    p.desc.alpha,
    f(d.baseSize * 0.02495),
    (countRandom % 7) + 5,
    0,
    1,
    1,
    1,
    d.kind,
    null,
    0x10,
    0xf,
    0,
    p.owner,
    p.list,
  );
  return false;
}

/** math_dirFromAngles (mathutil.c): (cos(pitch) sin(yaw), -sin(pitch), cos(pitch) cos(yaw)) times length; radians. */
export function dirFromAngles(yaw: number, pitch: number, length: number): Vec3 {
  const cosYaw = f(Math.cos(yaw));
  const sinYaw = f(Math.sin(yaw));
  const cosPitch = f(Math.cos(pitch));
  const sinPitch = f(Math.sin(pitch));
  const horizontal = f(length * cosPitch);
  return [f(horizontal * sinYaw), f(-length * sinPitch), f(horizontal * cosYaw)];
}
