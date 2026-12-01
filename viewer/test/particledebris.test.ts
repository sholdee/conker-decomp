// Blood debris (runtime/particles/blooddebris.ts), the model particle physics (model.ts:movePhysics) and the blood trails
// (blood.ts), against what the C does.
// src: blooddebris.c (blood_spawnDebris, blood_dropDebrisTrail, blood_onDebrisFloorHit, blood_emitDebrisDrop,
// blood_destroyDebris); modelparticle.c (particle_updateModelParticle, particle_movePhysics, particle_buildScaledMatrix);
// blood.c (blood_spawnTrail, blood_updateTrail); seqevents.c (commands 0x4D, 0x4E).

import { describe, expect, it } from 'vitest';
import { ParticleWorld } from '../src/runtime/particles/world.ts';
import type { BloodTrail, ModelParticle, ParticleHost, SpriteParticle } from '../src/runtime/particles/objects.ts';
import { BLOOD_DEBRIS_MODEL, cutsceneBloodDebris, spawnDebris, type DebrisEmitter } from '../src/runtime/particles/blooddebris.ts';
import { modelParticleMatrix } from '../src/runtime/particles/model.ts';
import { rotateRPY } from '../src/formats/level/transforms.ts';
import { PARTICLE_MODEL_IDS } from '../src/gen/particles.ts';
import type { CutsceneValue } from '../src/formats/cutscene/index.ts';
import { CutsceneParticles } from '../src/formats/cutscene/particles.ts';
import { explorer, hasRom } from './roms.ts';

const f = Math.fround;
const air: ParticleHost = { actorBones: () => undefined, floorUnder: () => null };
/** A flat floor at y = 0 under the whole test area. */
const TRI = [-20000, 0, -20000, 20000, 0, -20000, 0, 0, 20000];
const ground: ParticleHost = { actorBones: () => undefined, floorUnder: (p) => (p[1] >= 0 ? { height: 0, tri: TRI } : null) };
const of = <K extends string>(w: ParticleWorld, kind: K) => [...w.objects()].filter((o) => o.kind === kind);
const models = (w: ParticleWorld) => of(w, 'model') as ModelParticle[];
const trails = (w: ParticleWorld) => of(w, 'bloodTrail') as BloodTrail[];
const sprites = (w: ParticleWorld) => of(w, 'sprite') as SpriteParticle[];

/** One piece moving at `vel` from `pos` (mode 2), no spin, size 0.3, 90 ticks. */
const emitter = (pos: [number, number, number], vel: [number, number, number], gravity = 0): DebrisEmitter => ({
  count: 1, pos, lifetime: 90, radius: 0, yawBase: 0, yawRange: 0, pitchBase: 0, pitchRange: 0, speedBase: 0, speedRange: 0, velYBase: 0, velYRange: 0,
  dir: vel, sizeBase: 0.3, sizeRange: 0, gravityBase: gravity, gravityRange: 0, spinBase: 0, spinRange: 0, landPuffs: 0, landPuffFlag: 0, landPuffLifeBase: 0, landPuffLifeRange: 0,
});

describe('blood_spawnDebris', () => {
  it('draws the count, then 8 random numbers for each piece (mode 1)', () => {
    for (const command of [0x4d, 0x4e]) {
      const w = new ParticleWorld(air, { seed: 0x2468acen });
      const r = w.rng.clone();
      const ps = cutsceneBloodDebris(w, command, [0, 100, 0], 0, 1);
      const n = command === 0x4d ? (r.next() % 5) + 5 : (r.next() % 6) + 6;
      for (let i = 0; i < n * 8; i++) r.next();
      expect(w.rng.state).toBe(r.state);
      expect(ps.length).toBe(n);
    }
  });

  it('throws pieces of model 0x1B up and out in the ranges of command 0x4E, each with a blood trail on its position', () => {
    for (let k = 1n; k < 6n; k++) {
      const w = new ParticleWorld(air, { seed: k * 0x9e3779b97f4a7c15n });
      const ps = cutsceneBloodDebris(w, 0x4e, [10, 100, -10], 3, 1);
      expect(ps.length).toBeGreaterThanOrEqual(6);
      expect(ps.length).toBeLessThanOrEqual(11);
      expect(trails(w).length).toBe(ps.length);
      for (const p of ps) {
        expect([p.type, p.list, p.owner, p.model, p.flags, p.lifetime, p.updateFn, p.update2Fn, p.floorHitFn, p.destroyFn, p.matrixFn, p.maxLights]).toEqual([
          0x19, 1, 3, BLOOD_DEBRIS_MODEL, 0x21e9, 90, 1, 5, 4, 1, 0, 0,
        ]);
        expect([p.fadeStart, p.fadeRate, p.elasticity]).toEqual([32, 7, f(0.2)]);
        expect(Math.hypot(p.pos[0] - 10, p.pos[1] - 100, p.pos[2] + 10)).toBeLessThanOrEqual(151.51);
        const speed = Math.hypot(...p.vel);
        expect(speed).toBeGreaterThanOrEqual(15.09);
        expect(speed).toBeLessThanOrEqual(40.31);
        // pitched up by 24 to 64 binary degrees
        expect(p.vel[1] / speed).toBeGreaterThan(Math.sin((24 * Math.PI) / 128) - 1e-3);
        expect(p.sizeXZ).toBe(p.sizeY);
        expect(p.sizeY).toBeGreaterThanOrEqual(0.388 - 1e-6);
        expect(p.sizeY).toBeLessThanOrEqual(0.631 + 1e-6);
        expect(p.radius).toBe(f(p.sizeY * 30));
        expect(p.gravity).toBe(f(-1.0200001));
        expect(Math.abs(p.rotVel[0])).toBeLessThanOrEqual(4);
        expect(p.rotVel[1]).toBe(0);
        const t = p.debris!.trail!;
        expect(t.point).toBe(p.pos);
        expect([t.type, t.list, t.owner, t.emitter, t.flags, t.size]).toEqual([0x2a, 1, 3, 1, 2, p.sizeY]);
        expect(t.radius).toBe(f(15 * p.sizeY));
        expect(t.rate).toBe(f(0.358));
      }
    }
  });
});

describe('particle_movePhysics with the debris handlers', () => {
  it('speeds vel.y up by gravity * dt, then moves and spins by the new velocity', () => {
    const w = new ParticleWorld(air, { seed: 9n });
    const e = emitter([0, 500, 0], [3, 10, -2], -2);
    e.spinBase = 5;
    const [p] = spawnDebris(w, e, 2, 0, 1);
    w.step(2);
    expect(p.vel).toEqual([3, 8, -2]);
    expect(p.pos).toEqual([3, 508, -2]);
    expect(p.rot).toEqual([5, 0, 5]);
  });

  it('bounces a fast landing at 0.2 of its speed and drops the trail', () => {
    const w = new ParticleWorld(ground, { seed: 10n });
    const [p] = spawnDebris(w, emitter([0, 15, 0], [4, -30, 0]), 2, 0, 1);
    const t = p.debris!.trail!;
    w.step(2);
    expect(p.pos[1]).toBe(p.radius);
    expect(p.vel).toEqual([f(4 * f(0.2)), f(30 * f(0.2)), 0]);
    expect(p.hitFlags & 1).toBe(1);
    expect(t.dead).toBe(true);
    expect(p.debris!.trail).toBe(null);
    expect(p.flags).toBe(0x21e9);
  });

  it('stops a slow landing: no more probe, gravity, move or spin, at most 32 ticks left', () => {
    const w = new ParticleWorld(ground, { seed: 11n });
    const [p] = spawnDebris(w, emitter([0, 5, 0], [1, -6, 0], -1), 2, 0, 1);
    w.step(2);
    expect(p.pos[1]).toBe(p.radius);
    expect(p.vel).toEqual([0, 0, 0]);
    expect(p.flags & 0x6f).toBe(0);
    // stopped at 32, then counted down by this frame's 2 ticks
    expect(p.lifetime).toBe(30);
    w.step(2);
    expect(p.pos[1]).toBe(p.radius);
    expect(p.alpha).toBe(28 * 7);
  });

  it('drops the trail below 32 ticks and takes it along when it dies', () => {
    const w = new ParticleWorld(air, { seed: 12n });
    const [p] = spawnDebris(w, emitter([0, 500, 0], [0, 0, 0]), 2, 0, 1);
    const t = p.debris!.trail!;
    p.lifetime = 33;
    w.step(2);
    expect(t.dead).toBe(false);
    w.step(2);
    expect(t.dead).toBe(true);
    const [q] = spawnDebris(w, emitter([0, 500, 0], [0, 0, 0]), 2, 0, 1);
    const u = q.debris!.trail!;
    q.pos[0] = 19600;
    w.step(2);
    expect(q.dead).toBe(true);
    expect(u.dead).toBe(true);
  });

  it('builds the scaled matrix (matrix function 0): column c times scale[c], rows 0 and 2 times sizeXZ, row 1 times sizeY', () => {
    const w = new ParticleWorld(air, { seed: 13n });
    const [p] = spawnDebris(w, emitter([1, 2, 3], [0, 0, 0]), 2, 0, 1);
    p.rot = [10, 20, 30];
    p.scale = [1, 2, 3];
    p.sizeXZ = 0.5;
    p.sizeY = 4;
    const r = rotateRPY(10, 20, 30);
    const m = modelParticleMatrix(p)!;
    for (let c = 0; c < 3; c++) {
      expect(m[c]).toBeCloseTo(r[c] * p.scale[c] * 0.5, 6);
      expect(m[4 + c]).toBeCloseTo(r[4 + c] * p.scale[c] * 4, 6);
      expect(m[8 + c]).toBeCloseTo(r[8 + c] * p.scale[c] * 0.5, 6);
    }
    expect([m[12], m[13], m[14]]).toEqual([1, 2, 3]);
  });
});

describe('blood_updateTrail with blood_emitDebrisDrop', () => {
  it('skips its first update, then emits drops by the distance moved, going the same way at a quarter of the speed', () => {
    const w = new ParticleWorld(air, { seed: (0x1357n * 0x9e3779b97f4a7c15n) & 0xffffffffffffffffn });
    const [p] = spawnDebris(w, emitter([0, 1000, 0], [20, 0, 0]), 2, 5, 1);
    const t = p.debris!.trail!;
    w.step(2);
    expect(sprites(w).length).toBe(0);
    expect(t.accumulator).toBe(0);
    expect(t.previous).toEqual(p.pos);
    // second update: moved 20, diameter 9: (1 + 20 / 9) * 1 * 0.358 = 1.153 -> one drop
    const r = w.rng.clone();
    w.step(2);
    const scale = f(f(t.inverseDiameter * 20) + 1);
    expect(t.accumulator).toBe(f(f(scale * f(0.358)) - 1));
    const [s] = sprites(w);
    expect(sprites(w).length).toBe(1);
    // the trail's 4 numbers, then the drop's 5, then the sprite's 2 flip bits
    for (let i = 0; i < 11; i++) r.next();
    expect(w.rng.state).toBe(r.state);
    expect([s.type, s.list, s.owner, s.desc.texture, s.desc.r, s.desc.g, s.desc.b, s.desc.fadeStart]).toEqual([0x52, 1, 5, 39, 86, 39, 0, 15]);
    // along +x at 0.16 to 0.326 of the move a frame (no drag: the sprite's update this frame keeps it)
    expect(s.desc.vel[0]).toBeGreaterThan(20 * 0.159);
    expect(s.desc.vel[0]).toBeLessThan(20 * 0.327);
    expect(Math.abs(s.desc.vel[2])).toBe(0);
    expect(s.desc.width).toBeGreaterThanOrEqual(400 * 0.3 - 1e-3);
    expect(s.desc.width).toBeLessThanOrEqual(900 * 0.3 + 1e-3);
  });
});

describe.skipIf(!hasRom('us'))('commands 0x4D and 0x4E in the cutscene playback', () => {
  it('throw debris at the event position in t/6/4/11, and the stage links model 0x1B', async () => {
    const ex = await explorer('us');
    const v = (await ex.decode(ex.asset('t/6/4/11')!)).value as CutsceneValue;
    const ev = v.stage.effects.filter((e) => e.spawn === 'blood_spawnDebris');
    expect(ev.length).toBeGreaterThan(0);
    expect(v.stage.particleModels?.[BLOOD_DEBRIS_MODEL]).toBe(ex.retailId([9, PARTICLE_MODEL_IDS[BLOOD_DEBRIS_MODEL]]));
    const play = new CutsceneParticles(v, () => air);
    const tick = v.timeline.startTime + Math.ceil((ev[0].time - v.timeline.startTime) / 2) * 2;
    const w = play.at(tick);
    const ps = models(w).filter((m) => m.model === BLOOD_DEBRIS_MODEL);
    const [lo, hi] = ev[0].command === 0x4d ? [5, 9] : [6, 11];
    expect(ps.length).toBeGreaterThanOrEqual(lo);
    expect(ps.length).toBeLessThanOrEqual(hi);
    const pos = play.eventPos(ev[0], tick)!.map(Math.fround);
    const radius = ev[0].command === 0x4d ? 4.7 : 151.5;
    // one update after the spawn: within the radius and a frame's move of the event's position
    for (const p of ps) expect(Math.hypot(p.pos[0] - pos[0], p.pos[1] - pos[1], p.pos[2] - pos[2])).toBeLessThan(radius + 42);
    expect(trails(w).length).toBe(ps.length);
    expect(w.unportedSpawns().map((u) => u.fn)).not.toContain('blood_spawnDebris');
  });
});
