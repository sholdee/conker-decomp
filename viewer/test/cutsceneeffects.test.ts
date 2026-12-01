// The cutscene events that spawn effects (formats/cutscene/effects.ts) and the effect texture table
// (runtime/particles/textures.ts, formats/effecttextures). src: seqevents.c:cutscene_handleEvent1/2;
// texturetables.c:gEffectTextures; spritedraw.c:sprite_setSharedTexture.

import { describe, expect, it } from 'vitest';
import type { CutsceneValue } from '../src/formats/cutscene/index.ts';
import { effectSpawn } from '../src/formats/cutscene/effects.ts';
import { EFFECT_TEXTURES_ASSET, type EffectTexturesValue } from '../src/formats/effecttextures/index.ts';
import { ALL, explorer, hasRom } from './roms.ts';

const ev = (value: number, a4 = 0, a5 = 0, a6 = 0) => ({ type: 5, value, a4, a5, a6, marker: false });

describe('effectSpawn (cutscene_handleEvent1/2)', () => {
  it('names the function a command calls', () => {
    expect(effectSpawn(ev(0x24))).toBe('particle_throwSplashes');
    expect(effectSpawn(ev(0x47))).toBe('particle_startObjDustEmitter');
    // 0x65 sub-command 20 starts the dust emitter; unk4 1 is the end of its span, not a spawn.
    expect(effectSpawn(ev(0x65, 0, 20))).toBe('particle_startObjDustEmitter');
    expect(effectSpawn(ev(0x65, 1, 20))).toBeUndefined();
    // 0x5F 17 is a rumble, 8 a blast.
    expect(effectSpawn(ev(0x5f, 17))).toBeUndefined();
    expect(effectSpawn(ev(0x5f, 8))).toBe('particle_spawnBlast');
    // 0x1B spawns by unk6, only with unk4 0.
    expect(effectSpawn(ev(0x1b, 0, 0, 3))).toBe('particle_startColorEmitter');
    expect(effectSpawn(ev(0x1b, 1, 0, 3))).toBeUndefined();
    // Not an effect: a fade, a time marker.
    expect(effectSpawn(ev(0x01))).toBeUndefined();
    expect(effectSpawn({ ...ev(0x24), marker: true })).toBeUndefined();
    expect(effectSpawn({ ...ev(0x24), type: 6 })).toBeUndefined();
  });
});

describe.skipIf(!hasRom('us'))('cutscene effect census on US', () => {
  it('counts the effect spawns by C function', async () => {
    const ex = await explorer('us');
    const byFn = new Map<string, { events: number; scenes: number }>();
    let scenes = 0;
    for (const a of ex.assets.values()) {
      if (a.format !== 'cutscene') continue;
      const v = (await ex.decode(a)).value as CutsceneValue;
      const fns = new Set<string>();
      for (const e of v.stage.effects) {
        const n = byFn.get(e.spawn) ?? { events: 0, scenes: 0 };
        n.events++;
        if (!fns.has(e.spawn)) n.scenes++;
        fns.add(e.spawn);
        byFn.set(e.spawn, n);
        // Time order, and an actor exactly when the track is an object track.
        expect(e.actor === undefined).toBe(v.file.infos[e.track]?.type !== 2);
      }
      for (let i = 1; i < v.stage.effects.length; i++) expect(v.stage.effects[i].time).toBeGreaterThanOrEqual(v.stage.effects[i - 1].time);
      if (fns.size) scenes++;
    }
    const n = (fn: string) => [byFn.get(fn)?.events ?? 0, byFn.get(fn)?.scenes ?? 0];
    expect({ scenes, functions: byFn.size }).toEqual({ scenes: 160, functions: 68 });
    // [events, scenes] of the spawns that the census in docs/formats/runtime.md ("Particles") lists first.
    expect(n('particle_throwSplashes')).toEqual([426, 60]);
    expect(n('particle_fireTrailProjectile')).toEqual([329, 9]);
    expect(n('cutscene_spawnDebrisBurst')).toEqual([188, 20]);
    expect(n('blood_sprayFromBone')).toEqual([177, 17]);
    expect(n('weapon_spawnImpactBurst')).toEqual([135, 10]);
    expect(n('particle_spawnBlast')).toEqual([104, 21]);
    expect(n('particle_newFallingEmitter')).toEqual([68, 15]);
    expect(n('particle_spawnDroplets')).toEqual([75, 3]);
    expect(n('particle_spawnModelDroplets')).toEqual([66, 8]);
    expect(n('particle_startObjDustEmitter')).toEqual([19, 4]);
  });

  it('gives the dust emitter of W1 Bull Paddock / 4 its spans', async () => {
    const ex = await explorer('us');
    const v = (await ex.decode(ex.asset('t/6/0/4')!)).value as CutsceneValue;
    const dust = v.stage.effects.filter((e) => e.spawn === 'particle_startObjDustEmitter');
    expect(dust.length).toBe(9);
    for (const d of dust) {
      expect(d.end).toBeGreaterThan(d.time);
      expect(d.actor).toBeDefined();
    }
    expect(v.stage.effects.filter((e) => e.spawn === 'particle_throwSplashes').map((e) => [e.time, e.a5])).toEqual([
      [41, 10],
      [86, 10],
      [133, 10],
      [159, 10],
      [187, 10],
    ]);
  });
});

describe('effect texture table', () => {
  for (const v of ALL)
    it.skipIf(!hasRom(v))(`${v}: every entry's frames name pool textures and decode`, async () => {
      const ex = await explorer(v);
      const a = ex.asset(EFFECT_TEXTURES_ASSET);
      if (v === 'ects') {
        // ECTS keeps no TextureDesc of texturetables.c where the US unit has them (core/versions.ts).
        expect(a).toBeUndefined();
        return;
      }
      expect(a).toBeDefined();
      const d = await ex.decode(a!);
      const t = d.value as EffectTexturesValue;
      expect(t.entries.length).toBe(207);
      expect(d.warnings).toBeUndefined();
      let frames = 0;
      let images = 0;
      for (const e of t.entries) {
        expect(e.frames.length).toBe(e.addr === 0 ? 0 : e.frameCount);
        frames += e.frames.length;
        images += e.images.filter(Boolean).length;
        for (const img of e.images) if (img) expect([img.w, img.h]).toEqual([e.width, e.height]);
      }
      // Entry 94 is empty ({ 0x0, 22, ... }); every other entry's frames decode.
      expect(t.entries.filter((e) => e.addr === 0).map((e) => e.index)).toEqual([94]);
      expect(images).toBe(frames);
      // Every byte is read or a zero pad5.
      const covered = d.covered.reduce((n, r) => n + r.end - r.start, 0) + (d.padding ?? []).reduce((n, r) => n + r.end - r.start, 0);
      expect(covered).toBe(207 * 12);
    });
});
