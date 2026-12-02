// Quad sprites: the SpriteDef objects of types 0x1B and 0x4A, four vertices fixed in the world (a mark laid on the
// floor). docs/formats/runtime.md, "Particles".
//
// src: src/game/Particle/QuadParticle/quadparticle.c (particle_newQuadSprite, particle_spawnSurfaceQuadSprite,
//      particle_spawnSurfaceQuadSpriteNoModel, particle_layQuadSpriteOnSurface, particle_updateQuadSprite,
//      particle_setQuadTexCoords, particle_newQuadParticle, particle_updateQuadParticle, particle_sortDrawList)

import type { ParticleDef, QuadParticle, QuadSprite, SpriteDef, SquashData, Vec3 } from './objects.ts';
import { normalize, triEdges, type CollisionTri } from './collision.ts';
import type { ParticleWorld } from './world.ts';

const f = Math.fround;
/** A float stored into a Vtx coordinate (s16): truncated, then wrapped. */
const s16 = (x: number) => (Math.trunc(x) << 16) >> 16;

/** SpriteDef.flags bits (quadparticle.c). */
export const SPRITE = {
  LIFETIME: 0x1,
  ANIM_END_KILLS: 0x2,
  ANIM_PINGPONG: 0x4,
  ANIM_START_KILLS: 0x8,
  ANIM_HOLD_END: 0x40,
  ANIM_HOLD_START: 0x80,
  PRIM_MODE: 0x100,
  ENV_MODE: 0x200,
  LIGHTING: 0x400,
  VIEWPORT_MASK: 0x2000,
  MATERIAL: 0x4000,
  FADE: 0x8000,
  FADE_RGBA: 0x10000,
  CLAMP: 0x20000,
  /** Type 0x4A (draw group 1) in place of 0x1B (group 0). */
  GROUP_1: 0x40000,
} as const;

/** A SpriteDef with the fields a spawn function does not set at zero. */
export function emptySpriteDef(): SpriteDef {
  return {
    flags: 0, lifetime: 0, texture: 0, handlerSet: 0, frame: 0, frameSpeed: 0, alpha: 0, colorLevel: 0, rgba: [0, 0, 0, 0], primMode: 0,
    envMode: 0, renderModes: 0, material: 0, viewportMask: 0, fadeStart: 0, fadeRate: 0,
  };
}

/**
 * particle_newQuadSprite: a sprite of type 0x4A (flags 0x40000) or 0x1B with a copy of `def`, the texture coordinates
 * of `flip` (particle_setQuadTexCoords, worked out when it is drawn) and white vertex colours. The vertices are laid by
 * the caller.
 */
export function newQuadSprite(w: ParticleWorld, def: SpriteDef, updateFn: number, expireFn: number, flip: number, maxLights: number, lightMask: number, pos: Vec3 | null, owner: number, list: number): QuadSprite {
  return w.link<QuadSprite>({
    kind: 'quadSprite',
    type: def.flags & SPRITE.GROUP_1 ? 0x4a : 0x1b,
    list,
    owner,
    dead: false,
    serial: 0,
    def: { ...def, rgba: [...def.rgba] as SpriteDef['rgba'] },
    vtx: new Array(12).fill(0),
    flip,
    updateFn,
    expireFn,
    maxLights,
    lightMask,
    pos: pos ? [pos[0], pos[1], pos[2]] : null,
  });
}

/**
 * particle_layQuadSpriteOnSurface with a surface: the quad (half size width by height, turned by the binary angle) in
 * the plane of the triangle's edge and binormal (math_getTriEdges, both normalised). False for a degenerate triangle.
 * (The path without a surface, on the slopes of shadow_getTriSlopes, is not used by the ported spawns.)
 */
export function layQuadSpriteOnSurface(w: ParticleWorld, s: QuadSprite, tri: CollisionTri | null, x: number, y: number, z: number, width: number, height: number, angle: number): boolean {
  const cosA = w.cosBin((angle - 0x40) & 0xff);
  const sinA = w.cosBin(angle & 0xff);
  const edges = triEdges(tri);
  if (!edges) return false;
  // math_vec3Normalize leaves a zero vector as it is.
  const u = normalize(edges.binormal) ?? edges.binormal;
  const v = normalize(edges.edge) ?? edges.edge;
  const widthSin = f(width * sinA);
  const widthCos = f(width * cosA);
  const ux = f(f(widthSin * u[0]) + f(widthCos * v[0]));
  const uy = f(f(widthSin * u[1]) + f(widthCos * v[1]));
  const uz = f(f(widthSin * u[2]) + f(widthCos * v[2]));
  const heightCos = f(-height * cosA);
  const heightSin = f(height * sinA);
  const vx = f(f(heightCos * u[0]) + f(heightSin * v[0]));
  const vy = f(f(heightCos * u[1]) + f(heightSin * v[1]));
  const vz = f(f(heightCos * u[2]) + f(heightSin * v[2]));
  const corner = (k: number, a: number, b: number, c: number) => {
    s.vtx[k * 3] = s16(a);
    s.vtx[k * 3 + 1] = s16(b);
    s.vtx[k * 3 + 2] = s16(c);
  };
  corner(0, f(f(x - ux) + vx), f(f(y - uy) + vy), f(f(z - uz) + vz));
  corner(1, f(f(x + ux) + vx), f(f(y + uy) + vy), f(f(z + uz) + vz));
  corner(2, f(f(x + ux) - vx), f(f(y + uy) - vy), f(f(z + uz) - vz));
  corner(3, f(f(x - ux) - vx), f(f(y - uy) - vy), f(f(z - uz) - vz));
  return true;
}

/**
 * particle_spawnSurfaceQuadSprite (maxLights and lightMask given, its position kept for the light pick) and
 * particle_spawnSurfaceQuadSpriteNoModel (none): a sprite laid on the triangle, destroyed at once when the triangle is
 * degenerate (it never draws). Returns null then.
 */
export function spawnSurfaceQuadSprite(
  w: ParticleWorld,
  def: SpriteDef,
  updateFn: number,
  expireFn: number,
  tri: CollisionTri | null,
  x: number,
  y: number,
  z: number,
  width: number,
  height: number,
  angle: number,
  flip: number,
  model: { maxLights: number; lightMask: number } | null,
  owner: number,
  list: number,
): QuadSprite | null {
  const s = newQuadSprite(w, def, updateFn, expireFn, flip, model?.maxLights ?? 0, model?.lightMask ?? 0, model ? [x, y, z] : null, owner, list);
  if (!layQuadSpriteOnSurface(w, s, tri, x, y, z, width, height, angle)) {
    w.destroy(s);
    return null;
  }
  return s;
}

/**
 * particle_updateQuadSprite: the lifetime (flag 1), the update function, the fade of alpha (flag 0x8000) or of rgba[3]
 * (0x10000) below fadeStart, and the 16.16 animation over the texture's frames. Returns true when the sprite expires.
 */
export function updateQuadSprite(w: ParticleWorld, s: QuadSprite): boolean {
  const d = s.def;
  let expired = false;
  if (d.flags & SPRITE.LIFETIME) {
    d.lifetime = (d.lifetime - w.ticks) << 16 >> 16;
    if (d.lifetime < 0) expired = true;
  }
  if (s.updateFn !== 0) {
    w.notPorted(`gQuadSpriteUpdateFuncs[${s.updateFn}]`);
  }
  if (d.flags & SPRITE.FADE && !expired && d.lifetime < d.fadeStart) {
    const faded = d.lifetime * d.fadeRate;
    if (faded < d.alpha) d.alpha = faded & 0xff;
  }
  if (d.flags & SPRITE.FADE_RGBA && !expired && d.lifetime < d.fadeStart) {
    const faded = d.lifetime * d.fadeRate;
    if (faded < d.alpha) d.rgba[3] = faded & 0xff;
  }
  if (!expired && d.frameSpeed !== 0) {
    const speed = d.frameSpeed;
    const lastFrame = ((w.frameCounts?.[d.texture] ?? 1) << 16) - 1;
    d.frame = (d.frame + speed * w.ticks) | 0;
    if (lastFrame < d.frame) {
      if (d.flags & SPRITE.ANIM_END_KILLS) expired = true;
      else if (d.flags & SPRITE.ANIM_HOLD_END) {
        d.frameSpeed = 0;
        d.frame = lastFrame;
      } else if (d.flags & SPRITE.ANIM_PINGPONG) {
        d.frame = lastFrame - (d.frame % lastFrame);
        d.frameSpeed = -speed;
      } else
        do d.frame -= lastFrame;
        while (lastFrame < d.frame);
    } else if (d.frame < 0) {
      if (d.flags & SPRITE.ANIM_START_KILLS) expired = true;
      else if (d.flags & SPRITE.ANIM_HOLD_START) {
        d.frameSpeed = 0;
        d.frame = 0;
      } else if (d.flags & SPRITE.ANIM_PINGPONG) {
        d.frame = -d.frame % lastFrame;
        d.frameSpeed = -speed;
      } else
        do d.frame += lastFrame;
        while (d.frame < 0);
    }
  }
  // gQuadSpriteExpireFuncs: no ported sprite has one (an expire function returning 0 would keep it).
  if (expired && s.expireFn !== 0) w.notPorted(`gQuadSpriteExpireFuncs[${s.expireFn}]`);
  return expired;
}

/**
 * particle_setQuadTexCoords: the s and t (S10.5) of the four vertices for a texture of `width` by `height` texels: 0 and
 * (size - 1) << 6, swapped by flip bit 0 (s) and bit 1 (t). Vertex 0 and 3 start s, 0 and 1 start t.
 */
export function quadTexCoords(width: number, height: number, flip: number): [number, number][] {
  const maxS = ((width - 1) & 0xffff) << 6;
  const maxT = ((height - 1) & 0xffff) << 6;
  const s0 = flip & 1 ? maxS : 0;
  const s1 = flip & 1 ? 0 : maxS;
  const t0 = flip & 2 ? maxT : 0;
  const t1 = flip & 2 ? 0 : maxT;
  return [
    [s0, t0],
    [s1, t0],
    [s1, t1],
    [s0, t1],
  ];
}

/** ParticleDef.flags bits (quadparticle.c). */
export const QUAD_PARTICLE = {
  LIFETIME: 0x1,
  VIEWPORT_MASK: 0x8,
  ANIM_PINGPONG: 0x400,
  ANIM_END_KILLS: 0x800,
  ANIM_START_KILLS: 0x1000,
  PRIM_MODE: 0x40000,
  ENV_MODE: 0x80000,
  LIGHTING: 0x100000,
  /** Type 0x56 (draw group 2). */
  TYPE_56: 0x800000,
  /** Type 0x49 (draw group 1), without 0x800000. */
  TYPE_49: 0x2000000,
  FADE: 0x8000000,
  FADE_RGBA: 0x10000000,
  TWO_CYCLE: 0x20000000,
} as const;

/**
 * particle_newQuadParticle: a particle of type 0x56 (flags 0x800000), 0x49 (0x2000000) or 0x1C with a copy of `def`, its
 * handler indices, the flip of its texture coordinates and its lights. `squash` is the data the caller copies after it.
 */
export function newQuadParticle(
  w: ParticleWorld,
  def: ParticleDef,
  updateFn1: number,
  updateFn2: number,
  expireFn: number,
  vertexFn: number,
  flip: number,
  maxLights: number,
  lightMask: number,
  squash: SquashData | null,
  owner: number,
  list: number,
): QuadParticle {
  const type = def.flags & QUAD_PARTICLE.TYPE_56 ? 0x56 : def.flags & QUAD_PARTICLE.TYPE_49 ? 0x49 : 0x1c;
  return w.link<QuadParticle>({
    kind: 'quadParticle',
    type,
    list,
    owner,
    dead: false,
    serial: 0,
    def: { ...def, rgba: [...def.rgba] as ParticleDef['rgba'], pos: [...def.pos] as Vec3, scale: [...def.scale] as Vec3, ...(def.rot ? { rot: [...def.rot] as Vec3 } : {}) },
    updateFn1,
    updateFn2,
    expireFn,
    vertexFn,
    flip,
    maxLights,
    lightMask,
    squash: squash && { ...squash },
  });
}

/**
 * particle_updateQuadParticle: the lifetime (flag 1), the two update functions (`update2` runs the ported ones and returns
 * false when the particle ends), the fade of alpha (0x8000000) or rgba[3] (0x10000000) below fadeStart, the 16.16
 * animation. Returns true when the particle expires.
 */
export function updateQuadParticle(w: ParticleWorld, q: QuadParticle, update2: (q: QuadParticle) => boolean, update1?: (q: QuadParticle) => boolean): boolean {
  const d = q.def;
  let expired = false;
  if (d.flags & QUAD_PARTICLE.LIFETIME) {
    d.lifetime = (d.lifetime - w.ticks) << 16 >> 16;
    if (d.lifetime < 0) expired = true;
  }
  if (q.updateFn1 !== 0) {
    if (!update1) w.notPorted(`gQuadParticleUpdate1Funcs[${q.updateFn1}]`);
    else if (!update1(q)) expired = true;
  }
  if (q.updateFn2 !== 0 && !update2(q)) expired = true;
  if (d.flags & QUAD_PARTICLE.FADE && !expired && d.lifetime < d.fadeStart) {
    const faded = d.lifetime * d.fadeRate;
    if (faded < d.alpha) d.alpha = faded & 0xff;
  }
  if (d.flags & QUAD_PARTICLE.FADE_RGBA && !expired && d.lifetime < d.fadeStart) {
    const faded = d.lifetime * d.fadeRate;
    if (faded < d.alpha) d.rgba[3] = faded & 0xff;
  }
  if (!expired && d.frameSpeed !== 0) {
    const speed = d.frameSpeed;
    const lastFrame = ((w.frameCounts?.[d.texture] ?? 1) << 16) - 1;
    d.frame = (d.frame + speed * w.ticks) | 0;
    if (lastFrame < d.frame) {
      if (d.flags & QUAD_PARTICLE.ANIM_END_KILLS) expired = true;
      else if (d.flags & QUAD_PARTICLE.ANIM_PINGPONG) {
        d.frame = lastFrame - (d.frame % lastFrame);
        d.frameSpeed = -speed;
      } else
        do d.frame -= lastFrame;
        while (lastFrame < d.frame);
    } else if (d.frame < 0) {
      if (d.flags & QUAD_PARTICLE.ANIM_START_KILLS) expired = true;
      else if (d.flags & QUAD_PARTICLE.ANIM_PINGPONG) {
        d.frame = -d.frame % lastFrame;
        d.frameSpeed = -speed;
      } else
        do d.frame += lastFrame;
        while (d.frame < 0);
    }
  }
  // gQuadParticleExpireFuncs: no ported particle has one (one returning nonzero keeps the particle).
  if (expired && q.expireFn !== 0) w.notPorted(`gQuadParticleExpireFuncs[${q.expireFn}]`);
  return expired;
}

/**
 * particle_sortDrawList (the drawBegin of types 0x1C and 0x56, view 0): a stable insertion sort of the list by
 * texture << 8 + (frame >> 16), smallest first. It reorders the object list itself, so the next frame's update walks the
 * sorted order too.
 */
export function sortQuadParticles(objs: QuadParticle[]): QuadParticle[] {
  const key = (q: QuadParticle) => (q.def.texture << 8) + (q.def.frame >> 16);
  return objs
    .map((q, i) => ({ q, i }))
    .sort((a, b) => key(a.q) - key(b.q) || a.i - b.i)
    .map((x) => x.q);
}
