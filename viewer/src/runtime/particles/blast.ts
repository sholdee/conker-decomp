// The blast of the cutscenes (command 0x5F case 8, particle_spawnBlast): a spray of smoke sprites that slow down and
// fade, some of which throw sparks (falling trails), a light flash, and a fireball model that grows and fades.
// docs/formats/runtime.md, "Particles".
//
// src: src/game/Particle/HitImpact/hitimpact.c (particle_spawnBlast, particle_spawnBlastSpray, particle_spawnLightFlash)
// src: src/game/Particle/BurstConfigs/burstconfigs.c:particle_spawnJetSprayBursts
// src: src/game/Particle/SphereEmitter/sphereemitter.c (particle_burstAtYawPitch, particle_spawnDragFadeBurst,
//      particle_getBurstVelAtYawPitch, particle_spawnDragFadeSprite, particle_updateDragFade,
//      particle_spawnTrailBurstAtSprite)
// src: src/game/Particle/SpriteParticle/spriteparticle.c (particle_updateDrag, particle_applyDrag)
// src: src/game/Effects/Light/light.c (light_createWithEffect, light_createEffect, light_updateEffect)

import type { DragFadeData, LightEffect, SpriteParticle, Vec3 } from './objects.ts';
import { PARTICLE, emptyDesc } from './sprite.ts';
import { dirFromBinAngles } from './splash.ts';
import { spawnGrowFade } from './model.ts';
import { TRAIL_BURST, FALLING_SHAPE, spawnTrailBurst } from './fallingtrail.ts';
import { SPRITE_UPDATE, type ParticleWorld } from './world.ts';

const f = Math.fround;
const s16 = (x: number) => (x << 16) >> 16;

/** gDragFadeEventFuncs indices. */
export const DRAG_FADE_EVENT = { TRAIL_BURST: 0, HEAVY_TRAIL_BURST: 1 } as const;

/**
 * particle_spawnDragFadeSprite: a sprite particle (kind 1: type 0x52) of texture 39 at `pos` + `offset` moving at `vel`,
 * slowed by `drag` a tick (particle_updateDragFade, update function 0x11). It lives `timer` ticks; below `fadeStart` its
 * alpha fades by 255 / fadeStart a tick and below `fadeOutStart` its brightness by 255 / fadeOutStart. At `eventTime`
 * ticks left it runs gDragFadeEventFuncs[eventFunc] once (-1: none). Render mode 3 with combiner 0x52, prim colour mode
 * 7 (the colour and the alpha), env colour mode 2 (the brightness). The random numbers: the two flip bits (FLIP_S
 * first).
 */
export function spawnDragFadeSprite(
  w: ParticleWorld,
  pos: Vec3,
  offset: Vec3,
  vel: Vec3,
  drag: number,
  gravity: number,
  size: number,
  timer: number,
  alpha: number,
  fadeStart: number,
  fadeOutStart: number,
  eventTime: number,
  eventFunc: number,
  r: number,
  g: number,
  b: number,
  owner: number,
  list: number,
): SpriteParticle {
  if (fadeStart <= 0) fadeStart = 1;
  if (fadeOutStart <= 0) fadeOutStart = 1;
  const data: DragFadeData = { drag, fadeOutStart, fadeOutStep: s16(Math.trunc(255 / fadeOutStart)), eventTime, eventFunc };
  const desc = emptyDesc();
  desc.fadeStart = fadeStart;
  desc.fadeRate = s16(Math.trunc(255 / fadeStart));
  desc.texture = 39;
  desc.renderMode = 0x5203;
  desc.setGeometryMode = 0x200005;
  desc.timer = s16(timer);
  desc.r = r;
  desc.g = g;
  desc.b = b;
  desc.a = 0xff;
  desc.r2 = desc.g2 = desc.b2 = 0xff;
  desc.alpha = alpha & 0xff;
  desc.brightness = 0xff;
  desc.width = desc.height = size;
  desc.pos = [pos[0], pos[1], pos[2]];
  desc.offset = [offset[0], offset[1], offset[2]];
  desc.vel = [vel[0], vel[1], vel[2]];
  desc.scaleStart = 1;
  desc.gravity = gravity;
  desc.scaleRate = 1;
  // US: 0x800000 too. The compiled or-chain takes the 0x40 bit from the first number.
  const flipS = w.random() & 1 ? PARTICLE.FLIP_S : 0;
  const flipT = w.random() & 1 ? PARTICLE.FLIP_T : 0;
  desc.flags = flipS | PARTICLE.LIFETIME | PARTICLE.GRAVITY | PARTICLE.MOVE | flipT | PARTICLE.FADE | PARTICLE.USE_OFFSET | PARTICLE.HANDLERS | PARTICLE.DRAW_FUNC | 0x800000;
  desc.primColorMode = 7;
  desc.envColorMode = 2;
  desc.updateFunc = SPRITE_UPDATE.DRAG_FADE;
  desc.handlerSet = 2;
  return w.newSpriteParticle(desc, 1, data, owner, list);
}

/** particle_updateDrag (update function 0x10, particle_applyDrag): the velocity times `drag` once a tick. */
export function updateDrag(w: ParticleWorld, p: SpriteParticle): boolean {
  const d = (p.data as DragFadeData).drag;
  const v = p.desc.vel;
  for (let i = w.ticks; i > 0; i--) {
    v[0] = f(v[0] * d);
    v[1] = f(v[1] * d);
    v[2] = f(v[2] * d);
  }
  return true;
}

/**
 * particle_updateDragFade (update function 0x11): below fadeOutStart the brightness is timer * fadeOutStep; once the
 * timer is at or below eventTime the event runs once; then particle_updateDrag.
 */
export function updateDragFade(w: ParticleWorld, p: SpriteParticle): boolean {
  const d = p.data as DragFadeData;
  if (p.desc.timer < d.fadeOutStart) p.desc.brightness = (p.desc.timer * d.fadeOutStep) & 0xff;
  if (d.eventTime !== -1 && d.eventFunc !== -1 && d.eventTime >= p.desc.timer) {
    if (d.eventFunc === DRAG_FADE_EVENT.TRAIL_BURST) spawnTrailBurstAtSprite(w, p);
    else w.notPorted(`gDragFadeEventFuncs[${d.eventFunc}]`);
    d.eventTime = -1;
  }
  return updateDrag(w, p);
}

/** gDragFadeBurstColors: the colours particle_spawnDragFadeBurst picks from. */
const BURST_COLORS: readonly (readonly [number, number, number])[] = [
  [0, 0, 0],
  [89, 0, 0],
  [255, 255, 255],
  [128, 128, 128],
];

/**
 * particle_burstAtYawPitch (particle_spawnDragFadeBurst with the angles): `count` drag-fade sprites from `pos`; the k-th
 * at t = k / count moves along (yaw, pitch) at speed * (1 - t), is sizeBase + sizeSlope * t big, starts a random
 * direction of up to `spread` out (the offset), lives delay + min(fadeStart, fadeOutStart) ticks, and with the chance
 * 0.0802 runs its event at 25 ticks left. The random numbers for each: the delay, the offset's yaw and pitch and length,
 * the colour, the gravity, the alpha, the event chance, then the sprite's two.
 */
export function burstAtYawPitch(
  w: ParticleWorld,
  pos: Vec3,
  yaw: number,
  pitch: number,
  speed: number,
  sizeBase: number,
  sizeSlope: number,
  count: number,
  spread: number,
  drag: number,
  gravityBase: number,
  gravityRange: number,
  delayBase: number,
  delayRange: number,
  alphaBase: number,
  alphaRange: number,
  fadeStart: number,
  fadeOutStart: number,
  eventFunc: number,
  owner: number,
  list: number,
): SpriteParticle[] {
  const out: SpriteParticle[] = [];
  const minFade = fadeStart < fadeOutStart ? fadeStart : fadeOutStart;
  let t = 0;
  const step = f(1 / count);
  while (count !== 0) {
    const delay = s16((w.random() % (delayRange + 1)) + delayBase);
    let a = w.random();
    let b = w.random();
    const offset = dirFromBinAngles(w, a & 0xff, b & 0xff, f(w.randomFloat() * spread));
    const vel = dirFromBinAngles(w, yaw, pitch, f(f(1 - t) * speed));
    const color = BURST_COLORS[w.random() & 3];
    const rand = w.randomFloat();
    a = w.random();
    b = w.randomFloat() < f(0.0802000016) ? 25 : -1;
    out.push(
      spawnDragFadeSprite(
        w, pos, offset, vel, drag, f(f(rand * gravityRange) + gravityBase), f(f(sizeSlope * t) + sizeBase), s16(delay + minFade),
        (a % (alphaRange + 1)) + alphaBase, fadeStart, fadeOutStart, b, eventFunc, color[0], color[1], color[2], owner, list,
      ),
    );
    t = f(t + step);
    count = (count - 1) | 0;
  }
  return out;
}

/**
 * particle_spawnBlastSpray (particle_spawnJetSprayBursts): 9 to 12 bursts all round (yaw 0 to 255), from 64 binary degrees
 * up to 10 down, each of 7 to 10 drag-fade sprites: speed 323 to 537, size 203 to 466 growing by 677 to 1572 over the
 * burst, spread 45, drag 0.602 a tick, gravity -1.732 to -0.22, 27 to 42 ticks (15 to 30 plus 12), alpha 100 to 200,
 * fading over the last 12 ticks and darkening over the last 20, sparks at 25 ticks left (event 0). The random numbers:
 * the count, then for each burst yaw, pitch, speed, size, size slope and sprite count (left to right), then the burst's.
 */
export function spawnBlastSpray(w: ParticleWorld, pos: Vec3, owner: number, list: number): SpriteParticle[] {
  const out: SpriteParticle[] = [];
  let count = (w.random() % 4) + 9;
  while (count !== 0) {
    const yaw = s16(w.random() % 256);
    const pitch = s16((w.random() % 75) - 64);
    const speed = f(f(w.randomFloat() * 214) + 323);
    const sizeBase = f(f(w.randomFloat() * 263) + 203);
    const sizeSlope = f(f(w.randomFloat() * 895) + 677);
    const n = (w.random() % 4) + 7;
    out.push(...burstAtYawPitch(w, pos, yaw, pitch, speed, sizeBase, sizeSlope, n, 45, f(0.6020000577), f(-1.732000113), f(1.512000084), 15, 15, 100, 100, 12, 20, DRAG_FADE_EVENT.TRAIL_BURST, owner, list));
    count = (count - 1) | 0;
  }
  return out;
}

/**
 * gDragFadeEventFuncs[0], particle_spawnTrailBurstAtSprite: 8 to 14 sparks (particle_spawnTrailBurst: falling trails) at
 * the sprite's position (with its offset), all round and from 64 binary degrees up to 22 down, at a speed of 8 to 18,
 * falling by 0.268 a tick, 3 or 4 points, 17 to 35 ticks, half width 0.02 to 0.0553 times the sprite's mean size,
 * colour (255, 200 to 255, 200 to 255), white colour 2, fading over the last 7 ticks by 36. Render mode 1, combiner 0x24.
 */
export function spawnTrailBurstAtSprite(w: ParticleWorld, p: SpriteParticle) {
  const d = p.desc;
  const pos: Vec3 = d.flags & PARTICLE.USE_OFFSET ? [f(d.pos[0] + d.offset[0]), f(d.pos[1] + d.offset[1]), f(d.pos[2] + d.offset[2])] : [...d.pos];
  const mean = f(f(d.width + d.height) * 0.5);
  return spawnTrailBurst(
    w,
    {
      countBase: 8,
      countRange: 6,
      pos,
      sizeBase: f(mean * f(0.01999999955)),
      sizeRange: f(mean * f(0.03529999778)),
      gravityBase: f(-0.2680000067),
      gravityRange: 0,
      speedBase: 8,
      speedRange: 10,
      yawBase: 0,
      yawRange: 255,
      pitchBase: -64,
      pitchRange: 86,
      capacityBase: 3,
      capacityRange: 1,
      lifeBase: 17,
      lifeRange: 18,
      headerFlags: 1,
      colorBase: [255, 200, 200, 255],
      colorRange: [0, 55, 55, 0],
      color2Base: [255, 255, 255, 255],
      color2Range: [0, 0, 0, 0],
      colorLevelBase: 255,
      colorLevelRange: 0,
      params: {
        flags: TRAIL_BURST.FADE,
        primMode: 2,
        envMode: 3,
        renderMode: 1,
        combiner: 0x24,
        setGeometryMode: 0x200005,
        clearGeometryMode: 0x60600,
        fadeStart: 7,
        fadeRate: 0x24,
        shrinkStart: 1,
        shrinkPaused: 0,
        shrinkFactor: 1,
        moveFn: -1,
        shapeFn: FALLING_SHAPE.GROW,
      },
    },
    p.owner,
    p.list,
  );
}

/**
 * particle_spawnLightFlash (light_createWithEffect): a light effect (type 0x35) holding a point light of colour (255, 161,
 * 162) and radius 34 to 57 at `pos` (truncated to integers), for 20 to 30 ticks. The random numbers: the lifetime, then
 * the radius.
 */
export function spawnLightFlash(w: ParticleWorld, pos: Vec3, owner: number, list: number): LightEffect {
  const lifetime = s16((w.random() % 11) + 20);
  const radius = (w.random() % 24) + 34;
  return newLightEffect(w, pos, lifetime, radius, [255, 161, 162], owner, list);
}

/** light_createWithEffect with the header of the light flashes (flags 3, no update, light type 0): a light effect (type
 *  0x35) of `lifetime` ticks with a point light of `radius` and `color` at `pos`, truncated to integers (Vec3i). */
export function newLightEffect(w: ParticleWorld, pos: Vec3, lifetime: number, radius: number, color: [number, number, number], owner: number, list: number): LightEffect {
  return w.link<LightEffect>({
    kind: 'light',
    type: 0x35,
    list,
    owner,
    dead: false,
    serial: 0,
    flags: 3,
    lifetime,
    pos: [Math.trunc(pos[0]), Math.trunc(pos[1]), Math.trunc(pos[2])],
    radius,
    color,
  });
}

/** light_updateEffect: with flag 1 the lifetime counts down by gFrameTicks; below 0 the effect (and its light) goes.
 *  Returns true when it goes. (Update -1: no update function.) */
export function updateLightEffect(w: ParticleWorld, e: LightEffect): boolean {
  if (e.flags & 1) {
    e.lifetime = s16(e.lifetime - w.ticks);
    if (e.lifetime < 0) return true;
  }
  return false;
}

/**
 * particle_spawnBlast (command 0x5F case 8): the blast spray, the light flash, then a grow-fade fireball of 12 to 16
 * ticks, growth 1.641 and alpha 200 to 255. The random numbers: the spray's, the flash's two, then the fireball's
 * duration and alpha, then its own.
 */
export function spawnBlast(w: ParticleWorld, pos: Vec3, owner: number, list: number): void {
  spawnBlastSpray(w, pos, owner, list);
  spawnLightFlash(w, pos, owner, list);
  const randF = w.randomFloat();
  const randU = w.random();
  spawnGrowFade(w, pos, f(f(randF * 4) + 12), f(1.640999913), (randU % 56) + 200, 0, owner, list);
}
