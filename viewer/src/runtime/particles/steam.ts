// The liquids of the effect kinds (steam.c): the marks a landing leaves on the floor, the splashes and the steam
// particles (the wobbling drops of a kind). docs/formats/runtime.md, "Particles".
//
// src: src/game/Particle/Steam/steam.c (particle_spawnKindEmitter, particle_spawnSplash, particle_spawnSteamParticle,
//      particle_updateSteamParticle, particle_wobbleSteamSize, particle_steamFloorHit)

import { KIND_FLAG_A, KIND_FLAG_B, KIND_SPLASH_TEXTURES } from '../../gen/particles.ts';
import type { MotionTrail, QuadSprite, SpriteParticle, SteamData, Vec3 } from './objects.ts';
import { newFloorHit, probeFloor, type CollisionTri, type FloorHit } from './collision.ts';
import { pickKindSplatTexture, pickKindTexture } from './kinds.ts';
import { PARTICLE, emptyDesc } from './sprite.ts';
import { inWorldBounds } from './dust.ts';
import { spawnSquash } from './splash.ts';
import { SPRITE_UPDATE } from './world.ts';
import { emptySpriteDef, spawnSurfaceQuadSprite } from './quad.ts';
import { createMotionTrail, TRAIL_STATE } from './trail.ts';
import type { ParticleWorld } from './world.ts';

const f = Math.fround;

/** gMotionTrailHitFns and gMotionTrailHitKind3Fns indices of the splashes (motiontrail.c). */
export const TRAIL_HIT = { SPLASH_BURST: 7, SPLASH_SPRAY: 4 } as const;

/**
 * particle_spawnKindEmitter: the mark of effect kind `kind` (texture from gKindSplatTexturePickers) laid on the floor
 * triangle at `pos`, of half size `size`, turned by a random binary angle and flipped at random
 * (particle_spawnSurfaceQuadSprite). It lives `lifetime` ticks (-1: 300, not counted down) and fades over its last 32
 * (alpha = lifetime * 7). Lit: combiner 0x3B (texel times shade) with three point lights picked at `pos`; else 0x22.
 * Render mode 2 with `arg6`, else 3.
 * The random numbers: the texture, the angle, then the two flip bits. (`withDrip` starts a DripEffect on a floor that
 * faces up: the ported callers pass 0, so it is not ported.)
 */
export function spawnKindEmitter(
  w: ParticleWorld,
  kind: number,
  size: number,
  alpha: number,
  tri: CollisionTri | null,
  pos: Vec3,
  lifetime: number,
  arg6: number,
  lit: number,
  owner: number,
  list: number,
): QuadSprite | null {
  const def = emptySpriteDef();
  def.fadeStart = 32;
  def.fadeRate = 7;
  const texture = pickKindSplatTexture(kind, () => w.random());
  def.texture = (texture ?? 0) & 0xff;
  def.flags = (lifetime === -1 ? 0 : 1) | (KIND_FLAG_A[kind] ? 0x20000 : 0) | 0x100 | 0x200 | 0x400 | 0x1000 | 0x2000 | 0x4000 | 0x8000;
  def.lifetime = lifetime === -1 ? 300 : lifetime;
  def.frame = 0;
  def.frameSpeed = 0;
  def.alpha = alpha & 0xff;
  def.colorLevel = 0xff;
  def.rgba = [0, 0, 0, 0xff];
  def.renderModes = ((arg6 ? 2 : 3) + ((lit ? 0x3b : 0x22) << 16)) >>> 0;
  def.handlerSet = 0;
  def.primMode = 0;
  def.envMode = 7;
  def.viewportMask = 0xff;
  def.material = 0;
  // The arguments in order: the angle, then the flip's two bits.
  const angle = w.random() & 0xff;
  const flipLow = w.random() & 1;
  const flip = flipLow + (w.random() & 1) * 2;
  return spawnSurfaceQuadSprite(w, def, 0, 0, tri, pos[0], pos[1], pos[2], size, size, angle, flip, { maxLights: lit ? 3 : 0, lightMask: lit ? 0xff : 0 }, owner, list);
}

/**
 * particle_spawnSplash: a motion trail of effect kind `kind` (trail texture gKindSplashTextures[kind]) from `pos` with
 * velocity `vel`: `itemCount` point slots, falling by `size` a tick (TrailMotion.gravity), half width `scale`, living
 * `lifetime` + 16 ticks and fading over the last `fadeStart` by `fadeRate`. With `hitsFloor` it tests the ground once it
 * is full: a hit bursts into a mark or a squash (particle_splashBurst) or, on collision set 3, a kind splash
 * (particle_splashSpray). Drawn with combiner 0x46 (texel times shade) and render mode 3; lit: two point lights. It draws
 * no random number.
 */
export function spawnSplash(
  w: ParticleWorld,
  pos: Vec3,
  vel: Vec3,
  size: number,
  lifetime: number,
  alpha: number,
  scale: number,
  itemCount: number,
  hitsFloor: number,
  burstScale: number,
  altBurstScale: number,
  lit: number,
  kind: number,
  ground: FloorHit | null,
  fadeStart: number,
  fadeRate: number,
  material: number,
  owner: number,
  list: number,
): MotionTrail {
  let flags = (KIND_FLAG_A[kind] ? 0x80 : 0) | 8 | (KIND_FLAG_B[kind] ? 0x20 : 0) | 0x40;
  let hitFn = 0;
  let hitKind3Fn = 0;
  if (hitsFloor) {
    flags |= 3;
    hitFn = TRAIL_HIT.SPLASH_BURST;
    hitKind3Fn = TRAIL_HIT.SPLASH_SPRAY;
  }
  return createMotionTrail(
    w,
    { itemCount, pos, life: (lifetime + 16) << 16 >> 16, flags: 0x35, material },
    {
      halfWidth: scale,
      velocity: vel,
      gravity: size,
      flags,
      texture: KIND_SPLASH_TEXTURES[kind] ?? 0,
      shade: 0xff,
      alpha: alpha & 0xff,
      fadeStart,
      fadeRate,
    },
    TRAIL_STATE.MOVE_AND_APPEND,
    0,
    hitFn,
    hitKind3Fn,
    lit ? 2 : 0,
    lit ? 0xff : 0,
    { setGeometryMode: 0x220005, clearGeometryMode: 0x50600, renderMode: 3, combiner: 0x46, primMode: 0, envMode: 0xc },
    ground,
    { kind, burstScale: Math.fround(burstScale), altBurstScale: Math.fround(altBurstScale) },
    owner,
    list,
  );
}

/** SteamWobble.flags (steam.c): no size wobble; bounce on the floor instead of bursting. */
export const WOBBLE = { FIXED_SIZE: 1, BOUNCE: 2 } as const;

/**
 * particle_spawnSteamParticle: a sprite particle (kind 1: type 0x52) of effect kind `kind` (texture from
 * gKindParticleTexturePickers) at `pos` moving at `vel` and falling with `gravity`. It lives `lifetime` + 18 ticks and
 * fades over the last 18 (-99: 300 ticks, not counted down). Its size wobbles around `size` (0.7 times that for textures
 * 0x40 and 0x67) unless `wobbles` is 0. With `hitsFloor` it bursts where it falls on the floor (particle_steamFloorHit), or
 * with `bounces` it bounces there. Render mode 3, combiner 0x22 (0x44 lit), prim colour mode 6, env colour mode 8.
 * The random numbers: the texture, the two flip bits (FLIP_T first: the compiled or-chain calls its right end first),
 * the two phases, the two steps, then the two amplitudes.
 * (Flag 0x800000, from KIND_FLAG_A, only changes how math_gfxLoadTextureFrame loads the texture.)
 */
export function spawnSteamParticle(
  w: ParticleWorld,
  pos: Vec3,
  vel: Vec3,
  kind: number,
  gravity: number,
  lifetime: number,
  alpha: number,
  size: number,
  hitsFloor: number,
  burstScale: number,
  altBurstScale: number,
  lit: number,
  ground: FloorHit | null,
  wobbles: number,
  bounces: number,
  owner: number,
  list: number,
): SpriteParticle {
  const desc = emptyDesc();
  desc.texture = pickKindTexture(kind, () => w.random()) ?? 0;
  desc.renderMode = ((lit ? 0x44 : 0x22) << 8) + 3;
  desc.setGeometryMode = 0x200005;
  desc.a = 0xff;
  desc.alpha = alpha & 0xff;
  desc.brightness = 0xff;
  desc.pos = [pos[0], pos[1], pos[2]];
  desc.vel = [vel[0], vel[1], vel[2]];
  desc.scaleStart = 1;
  desc.gravity = gravity;
  desc.scaleRate = 1;
  const flipT = w.random() & 1 ? PARTICLE.FLIP_T : 0;
  const flipS = w.random() & 1 ? PARTICLE.FLIP_S : 0;
  desc.flags =
    (lifetime === -99 ? 0 : PARTICLE.LIFETIME) | PARTICLE.GRAVITY | PARTICLE.MOVE | flipS | flipT | PARTICLE.FADE | PARTICLE.HANDLERS |
    PARTICLE.DRAW_FUNC | (lit ? PARTICLE.LIT : 0) | (KIND_FLAG_A[kind] ? 0x800000 : 0);
  if (lifetime === -99) {
    desc.timer = 300;
    desc.fadeStart = 1;
    desc.fadeRate = 0xff;
  } else {
    desc.timer = (lifetime + 18) << 16 >> 16;
    desc.fadeStart = 18;
    desc.fadeRate = 14;
  }
  desc.primColorMode = 6;
  desc.envColorMode = 8;
  desc.updateFunc = hitsFloor & 0xff ? SPRITE_UPDATE.STEAM_PARTICLE : SPRITE_UPDATE.STEAM_WOBBLE;
  desc.views = 0xff;
  desc.maxSize = 10000;
  const phase: [number, number] = [w.random() & 0xff, 0];
  phase[1] = w.random() & 0xff;
  const base = desc.texture === 0x40 || desc.texture === 0x67 ? f(size * f(0.7)) : size;
  desc.width = desc.height = base;
  const step: [number, number] = [(w.random() % 6) + 5, 0];
  step[1] = (w.random() % 6) + 5;
  const amplitude: [number, number] = [f(f(f(w.randomFloat() * 0.25) + 0.2) * base), 0];
  amplitude[1] = f(f(f(w.randomFloat() * 0.25) + 0.2) * base);
  const data: SteamData = {
    size: base,
    phase,
    step,
    amplitude,
    burstScale: f(burstScale),
    altBurstScale: f(altBurstScale),
    kind,
    flags: (wobbles & 0xff ? 0 : WOBBLE.FIXED_SIZE) | (bounces & 0xff ? WOBBLE.BOUNCE : 0),
  };
  return w.newSpriteParticle(desc, 1, data, owner, list, ground);
}

/** particle_wobbleSteamSize (update function 0x22): the width and height wobble around the base size. */
export function wobbleSteamSize(w: ParticleWorld, p: SpriteParticle): boolean {
  const d = p.data as SteamData;
  if (d.flags & WOBBLE.FIXED_SIZE) return true;
  d.phase[0] = (d.phase[0] + d.step[0] * w.ticks) & 0xff;
  d.phase[1] = (d.phase[1] + d.step[1] * w.ticks) & 0xff;
  p.desc.width = f(f(d.amplitude[0] * w.cosBin(d.phase[0] - 0x40)) + d.size);
  p.desc.height = f(f(d.amplitude[1] * w.cosBin(d.phase[1] - 0x40)) + d.size);
  return true;
}

/**
 * particle_steamFloorHit (update function 0x23; 0x21 runs particle_wobbleSteamSize first): once the particle moves down,
 * the floor between its old and new height (collision_probeFloorSurfABSet0Cached on its own CollisionHit). On a hit,
 * with WOBBLE.BOUNCE it sits on the floor and bounces (0.399 of its speed, up), and stops below 0.326. Else it dies and
 * leaves, by a random bit, a mark (particle_spawnKindEmitter: half size (width + height) / 2 * 0.09 * burstScale, 100
 * ticks, lit) or a squash (particle_spawnSquash: size (width + height) / 2 * 0.025 * burstScale), 2 units above the
 * floor. On collision set 3 it would make a kind splash (particle_spawnKindSplash): the playback has no set 3.
 * Outside the world bounds it dies.
 */
export function steamFloorHit(w: ParticleWorld, p: SpriteParticle, prev: Vec3): boolean {
  const d = p.desc;
  if (!(d.pos[1] < prev[1])) return true;
  const point: Vec3 = [d.pos[0], prev[1], d.pos[2]];
  if (!inWorldBounds(point)) return false;
  const floor = (p.floor ??= newFloorHit());
  if (!probeFloor(w.host, point, d.pos[1], floor)) return true;
  point[1] = f(floor.height + 2);
  const s = p.data as SteamData;
  if (s.flags & WOBBLE.BOUNCE) {
    d.pos[1] = f(f(d.height * f(0.060000002)) + point[1]);
    d.vel[0] = f(d.vel[0] * f(0.39900002));
    d.vel[1] = f(d.vel[1] * f(-0.39900002));
    d.vel[2] = f(d.vel[2] * f(0.39900002));
    if (Math.abs(d.vel[1]) < f(0.326)) {
      d.vel = [0, 0, 0];
      d.flags &= ~(PARTICLE.GRAVITY | PARTICLE.MOVE);
      d.gravity = 0;
    }
    return true;
  }
  const avg = f(f(d.width + d.height) * 0.5);
  if (w.random() & 1) spawnKindEmitter(w, s.kind, f(f(avg * f(0.09)) * s.burstScale), d.alpha, floor.tri, point, 100, 0, 1, p.owner, p.list);
  else spawnSquash(w, s.kind, f(f(avg * f(0.025)) * s.burstScale), d.alpha, point, 1, p.owner, p.list);
  return false;
}
