// The colour emitter of the cutscenes (command 0x1B cases 3 and 4, particle_startColorEmitter): a timed effect that
// lets rising, wobbling smoke sprites go at its position for its span, after a flash burst (case 3): a flash sprite,
// a spray of drops, a short point light and a white flash of the screen. docs/formats/runtime.md, "Particles".
//
// src: src/game/Particle/ColorEmitter/coloremitter.c (particle_spawnFlashBurst, particle_startColorEmitter,
//      particle_updateColorEmitter)
// src: src/game/Effects/BoneBeamParticle/bonebeamparticle.c (effect_spawnFlashParticle, gFlashTextures)
// src: src/game/Particle/BurstConfigs/burstconfigs.c:particle_spawnDropSprayAtAngles
// src: src/game/Particle/HitImpact/hitimpact.c:particle_spawnShortLightFlash
// src: src/game/Screen/ViewEffects/vieweffects.c (screen_spawnFlash, screen_updateFlash, screen_drawFlash)
// src: src/game/Particle/SmokeEmitter/smokeemitter.c:particle_wobbleSmoke
// src: src/game/Particle/SpriteParticle/spriteparticle.c (particle_wobbleSpriteOffset, particle_applyDrag)

import type { ColorEmitterData, FlashData, LightEffect, SpriteParticle, TimedEffect, Vec3, WobbleData } from './objects.ts';
import { PARTICLE, emptyDesc } from './sprite.ts';
import { dirFromBinAngles } from './splash.ts';
import { spawnSteamParticle } from './steam.ts';
import { newLightEffect } from './blast.ts';
import type { FloorHit } from './collision.ts';
import { SPRITE_UPDATE, TICK, type ParticleWorld } from './world.ts';

const f = Math.fround;
const s16 = (x: number) => (x << 16) >> 16;

/** gTimedEffectDrawFuncs[3]: screen_drawFlash. */
export const FLASH_DRAW = 3;

/** gFlashTextures (bonebeamparticle.c). */
const FLASH_TEXTURES = [0x60, 0x61, 0x62, 0x63];

/**
 * effect_spawnFlashParticle: a still sprite particle (kind 1: type 0x52) of one of the four flash textures, white, half
 * size `size`, that lives `lifetime + 1` ticks and fades over its last 3 (alpha = timer * 0x55). Render mode 3 with
 * combiner 0x22, prim colour mode 6, env colour mode 8, drawn in the views of `views`. The random numbers: the texture,
 * then the two flip bits (FLIP_S first). The C leaves minSize and maxSize unset (no flag reads them) and keeps no
 * floor hit (particle_newOwnedSpriteParticle).
 */
export function spawnFlashParticle(w: ParticleWorld, lifetime: number, alpha: number, size: number, pos: Vec3, views: number, owner: number, list: number): SpriteParticle {
  const desc = emptyDesc();
  desc.texture = FLASH_TEXTURES[w.random() & 3];
  desc.renderMode = 0x2203;
  desc.setGeometryMode = 0x200005;
  desc.clearGeometryMode = 0x20000;
  desc.timer = s16(lifetime + 1);
  desc.r = desc.g = desc.b = desc.a = 0xff;
  desc.r2 = desc.g2 = desc.b2 = 0xff;
  desc.alpha = alpha & 0xff;
  desc.brightness = 0xff;
  desc.width = desc.height = f(size);
  desc.pos = [pos[0], pos[1], pos[2]];
  desc.fadeStart = 3;
  desc.fadeRate = 0x55;
  desc.scaleStart = 1;
  desc.scaleRate = 1;
  const flipS = w.random() & 1 ? PARTICLE.FLIP_S : 0;
  const flipT = w.random() & 1 ? PARTICLE.FLIP_T : 0;
  desc.flags = (flipS | PARTICLE.LIFETIME | flipT | PARTICLE.FADE | PARTICLE.HANDLERS | PARTICLE.DRAW_FUNC | PARTICLE.VIEWS | 0x800000) >>> 0;
  desc.primColorMode = 6;
  desc.envColorMode = 8;
  desc.views = views & 0xff;
  return w.newSpriteParticle(desc, 1, null, owner, list);
}

/** DropSpray and AngleRange (include/effects.h): the ranges of particle_spawnDropSprayAtAngles. */
export interface DropSpraySpec {
  pos: Vec3;
  /** AngleRange: s16 bases and ranges of the binary yaw and pitch. */
  yawBase: number;
  yawRange: number;
  pitchBase: number;
  pitchRange: number;
  countBase: number;
  countRange: number;
  speedBase: number;
  speedRange: number;
  lifeBase: number;
  lifeRange: number;
  gravityBase: number;
  gravityRange: number;
  alphaBase: number;
  alphaRange: number;
  sizeBase: number;
  sizeRange: number;
  kind: number;
  floorHitChance: number;
  wobbles: number;
  bounceChance: number;
}

/**
 * particle_spawnDropSprayAtAngles: `countBase` to `countBase + countRange` drops (particle_spawnSteamParticle, lit, burst
 * scales 1.4), each at a random binary yaw and pitch from the ranges. The random numbers of each drop, in the C's
 * argument order: the yaw, the pitch, the speed, the gravity, the lifetime, the alpha, the size, the floor-hit chance,
 * the bounce chance, then the drop's own.
 */
export function spawnDropSprayAtAngles(w: ParticleWorld, s: DropSpraySpec, ground: FloorHit | null, owner: number, list: number): void {
  let count = ((w.random() % (s.countRange + 1)) + s.countBase) | 0;
  while (count !== 0) {
    const yaw = (w.random() % (s.yawRange + 1)) + s.yawBase;
    const pitch = (w.random() % (s.pitchRange + 1)) + s.pitchBase;
    const vel = dirFromBinAngles(w, s16(yaw), s16(pitch), f(f(w.randomFloat() * s.speedRange) + s.speedBase));
    const gravity = f(f(w.randomFloat() * s.gravityRange) + s.gravityBase);
    const life = (w.random() % (s.lifeRange + 1)) + s.lifeBase;
    const alpha = ((w.random() % (s.alphaRange + 1)) + s.alphaBase) & 0xff;
    const size = f(f(w.randomFloat() * s.sizeRange) + s.sizeBase);
    const hits = w.randomFloat() < s.floorHitChance ? 1 : 0;
    const bounces = w.randomFloat() < s.bounceChance ? 1 : 0;
    spawnSteamParticle(w, s.pos, vel, s.kind, gravity, s16(life), alpha, size, hits, 1.4, 1.4, 1, ground, s.wobbles, bounces, owner, list);
    count--;
  }
}

/**
 * particle_spawnShortLightFlash (light_createWithEffect): a light effect (type 0x35) holding a point light of colour
 * (255, 232, 171) and radius 20 to 32 at `pos` (truncated to integers), for 4 to 6 ticks. The random numbers: the
 * lifetime, then the radius.
 */
export function spawnShortLightFlash(w: ParticleWorld, pos: Vec3, owner: number, list: number): LightEffect {
  const lifetime = s16((w.random() % 3) + 4);
  const radius = (w.random() % 13) + 20;
  return newLightEffect(w, pos, lifetime, radius, [255, 232, 171], owner, list);
}

/**
 * screen_spawnFlash: a timed effect (tick 0x39 screen_updateFlash, draw 3 screen_drawFlash) that fills view `view` with
 * (r, g, b) for `duration` ticks (an s16; none for 0 or less), its alpha falling from `alpha` to 0: each update sets it
 * to `alpha / duration` (integer) times the time left.
 */
export function spawnScreenFlash(w: ParticleWorld, r: number, g: number, b: number, alpha: number, duration: number, view: number, owner: number, list: number): TimedEffect | null {
  duration = s16(duration);
  if (duration <= 0) return null;
  const data: FlashData = { r: r & 0xff, g: g & 0xff, b: b & 0xff, alpha: alpha & 0xff, view: view & 0xff, alphaStep: s16(Math.trunc((alpha & 0xff) / duration)) };
  return w.newTimedEffect(duration, TICK.SCREEN_FLASH, 1, 0, data, owner, list, FLASH_DRAW);
}

/** screen_updateFlash: the alpha (u8) is alphaStep times the timer. */
export function updateScreenFlash(e: TimedEffect): void {
  const d = e.data as FlashData;
  d.alpha = (d.alphaStep * e.state) & 0xff;
}

/** A timed effect that screen_drawFlash draws in view 0 (the one-player view). */
export function isScreenFlash(o: TimedEffect): boolean {
  return o.drawCallback === FLASH_DRAW && (o.data as FlashData).view === 0;
}

/** The colour flashes of `w` that draw in view 0, in list order: [r, g, b, alpha] each. */
export function screenFlashes(w: ParticleWorld): [number, number, number, number][] {
  const out: [number, number, number, number][] = [];
  for (const o of w.objects())
    if (o.kind === 'timed' && isScreenFlash(o)) {
      const d = o.data as FlashData;
      out.push([d.r, d.g, d.b, d.alpha]);
    }
  return out;
}

/**
 * particle_spawnFlashBurst: a flash particle (12 to 16 ticks, alpha 200 to 255, half size 1700 to 2300, all views), a
 * spray of 12 to 19 drops of kind 12 (any yaw, pitch -64 to -4: upwards; speed 8 to 18, gravity -1.097 to -0.727, 36 to
 * 96 ticks, alpha 200 to 255, half size 280 to 670, floor hit chance 0.6, all bounce), a short light flash, and a white
 * flash of view 0 at alpha 150 to 200 for 8 to 12 ticks. The random numbers in that order (the flash particle's three
 * arguments first, the screen flash's two last).
 */
export function spawnFlashBurst(w: ParticleWorld, pos: Vec3, owner: number, list: number): void {
  const lifetime = (w.random() % 5) + 12;
  const alpha = (w.random() % 56) + 200;
  const size = f(f(w.randomFloat() * 600) + 1700);
  spawnFlashParticle(w, lifetime, alpha, size, pos, 0xff, owner, list);
  spawnDropSprayAtAngles(
    w,
    {
      pos: [pos[0], pos[1], pos[2]],
      countBase: 12,
      countRange: 7,
      yawBase: 0,
      yawRange: 0xff,
      pitchBase: -64,
      pitchRange: 60,
      lifeBase: 36,
      lifeRange: 60,
      alphaBase: 200,
      alphaRange: 55,
      kind: 12,
      wobbles: 1,
      speedBase: 8,
      speedRange: 10,
      gravityBase: f(-1.097),
      gravityRange: f(0.37),
      sizeBase: 280,
      sizeRange: 390,
      floorHitChance: f(0.6),
      bounceChance: 1,
    },
    null,
    owner,
    list,
  );
  spawnShortLightFlash(w, pos, owner, list);
  const flashAlpha = (w.random() % 51) + 150;
  const flashTicks = (w.random() % 5) + 8;
  spawnScreenFlash(w, 0xff, 0xff, 0xff, flashAlpha, flashTicks, 0, owner, list);
}

/**
 * particle_startColorEmitter (US and EU): with `burst` a flash burst first, then a timed effect (tick 0x5B) that lasts
 * `duration` ticks (an s16) at a copy of `pos`. With `randomColors` its particles take one of three colour pairs at
 * random, else the first one.
 */
export function startColorEmitter(w: ParticleWorld, pos: Vec3, duration: number, burst: number, randomColors: number, owner: number, list: number): TimedEffect {
  if (burst & 0xff) spawnFlashBurst(w, pos, owner, list);
  const data: ColorEmitterData = { pos: [pos[0], pos[1], pos[2]], accum: 0, randomColors: randomColors & 0xff };
  return w.newTimedEffect(s16(duration), TICK.COLOR_EMITTER, 1, 0, data, owner, list);
}

/** The colour pairs of particle_updateColorEmitter: [r, g, b] and [r2, g2, b2]. */
const COLORS: [number, number, number][] = [
  [0xef, 0xe0, 0xcd],
  [0x9e, 0x9c, 0xa0],
  [0x9e, 0x9c, 0xa0],
];
const COLORS2: [number, number, number][] = [
  [0x30, 0x30, 0x30],
  [0x9a, 0x69, 0xd2],
  [0xd5, 0x83, 0x91],
];

/**
 * particle_updateColorEmitter (tick 0x5B): adds (0.136 to 0.257) * gFrameDelta to the accumulator, and above 1 spawns a
 * particle for each whole unit: a sprite particle (kind 0: type 0x2B, in the emitter's list) of texture 0x6C at the
 * emitter, rising with gravity 0.191 to 0.342, 110 to 145 ticks, alpha 200 to 255, half size 403 to 773, growing by
 * 1.006579 a tick over its last 120 ticks and fading over its last 40 (alpha = timer * 6). Its offset wobbles on an
 * ellipse of radii 0 to 50 at 4 to 8 steps a tick and its velocity keeps 0.97047 a tick (update function 0x16). Render
 * mode 3 with combiner 0x51, prim colour mode 8, env colour mode 6. The random numbers of each particle: the two phase
 * steps, the two radii, the gravity, the two flip bits (FLIP_T first: the compiled or-chain calls its right end first),
 * the alpha, the timer, the size, then (randomColors) the colour pair. The C leaves views, minSize and maxSize unset (no
 * flag reads them).
 */
export function updateColorEmitter(w: ParticleWorld, e: TimedEffect): void {
  const d = e.data as ColorEmitterData;
  d.accum = f(d.accum + f(f(f(0.136) + f(w.randomFloat() * f(0.12100001))) * w.delta));
  if (!(d.accum > 1)) return;
  do {
    const desc = emptyDesc();
    desc.texture = 0x6c;
    desc.renderMode = 0x5103;
    desc.setGeometryMode = 0x200005;
    desc.fadeStart = 40;
    desc.fadeRate = 6;
    desc.primColorMode = 8;
    desc.envColorMode = 6;
    desc.updateFunc = SPRITE_UPDATE.WOBBLE_SMOKE;
    desc.scaleStart = 120;
    desc.brightness = 0xff;
    desc.scaleRate = f(1.006579);
    desc.pos = [d.pos[0], d.pos[1], d.pos[2]];
    if (d.randomColors === 0) [desc.r, desc.g, desc.b, desc.a, desc.r2, desc.g2, desc.b2] = [0xef, 0xe0, 0xcd, 0xff, 0x30, 0x30, 0x30];
    const step0 = (w.random() % 5) + 4;
    const step1 = (w.random() % 5) + 4;
    const amp0 = f(w.randomFloat() * 50);
    const amp1 = f(w.randomFloat() * 50);
    desc.gravity = f(f(w.randomFloat() * f(0.15100001)) + f(0.19100001));
    const flipT = w.random() & 1 ? PARTICLE.FLIP_T : 0;
    const flipS = w.random() & 1 ? PARTICLE.FLIP_S : 0;
    desc.flags = (0x80de07 & ~(PARTICLE.FLIP_S | PARTICLE.FLIP_T)) | flipS | flipT;
    desc.alpha = ((w.random() % 56) + 200) & 0xff;
    desc.timer = s16((w.random() % 36) + 110);
    desc.width = desc.height = f(f(w.randomFloat() * 370) + 403);
    if (d.randomColors !== 0) {
      const i = w.random() % 3;
      [desc.r, desc.g, desc.b] = COLORS[i];
      desc.a = 0xff;
      [desc.r2, desc.g2, desc.b2] = COLORS2[i];
    }
    const data: WobbleData = { phase: [0, 0], phaseStep: [step0 & 0xff, step1 & 0xff], amplitude: [amp0, amp1], drag: f(0.97047) };
    w.newSpriteParticle(desc, 0, data, e.owner, e.list, null);
    d.accum = f(d.accum - 1);
  } while (d.accum > 1);
}

/**
 * particle_wobbleSmoke (update function 0x16): the offset's x and z go round the wobble ellipse
 * (particle_wobbleSpriteOffset: amplitude * math_cosBinAngleMasked(phase - 0x40), then the phases advance by
 * step * gFrameTicks), then the velocity keeps `drag` once a tick (particle_applyDrag).
 */
export function wobbleSmoke(w: ParticleWorld, p: SpriteParticle): boolean {
  const o = p.data as WobbleData;
  const d = p.desc;
  d.offset[0] = f(o.amplitude[0] * w.cosBin(o.phase[0] - 0x40));
  d.offset[2] = f(o.amplitude[1] * w.cosBin(o.phase[1] - 0x40));
  o.phase[0] = (o.phase[0] + o.phaseStep[0] * w.ticks) & 0xff;
  o.phase[1] = (o.phase[1] + o.phaseStep[1] * w.ticks) & 0xff;
  for (let i = w.ticks; i > 0; i--) {
    d.vel[0] = f(d.vel[0] * o.drag);
    d.vel[1] = f(d.vel[1] * o.drag);
    d.vel[2] = f(d.vel[2] * o.drag);
  }
  return true;
}
