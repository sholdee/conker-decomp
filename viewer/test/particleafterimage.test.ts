// The actors' afterimages (runtime/particles/afterimage.ts) against what the C does. src: afterimage.c
// (trail_startActorAfterimage, trail_updateBoneTrails, trail_shiftActorHistory, trail_limitHistorySpacing,
// trail_drawActorAfterimage); mainloop.c (the order in the frame); seqevents.c (0x2D).

import { describe, expect, it } from 'vitest';
import { ParticleWorld } from '../src/runtime/particles/world.ts';
import type { ParticleHost, Vec3 } from '../src/runtime/particles/objects.ts';
import { afterimageAlpha, afterimageDraws, limitHistorySpacing, startActorAfterimage, updateBoneTrails } from '../src/runtime/particles/afterimage.ts';
import type { CutsceneValue } from '../src/formats/cutscene/index.ts';
import { CutsceneParticles } from '../src/formats/cutscene/particles.ts';
import { explorer, hasRom } from './roms.ts';

const host: ParticleHost = { actorBones: () => undefined, floorUnder: () => null };
/** `n` identity matrices, each translated by t plus its index along x. */
const bonesAt = (n: number, t: Vec3) => {
  const m = new Float32Array(n * 16);
  for (let i = 0; i < n; i++) {
    for (let k = 0; k < 4; k++) m[i * 16 + k * 5] = 1;
    m.set([t[0] + i, t[1], t[2]], i * 16 + 12);
  }
  return m;
};
/** One frame as the game runs it: the buffer flips, the trails update with the matrices of the frame before. */
const frame = (w: ParticleWorld, before: Float32Array | null) => {
  w.drawBuffer ^= 1;
  updateBoneTrails(w, 2, () => before && { bones: before, hiddenBones: 0 });
};

describe('trail_startActorAfterimage', () => {
  it('starts at alpha 20 with an empty history; a second start raises the timer and takes the new maxDist', () => {
    const w = new ParticleWorld(host);
    startActorAfterimage(w, 7, bonesAt(4, [0, 0, 0]), 30, 0);
    expect(w.boneTrails.map((t) => [t.actor, t.numFrames, t.numFilled, t.alpha, t.timer, t.numBones, t.maxDist])).toEqual([[7, 3, 0, 20, 30, 4, 0]]);
    expect(w.boneTrails[0].frames.flat().every((f) => f.every((x) => x === 0))).toBe(true);
    startActorAfterimage(w, 7, bonesAt(4, [0, 0, 0]), 10, 50);
    expect([w.boneTrails.length, w.boneTrails[0].timer, w.boneTrails[0].maxDist]).toEqual([1, 30, 50]);
    startActorAfterimage(w, 7, bonesAt(4, [0, 0, 0]), 40, 0);
    expect(w.boneTrails[0].timer).toBe(40);
  });

  it('makes no trail for an actor without matrices', () => {
    const w = new ParticleWorld(host);
    startActorAfterimage(w, 7, null, 30, 0);
    startActorAfterimage(w, 8, undefined, 30, 0);
    expect(w.boneTrails).toEqual([]);
  });
});

describe('trail_updateBoneTrails', () => {
  it('fades in by 32 a frame while the timer runs, then out by 16, and goes at 0', () => {
    const w = new ParticleWorld(host);
    startActorAfterimage(w, 1, bonesAt(2, [0, 0, 0]), 6, 0);
    const seen: [number, number][] = [];
    for (let k = 0; k < 12 && w.boneTrails.length; k++) {
      frame(w, bonesAt(2, [k, 0, 0]));
      if (w.boneTrails.length) seen.push([w.boneTrails[0].timer, w.boneTrails[0].alpha]);
    }
    expect(seen).toEqual([[4, 52], [2, 84], [0, 68], [0, 52], [0, 36], [0, 20], [0, 4]]);
    expect(w.boneTrails).toEqual([]);
  });

  it('caps the alpha at 255', () => {
    const w = new ParticleWorld(host);
    startActorAfterimage(w, 1, bonesAt(2, [0, 0, 0]), 100, 0);
    for (let k = 0; k < 10; k++) frame(w, bonesAt(2, [0, 0, 0]));
    expect(w.boneTrails[0].alpha).toBe(255);
  });

  it('draws the frames of the history oldest first, frame i at ((i + 3) * 32 * alpha) >> 8; the cleared frames first', () => {
    const w = new ParticleWorld(host);
    startActorAfterimage(w, 1, bonesAt(2, [0, 0, 0]), 100, 0);
    const xs = () => afterimageDraws(w).map((d) => [d.matrices[12], d.matrices[15], d.alpha]);
    frame(w, bonesAt(2, [10, 0, 0]));
    // numFilled 1: frame 0 is still cleared (a zero matrix draws nothing)
    expect(xs()).toEqual([[0, 0, (3 * 32 * 52) >> 8]]);
    frame(w, bonesAt(2, [20, 0, 0]));
    expect(xs()).toEqual([[0, 0, (3 * 32 * 84) >> 8], [10, 1, (4 * 32 * 84) >> 8]]);
    frame(w, bonesAt(2, [30, 0, 0]));
    expect(xs()).toEqual([[10, 1, (3 * 32 * 116) >> 8], [20, 1, (4 * 32 * 116) >> 8], [30, 1, (5 * 32 * 116) >> 8]]);
    frame(w, bonesAt(2, [40, 0, 0]));
    expect(xs().map((x) => x[0])).toEqual([20, 30, 40]);
    // actor_drawModel: times the actor's alpha
    expect(afterimageAlpha(159, 255)).toBe(158);
    expect(afterimageAlpha(159, 0)).toBe(0);
  });

  it('empties the history while the owner has no matrices, keeping the frames already shifted', () => {
    const w = new ParticleWorld(host);
    startActorAfterimage(w, 1, bonesAt(2, [0, 0, 0]), 100, 0);
    for (let k = 1; k <= 3; k++) frame(w, bonesAt(2, [k, 0, 0]));
    frame(w, null);
    expect(w.boneTrails[0].numFilled).toBe(0);
    expect(afterimageDraws(w)).toEqual([]);
    frame(w, bonesAt(2, [9, 0, 0]));
    // numFilled 1 again: frame 0 of this half is the other half's frame 1, the matrices of frame 3 (the frame without
    // matrices shifted frames 0 and 1 before it stopped)
    expect(afterimageDraws(w).map((d) => d.matrices[12])).toEqual([3]);
  });
});

describe('the hidden bones of the history', () => {
  it('keeps each frame collapsed by the hidden bones of the frame it was captured in', () => {
    const w = new ParticleWorld(host);
    startActorAfterimage(w, 1, bonesAt(3, [0, 0, 0]), 100, 0);
    const hidden = [2, 0, 4];
    for (let k = 0; k < 3; k++) {
      w.drawBuffer ^= 1;
      updateBoneTrails(w, 2, () => ({ bones: bonesAt(3, [k, 0, 0]), hiddenBones: hidden[k] }));
    }
    const d = afterimageDraws(w);
    // frame k: bone b's 3x3 is zero when bit b of hidden[k] is set; the translations stay
    expect(d.map((x) => [0, 1, 2].map((b) => x.matrices[b * 16]))).toEqual([
      [1, 0, 1],
      [1, 1, 1],
      [1, 1, 0],
    ]);
    expect(d.map((x) => x.matrices[12])).toEqual([0, 1, 2]);
  });
});

describe('trail_limitHistorySpacing', () => {
  it('pulls every bone of a frame towards the newer frame by the ratio of the root bones, to integers', () => {
    const w = new ParticleWorld(host);
    startActorAfterimage(w, 1, bonesAt(2, [0, 0, 0]), 100, 50);
    frame(w, bonesAt(2, [0, 0, 0]));
    frame(w, bonesAt(2, [0.5, 0, 0]));
    frame(w, bonesAt(2, [100, 0, 0]));
    // this frame's matrices (the owner's after the draw) are at x 300
    limitHistorySpacing(w, w.drawBuffer, () => bonesAt(2, [300, 30, 0]));
    const h = w.boneTrails[0].frames[w.drawBuffer];
    // frame 2 (x 100) is 202.24 from (300, 30): ratio 0.2472, so x = (100 - 300) * r + 300 = 250.56 -> 250, y 22.58 -> 22
    expect([h[2][12], h[2][13], h[2][14]]).toEqual([250, 22, 0]);
    // bone 1 by the same ratio (x 101 towards 301)
    expect([h[2][28], h[2][29]]).toEqual([251, 22]);
    // frame 1 (x 0.5) against the new frame 2 (250, 22): pulled to 50 of it
    const r = Math.fround(50 / Math.fround(Math.hypot(249.5, 22)));
    expect([h[1][12], h[1][13]]).toEqual([Math.trunc((0.5 - 250) * r + 250), Math.trunc(-22 * r + 22)]);
    // rotations stay
    expect(h[2][0]).toBe(1);
  });

  it('leaves frames closer than maxDist, and every frame with maxDist 0', () => {
    const w = new ParticleWorld(host);
    startActorAfterimage(w, 1, bonesAt(1, [0, 0, 0]), 100, 0);
    for (let k = 0; k < 3; k++) frame(w, bonesAt(1, [k * 100, 0, 0]));
    limitHistorySpacing(w, w.drawBuffer, () => bonesAt(1, [1000, 0, 0]));
    expect(afterimageDraws(w).map((d) => d.matrices[12])).toEqual([0, 100, 200]);
    w.boneTrails[0].maxDist = 150;
    limitHistorySpacing(w, w.drawBuffer, () => bonesAt(1, [250, 0, 0]));
    expect(afterimageDraws(w).map((d) => d.matrices[12])).toEqual([0, 100, 200]);
  });
});

describe.skipIf(!hasRom('us'))('0x2D with maxDist in the cutscene playback', () => {
  it('draws the history limited in the same frame (the limit runs before the task is sent)', async () => {
    const ex = await explorer('us');
    const v = (await ex.decode(ex.asset('t/6/2/6')!)).value as CutsceneValue;
    const ev = v.stage.effects.filter((e) => e.spawn === 'trail_startActorAfterimage');
    expect(ev.map((e) => [e.time, e.a5])).toEqual([[760, 50]]);
    // the actor moves 40 a tick along x (80 a frame, more than maxDist)
    const x = (t: number) => t * 40;
    const play = new CutsceneParticles(v, (tick) => ({ actorBones: (id) => (id === ev[0].actor ? bonesAt(2, [x(tick), 0, 0]) : null), floorUnder: () => null }));
    const tick = v.timeline.startTime + Math.ceil((ev[0].time - v.timeline.startTime) / 2) * 2;
    const w = play.at(tick + 4);
    // Captured at tick - 2, tick and tick + 2. At the end of each frame the newest filled frame is pulled to 50 from the
    // owner's matrices of that frame and each older one to 50 from the next: this frame draws x4 - 130 (30 from the next:
    // left), x4 - 100 and x4 - 50 (x4 = this frame's x), each written as an integer (truncated).
    const x4 = x(tick + 4);
    const got = afterimageDraws(w).map((d) => d.matrices[12]);
    [x4 - 130, x4 - 100, x4 - 50].forEach((want, i) => expect(Math.abs(got[i] - want)).toBeLessThanOrEqual(1));
    // without the limit they would be the captures themselves
    expect(got[0]).not.toBe(x(tick - 2));
  });
});

describe.skipIf(!hasRom('us'))('0x2D in the cutscene playback', () => {
  it('records the matrices of the frames before, newest last, and fades out after the span', async () => {
    const ex = await explorer('us');
    const v = (await ex.decode(ex.asset('t/6/4/10')!)).value as CutsceneValue;
    const ev = v.stage.effects.filter((e) => e.spawn === 'trail_startActorAfterimage');
    expect(ev.map((e) => [e.time, e.end, e.command, e.a4, e.a5])).toEqual([[542, 572, 0x2d, 0, 0]]);
    const play = new CutsceneParticles(v, (tick) => ({ actorBones: (id) => (id === ev[0].actor ? bonesAt(3, [tick, 0, 0]) : null), floorUnder: () => null }));
    const tick = v.timeline.startTime + Math.ceil((ev[0].time - v.timeline.startTime) / 2) * 2;
    let w = play.at(tick + 4);
    // three frames run: the history holds the matrices of the three frames before
    expect(afterimageDraws(w).map((d) => d.matrices[12])).toEqual([tick - 2, tick, tick + 2]);
    expect(w.boneTrails[0].alpha).toBe(20 + 3 * 32);
    expect(w.unportedSpawns().map((u) => u.fn)).not.toContain('trail_startActorAfterimage');
    // 30 ticks of span, then 255 / 16 frames of fade at most
    w = play.at(tick + 30 + 2 * 16);
    expect(w.boneTrails).toEqual([]);
  });
});
