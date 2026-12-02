// The screen sprites (runtime/particles/screensprite.ts): the blood that the cutscene command 0x48 splats on the camera,
// against what the C does. src: screensprite.c (sprite_newScreenSprite, sprite_overlapsScreenSprite,
// sprite_updateScreenSprite); blood.c (blood_spawnSplat, blood_updateSplat); seqevents.c (0x48).

import { describe, expect, it } from 'vitest';
import { ParticleWorld } from '../src/runtime/particles/world.ts';
import type { ParticleHost, ScreenSprite } from '../src/runtime/particles/objects.ts';
import { cutsceneBloodSplat, spawnBloodSplat, type BloodSplatArgs } from '../src/runtime/particles/screensprite.ts';
import { screenDrawOrder } from '../src/render/particles3d.ts';
import type { CutsceneValue } from '../src/formats/cutscene/index.ts';
import { CutsceneParticles } from '../src/formats/cutscene/particles.ts';
import { explorer, hasRom } from './roms.ts';

const host: ParticleHost = { actorBones: () => undefined, floorUnder: () => null };
const sprites = (w: ParticleWorld) => [...w.objects()].filter((o): o is ScreenSprite => o.kind === 'screenSprite');
const args: BloodSplatArgs = { size: 20, gravity: 0.05, spread: 0.3, alpha: 150, endAlpha: 0xff, delay: 4, lifetime: 100, fadeStart: 4, fadeRate: 0x40 };

describe('blood_spawnSplat', () => {
  it('makes a kind 2 splat and its kind 3 sparks around it, in the C order of random numbers', () => {
    const w = new ParticleWorld(host, { seed: 0x9e3779b97f4a7c15n });
    const r = w.rng.clone();
    const splat = spawnBloodSplat(w, [10, -20], args, 7, 1)!;
    // growth, two drifts, texture, s flip, (t flip for 0x3A), spark count, two spark sizes, then 5 per spark
    for (let i = 0; i < 4; i++) r.next();
    const flip = r.next();
    void flip;
    if (splat.info.texture === 0x3a) r.next();
    for (let i = 0; i < 3; i++) r.next();
    const sparks = sprites(w).filter((s) => s.info.kind === 3);
    for (let i = 0; i < sparks.length * 5; i++) r.next();
    expect(w.rng.state).toBe(r.state);
    expect([splat.type, splat.list, splat.owner, splat.updateFunc, splat.info.kind, splat.info.halfWidth, splat.info.timer, splat.info.flags & 9, splat.info.color1[3], splat.info.colorLevel]).toEqual([0x5d, 1, 7, 3, 2, 20, 100, 9, 150, 255]);
    // (100 to 400) * 20 / 1000 = 2 to 8: one fewer sparks, rounded up
    expect(sparks.length).toBeGreaterThanOrEqual(1);
    expect(sparks.length).toBeLessThanOrEqual(7);
    for (const s of sparks) {
      const d = Math.hypot(s.info.pos[0] - 10, s.info.pos[1] + 20);
      expect(d).toBeGreaterThanOrEqual(26 - 0.01);
      expect(d).toBeLessThanOrEqual(32 + 0.01);
      expect([s.info.timer, s.info.fadeStart, s.info.fadeRate, s.updateFunc]).toEqual([50, 16, 15, 0]);
      expect([0x3c, 0x3d]).toContain(s.info.texture);
    }
  });

  it('makes none (and no sparks) over a live kind 2 sprite', () => {
    const w = new ParticleWorld(host, { seed: 3n });
    spawnBloodSplat(w, [0, 0], args, 0, 1);
    const n = sprites(w).length;
    expect(spawnBloodSplat(w, [30, 30], args, 0, 1)).toBeNull();
    expect(sprites(w).length).toBe(n);
    expect(spawnBloodSplat(w, [90, 90], args, 0, 1)).not.toBeNull();
  });

  it('grows and drifts for its delay, then runs down the screen, and fades over its last ticks', () => {
    const w = new ParticleWorld(host, { seed: 11n });
    const s = spawnBloodSplat(w, [0, 0], { ...args, delay: 4, lifetime: 20 }, 0, 1)!;
    const m = s.splat!;
    const g = m.growth;
    w.step(2);
    w.step(2);
    expect(m.timer).toBe(0);
    expect(s.info.halfWidth).toBeCloseTo(20 + 2 * g, 4);
    const y = s.info.pos[1];
    w.step(2);
    // vel.y 0 at the centre: y by gravity / 2, then vel.y = gravity
    expect(s.info.pos[1]).toBeCloseTo(y + 0.025, 5);
    expect(m.velocity[1]).toBeCloseTo(0.05, 6);
    for (let k = 0; k < 7; k++) w.step(2);
    // timer 20 - 20 = 0 < 4: alpha 0 * 0x40
    expect(s.info.timer).toBe(0);
    expect(s.info.color1[3]).toBe(0);
    w.step(2);
    expect(s.dead).toBe(true);
  });

  it('ends the splat beyond 200 pixels from the centre', () => {
    const w = new ParticleWorld(host, { seed: 11n });
    const s = spawnBloodSplat(w, [0, 199.9], { ...args, delay: 0, gravity: 5, lifetime: 1000 }, 0, 1)!;
    w.step(2);
    expect(s.dead).toBe(true);
  });

  it('draws type 0x57 first, then the 0x5D sprites of group 4, each list from its head', () => {
    const w = new ParticleWorld(host, { seed: 0x9e3779b97f4a7c15n });
    cutsceneBloodSplat(w, 100, 0);
    const order = screenDrawOrder(w);
    expect(order.length).toBe(sprites(w).length);
    expect(order.every((s) => s.type === 0x5d)).toBe(true);
  });
});

describe.skipIf(!hasRom('us'))('0x48 in the cutscene playback', () => {
  it('splats for the span up to the end event of its unk5', async () => {
    const ex = await explorer('us');
    const v = (await ex.decode(ex.asset('t/6/60/11')!)).value as CutsceneValue;
    const ev = v.stage.effects.filter((e) => e.spawn === 'blood_spawnSplat');
    expect(ev.map((e) => [e.time, e.end, e.a5])).toEqual([[0, 200, 0]]);
    const play = new CutsceneParticles(v, () => host);
    const w = play.at(v.timeline.startTime + 2);
    const splat = sprites(w).find((s) => s.info.kind === 2)!;
    expect(splat.info.timer).toBe(200 - 2 * 2);
    expect(w.unportedSpawns().map((u) => u.fn)).not.toContain('blood_spawnSplat');
  });
});
