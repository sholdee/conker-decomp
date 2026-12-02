// Screen sprites: texture rectangles drawn on the screen over the view (types 0x5D and 0x57), such as the blood that the
// cutscene command 0x48 splats on the camera (blood_spawnSplat). docs/formats/runtime.md, "Particles".
//
// src: src/game/Sprite/ScreenSprite/screensprite.c (sprite_newScreenSprite, sprite_overlapsScreenSprite,
//      sprite_updateScreenSprite, gScreenSpriteUpdates)
// src: src/game/Effects/Blood/blood.c (blood_spawnSplat, blood_updateSplat)
// src: src/game/Cutscene/SeqEvents/seqevents.c:cutscene_handleEvent2 (0x48)

import type { ScreenSprite, ScreenSpriteInfo } from './objects.ts';
import type { ParticleWorld } from './world.ts';

const f = Math.fround;
const s16 = (x: number) => (x << 16) >> 16;

/** ScreenSpriteInfo.flags (screensprite.c). */
export const SCREEN_SPRITE = { TIMER: 0x1, FLIP_S: 0x2, FLIP_T: 0x4, FADE: 0x8, TYPE_57: 0x20 } as const;

/** gScreenSpriteUpdates indices that the playback ports. */
export const SCREEN_UPDATE = { BLOOD_SPLAT: 3 } as const;

/**
 * sprite_newScreenSprite(info, flags, kinds, kindCount, extraSize, owner, list): a screen sprite of type 0x57 (info flag
 * 0x20) or 0x5D with a copy of `info` and update function `updateFunc`; null when `kinds` are given and the rectangle
 * overlaps a live sprite of one of those kinds (sprite_overlapsScreenSprite).
 */
export function newScreenSprite(w: ParticleWorld, info: ScreenSpriteInfo, updateFunc: number, kinds: number[] | null, owner: number, list: number): ScreenSprite | null {
  if (kinds && kinds.length && overlapsScreenSprite(w, info.pos, [info.halfWidth, info.halfHeight], kinds)) return null;
  return w.link<ScreenSprite>({
    kind: 'screenSprite',
    type: info.flags & SCREEN_SPRITE.TYPE_57 ? 0x57 : 0x5d,
    list,
    owner,
    dead: false,
    serial: 0,
    info: structuredClone(info),
    updateFunc,
  });
}

/**
 * sprite_overlapsScreenSprite: whether a live sprite of types 0x5D or 0x57, in either list, of one of `kinds`, has its
 * centre within the rectangle centre +- (halfSize + its own half size).
 */
export function overlapsScreenSprite(w: ParticleWorld, center: readonly number[], halfSize: readonly number[], kinds: number[]): boolean {
  for (let list = 0; list < 2; list++)
    for (const type of [0x5d, 0x57])
      for (const o of w.lists[list][type]) {
        if (o.dead || o.kind !== 'screenSprite' || !kinds.includes(o.info.kind)) continue;
        const wx = f(halfSize[0] + o.info.halfWidth);
        const hy = f(halfSize[1] + o.info.halfHeight);
        const p = o.info.pos;
        if (f(center[0] - wx) <= p[0] && p[0] <= f(center[0] + wx) && f(center[1] - hy) <= p[1] && p[1] <= f(center[1] + hy)) return true;
      }
  return false;
}

/**
 * sprite_updateScreenSprite: with flag 1 the timer counts down by gFrameTicks (below 0 the sprite ends); the update
 * function runs (false ends it); with flag 8, below fadeStart the alpha (color1) falls to timer * fadeRate (an s16).
 * Returns true when the sprite ends.
 */
export function updateScreenSprite(w: ParticleWorld, s: ScreenSprite): boolean {
  const i = s.info;
  let finished = false;
  if (i.flags & SCREEN_SPRITE.TIMER) {
    i.timer = s16(i.timer - w.ticks);
    if (i.timer < 0) finished = true;
  }
  const fn = s.updateFunc & 0xf;
  if (fn !== 0 && !finished) {
    if (fn === SCREEN_UPDATE.BLOOD_SPLAT) {
      if (!updateBloodSplat(w, s)) finished = true;
    } else w.notPorted(`gScreenSpriteUpdates[${fn}]`);
  }
  if (i.flags & SCREEN_SPRITE.FADE && i.timer < i.fadeStart) {
    const a = s16(i.timer * i.fadeRate);
    if (a < i.color1[3]) i.color1[3] = a & 0xff;
  }
  return finished;
}

/** The arguments of blood_spawnSplat after the position. */
export interface BloodSplatArgs {
  size: number;
  gravity: number;
  spread: number;
  alpha: number;
  endAlpha: number;
  delay: number;
  lifetime: number;
  fadeStart: number;
  fadeRate: number;
}

const splatRender = { renderMode: 7, combiner: 60, primMode: 0, envMode: 9 } as const;

/**
 * blood_spawnSplat: a splat (kind 2, texture 0x3A or 0x3B, flipped at random; t also flipped at random for 0x3A) of half
 * size `size` at `pos` on the screen, update function 3 (blood_updateSplat): it grows by (0.1 to 0.2) * size a tick and
 * drifts by up to 0.006 * pos a tick for `delay` ticks, then runs down. None when it overlaps a live kind 2 sprite.
 * With it, (100 to 400) * size / 1000 - 1 (rounded up) sparks (kind 3, texture 0x3C or 0x3D, flipped at random, 50 ticks,
 * fading over the last 16) at a random angle (1.3 to 1.6) * size out. Render mode 7, combiner 60, prim colour mode 0,
 * env colour mode 9 (colorLevel grey with color1's alpha). The random numbers in the C's order: the growth, the two
 * drifts, the texture, the s flip, the t flip (0x3A only); then the spark count and the two spark sizes, and for each
 * spark its angle, distance, texture and two flips.
 */
export function spawnBloodSplat(w: ParticleWorld, pos: [number, number], a: BloodSplatArgs, owner: number, list: number): ScreenSprite | null {
  const size = f(a.size);
  const growth = f(f(f(f(w.randomFloat() * 100) + 100) * size) * f(0.001));
  const vx = f(f(f(w.randomFloat() * 6) * pos[0]) * f(0.001));
  const vy = f(f(f(w.randomFloat() * 6) * pos[1]) * f(0.001));
  const texture = [0x3a, 0x3b][w.random() & 1];
  const flip = w.random() & 1 ? 2 : 0;
  const flags = (texture === 58 ? (w.random() & 1 ? 4 : 0) : 0) | 9 | flip;
  const info: ScreenSpriteInfo = {
    pos: [f(pos[0]), f(pos[1])], halfWidth: size, halfHeight: size, texture, timer: s16(a.lifetime), flags, fadeStart: s16(a.fadeStart), fadeRate: s16(a.fadeRate), kind: 2,
    color1: [0xff, 0xff, 0xff, a.alpha & 0xff], color2: [0xff, 0xff, 0xff, 0xff], colorLevel: a.endAlpha & 0xff, ...splatRender, colorDither: 128, alphaDither: 32,
  };
  const splat = newScreenSprite(w, info, SCREEN_UPDATE.BLOOD_SPLAT, [2], owner, list);
  if (!splat) return null;
  splat.splat = { timer: s16(a.delay), growth, velocity: [vx, vy], gravity: f(a.gravity), spread: f(a.spread) };
  const scale = f(f(size + size) * 0.5);
  let count = f(f(f(f(w.randomFloat() * 300) + 100) * size) * f(0.001));
  const sw = f(f(f(f(w.randomFloat() * 120) + 80) * f(size * scale)) * f(0.0001));
  const sh = f(f(f(f(w.randomFloat() * 120) + 80) * f(size * scale)) * f(0.0001));
  const spark: ScreenSpriteInfo = {
    pos: [0, 0], halfWidth: sw, halfHeight: sh, texture: 0, timer: 50, flags: 9, fadeStart: 16, fadeRate: 15, kind: 3,
    color1: [0xff, 0xff, 0xff, a.alpha & 0xff], color2: [0xff, 0xff, 0xff, 0xff], colorLevel: a.endAlpha & 0xff, ...splatRender, colorDither: 64, alphaDither: 0,
  };
  while (count > 1) {
    const angle = w.random() & 0xff;
    const cosine = w.cosBin((angle - 64) & 0xff);
    const sine = w.cosBin(angle);
    const distance = f(f(f(f(w.randomFloat() * 300) + 1300) * scale) * f(0.001));
    spark.pos = [f(pos[0] + f(distance * sine)), f(pos[1] + f(distance * cosine))];
    spark.texture = [0x3c, 0x3d][w.random() & 1];
    spark.flags &= ~6;
    if (w.random() & 1) spark.flags |= 2;
    if (w.random() & 1) spark.flags |= 4;
    newScreenSprite(w, spark, 0, null, owner, list);
    count = f(count - 1);
  }
  return splat;
}

/**
 * blood_updateSplat (gScreenSpriteUpdates[3]): while its timer is above 0 it counts down by gFrameTicks, drifts by its
 * velocity and grows by `growth` (each times gFrameDelta); then it falls (y by vel.y * dt + gravity * dt^2 / 2, vel.y by
 * gravity * dt) and grows by |mean x velocity| * spread * dt. It ends beyond 200 from the centre on either axis.
 */
export function updateBloodSplat(w: ParticleWorld, s: ScreenSprite): boolean {
  const m = s.splat;
  if (!m) return true;
  const i = s.info;
  const dt = w.delta;
  if (m.timer > 0) {
    m.timer = s16(m.timer - w.ticks);
    i.pos[0] = f(i.pos[0] + f(m.velocity[0] * dt));
    i.pos[1] = f(i.pos[1] + f(m.velocity[1] * dt));
    i.halfWidth = f(i.halfWidth + f(m.growth * dt));
    i.halfHeight = f(i.halfHeight + f(m.growth * dt));
  } else {
    let ax = m.velocity[0];
    let ay = m.velocity[1];
    i.pos[1] = f(i.pos[1] + f(f(m.velocity[1] * dt) + f(f(f(m.gravity * dt) * dt) * 0.5)));
    m.velocity[1] = f(m.velocity[1] + f(m.gravity * dt));
    ax = f(ax + m.velocity[0]);
    ay = f(ay + m.velocity[1]);
    ax = f(ax * 0.5);
    ay = f(ay * 0.5);
    void ay;
    const growth = f(Math.abs(ax) * m.spread);
    i.halfWidth = f(i.halfWidth + f(growth * dt));
    i.halfHeight = f(i.halfHeight + f(growth * dt));
  }
  return !(i.pos[0] > 200 || i.pos[0] < -200 || i.pos[1] > 200 || i.pos[1] < -200);
}

/**
 * The cutscene command 0x48 with unk4 0: blood_spawnSplat at a random point (x -100 to 100, y -150 to 150), half size 10
 * to 30, gravity 0.035 to 0.1, spread 0.2 to 0.36, alpha 100 to 200, endAlpha 0xFF, a delay of 4 to 6 ticks, the span
 * as its lifetime, fading over the last 4 ticks by 0x40, list 1. The random numbers: x, y, size, gravity, spread, alpha,
 * delay (the arguments left to right), then blood_spawnSplat's.
 */
export function cutsceneBloodSplat(w: ParticleWorld, duration: number, owner: number): ScreenSprite | null {
  const x = f(f(w.randomFloat() * 200) + -100);
  const y = f(f(w.randomFloat() * 300) + -150);
  const size = f(f(w.randomFloat() * 20) + 10);
  const gravity = f(f(f(w.randomFloat() * 65) + 35) * f(0.001000000047));
  const spread = f(f(f(w.randomFloat() * 160) + 200) * f(0.001000000047));
  const alpha = ((w.random() >>> 0) % 101) + 100;
  const delay = ((w.random() >>> 0) % 3) + 4;
  return spawnBloodSplat(w, [x, y], { size, gravity, spread, alpha, endAlpha: 0xff, delay, lifetime: duration, fadeStart: 4, fadeRate: 0x40 }, owner, 1);
}
