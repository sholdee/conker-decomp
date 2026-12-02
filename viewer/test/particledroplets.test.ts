// The droplets of the cutscenes (runtime/particles/droplets.ts) and the growing billboards of their splashes, against
// what the C does. src: droplets.c (particle_spawnModelDroplets, particle_splashOnFloor, particle_dieBelowFloor,
// particle_fadeInAboveFloor); growingbillboard.c; mathutil.c (math_pickPaletteColour); seqevents.c (0x02, 0x27).

import { describe, expect, it } from 'vitest';
import { ParticleWorld } from '../src/runtime/particles/world.ts';
import type { Billboard, ModelParticle, ParticleHost, Vec3 } from '../src/runtime/particles/objects.ts';
import { cutsceneDroplets, pickPaletteColour, spawnGrowingBillboard, spawnModelDroplets } from '../src/runtime/particles/droplets.ts';
import { COLOUR_PALETTES } from '../src/gen/particles.ts';
import type { CutsceneValue } from '../src/formats/cutscene/index.ts';
import { CutsceneParticles } from '../src/formats/cutscene/particles.ts';
import { explorer, hasRom } from './roms.ts';

const flat = (y: number) => [-1000, y, -1000, 1000, y, -1000, 0, y, 1000];
const host = (y: number | null = 0): ParticleHost => ({
  actorBones: () => undefined,
  floorUnder: (p: Vec3) => (y !== null && y <= p[1] ? { height: y, tri: flat(y) } : null),
});
const models = (w: ParticleWorld) => [...w.objects()].filter((o): o is ModelParticle => o.kind === 'model');
const billboards = (w: ParticleWorld) => [...w.objects()].filter((o): o is Billboard => o.kind === 'billboard');

describe('particle_spawnModelDroplets', () => {
  it('makes a droplet that splashes and 1 to 4 small ones above it over a floor, in the C order of random numbers', () => {
    const w = new ParticleWorld(host(0), { seed: 0x9e3779b97f4a7c15n });
    const r = w.rng.clone();
    spawnModelDroplets(w, [0, 100, 0], 0, 1, 1, 0x1e, 3);
    for (let i = 0; i < 8; i++) r.next();
    const n = (r.next() & 3) + 1;
    for (let i = 0; i < n * 9; i++) r.next();
    expect(w.rng.state).toBe(r.state);
    const m = models(w);
    expect(m).toHaveLength(1 + n);
    // newest first: the small ones, then the splashing one
    const big = m[m.length - 1];
    expect([big.model, big.update2Fn, big.floorY, big.pos, big.sizeXZ, big.lifetime, big.flags, big.list, big.owner, big.updateFn, big.matrixFn]).toEqual([0x1e, 2, 0, [0, 100, 0], 1, 300, 0x9e8, 0, 3, 1, 0]);
    for (const s of m.slice(0, -1)) {
      expect(s.update2Fn).toBe(3);
      expect(s.sizeXZ).toBeGreaterThanOrEqual(0.1);
      expect(s.sizeXZ).toBeLessThanOrEqual(0.4);
      expect(s.pos[1]).toBeGreaterThanOrEqual(116);
      expect(s.pos[1]).toBeLessThanOrEqual(141);
      expect(Math.hypot(s.pos[0], s.pos[2])).toBeLessThanOrEqual(16.01);
    }
  });

  it('makes nothing where no floor is under the point', () => {
    const w = new ParticleWorld(host(null));
    spawnModelDroplets(w, [0, 100, 0], 30, 1, 5, 4, 0);
    expect(models(w)).toEqual([]);
  });

  it('takes the command arguments: unk4 droplets (1 for 0), size unk5 * 0.1 (1 for 0), within unk6 (30 below 0)', () => {
    const w = new ParticleWorld(host(0), { seed: 5n });
    cutsceneDroplets(w, 0x27, [0, 50, 0], 3, 5, -1, 0);
    const big = models(w).filter((m) => m.update2Fn === 2);
    expect(big).toHaveLength(3);
    for (const b of big) {
      expect([b.model, b.sizeXZ]).toEqual([4, Math.fround(5 * Math.fround(0.1000000015))]);
      expect(Math.hypot(b.pos[0], b.pos[2])).toBeLessThanOrEqual(30.01);
    }
  });
});

describe('the droplets falling', () => {
  it('fall with gravity -1.3 and splash below their floor into droplets of the same model and a growing billboard', () => {
    const w = new ParticleWorld(host(0), { seed: 0x9e3779b97f4a7c15n });
    spawnModelDroplets(w, [0, 20, 0], 0, 1, 1, 4, 0);
    const big = models(w).find((m) => m.update2Fn === 2)!;
    let frames = 0;
    while (!big.dead && frames < 100) {
      w.step(2);
      frames++;
    }
    // 20 units at a speed growing by 1.3 a frame (dt 1): 18.7, 16.1, 12.2, 7, 0.5, then below 0 on frame 6
    expect(frames).toBe(6);
    const splash = models(w).filter((m) => m.lifetime <= 50 && m.model === 4);
    expect(splash.length).toBeGreaterThanOrEqual(4);
    expect(splash.length).toBeLessThanOrEqual(7);
    for (const s of splash) {
      expect(s.floorY).toBe(0);
      expect(s.vel[1]).toBeGreaterThan(0);
      expect(s.update2Fn).toBe(s.sizeXZ > 0.25 ? 2 : 4);
    }
    const b = billboards(w);
    expect(b).toHaveLength(1);
    const t = b[0].tmpl;
    // list 1 is walked after list 0: the billboard has had its first update (life, fade, growth by 20 to 30, rise)
    expect([b[0].type, b[0].list, b[0].owner, t.anim, t.callback, t.flags & 1, t.life, t.fadeStep, t.primA]).toEqual([5, 1, 0xff, 0, 9, 1, 598, 10, 245]);
    expect(t.width).toBeGreaterThanOrEqual(220);
    expect(t.width).toBeLessThanOrEqual(230);
    expect(t.y).toBeGreaterThanOrEqual(2);
    expect(t.y).toBeLessThanOrEqual(3);
    // palette 1 for model 4, times intensity 255 >> 8
    expect(COLOUR_PALETTES[1].map((c) => (c * 255) >> 8).join()).toContain([t.primR, t.primG, t.primB].join());
  });

  it('fades the small splash droplets in by height (half of it) and lifetime (4 times it), and ends them below the floor', () => {
    const w = new ParticleWorld(host(0));
    spawnModelDroplets(w, [0, 20, 0], 0, 1, 1, 4, 0);
    const small = models(w).find((m) => m.update2Fn === 3)!;
    while (!small.dead) w.step(2);
    expect(small.pos[1]).toBeLessThan(0);
  });
});

describe('particle_spawnGrowingBillboard', () => {
  it('grows by its steps a frame and rises by velY in 1/256ths a tick', () => {
    const w = new ParticleWorld(host(null));
    const b = spawnGrowingBillboard(w, { pos: [1.5, 2.25, 3], width: 100, height: 100, widthStep: 25, heightStep: 25, velX: 0, velZ: 0, velY: 384, accelY: 0, life: 600, prim: [255, 255, 255], env: [128, 128, 128], intensity: 0x80, alpha: 200, fadeStep: 10, onExpire: 0 });
    expect([b.tmpl.x, b.tmpl.subX, b.tmpl.y, b.tmpl.subY, b.tmpl.primR, b.tmpl.envR, b.tmpl.primA]).toEqual([1, 128, 2, 64, 127, 64, 200]);
    w.step(2);
    expect([b.tmpl.width, b.tmpl.height, b.tmpl.y, b.tmpl.subY, b.tmpl.primA]).toEqual([125, 125, 5, 64, 190]);
  });

  it('picks palette colours at random from the four of a palette', () => {
    const w = new ParticleWorld(host(null), { seed: 0x9e3779b97f4a7c15n });
    const seen = new Set<string>();
    for (let i = 0; i < 40; i++) seen.add(pickPaletteColour(w, 0).join());
    expect(seen.size).toBe(4);
  });
});

describe.skipIf(!hasRom('us'))('0x02 in the cutscene playback', () => {
  it('drops droplets of model 0x1E at the event and lists the model for loading', async () => {
    const ex = await explorer('us');
    const v = (await ex.decode(ex.asset('t/6/14/1')!)).value as CutsceneValue;
    const ev = v.stage.effects.filter((e) => e.spawn === 'particle_spawnModelDroplets');
    expect(ev.length).toBeGreaterThan(0);
    expect(Object.keys(v.stage.particleModels ?? {})).toContain(String(0x1e));
    const play = new CutsceneParticles(v, () => host(0));
    const tick = v.timeline.startTime + Math.ceil((ev[0].time - v.timeline.startTime) / 2) * 2;
    const w = play.at(tick);
    expect(models(w).some((m) => m.model === 0x1e)).toBe(true);
    expect(w.unportedSpawns().map((u) => u.fn)).not.toContain('particle_spawnModelDroplets');
  });
});
