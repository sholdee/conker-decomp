// The tracers of the cutscenes (runtime/particles/tracer.ts) and the game's atan2 (runtime/gamemath.ts), against what the
// C does. src: tracer.c (beam_spawnTracer, beam_updateTracer, beam_drawTracer); atan2.c; acostable.c; acoslookup.c;
// seqevents.c (0x1A).

import { describe, expect, it } from 'vitest';
import { ParticleWorld } from '../src/runtime/particles/world.ts';
import type { ParticleHost, Tracer } from '../src/runtime/particles/objects.ts';
import { cutsceneTracer, tracerQuad } from '../src/runtime/particles/tracer.ts';
import { acosFixed, acosLookup, mathAtan2 } from '../src/runtime/gamemath.ts';
import type { CutsceneValue } from '../src/formats/cutscene/index.ts';
import { CutsceneParticles } from '../src/formats/cutscene/particles.ts';
import { evalTrack } from '../src/formats/cutscene/evaluate.ts';
import { explorer, hasRom } from './roms.ts';

const host: ParticleHost = { actorBones: () => undefined, floorUnder: () => null };
const tracers = (w: ParticleWorld) => [...w.objects()].filter((o): o is Tracer => o.kind === 'tracer');

describe('math_atan2', () => {
  it('reads the arc cosine tables: acos(0) is 0x8000, acos(1) 0, and past 32760 the entry after gAcosTableFine is 0', () => {
    expect(acosFixed(0)).toBe(32768);
    expect(acosFixed(-0x7fff)).toBe(0xffff - 58);
    // 32767: the fine table's index 3 (461) towards the padding (0) by 7 / 8
    expect(acosFixed(0x7fff)).toBe(461 - ((461 * 7) >> 3));
    expect(acosFixed(32736)).toBe(922);
    expect(acosFixed(30720)).toBe(7414);
    expect(acosLookup(0)).toBe(Math.fround(32768 * Math.fround(Math.fround(3.1415927410125732) / 65535)));
  });

  it('gives the axes exactly and the rest within the table steps, from 0 to 2 pi', () => {
    expect([mathAtan2(0, 1), mathAtan2(0, -1), mathAtan2(1, 0), mathAtan2(-1, 0)]).toEqual([0, Math.fround(Math.PI), Math.fround(Math.PI / 2), Math.fround((3 * Math.PI) / 2)]);
    for (let a = 0.05; a < 2 * Math.PI; a += 0.1) {
      const r = mathAtan2(Math.sin(a) * 37, Math.cos(a) * 37);
      // the tables' straight steps: up to 1.5e-3 radians off near the axes (acos near 1)
      expect(Math.abs(r - a)).toBeLessThan(2e-3);
    }
    // (1, 1): pi / 2 - acos(23169 / 32767); entry 45 (16501) towards 46 (16037) by 129 / 512 gives 16385
    const f = Math.fround;
    const PI = f(3.1415927410125732);
    expect(mathAtan2(1, 1)).toBe(f(f(PI / 2) - f(16385 * f(PI / 65535))));
  });
});

describe('beam_spawnTracer and beam_updateTracer (mode 0)', () => {
  it('turns towards the target, moves half a step before its first draw, then speed * gFrameTicks a frame', () => {
    const w = new ParticleWorld(host);
    const t = cutsceneTracer(w, [0, 0, 0], [0, 0, -100]);
    expect([t.type, t.list, t.owner, t.lifetime, t.timer, t.texture, t.halfWidth, t.length, t.yaw, t.pitch]).toEqual([0x0b, 0, 0xff, 600, 1, 0x23, 8, 60, 0, 0]);
    w.step(2);
    expect([t.x, t.y, t.z, t.dz, t.drawn]).toEqual([0, 0, -40, -0.5, 1]);
    w.step(2);
    expect([t.z, t.dz]).toEqual([-120, -1]);
  });

  it('flies past its target (stopDist 0) until its 600 ticks are over', () => {
    const w = new ParticleWorld(host);
    const t = cutsceneTracer(w, [10, 20, 30], [110, 20, 30]);
    // yaw math_atan2(-100, -0): 3 pi / 2, so the direction is +x
    expect(t.yaw).toBe(Math.fround((3 * Math.PI) / 2));
    for (let k = 0; k < 300; k++) w.step(2);
    expect(tracers(w)).toHaveLength(1);
    expect(t.x).toBeCloseTo(10 + 40 + 299 * 80, 0);
    expect(Math.abs(t.y - 20)).toBeLessThan(0.01);
    w.step(2);
    expect(tracers(w)).toHaveLength(0);
  });

  it('is drawn as a quad from its head back to its position, halfWidth to each side across the view', () => {
    const w = new ParticleWorld(host);
    const t = cutsceneTracer(w, [0, 0, 0], [0, 0, -100]);
    w.step(2);
    w.step(2);
    const q = tracerQuad(t, [0, 500, -120])!;
    // head at z -180, the position at -120; seen from above, the sides are along x
    expect(q.map((p) => p.map((x) => Math.round(x * 1000) / 1000))).toEqual([
      [8, 0, -180],
      [-8, 0, -180],
      [8, 0, -120],
      [-8, 0, -120],
    ]);
    // the eye on the line: no side vector, nothing drawn
    expect(tracerQuad(t, [0, 0, 100])).toBeNull();
  });
});

describe.skipIf(!hasRom('us'))('0x1A in the cutscene playback', () => {
  it("fires from the track's first path key towards its state", async () => {
    const ex = await explorer('us');
    const v = (await ex.decode(ex.asset('t/6/4/8')!)).value as CutsceneValue;
    const ev = v.stage.effects.filter((e) => e.spawn === 'beam_spawnTracer');
    expect(ev.length).toBe(9);
    const play = new CutsceneParticles(v, () => host);
    const tick = v.timeline.startTime + Math.ceil((ev[0].time - v.timeline.startTime) / 2) * 2;
    const w = play.at(tick);
    const t = tracers(w);
    expect(t.length).toBeGreaterThanOrEqual(1);
    const key = v.file.paths[ev[0].track]![0];
    const s = evalTrack(v.file, v.paths, ev[0].track, tick);
    // one half step from the key towards the state
    const d = [s.x - key.x, s.y + s.yOffset - key.y, s.z - key.z];
    const n = Math.hypot(...d);
    const last = t[0];
    expect(last.x).toBeCloseTo(key.x + (d[0] / n) * 40, 0);
    expect(last.y).toBeCloseTo(key.y + (d[1] / n) * 40, 0);
    expect(last.z).toBeCloseTo(key.z + (d[2] / n) * 40, 0);
    expect(w.unportedSpawns().map((u) => u.fn)).not.toContain('beam_spawnTracer');
  });
});
