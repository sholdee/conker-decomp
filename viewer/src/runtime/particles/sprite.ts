// Sprite particles: the ParticleDesc particles of object types 0x2B, 0x52 and 0x47 (particle_newSpriteParticleWithFloor),
// their per-frame update and their colours. docs/formats/runtime.md, "Particles".
//
// src: src/game/Particle/SpriteParticle/spriteparticle.c (particle_newSpriteParticleWithFloor,
//      particle_updateSpriteParticle, particle_getSpritePrimColor, particle_getSpriteEnvColor)
// src: include/effects.h (ParticleDesc, PARTICLE_*)

import type { Vec3 } from './objects.ts';

const f = Math.fround;

/** ParticleDesc.flags (include/effects.h). */
export const PARTICLE = {
  LIFETIME: 0x1,
  GRAVITY: 0x2,
  MOVE: 0x4,
  ANIM_PINGPONG: 0x8,
  ANIM_END_KILLS: 0x10,
  ANIM_START_KILLS: 0x20,
  FLIP_S: 0x40,
  FLIP_T: 0x80,
  FADE: 0x200,
  SCALE: 0x400,
  SCALE_MUL: 0x800,
  USE_OFFSET: 0x1000,
  HANDLERS: 0x4000,
  DRAW_FUNC: 0x8000,
  LIT: 0x10000,
  VIEW_MASK: 0x20000,
  VIEWS: 0x40000,
  SCALE_WIDTH_ONLY: 0x80000,
  SCALE_HEIGHT_ONLY: 0x100000,
  MAX_SIZE: 0x200000,
  MIN_SIZE: 0x400000,
} as const;

/** ParticleDesc (include/effects.h), without the zone pointer. Integer fields keep their C widths when they change. */
export interface ParticleDesc {
  setGeometryMode: number;
  clearGeometryMode: number;
  /** Low byte: gEffectRenderModes index; high byte: the particle_setCombineMode combiner. */
  renderMode: number;
  /** s16. */
  timer: number;
  /** 16.16 animation frame. */
  frame: number;
  frameRate: number;
  r: number;
  g: number;
  b: number;
  a: number;
  r2: number;
  g2: number;
  b2: number;
  /** u8. */
  alpha: number;
  brightness: number;
  /** gEffectTextures index. */
  texture: number;
  fadeStart: number;
  fadeRate: number;
  scaleStart: number;
  scaleRate: number;
  width: number;
  height: number;
  pos: Vec3;
  offset: Vec3;
  vel: Vec3;
  gravity: number;
  flags: number;
  primColorMode: number;
  envColorMode: number;
  /** gSpriteUpdateFuncs index, -1 for none. */
  updateFunc: number;
  deathFunc: number;
  drawFunc: number;
  handlerSet: number;
  views: number;
  minSize: number;
  maxSize: number;
}

/** A ParticleDesc with the values a spawn function does not set: zero, as the C's stack copy holds garbage there only
 *  for fields that the flags make unused. */
export function emptyDesc(): ParticleDesc {
  return {
    setGeometryMode: 0, clearGeometryMode: 0, renderMode: 0, timer: 0, frame: 0, frameRate: 0, r: 0, g: 0, b: 0, a: 0, r2: 0, g2: 0, b2: 0, alpha: 0,
    brightness: 0, texture: 0, fadeStart: 0, fadeRate: 0, scaleStart: 0, scaleRate: 0, width: 0, height: 0, pos: [0, 0, 0], offset: [0, 0, 0],
    vel: [0, 0, 0], gravity: 0, flags: 0, primColorMode: 0, envColorMode: 0, updateFunc: -1, deathFunc: -1, drawFunc: -1, handlerSet: 0, views: 0,
    minSize: 0, maxSize: 0,
  };
}

/** The object type of a sprite particle of `kind` (0x2B, 0x52 or 0x47). src: spriteparticle.c:particle_newSpriteParticleWithFloor */
export const spriteParticleType = (kind: number): number => (kind === 1 ? 0x52 : kind === 2 ? 0x47 : 0x2b);

const s16 = (x: number) => (x << 16) >> 16;

/** What particle_updateSpriteParticle does before the update function: returns true when the particle dies this frame.
 *  `frameCount` is gEffectTextures[texture].frameCount. `prevPos` gets the position before the move. */
export function stepSpriteDesc(d: ParticleDesc, ticks: number, delta: number, frameCount: number, prevPos: Vec3): boolean {
  let dead = false;
  if (d.flags & PARTICLE.LIFETIME) {
    d.timer = s16(d.timer - ticks);
    if (d.timer < 0) dead = true;
  }
  if (d.flags & PARTICLE.GRAVITY) d.vel[1] = f(d.vel[1] + f(d.gravity * delta));
  prevPos[0] = d.pos[0];
  prevPos[1] = d.pos[1];
  prevPos[2] = d.pos[2];
  if (d.flags & PARTICLE.MOVE) {
    d.pos[0] = f(d.pos[0] + f(d.vel[0] * delta));
    d.pos[1] = f(d.pos[1] + f(d.vel[1] * delta));
    d.pos[2] = f(d.pos[2] + f(d.vel[2] * delta));
  }
  if (d.flags & PARTICLE.FADE && d.timer < d.fadeStart) {
    const i = s16(Math.trunc(d.timer * d.fadeRate));
    if (i < d.alpha) d.alpha = i & 0xff;
  }
  if (d.flags & PARTICLE.SCALE && d.timer < d.scaleStart) {
    if (d.flags & PARTICLE.SCALE_MUL) {
      const widthOnly = d.flags & PARTICLE.SCALE_WIDTH_ONLY;
      const heightOnly = !widthOnly && d.flags & PARTICLE.SCALE_HEIGHT_ONLY;
      for (let i = ticks; i !== 0; i--) {
        if (!heightOnly) d.width = f(d.width * d.scaleRate);
        if (!widthOnly) d.height = f(d.height * d.scaleRate);
      }
    } else {
      if (!(d.flags & PARTICLE.SCALE_WIDTH_ONLY)) d.height = f(d.height + f(d.scaleRate * ticks));
      if (!(d.flags & PARTICLE.SCALE_HEIGHT_ONLY)) d.width = f(d.width + f(d.scaleRate * ticks));
    }
  }
  if (!dead && d.frameRate !== 0) {
    const rate = d.frameRate;
    const maxFrame = (frameCount << 16) - 1;
    d.frame = (d.frame + rate * ticks) | 0;
    if (maxFrame < d.frame) {
      if (d.flags & PARTICLE.ANIM_END_KILLS) dead = true;
      else if (d.flags & PARTICLE.ANIM_PINGPONG) {
        d.frame = maxFrame - (d.frame % maxFrame);
        d.frameRate = -rate;
      } else
        do d.frame -= maxFrame;
        while (maxFrame < d.frame);
    } else if (d.frame < 0) {
      if (d.flags & PARTICLE.ANIM_START_KILLS) dead = true;
      else if (d.flags & PARTICLE.ANIM_PINGPONG) {
        d.frame = -d.frame % maxFrame;
        d.frameRate = -rate;
      } else
        do d.frame += maxFrame;
        while (d.frame < 0);
    }
  }
  return dead;
}

/** particle_getSpritePrimColor: [r, g, b, a] by primColorMode. */
export function spritePrimColor(d: ParticleDesc): [number, number, number, number] {
  switch (d.primColorMode) {
    case 1:
      return [0, 0, 0, (d.a * d.alpha) >> 8];
    case 2:
      return [d.r, d.g, d.b, (d.a * d.alpha) >> 8];
    case 3:
      return [d.r2, d.g2, d.b2, (d.a * d.alpha) >> 8];
    case 4:
    case 6:
      return [0, 0, 0, 0];
    case 5:
      return [0, 0, 0, d.alpha];
    case 7:
      return [d.r, d.g, d.b, d.alpha];
    case 8:
      return [d.r, d.g, d.b, 0];
    default:
      return [(d.r * d.brightness) >> 8, (d.g * d.brightness) >> 8, (d.b * d.brightness) >> 8, 0];
  }
}

/** particle_getSpriteEnvColor: [r, g, b, a] by envColorMode. */
export function spriteEnvColor(d: ParticleDesc): [number, number, number, number] {
  switch (d.envColorMode) {
    case 1:
    case 5:
      return [0, 0, 0, 0];
    case 2:
      return [d.brightness, d.brightness, d.brightness, 0];
    case 8:
      return [0, 0, 0, d.alpha];
    case 3:
      return [d.r, d.g, d.b, 0];
    case 4:
    case 6:
      return [d.r2, d.g2, d.b2, d.alpha];
    case 7:
      return [d.brightness, d.brightness, d.brightness, d.alpha];
    case 9:
      return [d.r, d.g, d.b, d.alpha];
    default:
      return [d.brightness, d.brightness, d.brightness, (d.a * d.alpha) >> 8];
  }
}
