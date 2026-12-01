// The billboards and the falling emitters (runtime/particles/billboard.ts) and their draw (render/particles3d.ts),
// against what the C does.
// src: objectlist.c (effect_spawnBillboard, effect_updateBillboard, effect_drawBillboard); fallingparticle.c
// (particle_newFallingEmitter, particle_updateFallingEmitter, particle_spawnFallingParticle, particle_updateFallingParticle);
// seqevents.c (commands 0x0A, 0x0B).

import { describe, expect, it } from 'vitest';
import { ParticleWorld } from '../src/runtime/particles/world.ts';
import type { Billboard, FallingEmitter, ParticleHost, Vec3 } from '../src/runtime/particles/objects.ts';
import { cutsceneFallingEmitter, spawnFallingParticle } from '../src/runtime/particles/billboard.ts';
import { billboardModes, drawOrder } from '../src/render/particles3d.ts';
import { decodeOtherModeH } from '../src/n64/gbi.ts';
import type { CutsceneValue } from '../src/formats/cutscene/index.ts';
import { CutsceneParticles } from '../src/formats/cutscene/particles.ts';
import { explorer, hasRom } from './roms.ts';

const following = (at: { p: Vec3 | undefined }): ParticleHost => ({ actorBones: () => undefined, floorUnder: () => null, point: () => at.p });
const boards = (w: ParticleWorld) => [...w.objects()].filter((o): o is Billboard => o.kind === 'billboard');
const SEED = (0x77n * 0x9e3779b97f4a7c15n) & 0xffffffffffffffffn;
const f = Math.fround;

describe('particle_spawnFallingParticle', () => {
  it('draws 4 random numbers: the angle, speed and velY spreads on the full 32-bit number, then the phase', () => {
    const w = new ParticleWorld(following({ p: undefined }), { seed: SEED });
    const r = w.rng.clone();
    const b = spawnFallingParticle(w, 3, 3, 100, 50, -100, 0, 360, 0x320, 0x4b0, 0x190, 0xc8, 15, 0x66, 0x1c7, 0, 0);
    const a = r.next();
    const s = r.next();
    const v = r.next();
    const phase = r.next() & 0xff;
    expect(w.rng.state).toBe(r.state);
    const angle = f(f(180) + ((a % 360) - 180));
    const sine = f(Math.sin(f(angle * f(0.01745329238))));
    const speed = 0x190 + ((s % 0xc8) - 100);
    const t = b.tmpl;
    expect([t.anim, t.unk8, t.unk2B, t.velY, t.accelY, t.life, t.width, t.height, t.unk1A, t.callback, t.frameStep]).toEqual([
      3, 3, phase, 0x320 + ((v % 0x4b0) - 600), -160, 400, 0x1c7, 0x1c7, 0x1c7, 0, 0x100,
    ]);
    expect(t.velX).toBe(Math.trunc(f(speed * sine)));
    expect([t.unk4 >> 16, t.unk4 & 0xffff, t.y]).toEqual([0x66, 50, 51]);
    expect(Math.hypot(t.x - 100, t.z + 100)).toBeLessThanOrEqual(15.5);
    expect([t.primR, t.primG, t.primB, t.primA, b.type, b.onDeath]).toEqual([255, 255, 255, 255, 5, -1]);
  });

  it('gives kind 2 the brown colour', () => {
    const w = new ParticleWorld(following({ p: undefined }), { seed: SEED });
    const t = spawnFallingParticle(w, 3, 2, 0, 0, 0, 0, 360, 0, 1, 0, 0, 15, 0, 100, 0, 0).tmpl;
    expect([t.primR, t.primG, t.primB]).toEqual([0x68, 0x38, 0x10]);
  });
});

describe('effect_updateBillboard with particle_updateFallingParticle', () => {
  it('rises and falls by accelY a frame (8.8), shrinks to its minimum size, fades within 64 of its floor and ends there', () => {
    const w = new ParticleWorld(following({ p: undefined }), { seed: SEED });
    const b = spawnFallingParticle(w, 3, 3, 0, 1000, 0, 0, 360, 0x600, 1, 0, 0, 15, 0x66, 0x1c7, 0, 0);
    const t = b.tmpl;
    let y = (t.y << 8) | t.subY;
    let vy = t.velY;
    let width = t.width;
    let frames = 0;
    while (!b.dead) {
      const before = { y: t.y, velY: t.velY };
      w.step(2);
      frames++;
      if (b.dead) {
        // the callback saw the particle at or below its floor (1000)
        expect(before.y).toBeLessThanOrEqual(1000);
        break;
      }
      width = Math.max(0x66, width - 8);
      expect(t.width).toBe(width);
      expect(t.height).toBe(width);
      vy -= 160;
      y += vy * 2;
      expect((t.y << 8) | t.subY).toBe(y);
      const above = before.y - 1000;
      if (before.velY < 0 && above < 64) expect(t.primA).toBe(above * 4);
    }
    expect(frames).toBeGreaterThan(5);
  });

  it('pulses kind 1: the base size falls to 0.99 of itself a frame, width (sin + 3) / 3 and height (cos + 3) / 3 of it', () => {
    const w = new ParticleWorld(following({ p: undefined }), { seed: SEED });
    const t = spawnFallingParticle(w, 0x2f, 1, 0, 0, 0, 0, 360, 0x7d0, 1, 0, 0, 15, 0x400, 0x400, 0, 0).tmpl;
    const phase = t.unk2B;
    w.step(2);
    expect(t.unk1A).toBe(Math.trunc(f(0x400 * f(0.99))));
    expect(t.unk2B).toBe((phase + 12) & 0xff);
    const s = Math.sin(((phase + 12) * Math.PI) / 128);
    expect(t.width).toBeCloseTo(((s + 3) / 3) * t.unk1A, -1);
  });

  it('animates by frameStep and wraps past the last frame', () => {
    const w = new ParticleWorld(following({ p: undefined }), { seed: SEED, animFrameCounts: [] });
    const t = spawnFallingParticle(w, 3, 3, 0, 5000, 0, 0, 360, 0x200, 1, 0, 0, 15, 0x66, 0x1c7, 0, 0).tmpl;
    w.step(2);
    // a 1-frame entry: limit 0xFF, so 0x200 wraps to 0x200 - 0xFF - 0xFF
    expect(t.frame).toBe(0x200 - 0xff - 0xff);
  });
});

describe('particle_updateFallingEmitter', () => {
  it('throws count + 4 particles a frame at the followed point (the 4 at 1.5 times velY) until the timer runs out', () => {
    const at = { p: [10.9, 20.5, -30.2] as Vec3 };
    const w = new ParticleWorld(following(at), { seed: SEED });
    const e = cutsceneFallingEmitter(w, 0x0b, { actor: 1 }, 7, 0, 0);
    expect([e.type, e.animIndex, e.fall, e.count, e.size, e.minSize]).toEqual([7, 0x2f, 1, 6, 0x400, 0x400]);
    w.step(2);
    const made = boards(w);
    expect(made.length).toBe(10);
    // spawned during the walk of type 7: the billboards (type 5) wait for the next frame
    for (const b of made) expect([b.tmpl.unk4 & 0xffff, b.tmpl.y]).toEqual([20, 21]);
    w.step(2);
    w.step(2);
    w.step(2);
    // timer 7: 5, 3, 1, then -1 ends it after its fourth frame
    expect(e.dead).toBe(true);
    expect(boards(w).length).toBe(40);
  });

  it('draws the billboards (type 5, group 0) and not the emitter', () => {
    const w = new ParticleWorld(following({ p: [0, 0, 0] }), { seed: SEED });
    const e: FallingEmitter = cutsceneFallingEmitter(w, 0x0a, { track: 2 }, 10, 0, 0);
    w.step(2);
    const order = drawOrder(w);
    expect(order.length).toBe(6);
    expect(order.every((o) => o.kind === 'billboard')).toBe(true);
    expect(order).not.toContain(e);
  });
});

describe('effect_drawBillboard modes', () => {
  it('takes combiner 0xD and render mode 3 in one cycle, or for format 5 0xF and mode 0x11 in two (0xD and 0x12 with flag 0x10)', () => {
    expect(billboardModes(0, 3, 0).combiner).toBe(0xd);
    expect(billboardModes(0, 3, 0).renderMode).toBe(3);
    expect(decodeOtherModeH(billboardModes(0, 3, 0).h).cycleType).toBe(0);
    const five = billboardModes(0, 5, 0);
    expect([five.combiner, five.renderMode, decodeOtherModeH(five.h).cycleType]).toEqual([0xf, 0x11, 1]);
    expect(billboardModes(0x10, 5, 0)).toMatchObject({ combiner: 0xd, renderMode: 0x12 });
    const custom = billboardModes(0x300, 3, (0x44 << 16) | 7);
    expect([custom.combiner, custom.renderMode, decodeOtherModeH(custom.h).cycleType]).toEqual([0x44, 7, 1]);
  });
});

describe.skipIf(!hasRom('us'))('commands 0x0A and 0x0B in the cutscene playback', () => {
  it('throws falling billboards from the event position in t/6/2/2', async () => {
    const ex = await explorer('us');
    const v = (await ex.decode(ex.asset('t/6/2/2')!)).value as CutsceneValue;
    const ev = v.stage.effects.filter((e) => e.spawn === 'particle_newFallingEmitter');
    expect(ev.length).toBeGreaterThan(0);
    const host: ParticleHost = { actorBones: () => undefined, floorUnder: () => null };
    const play = new CutsceneParticles(v, () => host);
    const e0 = ev[0];
    const tick = v.timeline.startTime + Math.ceil((e0.time - v.timeline.startTime) / 2) * 2 + 2;
    const w = play.at(tick);
    const bs = boards(w);
    expect(bs.length).toBeGreaterThan(0);
    const pos = play.eventPos(e0, tick)!;
    for (const b of bs.slice(0, 5)) expect(Math.abs((((b.tmpl.unk4 & 0xffff) << 16) >> 16) - Math.trunc(pos[1]))).toBeLessThan(30);
    expect(w.unportedSpawns().map((u) => u.fn)).not.toContain('particle_newFallingEmitter');
  });
});
