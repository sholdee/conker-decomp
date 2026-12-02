// The blood sprays of the cutscenes (runtime/particles/blood.ts) and the steam particles they throw (steam.ts), against
// what the C does. src: bloodspray.c:blood_sprayFromBone; blood.c:blood_spray; steam.c (particle_spawnSteamParticle,
// particle_wobbleSteamSize, particle_steamFloorHit); seqevents.c (0x10).

import { describe, expect, it } from 'vitest';
import { ParticleWorld } from '../src/runtime/particles/world.ts';
import type { MotionTrail, ParticleHost, SpriteParticle, SteamData, Vec3 } from '../src/runtime/particles/objects.ts';
import { bloodSpray, scatterDecals, sprayFromBone, startShortTrail } from '../src/runtime/particles/blood.ts';
import type { BloodTrail, QuadSprite } from '../src/runtime/particles/objects.ts';
import { randomFloat as randomFloatOf } from '../src/runtime/random.ts';
import { WOBBLE, spawnSteamParticle } from '../src/runtime/particles/steam.ts';
import { PARTICLE } from '../src/runtime/particles/sprite.ts';
import { BLOOD_BONE_POINTS } from '../src/gen/particles.ts';
import type { CutsceneValue } from '../src/formats/cutscene/index.ts';
import { CutsceneParticles } from '../src/formats/cutscene/particles.ts';
import { explorer, hasRom } from './roms.ts';

const flat = (y: number) => [-1000, y, -1000, 1000, y, -1000, 0, y, 1000];
const host = (y: number | null = 0, bones?: Float32Array): ParticleHost => ({
  actorBones: () => bones,
  floorUnder: (p: Vec3) => (y !== null && y <= p[1] ? { height: y, tri: flat(y) } : null),
});
const all = <K extends string>(w: ParticleWorld, kind: K) => [...w.objects()].filter((o) => o.kind === kind);
/** `n` identity matrices, matrix `at` translated by t. */
const bonesWith = (n: number, at: number, t: Vec3) => {
  const m = new Float32Array(n * 16);
  for (let i = 0; i < n; i++) for (let k = 0; k < 4; k++) m[i * 16 + k * 5] = 1;
  m.set(t, at * 16 + 12);
  return m;
};

describe('blood_spray', () => {
  it('draws the random numbers in the C order: 8 for each splash, 7 for each steam particle and its own 9', () => {
    const w = new ParticleWorld(host(null), { seed: 21n });
    const r = w.rng.clone();
    bloodSpray(w, [0, 100, 0], [0, 100, 50], 1.5, 0, 0);
    const splashes = (r.next() % 5) + 3;
    for (let i = 0; i < splashes * 8; i++) r.next();
    const steam = (r.next() % 11) + 10;
    for (let i = 0; i < steam * 16; i++) r.next();
    expect(w.rng.state).toBe(r.state);
    expect(all(w, 'trail').length).toBe(splashes);
    expect(all(w, 'sprite').length).toBe(steam);
  });

  it('throws kind 0 splashes and steam particles in the ranges of the C', () => {
    for (let seed = 1n; seed < 8n; seed++) {
      const w = new ParticleWorld(host(null), { seed });
      bloodSpray(w, [10, 100, 0], [10, 100, 100], 2, 3, 1);
      for (const t of all(w, 'trail') as MotionTrail[]) {
        expect([t.type, t.list, t.owner, t.motion.texture, t.motion.flags & 3]).toEqual([0x22, 1, 3, 13, 0]);
        expect(t.tmpl.pos).toEqual([10, 100, 0]);
        // 20 to 40 ticks, plus 16
        expect(t.tmpl.life).toBeGreaterThanOrEqual(36);
        expect(t.tmpl.life).toBeLessThanOrEqual(56);
        expect(t.motion.alpha).toBeGreaterThanOrEqual(100);
        expect(t.motion.alpha).toBeLessThanOrEqual(200);
        expect(t.motion.halfWidth).toBeGreaterThanOrEqual(1.899);
        expect(t.motion.halfWidth).toBeLessThanOrEqual(6.1);
        expect(t.tmpl.itemCount).toBeGreaterThanOrEqual(3);
        expect(t.tmpl.itemCount).toBeLessThanOrEqual(5);
        // 0.201 to 0.819 of the way (100 along z) plus up to 2 in any direction
        expect(t.motion.velocity[2]).toBeGreaterThan(20.1 - 2.01);
        expect(t.motion.velocity[2]).toBeLessThan(81.9 + 2.01);
      }
      for (const p of all(w, 'sprite') as SpriteParticle[]) {
        const d = p.desc;
        const s = p.data as SteamData;
        expect([p.type, p.list, d.renderMode, d.updateFunc, d.primColorMode, d.envColorMode]).toEqual([0x52, 1, 0x2203, 0x22, 6, 8]);
        expect([88, 64, 62]).toContain(d.texture);
        const base = d.texture === 64 ? 0.7 : 1;
        expect(s.size).toBeGreaterThanOrEqual(50 * base - 1e-4);
        expect(s.size).toBeLessThanOrEqual(100 * base + 1e-4);
        expect(d.timer).toBeGreaterThanOrEqual(31 + 18);
        expect(d.timer).toBeLessThanOrEqual(82 + 18);
        expect(d.alpha).toBeGreaterThanOrEqual(155);
        expect(d.gravity).toBeGreaterThanOrEqual(-0.3021);
        expect(d.gravity).toBeLessThanOrEqual(-0.1549);
        expect(d.flags & (PARTICLE.LIT | 0x800000)).toBe(0x800000);
        expect(d.vel[2]).toBeLessThan(20 + 2.01);
        expect(s.flags).toBe(0);
      }
    }
  });
});

describe('blood_sprayFromBone', () => {
  it("sprays from the entry's bone between its two points, with a radius of 0.71 to 2.41", () => {
    const type = 15; // bone 17, from its origin to (23, 17, -2)
    expect(BLOOD_BONE_POINTS[type]).toEqual([17, 0, 0, 0, 23, 17, -2]);
    const w = new ParticleWorld(host(null), { seed: 9n });
    const r = w.rng.clone();
    expect(sprayFromBone(w, bonesWith(40, 17, [100, 200, 300]), type, 0, 0)).toBe(true);
    const trails = all(w, 'trail') as MotionTrail[];
    for (const t of trails) expect(t.tmpl.pos).toEqual([100, 200, 300]);
    // the radius is the first random number
    const radius = Math.fround(Math.fround(Math.fround((r.next() & 0xffff) * 1.5259021893143654e-5) * 170 + 71) * Math.fround(0.01));
    expect(radius).toBeGreaterThanOrEqual(0.7099);
    expect(radius).toBeLessThanOrEqual(2.4101);
  });

  it('does nothing without matrices or with too few', () => {
    const w = new ParticleWorld(host(null), { seed: 9n });
    const s = w.rng.state;
    expect(sprayFromBone(w, null, 0, 0, 0)).toBe(false);
    expect(sprayFromBone(w, undefined, 0, 0, 0)).toBe(false);
    expect(sprayFromBone(w, bonesWith(8, 0, [0, 0, 0]), 0, 0, 0)).toBe(false);
    expect(w.rng.state).toBe(s);
    expect([...w.objects()].length).toBe(0);
  });
});

describe('particle_spawnSteamParticle', () => {
  it('takes FLIP_T from the first flip draw and FLIP_S from the second (IDO evaluates the or-chain from the right)', () => {
    const seen = new Set<number>();
    for (let k = 1n; k < 20n; k++) {
      const w = new ParticleWorld(host(null), { seed: k * 0x9e3779b97f4a7c15n });
      const r = w.rng.clone();
      r.next(); // kind 0's texture
      const t = r.next() & 1;
      const s = r.next() & 1;
      const p = spawnSteamParticle(w, [0, 0, 0], [0, 0, 0], 0, 0, 10, 255, 20, 0, 1, 1, 0, null, 1, 0, 0, 0);
      expect(p.desc.flags & (PARTICLE.FLIP_S | PARTICLE.FLIP_T)).toBe((t ? PARTICLE.FLIP_T : 0) | (s ? PARTICLE.FLIP_S : 0));
      seen.add(t * 2 + s);
    }
    expect(seen.size).toBe(4);
  });

  it('lives 300 ticks without a countdown for lifetime -99', () => {
    const w = new ParticleWorld(host(null), { seed: 3n });
    const p = spawnSteamParticle(w, [0, 0, 0], [0, 0, 0], 2, 0, -99, 255, 20, 0, 1, 1, 0, null, 1, 0, 0, 0);
    expect([p.desc.timer, p.desc.flags & PARTICLE.LIFETIME, p.desc.fadeStart, p.desc.fadeRate]).toEqual([300, 0, 1, 255]);
  });

  it('wobbles its size around the base by up to 0.45 of it, or not at all without `wobbles`', () => {
    const w = new ParticleWorld(host(null), { seed: 4n });
    const p = spawnSteamParticle(w, [0, 0, 0], [0, 0, 0], 2, 0, 200, 255, 40, 0, 1, 1, 0, null, 1, 0, 0, 0);
    const q = spawnSteamParticle(w, [0, 0, 0], [0, 0, 0], 2, 0, 200, 255, 40, 0, 1, 1, 0, null, 0, 0, 0, 0);
    expect((q.data as SteamData).flags).toBe(WOBBLE.FIXED_SIZE);
    const sizes = new Set<number>();
    for (let i = 0; i < 30; i++) {
      w.step(2);
      expect(Math.abs(p.desc.width - 40)).toBeLessThanOrEqual(18);
      expect(Math.abs(p.desc.height - 40)).toBeLessThanOrEqual(18);
      sizes.add(p.desc.width);
      expect([q.desc.width, q.desc.height]).toEqual([40, 40]);
    }
    expect(sizes.size).toBeGreaterThan(5);
  });

  it('with hitsFloor, dies where it falls on the floor and leaves a mark or a squash 2 units above it', () => {
    const kinds = new Set<string>();
    for (let k = 1n; k < 12n; k++) {
      // a small seed leaves the low bits of the first numbers at 0: take large ones
      const w = new ParticleWorld(host(0), { seed: k * 0x9e3779b97f4a7c15n });
      const p = spawnSteamParticle(w, [0, 30, 0], [0, 0, 0], 2, -1, 200, 255, 40, 1, 1, 1, 0, null, 1, 0, 0, 0);
      expect(p.desc.updateFunc).toBe(0x21);
      let frames = 0;
      while (!p.dead && frames++ < 100) w.step(2);
      expect(p.dead).toBe(true);
      expect(p.desc.pos[1]).toBeLessThan(0);
      const left = [...w.objects()];
      expect(left.length).toBe(1);
      kinds.add(left[0].kind);
      if (left[0].kind === 'quadParticle') expect(left[0].def.pos[1]).toBe(2);
    }
    expect(kinds).toEqual(new Set(['quadSprite', 'quadParticle']));
  });

  it('with `bounces`, bounces on the floor at 0.399 of its speed and comes to rest', () => {
    const w = new ParticleWorld(host(0), { seed: 2n });
    const p = spawnSteamParticle(w, [0, 30, 0], [0, 0, 0], 2, -0.05, 400, 255, 40, 1, 1, 1, 0, null, 0, 1, 0, 0);
    let bounced = false;
    for (let i = 0; i < 200 && p.desc.flags & PARTICLE.MOVE; i++) {
      w.step(2);
      if (p.desc.vel[1] > 0) bounced = true;
    }
    expect(bounced).toBe(true);
    expect(p.dead).toBe(false);
    expect(p.desc.vel).toEqual([0, 0, 0]);
    expect(p.desc.gravity).toBe(0);
    // it sits 2 + 0.06 * height above the floor
    expect(p.desc.pos[1]).toBeCloseTo(2 + 40 * 0.06, 4);
    expect([...w.objects()].length).toBe(1);
  });
});

describe('blood_startShortTrail', () => {
  it('follows the point the host gives, spraying lit kind 0 steam against the move through emitter 5', () => {
    let x = 0;
    const w = new ParticleWorld({ ...host(null), point: () => [x, 50, 0] }, { seed: 0x9e3779b97f4a7c15n });
    const t = startShortTrail(w, { track: 3 }, [0, 50, 0], 20, 4, 0);
    expect([t.type, t.list, t.owner, t.emitter, t.flags, t.callback, t.lifetime, t.radius, t.rate]).toEqual([0x2a, 0, 4, 5, 1 | 2 | 4, -1, 20, Math.fround(10.30000019), Math.fround(0.5008999705)]);
    // the first update skips its drops
    x = 10;
    w.step(2);
    expect(all(w, 'sprite')).toHaveLength(0);
    x = 40;
    w.step(2);
    // (1 + 30 / 20.6) * 0.5009 = 1.23: one drop
    const s = all(w, 'sprite') as SpriteParticle[];
    expect(s).toHaveLength(1);
    const d = s[0].desc;
    // against the move (previous - current = -30 along x): +x, at 0.247 to 0.359 of 30
    expect(d.vel[0]).toBeGreaterThanOrEqual(30 * 0.247 - 0.01);
    expect(d.vel[0]).toBeLessThanOrEqual(30 * 0.359 + 0.01);
    expect(d.renderMode >> 8).toBe(0x44);
    // 20 ticks: at 0 after 10 frames, gone below 0 on the 11th
    for (let k = 0; k < 8; k++) w.step(2);
    expect((t as BloodTrail).dead).toBe(false);
    w.step(2);
    expect((t as BloodTrail).dead).toBe(true);
  });
});

describe('blood_scatterDecals', () => {
  it('lays (108 to 413) / 1e6 of the area in marks, less one, rounded up, on the floor within the radius', () => {
    for (const seed of [1n, 0x9e3779b97f4a7c15n, 77n]) {
      const w = new ParticleWorld(host(-30), { seed });
      const r = w.rng.clone();
      scatterDecals(w, [100, 0, 200], 90, 5, 1);
      const area = Math.fround(Math.fround(Math.fround(3.141592741) * 90) * 90);
      const count = Math.ceil(((randomFloatOf(r) * 305 + 108) * 1e-6 * area) - 1);
      const marks = all(w, 'quadSprite') as QuadSprite[];
      expect(marks).toHaveLength(count);
      for (const m of marks) {
        expect([m.list, m.owner, m.def.lifetime >= 400 && m.def.lifetime <= 600, m.def.alpha >= 100 && m.def.alpha <= 200]).toEqual([1, 5, true, true]);
        const c = [0, 1, 2].map((k) => (m.vtx[k] + m.vtx[3 + k] + m.vtx[6 + k] + m.vtx[9 + k]) / 4);
        expect(Math.hypot(c[0] - 100, c[2] - 200)).toBeLessThanOrEqual(91);
        expect(Math.abs(c[1] + 30)).toBeLessThanOrEqual(1);
      }
    }
  });

  it('lays nothing without a floor', () => {
    const w = new ParticleWorld(host(null), { seed: 1n });
    scatterDecals(w, [0, 0, 0], 90, 0, 1);
    expect(all(w, 'quadSprite')).toHaveLength(0);
  });
});

describe.skipIf(!hasRom('us'))('0x10 in the cutscene playback', () => {
  it('sprays from the bone matrices of the frame before the event (ob_matrix_ptr is rebuilt after the events)', async () => {
    const ex = await explorer('us');
    const v = (await ex.decode(ex.asset('t/6/37/4')!)).value as CutsceneValue;
    const ev = v.stage.effects.filter((e) => e.spawn === 'blood_sprayFromBone');
    expect(ev.map((e) => [e.time, e.command, e.a4])).toEqual([[155, 0x10, 6]]);
    const asked: number[] = [];
    const play = new CutsceneParticles(v, (tick) => ({
      actorBones: (id) => {
        if (id === ev[0].actor) asked.push(tick);
        return bonesWith(40, 1, [tick, 0, 0]);
      },
      floorUnder: () => null,
    }));
    const tick = v.timeline.startTime + Math.ceil((ev[0].time - v.timeline.startTime) / 2) * 2;
    const w = play.at(tick);
    expect(asked).toEqual([tick - 2]);
    const trails = all(w, 'trail') as MotionTrail[];
    expect(trails.length).toBeGreaterThanOrEqual(3);
    // type 6: bone 1, from (23, 1, -7)
    for (const t of trails) expect(t.tmpl.pos).toEqual([tick - 2 + 23, 1, -7]);
    expect(all(w, 'sprite').length).toBeGreaterThanOrEqual(10);
    expect(w.unportedSpawns().map((u) => u.fn)).not.toContain('blood_sprayFromBone');
  });
});
