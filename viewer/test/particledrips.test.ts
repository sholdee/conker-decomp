// The drip emitters (runtime/particles/drips.ts), against what the C does.
// src: drips.c (particle_newDripEmitter, particle_updateDripEmitter, particle_wobbleDrip, particle_buildDripQuad,
// particle_releaseDrips, particle_fallDrip, particle_fadeDrip, particle_retryDripEmitter, particle_sendDripMsg);
// dripdata.c; effectkind.c:level_getEffectKind; seqevents.c (0x65 sub-command 9).

import { describe, expect, it } from 'vitest';
import { ParticleWorld } from '../src/runtime/particles/world.ts';
import type { DripEmitter, ParticleHost, QuadParticle, TimedEffect } from '../src/runtime/particles/objects.ts';
import { DRIP, cutsceneDripEmitter, dripQuad, levelEffectKind, newDripEmitter } from '../src/runtime/particles/drips.ts';
import { DRIP_EMITTER_KINDS, KIND_SPRITE_TEXTURES } from '../src/gen/particles.ts';
import type { CollisionTri } from '../src/runtime/particles/collision.ts';
import type { CutsceneValue } from '../src/formats/cutscene/index.ts';
import { CutsceneParticles } from '../src/formats/cutscene/particles.ts';
import { explorer, hasRom } from './roms.ts';

/** Identity bone matrices at (0, 100, 0), a flat floor at y 0. */
function host(o: { bones?: () => boolean; alive?: () => boolean } = {}): ParticleHost {
  const m = new Float32Array(16 * 32);
  for (let b = 0; b < 32; b++) {
    m[b * 16] = m[b * 16 + 5] = m[b * 16 + 10] = m[b * 16 + 15] = 1;
    m[b * 16 + 13] = 100;
  }
  const tri: CollisionTri = [-10000, 0, -10000, 10000, 0, -10000, 0, 0, 10000];
  return {
    actorBones: () => ((o.alive?.() ?? true) ? ((o.bones?.() ?? true) ? m : null) : undefined),
    floorUnder: () => ({ height: 0, tri }),
  };
}
const objs = <K extends string>(w: ParticleWorld, kind: K) => [...w.objects()].filter((o) => o.kind === kind);
const drops = (w: ParticleWorld) => objs(w, 'quadParticle') as QuadParticle[];
const emitters = (w: ParticleWorld) => objs(w, 'drip') as DripEmitter[];
const big = (k: bigint) => k * 0x9e3779b97f4a7c15n;

describe('level_getEffectKind', () => {
  it('poop in the W1 sewer levels, 6 in the tank tunnel, else water (5)', () => {
    expect([0, 44, 55, 40, 61].map(levelEffectKind)).toEqual([2, 2, 2, 6, 5]);
  });
});

describe('particle_updateDripEmitter', () => {
  it('hangs drops (type 0x1C, owner 0xFF, list 0) on random free mounts at 0.45 a frame, in the C order of random numbers', () => {
    const w = new ParticleWorld(host(), { seed: big(3n), level: 61 });
    const e = cutsceneDripEmitter(w, 7, 'MODEL_CONKER', 400, 0);
    expect([e.type, e.list, e.link.kind, e.link.flags, e.link.timer, e.effectKind]).toEqual([0x20, 1, 0, 1, 400, 5]);
    w.step(2);
    w.step(2);
    expect(drops(w).length).toBe(0);
    const r = w.rng.clone();
    w.step(2);
    // accum 0.45 * 3 = 1.35: one drop; the skip, the alpha, two steps, the flip bit, the hold
    const skip = r.next() % 51;
    const alpha = (r.next() % 101) + 100;
    r.next();
    r.next();
    r.next();
    const hold = (r.next() % 21) + 10;
    expect(w.rng.state).toBe(r.state);
    const [q] = drops(w);
    expect([q.type, q.owner, q.list, q.def.texture, q.def.renderModes, q.updateFn1, q.vertexFn, q.flip, q.def.alpha]).toEqual([0x1c, 0xff, 0, KIND_SPRITE_TEXTURES[5], 0x1001, DRIP.WOBBLE, DRIP.VERTEX, 2, alpha]);
    // the free ring starts at the last free mount and goes down: skip k lands on mount 50 - k
    const index = e.slots.findIndex((s) => s.drop === q);
    expect(index).toBe(50 - skip);
    const m = DRIP_EMITTER_KINDS[0].mounts[index];
    expect(q.def.pos).toEqual([m[0], m[1] + 100, m[2]]);
    expect(e.slots[index].timer).toBe(hold);
    expect(e.dropCount).toBe(1);
  });

  it('lets a drop fall when its hold runs out; it splashes on the floor and fades over its last 15 ticks', () => {
    const w = new ParticleWorld(host(), { seed: big(5n), level: 61 });
    cutsceneDripEmitter(w, 7, undefined, 1000, 0);
    let fell: QuadParticle | undefined;
    for (let i = 0; i < 40 && !fell; i++) {
      w.step(2);
      fell = drops(w).find((q) => q.updateFn1 === DRIP.FALL);
    }
    expect(fell).toBeDefined();
    expect([fell!.updateFn2, fell!.def.flags & 1]).toEqual([DRIP.FADE, 1]);
    expect(fell!.def.lifetime).toBeGreaterThanOrEqual(20);
    expect(fell!.def.lifetime).toBeLessThanOrEqual(40);
    const y = fell!.def.pos[1];
    w.step(2);
    if (!fell!.dead) expect(fell!.def.pos[1]).toBeLessThan(y);
  });

  it('ends with its timer and lets every held drop fall', () => {
    const w = new ParticleWorld(host(), { seed: big(7n) });
    const e = cutsceneDripEmitter(w, 7, undefined, 30, 0);
    for (let i = 0; i < 15; i++) w.step(2);
    const held = e.slots.filter((s) => s.drop).map((s) => s.drop!);
    expect(held.length).toBeGreaterThan(0);
    w.step(2);
    expect(e.dead).toBe(true);
    for (const q of held) expect(q.updateFn1 === DRIP.FALL || q.dead).toBe(true);
  });

  it('a new emitter on the same actor removes the old one; without matrices it becomes a retry task', () => {
    let bones = true;
    const w = new ParticleWorld(host({ bones: () => bones }), { seed: big(9n) });
    const a = newDripEmitter(w, { actorId: 7, timer: 100, flags: 1, kind: 0 }, 5, 0, 1);
    const b = newDripEmitter(w, { actorId: 7, timer: 100, flags: 1, kind: 2 }, 5, 0, 1);
    expect([a.dead, b.dead]).toEqual([true, false]);
    bones = false;
    w.step(2);
    expect(b.dead).toBe(true);
    const [t] = objs(w, 'timed') as TimedEffect[];
    expect([t.tickCallback, t.callbackSet, t.flags, t.owner, t.list, t.state]).toEqual([13, 8, 1, 0xff, 0, 98]);
    bones = true;
    w.step(2);
    const [c] = emitters(w).filter((x) => !x.dead);
    expect([c.link.timer, c.link.kind, c.list, c.owner]).toEqual([96, 2, 0, 0xff]);
  });
});

describe('particle_buildDripQuad', () => {
  it('hangs a still drop straight down across the view: width to each side, height below', () => {
    const w = new ParticleWorld(host(), { seed: big(3n) });
    cutsceneDripEmitter(w, 7, undefined, 400, 0);
    for (let i = 0; i < 3; i++) w.step(2);
    const [q] = drops(w);
    q.def.rot = [...q.def.pos];
    q.def.width = 4;
    q.def.height = 20;
    const [x, y, z] = q.def.pos.map(Math.trunc);
    // view heading 0 (looking along -z): sin 0, cos 1
    const v = dripQuad(q, 0, 1, 1);
    expect(v).toEqual([x - 4, y, z, x + 4, y, z, x + 4, y - 20, z, x - 4, y - 20, z].map((n, i) => (i % 3 === 0 ? Math.trunc(q.def.pos[0] + (n - x)) : n)));
  });
});

describe.skipIf(!hasRom('us'))('0x65 sub-command 9 in the cutscene playback', () => {
  it('hangs drops on the brown sack (kind 1) in W5 Throne Room / 7 for its span', async () => {
    const ex = await explorer('us');
    const v = (await ex.decode(ex.asset('t/6/24/7')!)).value as CutsceneValue;
    const [ev] = v.stage.effects.filter((e) => e.spawn === 'particle_newDripEmitter');
    expect([ev.time, ev.end, ev.actor]).toEqual([835, 1154, 22]);
    const play = new CutsceneParticles(v, (t) => ({ ...host(), actorBones: (id) => (id === 22 && t >= 0 ? host().actorBones(id) : undefined) }));
    const w = play.at(838);
    const [e] = emitters(w);
    expect([e.link.kind, e.effectKind, e.list]).toEqual([1, 5, 1]);
    expect(w.unportedSpawns().map((u) => u.fn)).not.toContain('particle_newDripEmitter');
    expect(drops(play.at(900)).length).toBeGreaterThan(0);
  });
});
