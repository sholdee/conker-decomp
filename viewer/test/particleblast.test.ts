// The blast (runtime/particles/blast.ts), its sparks (fallingtrail.ts) and its fireball (model.ts:spawnGrowFade), against
// what the C does. src: hitimpact.c (particle_spawnBlast, particle_spawnBlastSpray, particle_spawnLightFlash);
// burstconfigs.c (particle_spawnJetSprayBursts, particle_spawnTrailBurst, particle_spawnGrowFade, particle_updateGrowFade);
// sphereemitter.c (particle_spawnDragFadeBurst, particle_spawnDragFadeSprite, particle_updateDragFade,
// particle_spawnTrailBurstAtSprite); fallingtrail.c; light.c; seqevents.c (0x5F case 8).

import { describe, expect, it } from 'vitest';
import { ParticleWorld } from '../src/runtime/particles/world.ts';
import type { DragFadeData, FallingTrail, LightEffect, ModelParticle, ParticleHost, SpriteParticle } from '../src/runtime/particles/objects.ts';
import { spawnBlast, spawnBlastSpray, spawnDragFadeSprite, spawnLightFlash, spawnTrailBurstAtSprite } from '../src/runtime/particles/blast.ts';
import { spawnGrowFade } from '../src/runtime/particles/model.ts';
import { PARTICLE } from '../src/runtime/particles/sprite.ts';
import { drawOrder } from '../src/render/particles3d.ts';
import type { CutsceneValue } from '../src/formats/cutscene/index.ts';
import { CutsceneParticles } from '../src/formats/cutscene/particles.ts';
import { explorer, hasRom } from './roms.ts';

const host: ParticleHost = { actorBones: () => undefined, floorUnder: () => null };
const of = <K extends string>(w: ParticleWorld, kind: K) => [...w.objects()].filter((o) => o.kind === kind);
const f = Math.fround;
const big = (k: bigint) => k * 0x9e3779b97f4a7c15n;

describe('particle_spawnBlast', () => {
  it('draws the spray (6 for each burst, 10 for each sprite), the flash (2), the fireball (2, then 5) in that order', () => {
    const w = new ParticleWorld(host, { seed: big(3n) });
    const r = w.rng.clone();
    spawnBlast(w, [0, 50, 0], 0, 1);
    const bursts = (r.next() % 4) + 9;
    let sprites = 0;
    for (let b = 0; b < bursts; b++) {
      for (let i = 0; i < 5; i++) r.next();
      const n = (r.next() % 4) + 7;
      sprites += n;
      for (let i = 0; i < n * 10; i++) r.next();
    }
    for (let i = 0; i < 2 + 2 + 5; i++) r.next();
    expect(w.rng.state).toBe(r.state);
    expect(of(w, 'sprite').length).toBe(sprites);
    expect(of(w, 'light').length).toBe(1);
    const [m] = of(w, 'model') as ModelParticle[];
    expect([m.model, m.type, m.list, m.flags, m.maxLights, m.updateFn]).toEqual([84, 0x19, 1, 0x100140, 0, 15]);
    expect(m.alpha).toBeGreaterThanOrEqual(200);
    expect(m.grow!.duration).toBeGreaterThanOrEqual(12);
    expect(m.grow!.duration).toBeLessThanOrEqual(16);
  });

  it('sprays smoke sprites of texture 39 that slow down by 0.602 a tick and darken over their last 20 ticks', () => {
    const w = new ParticleWorld(host, { seed: big(4n) });
    const ss = spawnBlastSpray(w, [0, 0, 0], 0, 1);
    for (const p of ss) {
      const d = p.desc;
      expect([p.type, d.texture, d.renderMode, d.updateFunc, d.primColorMode, d.envColorMode, d.fadeStart]).toEqual([0x52, 39, 0x5203, 0x11, 7, 2, 12]);
      expect(d.flags & PARTICLE.USE_OFFSET).toBe(PARTICLE.USE_OFFSET);
      expect(d.timer).toBeGreaterThanOrEqual(27);
      expect(d.timer).toBeLessThanOrEqual(42);
      expect(d.alpha).toBeGreaterThanOrEqual(100);
      expect(d.alpha).toBeLessThanOrEqual(200);
      expect(Math.hypot(...d.offset)).toBeLessThanOrEqual(45.01);
      expect([[0, 0, 0], [89, 0, 0], [255, 255, 255], [128, 128, 128]]).toContainEqual([d.r, d.g, d.b]);
      expect((p.data as DragFadeData).fadeOutStep).toBe(12);
    }
    const p = ss[0];
    const v = [...p.desc.vel];
    p.desc.gravity = 0;
    w.step(2);
    const k = f(f(0.6020000577));
    expect(p.desc.vel[0]).toBe(f(f(v[0] * k) * k));
  });

  it('takes FLIP_S from the first flip draw of a drag-fade sprite', () => {
    const seen = new Set<number>();
    for (let k = 1n; k < 16n; k++) {
      const w = new ParticleWorld(host, { seed: big(k) });
      const r = w.rng.clone();
      const s = r.next() & 1;
      const t = r.next() & 1;
      const p = spawnDragFadeSprite(w, [0, 0, 0], [0, 0, 0], [0, 0, 0], 1, 0, 10, 30, 255, 12, 20, -1, -1, 0, 0, 0, 0, 0);
      expect(p.desc.flags & (PARTICLE.FLIP_S | PARTICLE.FLIP_T)).toBe((s ? PARTICLE.FLIP_S : 0) | (t ? PARTICLE.FLIP_T : 0));
      seen.add(s * 2 + t);
    }
    expect(seen.size).toBe(4);
  });

  it('runs the spark event once, at 25 ticks left, at the sprite with its offset', () => {
    const w = new ParticleWorld(host, { seed: big(5n) });
    const p = spawnDragFadeSprite(w, [10, 20, 30], [1, 2, 3], [0, 0, 0], 1, 0, 100, 40, 255, 12, 20, 25, 0, 0, 0, 0, 0, 1);
    let frames = 0;
    while (!of(w, 'fallingTrail').length) {
      w.step(2);
      frames++;
    }
    expect(p.desc.timer).toBe(24);
    expect(frames).toBe(8);
    const ts = of(w, 'fallingTrail') as FallingTrail[];
    expect(ts.length).toBeGreaterThanOrEqual(8);
    expect(ts.length).toBeLessThanOrEqual(14);
    for (const t of ts) {
      expect([t.type, t.list, t.tmpl.pos]).toEqual([0x22, 1, [11, 22, 33]]);
      expect(t.data.width).toBeGreaterThanOrEqual(2 - 1e-5);
      expect(t.data.width).toBeLessThanOrEqual(5.53 + 1e-3);
    }
    expect((p.data as DragFadeData).eventTime).toBe(-1);
    w.step(2);
    expect(of(w, 'fallingTrail').length).toBe(ts.length);
  });
});

describe('the falling trails (sparks)', () => {
  it('add a point a frame until itemCount - 1 are out, fall, fade by 36 a tick over their last 7 ticks and end', () => {
    const w = new ParticleWorld(host, { seed: big(6n) });
    const sprite = spawnDragFadeSprite(w, [0, 100, 0], [0, 0, 0], [0, 0, 0], 1, 0, 100, 40, 255, 12, 20, -1, -1, 0, 0, 0, 0, 0);
    w.destroy(sprite);
    const ts = spawnTrailBurstAtSprite(w, sprite);
    const t = ts[0];
    const life = t.tmpl.life;
    expect(life).toBeGreaterThanOrEqual(17);
    expect(life).toBeLessThanOrEqual(35);
    let frames = 0;
    while (!t.dead) {
      w.step(2);
      frames++;
      if (t.dead) break;
      expect(t.count).toBe(Math.min(frames, t.tmpl.itemCount - 1));
      // while it grows, the newest point sits at the spawn point (the move comes before the grow)
      if (frames <= t.tmpl.itemCount - 1) expect(t.items[(t.end + t.tmpl.itemCount - 1) % t.tmpl.itemCount].pos).toEqual([0, 100, 0]);
      if (frames > 1) expect(t.items[t.start].pos).not.toEqual([0, 100, 0]);
      if (t.tmpl.life < 7) expect(t.data.color[3]).toBe(Math.min(255, t.tmpl.life * 36));
    }
    expect(frames).toBe(Math.floor(life / 2) + 1);
  });

  it('are drawn by the particle layer in the list order', () => {
    const w = new ParticleWorld(host, { seed: big(7n) });
    const sprite = spawnDragFadeSprite(w, [0, 100, 0], [0, 0, 0], [0, 0, 0], 1, 0, 100, 40, 255, 12, 20, -1, -1, 0, 0, 0, 0, 0);
    const ts = spawnTrailBurstAtSprite(w, sprite);
    spawnLightFlash(w, [0, 0, 0], 0, 1);
    const drawn = drawOrder(w);
    expect(drawn.filter((o) => o.kind === 'fallingTrail')).toEqual([...ts].reverse());
    expect(drawn.some((o) => (o as { kind: string }).kind === 'light')).toBe(false);
  });
});

describe('particle_spawnLightFlash', () => {
  it('keeps a point light of radius 34 to 57 for 20 to 30 ticks', () => {
    const w = new ParticleWorld(host, { seed: big(8n) });
    const r = w.rng.clone();
    const l = spawnLightFlash(w, [1.7, -2.5, 3], 0, 1) as LightEffect;
    const life = l.lifetime;
    expect(l.lifetime).toBe((r.next() % 11) + 20);
    expect(l.radius).toBe((r.next() % 24) + 34);
    expect([l.type, l.pos, l.color]).toEqual([0x35, [1, -2, 3], [255, 161, 162]]);
    let frames = 0;
    while (!l.dead) {
      w.step(2);
      frames++;
    }
    expect(frames).toBe(Math.floor(life / 2) + 1);
  });
});

describe('particle_spawnGrowFade', () => {
  it('grows by growth * sqrt(elapsed) and fades by alpha * (elapsed / duration)^2 until the duration ends', () => {
    const w = new ParticleWorld(host, { seed: big(9n) });
    const p = spawnGrowFade(w, [0, 0, 0], 13, f(1.640999913), 240, 0, 0, 1)!;
    expect(spawnGrowFade(w, [0, 0, 0], 0, 1, 240, 0, 0, 1)).toBeNull();
    let frames = 0;
    while (!p.dead) {
      const e = p.grow!.elapsed;
      w.step(2);
      frames++;
      if (p.dead) break;
      expect(p.sizeXZ).toBeCloseTo(1.641 * Math.sqrt(e), 4);
      expect(p.sizeY).toBe(p.sizeXZ);
      expect(p.alpha).toBe(Math.trunc(f(240 - f(f(p.grow!.fade * e) * e))));
    }
    // elapsed 0, 1, ..., 13 are drawn; at 14 > 13 it goes
    expect(frames).toBe(14);
  });

  it('with sizeY, turns about y only and keeps its height', () => {
    const w = new ParticleWorld(host, { seed: big(10n) });
    const r = w.rng.clone();
    const p = spawnGrowFade(w, [0, 0, 0], 10, 2, 200, 5, 0, 1)!;
    r.next();
    r.next();
    expect(w.rng.state).toBe(r.state);
    expect([p.rot[0], p.rot[2], p.rotVel[0], p.rotVel[2]]).toEqual([0, 0, 0, 0]);
    w.step(2);
    w.step(2);
    expect(p.sizeY).toBe(5);
    expect(p.sizeXZ).toBeCloseTo(2, 5);
  });
});

describe.skipIf(!hasRom('us'))('0x5F case 8 in the cutscene playback', () => {
  it('sets off a blast at the event position in t/6/4/11, and the stage links the fireball model', async () => {
    const ex = await explorer('us');
    const v = (await ex.decode(ex.asset('t/6/4/11')!)).value as CutsceneValue;
    const ev = v.stage.effects.filter((e) => e.spawn === 'particle_spawnBlast');
    expect(ev.length).toBeGreaterThan(0);
    expect(v.stage.particleModels?.[84]).toBeDefined();
    const play = new CutsceneParticles(v, () => host);
    const tick = v.timeline.startTime + Math.ceil((ev[0].time - v.timeline.startTime) / 2) * 2;
    const w = play.at(tick);
    const pos = play.eventPos(ev[0], tick)!.map(Math.fround);
    const fire = (of(w, 'model') as ModelParticle[]).filter((m) => m.model === 84);
    expect(fire.length).toBe(1);
    expect(fire[0].pos).toEqual(pos);
    const smoke = (of(w, 'sprite') as SpriteParticle[]).filter((s) => s.desc.texture === 39);
    expect(smoke.length).toBeGreaterThanOrEqual(63);
    expect(of(w, 'light').length).toBeGreaterThanOrEqual(1);
    expect(w.unportedSpawns().map((u) => u.fn)).not.toContain('particle_spawnBlast');
  });
});
