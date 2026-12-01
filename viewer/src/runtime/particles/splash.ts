// The splashes that the cutscenes throw (particle_throwSplashes, commands 0x24 and 0x3A) and what they leave where they
// land: a mark or a squash. docs/formats/runtime.md, "Particles".
//
// src: src/game/Particle/Steam/steam.c (particle_throwSplashes, particle_splashBurst, particle_spawnSquash,
//      particle_updateSquashEffect, particle_buildSquashQuad)
// src: src/game/Particle/BurstConfigs/burstconfigs.c:particle_spawnSplashSprayAtAngles
// src: src/game/Math/MathUtil/mathutil.c:math_dirFromBinAngles

import { KIND_FLAG_A } from '../../gen/particles.ts';
import type { MotionTrail, QuadParticle, Vec3 } from './objects.ts';
import type { CollisionTri } from './collision.ts';
import { pickKindTexture } from './kinds.ts';
import { newQuadParticle } from './quad.ts';
import { spawnKindEmitter, spawnSplash } from './steam.ts';
import { TRAIL_STATE } from './trail.ts';
import type { ParticleWorld } from './world.ts';

const f = Math.fround;

/** gQuadParticleUpdate2Funcs and gQuadParticleVertexFuncs indices of the squash (quadparticle.c). */
export const SQUASH = { UPDATE2: 20, VERTEX: 14 } as const;

/** math_dirFromBinAngles: (cos(pitch) sin(yaw), -sin(pitch), cos(pitch) cos(yaw)) times length, binary angles (256 a turn). */
export function dirFromBinAngles(w: ParticleWorld, yaw: number, pitch: number, length: number): Vec3 {
  const cosYaw = w.cosBin(yaw & 0xff);
  const sinYaw = w.cosBin((yaw - 0x40) & 0xff);
  const cosPitch = w.cosBin(pitch & 0xff);
  const sinPitch = w.cosBin((pitch - 0x40) & 0xff);
  const horizontal = f(length * cosPitch);
  return [f(horizontal * sinYaw), f(-length * sinPitch), f(horizontal * cosYaw)];
}

/** SplashSpray and AngleRange (burstconfigs.c): the ranges of a spray of splashes. */
export interface SplashSpraySpec {
  pos: Vec3;
  countBase: number;
  countRange: number;
  yawBase: number;
  yawRange: number;
  pitchBase: number;
  pitchRange: number;
  speedBase: number;
  speedRange: number;
  sizeBase: number;
  sizeRange: number;
  lifeBase: number;
  lifeRange: number;
  alphaBase: number;
  alphaRange: number;
  scaleBase: number;
  scaleRange: number;
  itemCountBase: number;
  itemCountRange: number;
  burstChance: number;
  kind: number;
  fadeStart: number;
  fadeRate: number;
  material: number;
}

/**
 * particle_spawnSplashSprayAtAngles: countBase + random % (countRange + 1) splashes (particle_spawnSplash), each with a
 * random yaw and pitch (binary angles) and speed, and a random gravity, life, alpha, half width and item count; each
 * tests the ground with the chance burstChance, and bursts with scale 1.7. The random numbers, for each splash in
 * argument order: yaw, pitch, speed, gravity, life, alpha, half width, item count, ground test.
 */
export function spawnSplashSprayAtAngles(w: ParticleWorld, c: SplashSpraySpec, owner: number, list: number): MotionTrail[] {
  const out: MotionTrail[] = [];
  let count = (w.random() % (c.countRange + 1)) + c.countBase;
  while (count !== 0) {
    const yaw = ((w.random() % (c.yawRange + 1)) + c.yawBase) << 16 >> 16;
    const pitch = ((w.random() % (c.pitchRange + 1)) + c.pitchBase) << 16 >> 16;
    const velocity = dirFromBinAngles(w, yaw, pitch, f(f(w.randomFloat() * c.speedRange) + c.speedBase));
    const size = f(f(w.randomFloat() * c.sizeRange) + c.sizeBase);
    const life = ((w.random() % (c.lifeRange + 1)) + c.lifeBase) << 16 >> 16;
    const alpha = ((w.random() % (c.alphaRange + 1)) + c.alphaBase) & 0xff;
    const scale = f(f(w.randomFloat() * c.scaleRange) + c.scaleBase);
    const items = (w.random() % (c.itemCountRange + 1)) + c.itemCountBase;
    const hits = w.randomFloat() < c.burstChance ? 1 : 0;
    out.push(spawnSplash(w, c.pos, velocity, size, life, alpha, scale, items, hits, 1.7, 1.7, 1, c.kind, null, c.fadeStart, c.fadeRate, c.material, owner, list));
    count = (count - 1) | 0;
  }
  return out;
}

/**
 * particle_throwSplashes: `count` splashes of effect kind `kind` from `pos`, all round (yaw 0 to 255), pitched up by 18
 * to 64 binary degrees, at a speed of 10 to 20.2: gravity 0.613 to 1.216, 30 to 60 ticks, alpha 155 to 255, half width
 * 5.5 to 8.44, 3 to 5 point slots, fading over the last 16 ticks by 15; half of them test the ground.
 */
export function throwSplashes(w: ParticleWorld, pos: Vec3, count: number, kind: number, owner: number, list: number): MotionTrail[] {
  return spawnSplashSprayAtAngles(
    w,
    {
      pos: [pos[0], pos[1], pos[2]],
      countBase: count,
      countRange: 0,
      yawBase: 0,
      yawRange: 0xff,
      pitchBase: -64,
      pitchRange: 46,
      itemCountBase: 3,
      itemCountRange: 2,
      lifeBase: 30,
      lifeRange: 30,
      alphaBase: 155,
      alphaRange: 100,
      scaleBase: 5.5,
      scaleRange: f(2.9399998),
      sizeBase: f(0.61300004),
      sizeRange: f(0.60300004),
      speedBase: 10,
      speedRange: f(10.2),
      fadeStart: 16,
      fadeRate: 15,
      material: 0,
      burstChance: 0.5,
      kind,
    },
    owner,
    list,
  );
}

/**
 * particle_splashBurst (gMotionTrailHitFns[7]): where the splash's oldest point lands, 2 units above the floor, either a
 * mark (particle_spawnKindEmitter of half size halfWidth * 3 * burstScale on the hit triangle, 100 ticks, lit) or a
 * squash (particle_spawnSquash of size halfWidth * 1.1 * burstScale), by a random bit; with the splash's alpha. The
 * splash then drops its points (state 4).
 */
export function splashBurst(w: ParticleWorld, t: MotionTrail, floorY: number, tri: CollisionTri | null): boolean {
  const b = t.burst!;
  const p = t.items[t.start].pos;
  const point: Vec3 = [p[0], f(floorY + 2), p[2]];
  if (w.random() & 1) spawnKindEmitter(w, b.kind, f(f(t.motion.halfWidth * 3) * b.burstScale), t.motion.alpha, tri, point, 100, 0, 1, t.owner, t.list);
  else spawnSquash(w, b.kind, f(f(t.motion.halfWidth * 1.1) * b.burstScale), t.motion.alpha, point, 1, t.owner, t.list);
  t.state = TRAIL_STATE.DROP_NEWEST;
  return true;
}

/**
 * particle_spawnSquash: a quad particle (type 0x56: flags 0x0CDC0009) of the kind's particle texture standing at `pos`,
 * size by size, 100 ticks, fading over the last 32 (alpha = lifetime * 7), that squashes and stretches
 * (particle_updateSquashEffect) and faces the camera's yaw (particle_buildSquashQuad). Combiner 0x3B when lit (three
 * point lights), else 0x22; render mode 3. The random numbers: the texture, the step, the two amplitudes, the flip.
 */
export function spawnSquash(w: ParticleWorld, kind: number, size: number, alpha: number, pos: Vec3, lit: number, owner: number, list: number): QuadParticle {
  const texture = pickKindTexture(kind, () => w.random());
  const step = ((w.random() % 3) + 6) << 24 >> 24;
  const amplitudeX = f(f(w.randomFloat() * 0.2) + 0.1);
  const amplitudeY = f(f(w.randomFloat() * 0.2) + 0.1);
  const coinFlip = w.random() & 1 ? 1 : 0;
  return newQuadParticle(
    w,
    {
      texture: (texture ?? 0) & 0xff,
      renderModes: (((lit ? 0x3b : 0x22) << 8) + 3) & 0xffff,
      lifetime: 100,
      frame: 0,
      frameSpeed: 0,
      rgba: [0, 0, 0, 0xff],
      width: size,
      height: size,
      pos: [pos[0], pos[1], pos[2]],
      scale: [1, 1, 1],
      flags: ((KIND_FLAG_A[kind] ? 0x40000000 : 0) | 0x0cdc0009) >>> 0,
      alpha: alpha & 0xff,
      colorLevel: 0xff,
      primMode: 0,
      envMode: 7,
      viewportMask: 0xff,
      material: 0,
      fadeStart: 32,
      fadeRate: 7,
    },
    0,
    SQUASH.UPDATE2,
    0,
    SQUASH.VERTEX,
    coinFlip | 2,
    lit ? 3 : 0,
    lit ? 0xff : 0,
    { phase: 0, step, amplitudeX, amplitudeY },
    owner,
    list,
  );
}

/** particle_updateSquashEffect: the phase moves by step a tick; scale.x = 1 + amplitudeX * wave, scale.y = 1.3 - amplitudeY * wave. */
export function updateSquash(w: ParticleWorld, q: QuadParticle): boolean {
  const s = q.squash!;
  s.phase = (s.phase + s.step * w.ticks) & 0xff;
  const wave = w.cosBin((s.phase - 0x40) & 0xff);
  q.def.scale[0] = f(f(s.amplitudeX * wave) + 1);
  q.def.scale[1] = f(1.3 - f(s.amplitudeY * wave));
  return true;
}

/**
 * particle_buildSquashQuad: an upright quad facing the camera's yaw (TrueCameraAngleRad: the camera looks along
 * (-sin a, -cos a) in x and z): half width size.width * scale.x to either side, size.height * scale.y high, standing on
 * pos. Vertex 0 at +(cos a, -sin a) * half width, 1 at the other side, 2 and 3 above them (s16).
 */
export function squashQuad(q: QuadParticle, sinA: number, cosA: number): number[] {
  const halfWidth = f(q.def.width * q.def.scale[0]);
  const height = f(q.def.height * q.def.scale[1]);
  const dz = f(sinA * halfWidth);
  const dx = f(cosA * halfWidth);
  const [x, y, z] = q.def.pos;
  const s16 = (v: number) => (Math.trunc(v) << 16) >> 16;
  return [
    s16(f(x + dx)), s16(y), s16(f(z - dz)),
    s16(f(x - dx)), s16(y), s16(f(z + dz)),
    s16(f(x - dx)), s16(f(y + height)), s16(f(z + dz)),
    s16(f(x + dx)), s16(f(y + height)), s16(f(z - dz)),
  ];
}
