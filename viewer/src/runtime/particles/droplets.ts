// Droplets: the model particles of particle_spawnModelDroplets (cutscene commands 0x02 and 0x27). Each droplet falls from
// a random point near `pos` to the floor under it, where it splashes into smaller droplets and a growing billboard.
// docs/formats/runtime.md, "Particles".
//
// src: src/game/Particle/Droplets/droplets.c (particle_spawnModelDroplets, particle_spawnDroplets, particle_splashOnFloor,
//      particle_dieBelowFloor, particle_fadeInAboveFloor)
// src: src/game/Particle/GrowingBillboard/growingbillboard.c (particle_spawnGrowingBillboard, particle_updateGrowingBillboard)
// src: src/game/Math/MathUtil/mathutil.c:math_pickPaletteColour
// src: src/game/Cutscene/SeqEvents/seqevents.c:cutscene_handleEvent2 (0x02, 0x27)

import { COLOUR_PALETTES } from '../../gen/particles.ts';
import type { Billboard, ModelParticle, Vec3 } from './objects.ts';
import { newFloorHit, probeFloor } from './collision.ts';
import { MODEL_MATRIX, MODEL_UPDATE, newModelParticle, type ModelSpawn } from './model.ts';
import { BILLBOARD, BILLBOARD_CALLBACK, spawnBillboard } from './billboard.ts';
import type { ParticleWorld } from './world.ts';

const f = Math.fround;
const s16 = (x: number) => (x << 16) >> 16;
const toS16 = (x: number) => s16(Math.trunc(x));

/** gModelParticleUpdate2Funcs indices of the droplets (model.ts MODEL_UPDATE2). */
const DROPLET_UPDATE2 = { SPLASH: 2, DIE_BELOW_FLOOR: 3, FADE_IN: 4 } as const;

/** The droplets' ParticleSpawn flags (US): lit (0x800), the variant's handlers (0x100), lifetime, spin, move, gravity. */
const DROPLET_FLAGS = 0x9e8;

/** The template fields that particle_spawnModelDroplets and particle_splashOnFloor set alike. drawFn is a stack byte the C
 *  leaves unset: -1 (none) here. */
const dropletTemplate = (model: number, lifetime: number): ModelSpawn => ({
  radius: 0,
  elasticity: f(0.4),
  sizeXZ: 0,
  sizeY: 0,
  rot: [0, 0, 0],
  scale: [1, 1, 1],
  pos: [0, 0, 0],
  vel: [0, 0, 0],
  rotVel: [0, 0, 0],
  gravity: f(-1.3),
  flags: DROPLET_FLAGS,
  lifetime,
  model,
  variant: 0,
  alpha: 0xff,
  updateFn: MODEL_UPDATE.PHYSICS,
  update2Fn: 0,
  floorHitFn: 0,
  destroyFn: 0,
  matrixFn: MODEL_MATRIX.SCALED,
  drawFn: -1,
  lightMode: 2,
  fadeStart: 1,
  fadeRate: 0xff,
});

/** particle_newModelParticle(&spawn, 3, 0xFF, sizeof(f32), owner, list) with the droplet's floor height after it. */
function newDroplet(w: ParticleWorld, spawn: ModelSpawn, floorY: number, owner: number, list: number): ModelParticle | null {
  const p = newModelParticle(w, spawn, 3, 0xff, owner, list);
  if (p) p.floorY = floorY;
  return p;
}

/**
 * particle_spawnModelDroplets(pos, radius, size, count, model, unused, owner): `count` times a random point within
 * `radius` of pos (a random binary angle and distance, and y from pos.y + radius down by up to 2 * radius). Where the
 * floor probe (collision_probeFloorSurfABSet0Cached down to -10000, its CollisionHit kept from one point to the next) finds
 * a floor, a droplet of size `size` (update2 2: it splashes there) and 1 to 4 small ones (size 0.1 to 0.4, update2 3:
 * they end there) up to 16 * size around and 16 * size to 16 * size + 25 above it, all of list 0, 300 ticks, at rest,
 * spinning by up to 25 degrees a tick about x and y. The random numbers in the C's order: for each point the angle,
 * the distance, the three rotations, the height, the two spins, then (on a floor) the count and for each small one the
 * angle, distance, size, three rotations, height and two spins.
 */
export function spawnModelDroplets(w: ParticleWorld, pos: Vec3, radius: number, size: number, count: number, model: number, owner: number): void {
  radius = f(radius);
  size = f(size);
  const spawn = dropletTemplate(model, 300);
  const floor = { ...newFloorHit(), height: f(99999.9) };
  for (; count > 0; count--) {
    let angle = w.random() & 0xff;
    let dist = f(w.randomFloat() * radius);
    spawn.radius = spawn.sizeY = spawn.sizeXZ = size;
    spawn.rot = [f(w.randomFloat() * 360), 0, 0];
    spawn.rot[1] = f(w.randomFloat() * 360);
    spawn.rot[2] = f(w.randomFloat() * 360);
    const x = f(pos[0] + f(w.cosBin(angle) * dist));
    const y = f(f(pos[1] + radius) - f(f(w.randomFloat() * 2) * radius));
    const z = f(pos[2] - f(w.cosBin((angle - 0x40) & 0xff) * dist));
    spawn.pos = [x, y, z];
    spawn.rotVel = [f(25 - f(w.randomFloat() * 50)), 0, 0];
    spawn.rotVel[1] = f(25 - f(w.randomFloat() * 50));
    if (!probeFloor(w.host, spawn.pos, -10000, floor)) continue;
    spawn.update2Fn = DROPLET_UPDATE2.SPLASH;
    newDroplet(w, spawn, floor.height, owner, 0);
    let n = (w.random() & 3) + 1;
    const top = f(f(size * 16) + spawn.pos[1]);
    for (; n > 0; n--) {
      angle = w.random() & 0xff;
      dist = f(f(w.randomFloat() * size) * 16);
      const scale = f(f(w.randomFloat() * f(0.3)) + f(0.1));
      spawn.radius = spawn.sizeXZ = spawn.sizeY = scale;
      spawn.rot = [f(w.randomFloat() * 360), 0, 0];
      spawn.rot[1] = f(w.randomFloat() * 360);
      spawn.rot[2] = f(w.randomFloat() * 360);
      const sx = f(f(w.cosBin(angle) * dist) + x);
      const sy = f(f(w.randomFloat() * 25) + top);
      const sz = f(z - f(w.cosBin((angle - 0x40) & 0xff) * dist));
      spawn.pos = [sx, sy, sz];
      spawn.rotVel = [f(25 - f(w.randomFloat() * 50)), 0, 0];
      spawn.rotVel[1] = f(25 - f(w.randomFloat() * 50));
      spawn.update2Fn = DROPLET_UPDATE2.DIE_BELOW_FLOOR;
      newDroplet(w, spawn, floor.height, owner, 0);
    }
  }
}

/** particle_spawnDroplets: particle_spawnModelDroplets with model 4. */
export function spawnDroplets(w: ParticleWorld, pos: Vec3, radius: number, size: number, count: number, owner: number): void {
  spawnModelDroplets(w, pos, radius, size, count, 4, owner);
}

/**
 * The cutscene commands 0x27 (particle_spawnDroplets) and 0x02 (particle_spawnModelDroplets, model 0x1E): `unk4` droplets
 * (1 for 0) of size `unk5 * 0.1` (1 for 0) within `unk6` (30 below 0) of the dispatcher's pos.
 */
export function cutsceneDroplets(w: ParticleWorld, command: number, pos: Vec3, a4: number, a5: number, a6: number, owner: number): void {
  const n = a4 !== 0 ? a4 : 1;
  const size = a5 !== 0 ? f(a5 * f(0.1000000015)) : 1;
  const dist = a6 >= 0 ? a6 : 30;
  if (command === 0x27) spawnDroplets(w, pos, dist, size, n, owner);
  else spawnModelDroplets(w, pos, dist, size, n, 0x1e, owner);
}

/** gModelParticleUpdate2Funcs[2..4] of a droplet: false ends it. */
export function dropletUpdate2(w: ParticleWorld, p: ModelParticle): boolean {
  const floorY = p.floorY ?? 0;
  switch (p.update2Fn) {
    case DROPLET_UPDATE2.SPLASH:
      return splashOnFloor(w, p, floorY);
    case DROPLET_UPDATE2.DIE_BELOW_FLOOR:
      return !(p.pos[1] < floorY);
    default:
      return fadeInAboveFloor(p, floorY);
  }
}

/**
 * particle_fadeInAboveFloor: below the floor the droplet ends; else its alpha is the least of lifetime * 4, half its
 * height above the floor (an s32, shifted) and 255.
 */
function fadeInAboveFloor(p: ModelParticle, floorY: number): boolean {
  const height = f(p.pos[1] - floorY);
  if (height < 0) return false;
  let byLife = p.lifetime * 4;
  if (byLife >= 256) byLife = 255;
  let byHeight = Math.trunc(height) >> 1;
  if (byHeight >= 256) byHeight = 255;
  const alpha = byHeight < byLife ? byHeight : byLife;
  if (alpha < 0) return false;
  p.alpha = alpha & 0xff;
  return true;
}

/**
 * particle_splashOnFloor: once the droplet is below its floor, 4 to 7 droplets of its model at the floor (size up to half
 * its radius, plus 0.05; thrown up at 5 to 15 at a binary pitch of -32 to -63 and any yaw; 50 ticks; update2 2 above size
 * 0.25, else 4), in its own list and owner, then a growing billboard (palette 1 for model 4, else 0), and the droplet
 * ends. The random numbers: the count; for each droplet its size, yaw, pitch, speed, three rotations and two spins; then
 * the billboard's step, velY and the two palette picks.
 */
function splashOnFloor(w: ParticleWorld, p: ModelParticle, floorY: number): boolean {
  if (!(p.pos[1] < floorY)) return true;
  const spawn = dropletTemplate(p.model, 50);
  spawn.pos = [p.pos[0], floorY, p.pos[2]];
  for (let count = (w.random() & 3) + 4; count > 0; count--) {
    const size = f(f(w.randomFloat() * f(p.radius * 0.5)) + f(0.05));
    const yaw = w.random() & 0xff;
    const pitch = (-0x20 - (w.random() & 0x1f)) & 0xff;
    const speed = f(f(w.randomFloat() * 10) + 5);
    const sinYaw = w.cosBin((yaw - 0x40) & 0xff);
    const cosYaw = w.cosBin(yaw);
    const sinPitch = w.cosBin((pitch - 0x40) & 0xff);
    const cosPitch = w.cosBin(pitch);
    spawn.sizeY = spawn.sizeXZ = spawn.radius = size;
    spawn.vel = [f(f(speed * cosPitch) * sinYaw), f(f(-speed) * sinPitch), f(f(speed * cosPitch) * cosYaw)];
    spawn.rot = [f(w.randomFloat() * 360), 0, 0];
    spawn.rot[1] = f(w.randomFloat() * 360);
    spawn.rot[2] = f(w.randomFloat() * 360);
    spawn.rotVel = [f(25 - f(w.randomFloat() * 50)), 0, 0];
    spawn.rotVel[1] = f(25 - f(w.randomFloat() * 50));
    spawn.update2Fn = size > 0.25 ? DROPLET_UPDATE2.SPLASH : DROPLET_UPDATE2.FADE_IN;
    newDroplet(w, spawn, floorY, p.owner, p.list);
  }
  const step = f(f(f(w.randomFloat() * 10) + 20) * p.radius);
  const velY = ((w.random() >>> 0) % 201) + 300;
  const palette = p.model === 4 ? 1 : 0;
  const prim = pickPaletteColour(w, palette);
  const env = pickPaletteColour(w, palette);
  const scaled = Math.trunc(f(p.radius * 511));
  spawnGrowingBillboard(w, {
    pos: [p.pos[0], floorY, p.pos[2]],
    width: toS16(f(p.radius * 200)),
    height: toS16(f(p.radius * 200)),
    widthStep: toS16(step),
    heightStep: toS16(step),
    velX: 0,
    velZ: 0,
    velY: s16(velY),
    accelY: 0,
    life: 600,
    prim,
    env,
    intensity: 0xff,
    alpha: scaled > 255 ? 0xff : scaled & 0xff,
    fadeStep: 10,
    onExpire: 0,
  });
  return false;
}

/** math_pickPaletteColour: one of the four colours of gColourPalettes[palette], at random. */
export function pickPaletteColour(w: ParticleWorld, palette: number): [number, number, number] {
  const row = COLOUR_PALETTES[palette];
  const i = (w.random() & 3) * 3;
  return [row[i], row[i + 1], row[i + 2]];
}

/** BillboardSpawn (include/effects.h) with the float position (mode 1). */
export interface GrowingBillboardSpawn {
  pos: Vec3;
  width: number;
  height: number;
  widthStep: number;
  heightStep: number;
  velX: number;
  velZ: number;
  velY: number;
  accelY: number;
  life: number;
  prim: [number, number, number];
  env: [number, number, number];
  intensity: number;
  alpha: number;
  fadeStep: number;
  onExpire: number;
}

/**
 * particle_spawnGrowingBillboard(effect, 1): a billboard (effect_spawnBillboard(&template, 0, 0, -1, 0xFF, 1): type 5,
 * list 1, owner 0xFF) of gEffectAnimTextures[0] at a frame a tick, with its env colour (flag 1), the colours times
 * intensity / 256, the position as s16 and 1/256ths, and callback 9, which grows it by (widthStep, heightStep) a frame
 * (template.unk4 = widthStep << 16 + heightStep).
 */
export function spawnGrowingBillboard(w: ParticleWorld, e: GrowingBillboardSpawn): Billboard {
  const k = e.intensity;
  const sub = (x: number) => Math.trunc(f(f(x) * 256)) & 0xff;
  return spawnBillboard(
    w,
    {
      anim: 0, unk4: ((e.widthStep << 16) + e.heightStep) | 0, unk8: 0, frame: 0, frameStep: 0x100,
      x: toS16(e.pos[0]), y: toS16(e.pos[1]), z: toS16(e.pos[2]), subX: sub(e.pos[0]), subY: sub(e.pos[1]), subZ: sub(e.pos[2]),
      velX: e.velX, velZ: e.velZ, velY: e.velY, accelY: e.accelY, unk1A: 0, callback: BILLBOARD_CALLBACK.GROWING,
      width: e.width, height: e.height, life: e.life, fadeStep: e.fadeStep, unk2B: e.onExpire,
      primR: (e.prim[0] * k) >> 8, primG: (e.prim[1] * k) >> 8, primB: (e.prim[2] * k) >> 8, primA: e.alpha,
      envR: (e.env[0] * k) >> 8, envG: (e.env[1] * k) >> 8, envB: (e.env[2] * k) >> 8, flags: BILLBOARD.ENV_COLOR,
    },
    0,
    -1,
    0xff,
    1,
  );
}

/**
 * particle_updateGrowingBillboard (gParticleCallbacks[9]): width += the high half of unk4 (unsigned), height += the low
 * half; at life 0 the expiry hook of onExpire & 0xF runs (hook 1, particle_renewBillboard, is not ported: no ported spawn
 * sets it).
 */
export function updateGrowingBillboard(w: ParticleWorld, b: Billboard): void {
  const t = b.tmpl;
  t.width = s16(t.width + (t.unk4 >>> 16));
  t.height = s16(t.height + (t.unk4 & 0xffff));
  if (t.life === 0 && t.unk2B & 0xf) w.notPorted('gBillboardExpireFuncs[1]');
}
