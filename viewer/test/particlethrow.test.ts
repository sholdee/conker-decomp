// The splashes the cutscenes throw (particle_throwSplashes) and what they leave where they land (runtime/particles/
// splash.ts), against what the C does. src: steam.c (particle_throwSplashes, particle_splashBurst, particle_spawnSquash,
// particle_updateSquashEffect, particle_buildSquashQuad); burstconfigs.c:particle_spawnSplashSprayAtAngles;
// quadparticle.c (particle_updateQuadParticle, particle_sortDrawList); seqevents.c (0x24, 0x3A).

import { describe, expect, it } from 'vitest';
import { ParticleWorld } from '../src/runtime/particles/world.ts';
import type { MotionTrail, ParticleHost, QuadParticle, QuadSprite, Vec3 } from '../src/runtime/particles/objects.ts';
import { dirFromBinAngles, spawnSquash, splashBurst, squashQuad, throwSplashes } from '../src/runtime/particles/splash.ts';
import { spawnSplash } from '../src/runtime/particles/steam.ts';
import { sortQuadParticles } from '../src/runtime/particles/quad.ts';
import { drawOrder } from '../src/render/particles3d.ts';
import type { CutsceneValue } from '../src/formats/cutscene/index.ts';
import { CutsceneParticles } from '../src/formats/cutscene/particles.ts';
import { explorer, hasRom } from './roms.ts';

const flat = (y: number) => [-1000, y, -1000, 1000, y, -1000, 0, y, 1000];
const host = (y: number | null = 0): ParticleHost => ({
  actorBones: () => undefined,
  floorUnder: (p: Vec3) => (y !== null && y <= p[1] ? { height: y, tri: flat(y) } : null),
});
const all = <K extends string>(w: ParticleWorld, kind: K) => [...w.objects()].filter((o) => o.kind === kind);

describe('particle_throwSplashes', () => {
  it('throws `count` splashes upwards all round, drawing 9 random numbers for each after the count', () => {
    const w = new ParticleWorld(host(), { seed: 11n });
    const before = w.rng.clone();
    const ts = throwSplashes(w, [0, 100, 0], 6, 0, 0, 0);
    // count (random % 1), then per splash: yaw, pitch, speed, gravity, life, alpha, half width, items, ground test
    for (let i = 0; i < 1 + 6 * 9; i++) before.next();
    expect(w.rng.state).toBe(before.state);
    expect(ts.length).toBe(6);
    for (const t of ts) {
      expect([t.type, t.list, t.motion.texture]).toEqual([0x22, 0, 13]);
      const v = t.motion.velocity;
      const speed = Math.hypot(...v);
      expect(speed).toBeGreaterThan(9.9);
      expect(speed).toBeLessThan(20.3);
      // pitched up by 18 to 64 binary degrees (25 to 90 degrees)
      expect(v[1] / speed).toBeGreaterThan(Math.sin((18 * Math.PI) / 128) - 1e-3);
      expect(t.tmpl.itemCount).toBeGreaterThanOrEqual(3);
      expect(t.tmpl.itemCount).toBeLessThanOrEqual(5);
      expect(t.tmpl.life).toBeGreaterThanOrEqual(46);
      expect(t.tmpl.life).toBeLessThanOrEqual(76);
      expect(t.motion.alpha).toBeGreaterThanOrEqual(155);
      expect(t.motion.halfWidth).toBeGreaterThanOrEqual(5.5);
      expect(t.motion.halfWidth).toBeLessThan(8.45);
      expect([0, 3]).toContain(t.motion.flags & 3);
      expect(t.burst).toEqual({ kind: 0, burstScale: Math.fround(1.7), altBurstScale: Math.fround(1.7) });
    }
  });

  it('turns binary angles into a direction as math_dirFromBinAngles does', () => {
    const w = new ParticleWorld(host());
    const v = dirFromBinAngles(w, 0, -64, 10);
    expect(v[1]).toBeCloseTo(10, 4);
    const h = dirFromBinAngles(w, 0x40, 0, 10);
    expect(h[0]).toBeCloseTo(10, 4);
    expect(h[2]).toBeCloseTo(0, 4);
  });
});

describe('particle_splashBurst', () => {
  const landed = (seed: bigint) => {
    const w = new ParticleWorld(host(0), { seed });
    const t: MotionTrail = spawnSplash(w, [0, 30, 0], [0, 2, 0], 1, 60, 200, 6, 4, 1, 1.7, 1.7, 1, 2, null, 16, 15, 0, 0, 0);
    let frames = 0;
    while (t.state !== 4 && !t.dead && frames++ < 100) w.step(2);
    return { w, t };
  };

  it('leaves a mark or a squash 2 units above the floor where the oldest point lands, and drops the points', () => {
    const kinds = new Set<string>();
    for (let seed = 1n; seed < 12n; seed++) {
      const { w, t } = landed(seed);
      expect(t.state).toBe(4);
      const mark = all(w, 'quadSprite')[0] as QuadSprite | undefined;
      const squash = all(w, 'quadParticle')[0] as QuadParticle | undefined;
      expect(!!mark !== !!squash).toBe(true);
      if (mark) {
        kinds.add('mark');
        expect(mark.pos![1]).toBe(2);
        // half size halfWidth * 3 * 1.7
        const r = Math.hypot(mark.vtx[0] - mark.pos![0], mark.vtx[2] - mark.pos![2]);
        expect(r).toBeCloseTo(Math.SQRT2 * 6 * 3 * 1.7, -0.5);
      } else {
        kinds.add('squash');
        expect([squash!.type, squash!.def.pos[1], squash!.def.texture]).toEqual([0x56, 2, 29]);
        expect(squash!.def.width).toBeCloseTo(6 * 1.1 * 1.7, 4);
      }
      // trail_dropNewestPoint: one point a frame, then the trail ends below 3.
      while (!t.dead) w.step(2);
      expect(t.count).toBeLessThan(3);
    }
    expect([...kinds].sort()).toEqual(['mark', 'squash']);
  });

  it('draws the coin before the mark or squash draws its own', () => {
    const w = new ParticleWorld(host(0), { seed: 3n });
    const t = spawnSplash(w, [0, 0, 0], [0, 0, 0], 1, 60, 200, 6, 4, 1, 1.7, 1.7, 1, 2, null, 16, 15, 0, 0, 0);
    t.items[0].pos = [0, -1, 0];
    t.count = 1;
    const r = w.rng.clone();
    const coin = r.next() & 1;
    splashBurst(w, t, 0, flat(0));
    // a mark: the splat texture (1), angle, 2 flip bits; a squash: texture (none for kind 2), step, 2 floats, flip: 4 either way
    void coin;
    for (let i = 0; i < 4; i++) r.next();
    expect(w.rng.state).toBe(r.state);
  });
});

describe('the squash (particle_spawnSquash)', () => {
  it('squashes and stretches on its phase and fades over its last 32 ticks', () => {
    const w = new ParticleWorld(host(null), { seed: 5n });
    const q = spawnSquash(w, 2, 10, 200, [0, 0, 0], 1, 0, 0);
    expect([q.type, q.def.renderModes, q.def.lifetime, q.maxLights, q.flip & 2]).toEqual([0x56, 0x3b03, 100, 3, 2]);
    const s = q.squash!;
    expect(s.step).toBeGreaterThanOrEqual(6);
    expect(s.step).toBeLessThanOrEqual(8);
    let frames = 0;
    while (!q.dead) {
      w.step(2);
      frames++;
      if (!q.dead) {
        const wave = w.cosBin((s.phase - 0x40) & 0xff);
        expect(q.def.scale[0]).toBeCloseTo(1 + s.amplitudeX * wave, 5);
        expect(q.def.scale[1]).toBeCloseTo(1.3 - s.amplitudeY * wave, 5);
      }
      if (q.def.lifetime === 20) expect(q.def.alpha).toBe(140);
    }
    expect(frames).toBe(51);
  });

  it('stands upright, its width across the camera: the camera looks along (-sin a, -cos a)', () => {
    const w = new ParticleWorld(host(null), { seed: 5n });
    const q = spawnSquash(w, 2, 10, 200, [100, 0, 100], 1, 0, 0);
    // a = 0: the camera looks along -z, so the quad spreads along x
    const v = squashQuad(q, 0, 1);
    expect([v[1], v[4], v[7] > 0, v[10] > 0]).toEqual([0, 0, true, true]);
    expect(v[0] - v[3]).toBe(20);
    expect(v[2]).toBe(v[5]);
  });

  it('sorts the quad particle lists by texture and frame, keeping the order of equal keys (particle_sortDrawList)', () => {
    const w = new ParticleWorld(host(null), { seed: 5n });
    const a = spawnSquash(w, 2, 10, 200, [0, 0, 0], 1, 0, 0);
    const b = spawnSquash(w, 0, 10, 200, [0, 0, 0], 1, 0, 0);
    const c = spawnSquash(w, 2, 10, 200, [0, 0, 0], 1, 0, 0);
    // the list from its head: c, b, a; kind 0 textures (88, 64, 62) are above 29
    expect(sortQuadParticles([c, b, a])).toEqual([c, a, b]);
    w.step(2);
    expect(w.lists[0][0x56]).toEqual([c, a, b]);
    expect(drawOrder(w)).toEqual([c, a, b]);
  });
});

describe.skipIf(!hasRom('us'))('0x24 in the cutscene playback', () => {
  it("throws the prune juice of W1 Bull Paddock / 4 from track 16's position, 10 splashes of kind 10 each", async () => {
    const ex = await explorer('us');
    const v = (await ex.decode(ex.asset('t/6/0/4')!)).value as CutsceneValue;
    const ev = v.stage.effects.filter((e) => e.spawn === 'particle_throwSplashes');
    expect(ev.map((e) => [e.time, e.command, e.a4, e.a5])).toEqual([41, 86, 133, 159, 187].map((t) => [t, 0x24, 0, 10]));
    const play = new CutsceneParticles(v, () => host(-100000));
    // The frame on the 2-tick grid that takes the event at tick 41 runs at tick 42.
    const tick = v.timeline.startTime + Math.ceil((ev[0].time - v.timeline.startTime) / 2) * 2;
    const w = play.at(tick);
    const ts = all(w, 'trail') as MotionTrail[];
    expect(ts.length).toBe(10);
    const pos = play.eventPos(ev[0], tick)!;
    for (const t of ts) {
      expect(t.tmpl.pos).toEqual(pos.map(Math.fround));
      expect([t.list, t.motion.texture, t.burst!.kind]).toEqual([0, 15, 10]);
    }
    expect(w.unportedSpawns().map((u) => u.fn)).not.toContain('particle_throwSplashes');
  });
});
