// Style particles: the sprite emitters of particle_newSpriteEmitter (types 0x11 and 0x66) and the particles they make
// (particle_newStyleParticle: types 0x12 and 0x67): sprites on the integer grid with 8.8 fixed point motion, each run
// by the update function of its kind (gStyleUpdateFuncs). docs/formats/runtime.md, "Particles".
//
// src: src/game/Particle/StyleParticle/styleparticle.c (particle_newSpriteEmitter, particle_updateSpriteEmitter,
//      particle_newStyleParticle, particle_updateStyleParticle, gStyleUpdateFuncs, particle_updateStyleTint,
//      particle_spawnEmitterFollowingPos)
// src: src/game/Math/BinAngle/binangle.c (math_cosBinAngle, math_sinBinAngle)

import type { PointRef, SpriteEmitter, StyleParticle } from './objects.ts';
import type { ParticleWorld } from './world.ts';

const f = Math.fround;
const s16 = (x: number) => (x << 16) >> 16;
const s8 = (x: number) => (x << 24) >> 24;
/** An f32 stored to an s16 (cvt.w.s truncates; the store keeps the low 16 bits). */
const toS16 = (x: number) => s16(Math.trunc(x));

/** SpriteEmitter.flags. */
export const EMITTER = {
  /** One random scale for x and y. */
  SAME_SCALE: 0x1,
  /** The chance falls with the timer (chance * timer / initialTimer). */
  CHANCE_BY_TIMER: 0x4,
  /** A random direction (particle_getRandomDirection) at `speed`. */
  RANDOM_DIRECTION: 0x8,
  /** x:y is a pointer to an s16 position (0x10) or an f32 one (0x20). */
  FOLLOW_S16: 0x10,
  FOLLOW_F32: 0x20,
  /** The velocities come from the bone segment, not the template. */
  SEGMENT_VELOCITY: 0x80,
} as const;

/** gStyleUpdateFuncs indices that the playback ports. */
export const STYLE_UPDATE = { TINT: 4 } as const;

/** The arguments of particle_newSpriteEmitter (the template), with the followed point in place of the x:y pointer. */
export type SpriteEmitterArgs = Omit<SpriteEmitter, 'kind' | 'type' | 'list' | 'owner' | 'dead' | 'serial' | 'initialTimer' | 'countdown'> & { isAlt: number };

/** math_cosBinAngle: the quarter-wave gCosTable by symmetry (binangle.c). */
export function cosBinAngle(w: ParticleWorld, angle: number): number {
  const a = angle & 0xff;
  const t = (i: number) => (w.cosTable ? w.cosTable[i] : f(Math.cos((i * Math.PI) / 128)));
  if (a > 64) {
    if (a > 128) return a > 192 ? t(256 - a) : -t(a - 128);
    return -t(128 - a);
  }
  return t(a);
}

/** math_sinBinAngle: math_cosBinAngle(angle - 64). */
export const sinBinAngle = (w: ParticleWorld, angle: number) => cosBinAngle(w, angle - 64);

/**
 * particle_newSpriteEmitter: an emitter of type 0x66 (isAlt) or 0x11 with the template, its countdown at 0 and
 * initialTimer the timer's low byte. An alternate emitter makes at most 3 particles at a time.
 */
export function newSpriteEmitter(w: ParticleWorld, a: SpriteEmitterArgs, owner: number, list: number): SpriteEmitter {
  const { isAlt, ...t } = a;
  return w.link<SpriteEmitter>({
    ...t,
    u: t.u.slice(),
    kind: 'spriteEmitter',
    type: isAlt ? 0x66 : 0x11,
    list,
    owner,
    dead: false,
    serial: 0,
    initialTimer: t.timer & 0xff,
    countdown: 0,
    burst: isAlt && (t.burst & 0xff) >= 4 ? 3 : t.burst & 0xff,
  });
}

/**
 * particle_updateSpriteEmitter: the countdown falls by gFrameTicks; while it is below 0 it rises by `interval` (or
 * becomes 0) and the emitter makes `burst` particles, each with the chance `chance` / 256 (0: always). A particle starts
 * at the followed point (flag 0x20: an f32 point; y plus z) or at (x, y, z), then a random point within radiusXZ
 * across and radiusY up, with a random scale and the template's velocities plus their random parts. Then the timer
 * falls by gFrameTicks (0xFFFF: never) and the emitter ends at 0. The random numbers for each particle: the chance, the
 * radius' angle and length, the radiusY's angle and length, the scales, velocityY, then the four velocity bytes (each
 * only where its range is not 0). Not ported (counted): the bone segments of an emitter on an object, the random
 * direction (flag 8), the segment velocities (0x80) and an s16 point (0x10). A followed point that the host does not know makes no particle.
 * Returns true when the emitter ends.
 */
export function updateSpriteEmitter(w: ParticleWorld, e: SpriteEmitter): boolean {
  const isAlt = e.type === 0x11 ? 0 : 1;
  let countdown = e.countdown - w.ticks;
  while (countdown < 0) {
    countdown = e.interval !== 0 ? countdown + e.interval : 0;
    for (let i = 0; i < e.burst; i++) {
      let roll = 0;
      let threshold = 0;
      if (e.chance !== 0) {
        roll = w.random() & 0xff;
        threshold = e.flags & EMITTER.CHANCE_BY_TIMER ? Math.trunc((e.timer * e.chance) / e.initialTimer) : e.chance;
      }
      if (e.chance !== 0 && !(roll < threshold)) continue;
      let x: number;
      let y: number;
      let z: number;
      if (e.object !== 0xff) {
        w.notPorted('particle_updateSpriteEmitter (bone segment)');
        continue;
      }
      if (e.flags & EMITTER.FOLLOW_S16) {
        w.notPorted('particle_updateSpriteEmitter (s16 point)');
        continue;
      }
      if (e.flags & EMITTER.FOLLOW_F32) {
        const p = e.follow && w.host.point?.(e.follow);
        if (!p) continue;
        // the f32 point, each coordinate to an s16; y is the point's plus z
        x = toS16(p[0]);
        y = toS16(f(p[1] + e.z));
        z = toS16(p[2]);
      } else {
        x = e.x;
        y = e.y;
        z = e.z;
      }
      if (e.flags & (EMITTER.RANDOM_DIRECTION | EMITTER.SEGMENT_VELOCITY)) {
        w.notPorted('particle_updateSpriteEmitter (direction, segment velocity)');
        continue;
      }
      if (e.radiusXZ !== 0) {
        const angle = w.random() & 0xff;
        const s = sinBinAngle(w, angle);
        const c = cosBinAngle(w, angle);
        const speed = f(f((w.random() & 0xffff) * e.radiusXZ) * f(1 / 65536));
        x = toS16(f(x + f(speed * s)));
        z = toS16(f(z + f(speed * c)));
      }
      if (e.radiusY !== 0) {
        const s = sinBinAngle(w, w.random() & 0xff);
        const speed = f(f((w.random() & 0xffff) * e.radiusY) * f(1 / 65536));
        y = s16(y + Math.trunc(f(speed * s)));
      }
      let scaleX = e.scaleX;
      let scaleY = e.scaleY;
      // math_random() % an s16: an unsigned remainder
      const scaleRandom = e.scaleXRandom !== 0 ? w.random() % (e.scaleXRandom >>> 0) : 0;
      if (e.flags & EMITTER.SAME_SCALE) {
        scaleX += scaleRandom;
        scaleY += scaleRandom;
      } else {
        scaleX += scaleRandom;
        if (e.scaleYRandom !== 0) scaleY += w.random() % (e.scaleYRandom >>> 0);
      }
      let velocityY = e.velocityY;
      if (e.velocityYRandom !== 0) velocityY += w.random() % e.velocityYRandom;
      const vel = (base: number, range: number) => {
        let v = base;
        if (range !== 0) {
          v += w.random() % range;
          if (v >= 0x100) v = 0xff;
        }
        return v;
      };
      const velXHigh = vel(e.u[0], e.velocityXHighRandom);
      const velXLow = vel(e.u[1], e.velocityXLowRandom);
      const velZHigh = vel(e.u[2], e.velocityZHighRandom);
      const velZLow = vel(e.u[3], e.velocityZLowRandom);
      newStyleParticle(
        w,
        {
          x, y, z, texture: e.texture, frame: e.frame, r: e.r, g: e.g, b: e.b, alpha: e.alpha, envR: e.envR, envG: e.envG, envB: e.envB, update: e.update,
          u: [velXHigh, velXLow, velZHigh, velZLow, ...e.u.slice(4)], scaleX, scaleY, lifetime: e.particleLifetime, velocityY,
        },
        isAlt,
        e.particleLink,
        e.owner,
        e.list,
      );
    }
  }
  e.countdown = countdown & 0xff;
  if (e.timer !== 0xffff) {
    const t = e.timer - w.ticks;
    if (t > 0) e.timer = t;
    else return true;
  }
  return false;
}

/** The arguments of particle_newStyleParticle. */
export type StyleParticleArgs = Pick<StyleParticle, 'x' | 'y' | 'z' | 'texture' | 'frame' | 'r' | 'g' | 'b' | 'alpha' | 'envR' | 'envG' | 'envB' | 'update' | 'u' | 'scaleX' | 'scaleY' | 'lifetime' | 'velocityY'>;

/**
 * particle_newStyleParticle: a particle of type 0x67 (isAlt) or 0x12, the arguments narrowed as the K&R definition
 * narrows them (u8 and s16), yFraction 0. A linked trigger volume (linkArg, collision_addTriggerVolume) is counted, not
 * made. The alternate types are above OBJ_TYPE_COUNT in US: their particles are counted, not made.
 */
export function newStyleParticle(w: ParticleWorld, a: StyleParticleArgs, isAlt: number, linkArg: number, owner: number, list: number): StyleParticle | null {
  if (isAlt) {
    w.notPorted('particle_newStyleParticle (type 0x67)');
    return null;
  }
  if (linkArg !== 0) w.notPorted('collision_addTriggerVolume');
  const u8 = (x: number) => x & 0xff;
  return w.link<StyleParticle>({
    kind: 'style',
    type: 0x12,
    list,
    owner,
    dead: false,
    serial: 0,
    x: s16(a.x),
    y: s16(a.y),
    z: s16(a.z),
    texture: u8(a.texture),
    frame: u8(a.frame),
    r: u8(a.r),
    g: u8(a.g),
    b: u8(a.b),
    alpha: u8(a.alpha),
    envR: u8(a.envR),
    envG: u8(a.envG),
    envB: u8(a.envB),
    update: u8(a.update),
    scaleX: s16(a.scaleX),
    scaleY: s16(a.scaleY),
    lifetime: u8(a.lifetime),
    velocityY: s16(a.velocityY),
    yFraction: 0,
    u: a.u.map(u8),
  });
}

/**
 * particle_updateStyleParticle: the lifetime falls by gFrameTicks to 0, then the kind's update function runs. When it
 * says so the particle ends; else y (8.8 fixed point with yFraction) moves by velocityY a tick. A kind whose function is
 * not ported is counted and ends at once. Returns true when the particle ends.
 */
export function updateStyleParticle(w: ParticleWorld, p: StyleParticle): boolean {
  if (p.lifetime !== 0) p.lifetime = Math.max(0, p.lifetime - w.ticks);
  let done: boolean;
  if (p.update === STYLE_UPDATE.TINT) done = updateStyleTint(w, p);
  else {
    w.notPorted(`gStyleUpdateFuncs[${p.update}]`);
    done = true;
  }
  if (done) return true;
  const v = (p.y << 8) + p.yFraction + p.velocityY * w.ticks;
  p.y = s16(v >> 8);
  p.yFraction = v & 0xff;
  return false;
}

/**
 * particle_updateStyleTint (kind 4): while the lifetime runs the alpha rises by 16 a tick to 255; after it, it falls by
 * gFrameTicks << fadeShift, and the particle ends at 0. The scale grows by growX and growY a tick (it ends when scaleX
 * is 0 or less: the C tests scaleX twice and never scaleY). The colour goes from (r0, g0, b0) to (r1, g1, b1) as `blend`
 * rises by a tick to 127: c0 + ((c1 - c0) * blend * 2 >> 8).
 */
export function updateStyleTint(w: ParticleWorld, p: StyleParticle): boolean {
  const u = p.u;
  let v = p.alpha;
  if (p.lifetime !== 0) {
    if (v !== 0xff) {
      v += w.ticks << 4;
      if (v >= 0x100) v = 0xff;
      p.alpha = v;
    }
  } else if (v !== 0) {
    v -= w.ticks << u[9];
    if (v < 0) v = 0;
    p.alpha = v;
  }
  if (p.lifetime === 0 && v === 0) return true;
  p.scaleX = s16(p.scaleX + s8(u[7]) * w.ticks);
  p.scaleY = s16(p.scaleY + s8(u[8]) * w.ticks);
  if (p.scaleX <= 0) {
    p.scaleX = p.scaleY = 0;
    return true;
  }
  v = u[6] + w.ticks;
  if (v >= 0x80) v = 0x7f;
  u[6] = v;
  v *= 2;
  p.r = (((u[3] - u[0]) * v) >> 8) + u[0];
  p.g = (((u[4] - u[1]) * v) >> 8) + u[1];
  p.b = (((u[5] - u[2]) * v) >> 8) + u[2];
  p.r &= 0xff;
  p.g &= 0xff;
  p.b &= 0xff;
  return false;
}

/**
 * particle_spawnEmitterFollowingPos (flags 0x21): for `duration` ticks, one particle every 4 ticks at the followed point
 * (within 30 across) of gEffectAnimTextures[texture], kind 4 (particle_updateStyleTint): black to (255, 255, 255) with
 * no env colour, scale 0x155 to 0x2A9 (one random part for both) growing by 8 a tick, 40 ticks then a fade by 2 a tick
 * (gFrameTicks << 1), rising by 0x168 to 0x17F (1.41 to 1.5 units) a tick.
 */
export function spawnEmitterFollowingPos(w: ParticleWorld, follow: PointRef, duration: number, texture: number, owner: number, list: number): SpriteEmitter {
  return newSpriteEmitter(
    w,
    {
      x: 0, y: 0, z: 0, follow, texture: texture & 0xff, frame: 0, r: 0, g: 0, b: 0, alpha: 0, envR: 0, envG: 0, envB: 0, update: STYLE_UPDATE.TINT,
      u: [0, 0, 0, 0xff, 0xff, 0xff, 0, 8, 8, 1],
      velocityXHighRandom: 0, velocityXLowRandom: 0, velocityZHighRandom: 0, velocityZLowRandom: 0,
      scaleX: 0x155, scaleY: 0x155, scaleXRandom: 0x155, scaleYRandom: 0x155, timer: duration & 0xffff, radiusXZ: 0x1e, radiusY: 0, object: 0xff,
      particleLifetime: 0x28, velocityY: 0x168, velocityYRandom: 0x18, flags: 0x21, interval: 4, chance: 0, burst: 1, speed: 0, startOffset: 0,
      isAlt: 0, bone: 0, particleLink: 0,
    },
    owner,
    list,
  );
}
