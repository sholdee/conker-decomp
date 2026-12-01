// The liquids of the effect kinds (steam.c): the marks a landing leaves on the floor and the splashes.
// docs/formats/runtime.md, "Particles".
//
// src: src/game/Particle/Steam/steam.c (particle_spawnKindEmitter, particle_spawnSplash)

import { KIND_FLAG_A, KIND_FLAG_B, KIND_SPLASH_TEXTURES } from '../../gen/particles.ts';
import type { MotionTrail, QuadSprite, Vec3 } from './objects.ts';
import type { CollisionTri, FloorHit } from './collision.ts';
import { pickKindSplatTexture } from './kinds.ts';
import { emptySpriteDef, spawnSurfaceQuadSprite } from './quad.ts';
import { createMotionTrail, TRAIL_STATE } from './trail.ts';
import type { ParticleWorld } from './world.ts';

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
