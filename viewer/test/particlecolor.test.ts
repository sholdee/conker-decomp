// The colour emitter (runtime/particles/coloremitter.ts) and its flash burst, against what the C does.
// src: coloremitter.c (particle_spawnFlashBurst, particle_startColorEmitter, particle_updateColorEmitter);
// bonebeamparticle.c:effect_spawnFlashParticle; burstconfigs.c:particle_spawnDropSprayAtAngles;
// hitimpact.c:particle_spawnShortLightFlash; vieweffects.c (screen_spawnFlash, screen_updateFlash);
// smokeemitter.c:particle_wobbleSmoke; seqevents.c (0x1B cases 3 and 4).

import { describe, expect, it } from 'vitest';
import { ParticleWorld } from '../src/runtime/particles/world.ts';
import type { ColorEmitterData, FlashData, LightEffect, ParticleHost, SpriteParticle, TimedEffect, WobbleData } from '../src/runtime/particles/objects.ts';
import { FLASH_DRAW, screenFlashes, spawnFlashBurst, spawnScreenFlash, startColorEmitter } from '../src/runtime/particles/coloremitter.ts';
import { PARTICLE } from '../src/runtime/particles/sprite.ts';
import type { CutsceneValue } from '../src/formats/cutscene/index.ts';
import { CutsceneParticles } from '../src/formats/cutscene/particles.ts';
import { explorer, hasRom } from './roms.ts';
import * as THREE from 'three';
import { ParticleLayer, drawOrder } from '../src/render/particles3d.ts';

const host: ParticleHost = { actorBones: () => undefined, floorUnder: () => null };
const of = <K extends string>(w: ParticleWorld, kind: K) => [...w.objects()].filter((o) => o.kind === kind);
const sprites = (w: ParticleWorld) => of(w, 'sprite') as SpriteParticle[];
const f = Math.fround;
const big = (k: bigint) => k * 0x9e3779b97f4a7c15n;

describe('particle_spawnFlashBurst', () => {
  it('takes the flash particle (3 + 3), the drops (1 + 18 each), the light (2) and the screen flash (2) in that order', () => {
    const w = new ParticleWorld(host, { seed: big(5n) });
    const r = w.rng.clone();
    spawnFlashBurst(w, [10, 20, 30], 0, 0);
    for (let i = 0; i < 6; i++) r.next();
    const drops = (r.next() % 8) + 12;
    for (let i = 0; i < drops * 18 + 4; i++) r.next();
    expect(w.rng.state).toBe(r.state);
    const ss = sprites(w);
    expect(ss.length).toBe(drops + 1);
    const flash = ss.find((p) => p.desc.texture >= 0x60 && p.desc.texture <= 0x63 && p.desc.renderMode === 0x2203)!;
    expect([flash.type, flash.desc.fadeStart, flash.desc.fadeRate, flash.desc.views, flash.desc.primColorMode, flash.desc.envColorMode]).toEqual([0x52, 3, 0x55, 0xff, 6, 8]);
    expect(flash.desc.timer).toBeGreaterThanOrEqual(13);
    expect(flash.desc.timer).toBeLessThanOrEqual(17);
    expect(flash.desc.width).toBeGreaterThanOrEqual(1700);
    expect(flash.desc.flags & (PARTICLE.MOVE | PARTICLE.GRAVITY)).toBe(0);
    for (const d of ss.filter((p) => p !== flash)) {
      expect([96, 97, 98, 99]).toContain(d.desc.texture);
      expect(d.desc.renderMode).toBe(0x4403);
      // pitch -64 to -4: up (y = -length * sin(pitch))
      expect(d.desc.vel[1]).toBeGreaterThan(0);
    }
    const [l] = of(w, 'light') as LightEffect[];
    expect(l.color).toEqual([255, 232, 171]);
    expect(l.lifetime).toBeGreaterThanOrEqual(4);
    expect(l.lifetime).toBeLessThanOrEqual(6);
    const [t] = of(w, 'timed') as TimedEffect[];
    expect([t.tickCallback, t.drawCallback, t.flags]).toEqual([0x39, FLASH_DRAW, 1]);
    const fd = t.data as FlashData;
    expect([fd.r, fd.g, fd.b, fd.view]).toEqual([255, 255, 255, 0]);
    expect(fd.alphaStep).toBe(Math.trunc(fd.alpha / t.state));
  });
});

describe('screen_spawnFlash', () => {
  it('sets the alpha to alphaStep times the time left each update, and ends below 0', () => {
    const w = new ParticleWorld(host);
    const t = spawnScreenFlash(w, 255, 255, 255, 200, 10, 0, 0, 0)!;
    expect((t.data as FlashData).alphaStep).toBe(20);
    w.step(2);
    expect(screenFlashes(w)).toEqual([[255, 255, 255, 160]]);
    for (let i = 0; i < 4; i++) w.step(2);
    expect(screenFlashes(w)).toEqual([[255, 255, 255, 0]]);
    w.step(2);
    expect(screenFlashes(w)).toEqual([]);
    expect(spawnScreenFlash(w, 255, 255, 255, 200, 0, 0, 0, 0)).toBeNull();
  });
});

describe('screen_drawFlash', () => {
  it('fills the 292 x 216 view in the flash colour, blended by its alpha, in the object order of the main pass', () => {
    const w = new ParticleWorld(host);
    const t = spawnScreenFlash(w, 255, 128, 0, 200, 10, 0, 0, 0)!;
    spawnScreenFlash(w, 255, 255, 255, 200, 10, 1, 0, 0);
    w.step(2);
    expect(drawOrder(w)).toEqual([t]);
    const layer = new ParticleLayer({ entries: [], trails: [] });
    const cam = new THREE.PerspectiveCamera(50, 1.3, 10, 10000);
    cam.position.set(100, 50, 500);
    cam.lookAt(0, 0, 0);
    cam.updateMatrixWorld();
    layer.update(w, cam, () => () => [0, 0, 0]);
    const g = layer.mesh.geometry;
    const p = g.getAttribute('position');
    expect(p.count).toBe(4);
    const ndc = new THREE.Vector3(p.getX(1), p.getY(1), p.getZ(1)).project(cam);
    expect(ndc.x).toBeCloseTo(146 / 151, 4);
    expect(ndc.y).toBeCloseTo(108 / 113, 4);
    const prim = g.getAttribute('prim');
    expect([prim.getX(0), prim.getY(0), prim.getZ(0), prim.getW(0)].map((x) => Math.round(x * 255))).toEqual([255, 128, 0, 160]);
    const m = (layer.mesh.material as THREE.ShaderMaterial[])[0];
    expect([m.depthTest, m.depthWrite, m.blending, m.blendSrc, m.blendDst]).toEqual([false, false, THREE.CustomBlending, THREE.SrcAlphaFactor, THREE.OneMinusSrcAlphaFactor]);
  });
});

describe('particle_startColorEmitter', () => {
  it('without the burst makes only the emitter; it emits (0.136 to 0.257) * gFrameDelta particles a frame for its span', () => {
    const w = new ParticleWorld(host, { seed: big(7n) });
    const e = startColorEmitter(w, [0, 100, 0], 200, 0, 0, 0, 0);
    expect(w.rng.state).toBe(new ParticleWorld(host, { seed: big(7n) }).rng.state);
    expect([e.type, e.tickCallback, e.drawCallback, e.flags, e.state]).toEqual([35, 0x5b, -1, 1, 200]);
    let frames = 0;
    const made = new Set<number>();
    while (!e.dead) {
      w.step(2);
      frames++;
      for (const p of sprites(w)) made.add(p.serial);
    }
    expect(frames).toBe(101);
    const n = made.size;
    expect(n).toBeGreaterThanOrEqual(Math.floor(101 * 0.136) - 1);
    expect(n).toBeLessThanOrEqual(Math.ceil(101 * 0.257));
  });

  it('makes rising type 0x2B sprites of texture 0x6C in the fixed colours, wobbling and slowing down', () => {
    const w = new ParticleWorld(host, { seed: big(9n) });
    const e = startColorEmitter(w, [5, 100, -5], 400, 0, 0, 0, 1);
    (e.data as ColorEmitterData).accum = 1;
    w.step(2);
    const [p] = sprites(w);
    const d = p.desc;
    expect([p.type, p.list, d.texture, d.renderMode, d.updateFunc, d.primColorMode, d.envColorMode, d.fadeStart, d.fadeRate, d.scaleStart]).toEqual([0x2b, 1, 0x6c, 0x5103, 0x16, 8, 6, 40, 6, 120]);
    expect(d.flags & ~(PARTICLE.FLIP_S | PARTICLE.FLIP_T)).toBe(0x80de07 & ~(PARTICLE.FLIP_S | PARTICLE.FLIP_T));
    expect([d.r, d.g, d.b, d.a, d.r2, d.g2, d.b2]).toEqual([0xef, 0xe0, 0xcd, 0xff, 0x30, 0x30, 0x30]);
    expect(d.gravity).toBeGreaterThanOrEqual(f(0.191));
    expect(d.width).toBeGreaterThanOrEqual(403);
    const o = p.data as WobbleData;
    // spawned this frame and updated in the same walk (type 0x2B comes after type 35): one wobble step from phase 0
    expect(o.phase).toEqual([(o.phaseStep[0] * 2) & 0xff, (o.phaseStep[1] * 2) & 0xff]);
    expect(d.offset[0]).toBe(f(o.amplitude[0] * w.cosBin(-0x40)));
    const v = d.vel[1];
    w.step(2);
    const k = f(0.97047);
    expect(d.vel[1]).toBe(f(f(f(v + f(d.gravity * 1)) * k) * k));
    expect(d.vel[1]).toBeGreaterThan(0);
  });

  it('with randomColors takes one of the three pairs from the last random number; FLIP_T from the first flip draw', () => {
    const pairs = new Set<string>();
    for (let k = 1n; k < 24n; k++) {
      const w = new ParticleWorld(host, { seed: big(k) });
      const e = startColorEmitter(w, [0, 0, 0], 400, 0, 1, 0, 0);
      (e.data as ColorEmitterData).accum = 1;
      const r = w.rng.clone();
      r.next(); // the rate
      for (let i = 0; i < 5; i++) r.next();
      const t = r.next() & 1;
      const s = r.next() & 1;
      for (let i = 0; i < 3; i++) r.next();
      const c = r.next() % 3;
      w.step(2);
      const d = sprites(w)[0].desc;
      expect(d.flags & (PARTICLE.FLIP_S | PARTICLE.FLIP_T)).toBe((s ? PARTICLE.FLIP_S : 0) | (t ? PARTICLE.FLIP_T : 0));
      expect([d.r2, d.g2, d.b2]).toEqual([
        [0x30, 0x30, 0x30],
        [0x9a, 0x69, 0xd2],
        [0xd5, 0x83, 0x91],
      ][c]);
      pairs.add(`${d.r2}`);
    }
    expect(pairs.size).toBe(3);
  });
});

describe.skipIf(!hasRom('us'))('0x1B case 3 in the cutscene playback', () => {
  it('bursts, then emits at the dispatcher pos for the span', async () => {
    const ex = await explorer('us');
    for (const id of ['t/6/34/2', 't/6/36/5', 't/6/60/14', 't/6/65/5', 't/6/65/9']) {
      const v = (await ex.decode(ex.asset(id)!)).value as CutsceneValue;
      const ev = v.stage.effects.filter((e) => e.spawn === 'particle_startColorEmitter');
      expect(ev.length).toBeGreaterThan(0);
      const [e] = ev;
      expect(e.a6).toBe(3);
      const play = new CutsceneParticles(v, () => host);
      const w = play.at(Math.max(e.time, v.timeline.startTime) + 2);
      expect(w.unportedSpawns().map((u) => u.fn)).not.toContain('particle_startColorEmitter');
      const emitter = of(w, 'timed').find((t) => (t as TimedEffect).tickCallback === 0x5b);
      expect(emitter, id).toBeDefined();
      expect(of(w, 'light').length).toBeGreaterThan(0);
    }
  });
});
