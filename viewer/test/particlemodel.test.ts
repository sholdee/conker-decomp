// The model particles (runtime/particles/model.ts) and their draw (render/modelparticles3d.ts), against what the C does.
// src: modelparticle.c (particle_newModelParticleWithFloor, particle_updateModelParticle, particle_moveBallistic,
// particle_buildUniformMatrix, particle_drawModelParticle); burstconfigs.c:particle_spawnDebrisBurst;
// eventeffects.c:cutscene_spawnDebrisBurst; seqevents.c (0x5F case 14).

import { describe, expect, it } from 'vitest';
import { ParticleWorld } from '../src/runtime/particles/world.ts';
import type { ModelParticle, ParticleHost } from '../src/runtime/particles/objects.ts';
import { MAX_MODEL_PARTICLES, MODEL, cutsceneDebrisBurst, cutsceneTrackEffect, modelParticleMatrix, spawnDebrisBurst, type DebrisBurst } from '../src/runtime/particles/model.ts';
import { modelParticleMaterials } from '../src/render/modelparticles3d.ts';
import { GM } from '../src/n64/gbi.ts';
import type { DlMaterial } from '../src/n64/dl.ts';
import { RENDER_MODE_TABLES } from '../src/gen/rendermodes.ts';
import { PARTICLE_MODEL_IDS } from '../src/gen/particles.ts';
import type { CutsceneValue } from '../src/formats/cutscene/index.ts';
import { CutsceneParticles } from '../src/formats/cutscene/particles.ts';
import { explorer, hasRom } from './roms.ts';

const host: ParticleHost = { actorBones: () => undefined, floorUnder: () => null };
const models = (w: ParticleWorld) => [...w.objects()].filter((o): o is ModelParticle => o.kind === 'model');
const f = Math.fround;

describe('particle_spawnDebrisBurst', () => {
  it('draws the count, then 12 random numbers for each piece', () => {
    const w = new ParticleWorld(host, { seed: 0x1234567n });
    const r = w.rng.clone();
    const ps = cutsceneDebrisBurst(w, [0, 100, 0], 13, 1, 0, 1);
    const n = (r.next() % 8) + 10;
    for (let i = 0; i < n * 12; i++) r.next();
    expect(w.rng.state).toBe(r.state);
    expect(ps.length).toBe(n);
  });

  it("throws 10 to 17 lit, fading pieces of the model upwards, in the ranges of cutscene_spawnDebrisBurst", () => {
    for (let k = 1n; k < 6n; k++) {
      const w = new ParticleWorld(host, { seed: k * 0x9e3779b97f4a7c15n });
      const ps = cutsceneDebrisBurst(w, [10, 100, -10], 36, 0.5, 7, 1);
      expect(ps.length).toBeGreaterThanOrEqual(10);
      expect(ps.length).toBeLessThanOrEqual(17);
      for (const p of ps) {
        expect([p.type, p.list, p.owner, p.model, p.flags, p.alpha, p.maxLights, p.lightMask, p.updateFn, p.matrixFn]).toEqual([0x19, 1, 7, 36, 0x29e8, 255, 3, 0xff, 8, 2]);
        expect(p.pos).toEqual([10, 100, -10]);
        const speed = Math.hypot(...p.vel);
        expect(speed).toBeGreaterThan(9.99);
        expect(speed).toBeLessThan(18.01);
        expect(p.speed).toBeCloseTo(speed, 4);
        // pitched up by 29 to 53 binary degrees
        expect(p.vel[1] / speed).toBeGreaterThan(Math.sin((29 * Math.PI) / 128) - 1e-3);
        expect(p.vel[1] / speed).toBeLessThan(Math.sin((53 * Math.PI) / 128) + 1e-3);
        expect(p.lifetime).toBeGreaterThanOrEqual(50);
        expect(p.lifetime).toBeLessThanOrEqual(70);
        expect(p.sizeXZ).toBe(p.sizeY);
        expect(p.sizeY).toBeGreaterThanOrEqual(0.3 - 1e-6);
        expect(p.sizeY).toBeLessThanOrEqual(0.7 + 1e-6);
        expect(p.gravity).toBeGreaterThanOrEqual(-1.3241);
        expect(p.gravity).toBeLessThanOrEqual(-0.5799);
        for (const a of p.rot) expect(a >= 0 && a <= 360).toBe(true);
        expect(Math.abs(p.rotVel[0])).toBeLessThanOrEqual(26.19);
        expect(p.rotVel[1]).toBe(0);
        expect(Math.abs(p.rotVel[2])).toBeLessThanOrEqual(26.19);
      }
    }
  });

  it('picks a variant for each piece and starts it `radius` out along its direction', () => {
    const w = new ParticleWorld(host, { seed: 0xfeedbeefcafen });
    const c: DebrisBurst = {
      countBase: 40, countRange: 0, pos: [0, 0, 0], yawBase: 0, yawRange: 0xff, pitchBase: 0, pitchRange: 0, speedBase: 1, speedRange: 0,
      gravityBase: 0, gravityRange: 0, lifeBase: 10, lifeRange: 0, scaleBase: 1, scaleRange: 0, spin: 0,
    };
    const ps = spawnDebrisBurst(w, c, [4, 30], [2, 3], 40, 1, 0, 0);
    expect(new Set(ps.map((p) => p.model))).toEqual(new Set([4, 30]));
    for (const p of ps) {
      expect(p.sizeY).toBe(p.model === 4 ? 2 : 3);
      expect(Math.hypot(...p.pos)).toBeCloseTo(40, 3);
      expect(p.flags).toBe(0x1029e8);
    }
  });

  it('makes no model particle while more than 300 are live (gModelParticleCount)', () => {
    const w = new ParticleWorld(host, { seed: 3n });
    while (models(w).length <= MAX_MODEL_PARTICLES) cutsceneDebrisBurst(w, [0, 0, 0], 13, 1, 0, 0);
    expect(models(w).length).toBe(MAX_MODEL_PARTICLES + 1);
    expect(cutsceneDebrisBurst(w, [0, 0, 0], 13, 1, 0, 0).length).toBe(0);
  });
});

describe('particle_updateModelParticle', () => {
  const one = (w: ParticleWorld) => {
    const p = cutsceneDebrisBurst(w, [0, 100, 0], 13, 1, 0, 0)[0];
    for (const o of models(w)) if (o !== p) w.destroy(o);
    return p;
  };

  it('moves a ballistic piece by vel * dt + gravity * dt * dt / 2, then speeds it up by gravity * dt', () => {
    const w = new ParticleWorld(host, { seed: 5n });
    const p = one(w);
    const [x, y, z] = p.pos;
    const [vx, vy, vz] = p.vel;
    const rot = [...p.rot];
    w.step(2);
    expect(p.pos).toEqual([f(x + vx), f(y + f(vy + f(f(p.gravity) * 0.5))), f(z + vz)]);
    expect(p.vel[1]).toBe(f(vy + p.gravity));
    expect(p.rot).toEqual(rot.map((r, i) => f(r + p.rotVel[i])));
  });

  it('fades to lifetime * 21 over its last 12 ticks and dies below 0', () => {
    const w = new ParticleWorld(host, { seed: 6n });
    const p = one(w);
    p.gravity = 0;
    p.vel = [0, 0, 0];
    const life = p.lifetime;
    let frames = 0;
    while (!p.dead) {
      w.step(2);
      frames++;
      if (!p.dead) expect(p.alpha).toBe(p.lifetime < 12 ? p.lifetime * 21 : 255);
    }
    expect(frames).toBe(Math.floor(life / 2) + 1);
  });

  it('dies outside the world bounds', () => {
    const w = new ParticleWorld(host, { seed: 7n });
    const p = one(w);
    p.pos = [19600, 0, 0];
    w.step(2);
    expect(p.dead).toBe(true);
  });
});

describe('particle_drawModelParticle', () => {
  it('builds the uniform matrix: the RPY rotation, rows 0 and 2 times sizeXZ, row 1 times sizeY, at pos', () => {
    const w = new ParticleWorld(host, { seed: 8n });
    const p = cutsceneDebrisBurst(w, [1, 2, 3], 13, 1, 0, 0)[0];
    p.rot = [0, 90, 0];
    p.sizeXZ = 2;
    p.sizeY = 3;
    const m = modelParticleMatrix(p)!;
    const r = (i: number) => m.slice(i * 4, i * 4 + 3).map((x) => Math.round(x * 1e6) / 1e6 + 0);
    // RPY(0, 90, 0): x -> -z, z -> x (row vectors)
    expect([r(0), r(1), r(2), r(3)]).toEqual([[0, 0, -2], [0, 3, 0], [2, 0, 0], [1, 2, 3]]);
    // particle_buildLookAtMatrix (1) is not ported
    p.matrixFn = 1;
    expect(modelParticleMatrix(p)).toBeNull();
  });

  it('binds the translucent table below alpha 255 and sets the geometry mode the display list leaves alone', () => {
    const opa = RENDER_MODE_TABLES.gEffectOpaRenderModes[3];
    const xlu = RENDER_MODE_TABLES.gEffectXluRenderModes[3];
    const base = { otherModeH: opa[0], otherModeL: opa[1], renderMode: 3 } as DlMaterial;
    const untouched = { ...base, geometryMode: GM.ZBUFFER | GM.SHADE | GM.SHADING_SMOOTH | GM.CULL_BACK };
    const own = { ...base, geometryMode: GM.ZBUFFER | GM.SHADE | GM.CULL_FRONT | GM.FOG };
    const [a, b] = modelParticleMaterials([untouched, own], 128, MODEL.LIT);
    expect([a.otherModeH, a.otherModeL]).toEqual(xlu);
    // the draw: lighting on, culling off
    expect(a.geometryMode).toBe(GM.ZBUFFER | GM.SHADE | GM.SHADING_SMOOTH | GM.LIGHTING);
    // the list set its own culling, fog and flat shading: kept; lighting is the draw's
    expect(b.geometryMode).toBe(GM.ZBUFFER | GM.SHADE | GM.CULL_FRONT | GM.FOG | GM.LIGHTING);
    const [c] = modelParticleMaterials([untouched], 255, 0);
    expect([c.otherModeH, c.otherModeL]).toEqual(opa);
    expect(c.geometryMode & GM.LIGHTING).toBe(0);
  });
});

describe.skipIf(!hasRom('us'))('0x5F case 14 in the cutscene playback', () => {
  it('bursts model 13 at 0.06 times its size from the actor of t/6/1/7, and the stage links the model', async () => {
    const ex = await explorer('us');
    const v = (await ex.decode(ex.asset('t/6/1/7')!)).value as CutsceneValue;
    const ev = v.stage.effects.filter((e) => e.spawn === 'cutscene_spawnDebrisBurst');
    expect(ev.length).toBe(21);
    expect([ev[0].time, ev[0].a4, ev[0].a5, ev[0].a6]).toEqual([562, 14, 13, 6]);
    expect(v.stage.particleModels).toEqual({ 13: ex.retailId([9, PARTICLE_MODEL_IDS[13]]) });
    expect(v.stage.links.some((l) => l.id === v.stage.particleModels![13] && l.rel === 'particle model 13')).toBe(true);
    const play = new CutsceneParticles(v, () => host);
    const tick = v.timeline.startTime + Math.ceil((ev[0].time - v.timeline.startTime) / 2) * 2;
    const ps = models(play.at(tick));
    expect(ps.length).toBeGreaterThanOrEqual(10);
    expect(ps.length).toBeLessThanOrEqual(17);
    const pos = play.eventPos(ev[0], tick)!.map(Math.fround);
    for (const p of ps) {
      expect([p.model, p.list]).toEqual([13, 1]);
      expect(p.sizeY / Math.fround(6 * Math.fround(0.01))).toBeGreaterThanOrEqual(0.6 - 1e-5);
      // one update after the spawn: within a frame's move of the event's position
      expect(Math.hypot(p.pos[0] - pos[0], p.pos[1] - pos[1], p.pos[2] - pos[2])).toBeLessThan(18 + 1.4);
    }
    expect(play.at(tick).unportedSpawns().map((u) => u.fn)).not.toContain('cutscene_spawnDebrisBurst');
  });
});

describe('cutscene_spawnTrackEffect', () => {
  it("places the particle model by the track's state and copies it every frame, for the span", () => {
    let x = 10;
    const state = () => ({ x, y: 20, z: 30, pitch: 45, yaw: 90, roll: 0, unk18: 15, unk1C: 5 });
    const w = new ParticleWorld({ actorBones: () => undefined, floorUnder: () => null, trackState: (t) => (t === 4 ? state() : undefined) });
    const p = cutsceneTrackEffect(w, 4, state(), 201, 6, 0, 1)!;
    expect([p.model, p.type, p.list, p.flags, p.updateFn, p.matrixFn, p.lifetime, p.sizeXZ, p.sizeY, p.rot, p.pos, p.track]).toEqual([
      201, 0x19, 1, 0x980, 0x15, 2, 6, Math.fround(15 * Math.fround(0.1)), Math.fround(5 * Math.fround(0.1)), [45, 90, 0], [10, 20, 30], 4,
    ]);
    x = 50;
    w.step(2);
    expect(p.pos).toEqual([50, 20, 30]);
    w.step(2);
    w.step(2);
    expect(p.dead).toBe(false);
    w.step(2);
    expect(p.dead).toBe(true);
  });
});
