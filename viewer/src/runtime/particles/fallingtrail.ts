// Falling trails: the effect objects (types 0x22, 0x4D) of particle_spawnTrailBurst. A trail adds a point at its
// spawn point each frame until its slots are full; every point flies with the trail's velocity and falls with its
// gravity. Drawn as a ribbon of gEffectTextures[66] that fades towards the newest point. The blast's sparks are falling
// trails. docs/formats/runtime.md, "Particles".
//
// src: src/game/Effects/Trail/FallingTrail/fallingtrail.c (trail_spawnFallingTrail, trail_moveFallingTrail,
//      trail_fadeFallingTrail, trail_growFallingTrail, trail_shrinkFallingTrail, trail_drawFallingTrail)
// src: src/game/Effects/EffectObj/effectobj.c (effect_newEffectObj, effect_updateEffectObj: update kinds 8)
// src: src/game/Particle/BurstConfigs/burstconfigs.c:particle_spawnTrailBurst

import type { FallingTrail, TrailBurstParams, Vec3 } from './objects.ts';
import type { EffectTemplate } from './trail.ts';
import { dirFromBinAngles } from './splash.ts';
import type { ParticleWorld } from './world.ts';

const f = Math.fround;
const s16 = (x: number) => (x << 16) >> 16;

/** TrailBurstParams.flags (include/effects.h). */
export const TRAIL_BURST = { TWO_CYCLE: 0x1, FADE: 0x4, SHRINK: 0x8 } as const;
/** gFallingTrailShapeProcs indices. */
export const FALLING_SHAPE = { GROW: 0, SHRINK: 1 } as const;

/** trail_spawnFallingTrail (US): an effect object (update kinds 8 and 8, draw kind 8) with a copy of `data`. */
export function spawnFallingTrail(w: ParticleWorld, header: EffectTemplate, data: TrailBurstParams, owner: number, list: number): FallingTrail {
  return w.link<FallingTrail>({
    kind: 'fallingTrail',
    type: header.flags & 0x40 ? 0x4d : 0x22,
    list,
    owner,
    dead: false,
    serial: 0,
    tmpl: { pos: [header.pos[0], header.pos[1], header.pos[2]], itemCount: header.itemCount, life: header.life, flags: header.flags, material: header.material },
    items: Array.from({ length: header.itemCount }, () => ({ pos: [0, 0, 0] as Vec3, velY: 0 })),
    count: 0,
    start: 0,
    end: 0,
    data: structuredClone(data),
    modelPos: [0, 0, 0],
  });
}

/**
 * effect_updateEffectObj for a falling trail: the life counts down by gFrameTicks (flag 1) and below 0 the trail goes;
 * else trail_moveFallingTrail, then trail_fadeFallingTrail. Returns true when the trail is destroyed.
 */
export function updateFallingTrail(w: ParticleWorld, t: FallingTrail): boolean {
  if (t.tmpl.flags & 1) {
    t.tmpl.life = s16(t.tmpl.life - w.ticks);
    if (t.tmpl.life < 0) return true;
  }
  if (!moveFallingTrail(w, t)) return true;
  return !fadeFallingTrail(w, t);
}

/** trail_moveFallingTrail: every point moves by the trail's x and z velocity and its own falling y velocity; modelPos is
 *  the oldest point. (moveFn is -1 for the ported trails.) */
export function moveFallingTrail(w: ParticleWorld, t: FallingTrail): boolean {
  const d = t.data;
  const dt = w.delta;
  if (t.count) {
    let i = t.start;
    while (i !== t.end) {
      const p = t.items[i];
      p.pos[0] = f(p.pos[0] + f(d.vel[0] * dt));
      p.pos[1] = f(p.pos[1] + f(f(p.velY * dt) + f(f(f(d.gravity * dt) * dt) * 0.5)));
      p.pos[2] = f(p.pos[2] + f(d.vel[2] * dt));
      p.velY = f(p.velY + f(d.gravity * dt));
      i++;
      if (i === t.tmpl.itemCount) i = 0;
    }
  }
  if (d.moveFn !== -1) w.notPorted(`gFallingTrailMoveProcs[${d.moveFn}]`);
  t.modelPos = t.count > 0 ? [...t.items[t.start].pos] : [0, 0, 0];
  return true;
}

/**
 * trail_fadeFallingTrail: the shape handler (grow: a point at the spawn point with the trail's y velocity until
 * itemCount - 1 are out; shrink: drop the newest point, fail at 2), then the fade of color.alpha to life * fadeRate below
 * fadeStart, then the shrink of the width by shrinkFactor a tick below shrinkStart.
 */
export function fadeFallingTrail(w: ParticleWorld, t: FallingTrail): boolean {
  const d = t.data;
  if (d.shapeFn === FALLING_SHAPE.GROW) {
    if (t.count < t.tmpl.itemCount - 1) {
      t.count++;
      t.items[t.end] = { pos: [t.tmpl.pos[0], t.tmpl.pos[1], t.tmpl.pos[2]], velY: d.vel[1] };
      t.end++;
      if (t.end === t.tmpl.itemCount) t.end = 0;
    } else d.shapeFn = -1;
  } else if (d.shapeFn === FALLING_SHAPE.SHRINK) {
    if (t.count < 3) return false;
    t.count--;
    t.end--;
    if (t.end < 0) t.end = t.tmpl.itemCount - 1;
  }
  if (d.flags & TRAIL_BURST.FADE && t.tmpl.life < d.fadeStart) {
    const a = t.tmpl.life * d.fadeRate;
    if (a < d.color[3]) d.color[3] = a & 0xff;
  }
  if (d.flags & TRAIL_BURST.SHRINK && t.tmpl.life < d.shrinkStart && !d.shrinkPaused)
    for (let n = w.ticks; n !== 0; n--) d.width = f(d.width * d.shrinkFactor);
  return true;
}

/** TrailBurst (include/effects.h): the ranges of a burst of falling trails. */
export interface TrailBurst {
  countBase: number;
  countRange: number;
  pos: Vec3;
  sizeBase: number;
  sizeRange: number;
  gravityBase: number;
  gravityRange: number;
  speedBase: number;
  speedRange: number;
  yawBase: number;
  yawRange: number;
  pitchBase: number;
  pitchRange: number;
  capacityBase: number;
  capacityRange: number;
  lifeBase: number;
  lifeRange: number;
  headerFlags: number;
  /** The colour, colour 2 and colour level ranges: [r, g, b, a] bases and ranges. */
  colorBase: [number, number, number, number];
  colorRange: [number, number, number, number];
  color2Base: [number, number, number, number];
  color2Range: [number, number, number, number];
  colorLevelBase: number;
  colorLevelRange: number;
  params: Omit<TrailBurstParams, 'width' | 'gravity' | 'vel' | 'color' | 'color2' | 'colorLevel'>;
}

/**
 * particle_spawnTrailBurst: countBase + random % (countRange + 1) falling trails (trail_spawnFallingTrail) at `pos`. The
 * random numbers, for each trail: the point slots, the life, the width, the gravity, the yaw, the pitch, the speed, the
 * four colour components, the four of colour 2, the colour level.
 */
export function spawnTrailBurst(w: ParticleWorld, c: TrailBurst, owner: number, list: number): FallingTrail[] {
  const out: FallingTrail[] = [];
  let count = (w.random() % (c.countRange + 1)) + c.countBase;
  while (count !== 0) {
    const itemCount = s16((w.random() % (c.capacityRange + 1)) + c.capacityBase);
    const life = s16((w.random() % (c.lifeRange + 1)) + c.lifeBase);
    const width = f(f(w.randomFloat() * c.sizeRange) + c.sizeBase);
    const gravity = f(f(w.randomFloat() * c.gravityRange) + c.gravityBase);
    const yaw = s16((w.random() % (c.yawRange + 1)) + c.yawBase);
    const pitch = s16((w.random() % (c.pitchRange + 1)) + c.pitchBase);
    const vel = dirFromBinAngles(w, yaw, pitch, f(f(w.randomFloat() * c.speedRange) + c.speedBase));
    const pick = (base: number[], range: number[]) => base.map((b, i) => ((w.random() % (range[i] + 1)) + b) & 0xff) as [number, number, number, number];
    const color = pick(c.colorBase, c.colorRange);
    const color2 = pick(c.color2Base, c.color2Range);
    const colorLevel = ((w.random() % (c.colorLevelRange + 1)) + c.colorLevelBase) & 0xff;
    out.push(
      spawnFallingTrail(
        w,
        { itemCount, pos: c.pos, life, flags: c.headerFlags, material: 0 },
        { ...c.params, width, gravity, vel, color, color2, colorLevel },
        owner,
        list,
      ),
    );
    count = (count - 1) | 0;
  }
  return out;
}
