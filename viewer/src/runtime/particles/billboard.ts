// Billboards: the sprite particles of effect_spawnBillboard (types 5 and 0x42), a BillboardTemplate copied into the
// object: 24.8 fixed point motion, an 8.8 animation of a gEffectAnimTextures entry, a life and a fade, and a particle
// callback (gParticleCallbacks). The falling emitters (type 7, particle_newFallingEmitter) throw them.
// docs/formats/runtime.md, "Particles".
//
// src: src/game/Effects/ObjectList/objectlist.c (effect_spawnBillboard, effect_updateBillboard, gParticleCallbacks)
// src: src/game/Particle/FallingParticle/fallingparticle.c (particle_newFallingEmitter, particle_updateFallingEmitter,
//      particle_spawnFallingParticle, particle_updateFallingParticle)
// src: src/game/Cutscene/SeqEvents/seqevents.c:cutscene_handleEvent2 (commands 0x0A, 0x0B)

import type { Billboard, BillboardTemplate, FallingEmitter, PointRef } from './objects.ts';
import { sinBinAngle, cosBinAngle } from './style.ts';
import type { ParticleWorld } from './world.ts';
import { updateGrowingBillboard } from './droplets.ts';

const f = Math.fround;
const s16 = (x: number) => (x << 16) >> 16;
const toS16 = (x: number) => s16(Math.trunc(x));

/** BillboardTemplate.flags (include/effects.h). */
export const BILLBOARD = {
  ENV_COLOR: 0x1,
  PINGPONG: 0x2,
  FLIP_S: 0x4,
  FLIP_T: 0x8,
  DIE_AT_END: 0x20,
  DIE_AT_START: 0x40,
  LOOPED: 0x80,
  CUSTOM_MODE: 0x100,
  TWO_CYCLE: 0x200,
} as const;

/** gParticleCallbacks indices that the playback ports. */
export const BILLBOARD_CALLBACK = { FALLING: 0, GROWING: 9 } as const;

/** effect_spawnBillboard: a billboard of type 0x42 (altType) or 5 with a copy of the template. */
export function spawnBillboard(w: ParticleWorld, t: BillboardTemplate, altType: number, onDeath: number, owner: number, list: number): Billboard {
  return w.link<Billboard>({ kind: 'billboard', type: altType ? 0x42 : 5, list, owner, dead: false, serial: 0, tmpl: { ...t }, onDeath });
}

/**
 * effect_updateBillboard: the life falls by gFrameTicks (0x7FFF: never) and the billboard ends at 0; a fadeStep above 0
 * takes the alpha down by that much a frame (it ends when the alpha would reach it). Then the callback runs. While it
 * lives, velY grows by accelY, x, y and z (24.8 with subX, subY, subZ) move by their velocities a tick, and the 8.8 frame
 * steps by frameStep a tick: past the last frame it ends (DIE_AT_END), turns back (PINGPONG) or wraps; below 0 the same
 * with DIE_AT_START. The onDeath callbacks are counted, not run. Returns true when it ends.
 */
export function updateBillboard(w: ParticleWorld, b: Billboard): boolean {
  const t = b.tmpl;
  let finished = false;
  if (t.life !== 0x7fff) {
    t.life = s16(t.life - w.ticks);
    if (t.life < 0) {
      t.life = 0;
      finished = true;
    }
  }
  if (t.fadeStep > 0) {
    if (t.fadeStep < t.primA) t.primA -= t.fadeStep;
    else {
      t.life = 0;
      finished = true;
    }
  }
  if (t.callback !== -1) {
    if (t.callback === BILLBOARD_CALLBACK.FALLING) updateFallingParticle(w, b);
    else if (t.callback === BILLBOARD_CALLBACK.GROWING) updateGrowingBillboard(w, b);
    else w.notPorted(`gParticleCallbacks[${t.callback}]`);
  }
  if (t.life !== 0) {
    t.velY = s16(t.velY + t.accelY);
    let p = ((t.y << 8) | t.subY) + t.velY * w.ticks;
    t.y = s16(p >> 8);
    t.subY = p & 0xff;
    p = ((t.x << 8) | t.subX) + t.velX * w.ticks;
    t.x = s16(p >> 8);
    t.subX = p & 0xff;
    p = ((t.z << 8) | t.subZ) + t.velZ * w.ticks;
    t.z = s16(p >> 8);
    t.subZ = p & 0xff;
    if (t.frameStep !== 0) {
      const limit = ((w.animFrameCounts?.[t.anim] ?? 1) << 8) - 1;
      let frame = s16(t.frame + t.frameStep * w.ticks);
      if (limit < frame) {
        if (t.flags & BILLBOARD.DIE_AT_END) {
          t.life = 0;
          finished = true;
        } else {
          t.flags |= BILLBOARD.LOOPED;
          if (t.flags & BILLBOARD.PINGPONG) {
            frame = limit - (frame % limit);
            t.frameStep = s16(-t.frameStep);
          } else
            do frame -= limit;
            while (limit < frame);
        }
      } else if (frame < 0) {
        if (t.flags & BILLBOARD.DIE_AT_START) {
          t.life = 0;
          finished = true;
        } else if (t.flags & BILLBOARD.PINGPONG) {
          frame = -frame % limit;
          t.frameStep = s16(-t.frameStep);
        } else
          do frame += limit;
          while (frame < 0);
      }
      t.frame = s16(frame);
    }
  } else finished = true;
  if (finished && b.onDeath !== -1) w.notPorted(`gObjectCallbacks[${b.onDeath}]`);
  return finished;
}

/** The arguments of particle_newFallingEmitter after the follow pointer: the particles' template. */
export type FallingEmitterArgs = Omit<FallingEmitter, 'kind' | 'type' | 'list' | 'owner' | 'dead' | 'serial'>;

/** particle_newFallingEmitter: a falling emitter (type 7) with the fields as given. */
export function newFallingEmitter(w: ParticleWorld, a: FallingEmitterArgs, owner: number, list: number): FallingEmitter {
  return w.link<FallingEmitter>({ ...a, kind: 'fallingEmitter', type: 7, list, owner, dead: false, serial: 0 });
}

/**
 * particle_updateFallingEmitter: at the followed point (each coordinate to an s16) or at (x, y, z), `count` falling
 * particles, then 4 more with 1.5 times velY and twice velYRange, all round, 15 out. Then the timer falls by
 * gFrameTicks and the emitter ends below 0. A followed point that the host does not know makes no particle this frame.
 * Returns true when the emitter ends.
 */
export function updateFallingEmitter(w: ParticleWorld, e: FallingEmitter): boolean {
  let at: [number, number, number] | undefined = [e.x, e.y, e.z];
  if (e.follow) {
    const p = w.host.point?.(e.follow);
    at = p && [toS16(p[0]), toS16(p[1]), toS16(p[2])];
  }
  if (at) {
    const [x, y, z] = at;
    for (let i = 0; i < e.count; i++)
      spawnFallingParticle(w, e.animIndex, e.fall, x, y, z, 0, 360, e.velY, e.velYRange, e.speed, e.speedRange, 15, e.minSize, e.size, e.owner, e.list);
    for (let i = 0; i < 4; i++)
      spawnFallingParticle(w, e.animIndex, e.fall, x, y, z, 0, 360, Math.trunc((e.velY * 3) / 2), e.velYRange * 2, e.speed, e.speedRange, 15, e.minSize, e.size, e.owner, e.list);
  }
  const timer = e.timer - w.ticks;
  if (timer < 0) return true;
  e.timer = timer;
  return false;
}

/** RAND_SPREAD: (math_random() % range) - (range >> 1) on u32s (the full 32-bit number: the matched asm does not mask the
 *  u8 view's value before the divu), as an s32. */
const spread = (w: ParticleWorld, range: number) => ((w.random() % (range >>> 0)) - ((range >> 1) >>> 0)) | 0;

/**
 * particle_spawnFallingParticle: one billboard of gEffectAnimTextures[animIndex] around (x, y, z), `radius` out at
 * angle + 180 degrees (+ spread), moving out at `speed` (+ spread) and up at `velY` (+ spread), falling by 160 a tick
 * squared (8.8), 400 ticks, size `size`, colour (0x68, 0x38, 0x10) for kind 2 else white, animated at a frame a tick,
 * with callback 0 (particle_updateFallingParticle), which ends it at the spawn height. The random numbers: the angle,
 * the speed and velY spreads, then unk2B (the pulse phase). The template's subX, subY, subZ and env colour are stack
 * bytes the C leaves unset: 0 here.
 */
export function spawnFallingParticle(
  w: ParticleWorld, animIndex: number, kind: number, x: number, y: number, z: number, angle: number, angleSpread: number,
  velY: number, velYRange: number, speed: number, speedRange: number, radius: number, minSize: number, size: number, owner: number, list: number,
): Billboard {
  const floorY = y;
  angle = f(angle + 180);
  angle = f(angle + spread(w, angleSpread));
  const sine = f(Math.sin(f(angle * f(0.01745329238))));
  const cosine = f(Math.cos(f(angle * f(0.01745329238))));
  let dist = f(speed);
  if (speedRange === 0) speedRange = 1;
  dist = f(dist + spread(w, speedRange));
  const outSpeed = dist;
  x = toS16(f(x + f(radius * sine)));
  z = toS16(f(z + f(radius * cosine)));
  y = s16(y + 1);
  const upSpeed = velY + spread(w, velYRange);
  const [r, g, b] = kind === 2 ? [0x68, 0x38, 0x10] : [0xff, 0xff, 0xff];
  return spawnBillboard(
    w,
    {
      anim: animIndex, unk4: ((minSize << 16) | (floorY & 0xffff)) | 0, unk8: kind, frame: 0, frameStep: 0x100, x, y, z,
      velX: toS16(f(outSpeed * sine)), velZ: toS16(f(outSpeed * cosine)), unk1A: s16(size), subX: 0, subZ: 0, subY: 0, callback: BILLBOARD_CALLBACK.FALLING,
      velY: s16(upSpeed), accelY: -160, width: s16(size), height: s16(size), life: 400, fadeStep: 0, unk2B: w.random() & 0xff,
      primR: r, primG: g, primB: b, primA: 0xff, envR: 0, envG: 0, envB: 0, flags: 0,
    },
    0,
    -1,
    owner,
    list,
  );
}

/**
 * particle_updateFallingParticle (gParticleCallbacks[0]): kind 1 pulses (the phase unk2B steps by 6 a tick, the base size
 * unk1A falls to 0.99 of itself a frame, width (sin + 3) / 3 and height (cos + 3) / 3 of it); the other kinds shrink by 4
 * a tick to the minimum size (unk4's high half). At or below its floor height (unk4's low half) the particle's life is 0
 * (it ends); falling within 64 above it, its alpha is 4 times the height. Kind 0's floor sprite and sound are counted,
 * not run.
 */
export function updateFallingParticle(w: ParticleWorld, b: Billboard): void {
  const t = b.tmpl;
  const kind = t.unk8;
  if (kind === 1) {
    t.unk2B = (t.unk2B + w.ticks * 4 + w.ticks * 2) & 0xff;
    t.unk1A = toS16(f(t.unk1A * f(0.99)));
    const size = t.unk1A;
    t.width = toS16(f(f(f(sinBinAngle(w, t.unk2B) + 3) * size) * f(1 / 3)));
    t.height = toS16(f(f(f(cosBinAngle(w, t.unk2B) + 3) * size) * f(1 / 3)));
  } else {
    const minSize = t.unk4 >> 16;
    if (minSize !== t.width) {
      let v = t.width - w.ticks * 4;
      if (v < minSize) v = minSize;
      t.height = t.width = s16(v);
    }
  }
  const v = t.y;
  const floorY = s16(t.unk4 & 0xffff);
  if (floorY >= v) {
    t.life = 0;
    if (kind === 0) w.notPorted('particle_updateFallingParticle (kind 0: floor sprite, sound)');
  } else {
    const above = v - floorY;
    if (t.velY < 0 && above < 64) t.primA = (above * 4) & 0xff;
  }
}

/**
 * The falling emitters of cutscene_handleEvent2 for a span, following the dispatcher's `pos`: command 0x0A,
 * gEffectAnimTextures[3] kind 3, 2 particles a frame (and 4 more), velY 800 (+-600), speed 400 (+-100), size 455
 * shrinking to 102; command 0x0B, entry 0x2F kind 1, 6 a frame, velY 2000 (+-500), speed 400 (+-100), size 1024 pulsing.
 */
export function cutsceneFallingEmitter(w: ParticleWorld, command: number, follow: PointRef, duration: number, owner: number, list: number): FallingEmitter {
  const common = { follow, x: 0, y: 0, z: 0, timer: s16(duration) };
  return newFallingEmitter(
    w,
    command === 0x0a
      ? { ...common, animIndex: 3, fall: 3, velY: 0x320, velYRange: 0x4b0, speed: 0x190, speedRange: 0xc8, minSize: 0x66, size: 0x1c7, count: 2 }
      : { ...common, animIndex: 0x2f, fall: 1, velY: 0x7d0, velYRange: 0x3e8, speed: 0x190, speedRange: 0xc8, minSize: 0x400, size: 0x400, count: 6 },
    owner,
    list,
  );
}
