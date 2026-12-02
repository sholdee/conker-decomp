// The cutscene events that spawn effects (formats/cutscene/effects.ts) and the effect texture table
// (runtime/particles/textures.ts, formats/effecttextures). src: seqevents.c:cutscene_handleEvent1/2;
// texturetables.c:gEffectTextures; spritedraw.c:sprite_setSharedTexture.

import { describe, expect, it } from 'vitest';
import type { CutsceneValue } from '../src/formats/cutscene/index.ts';
import { effectSpawn } from '../src/formats/cutscene/effects.ts';
import { EFFECT_TEXTURES_ASSET, type EffectTexturesValue } from '../src/formats/effecttextures/index.ts';
import { ALL, explorer, hasRom } from './roms.ts';
import { CHARACTER_TYPE } from '../src/gen/names.ts';

const ev = (value: number, a4 = 0, a5 = 0, a6 = 0) => ({ type: 5, value, a4, a5, a6, marker: false });
const typeId = (name: string) => Number(Object.entries(CHARACTER_TYPE).find(([, v]) => v === name)![0]);
const OBJ = { trackType: 2 };
const WORLD = { trackType: 3 };
const NONE = { trackType: 0 };

describe('effectSpawn (cutscene_dispatchEvent, cutscene_handleEvent1/2/3)', () => {
  it('spawns a span command only with unk4 0 (unk4 1 ends the span)', () => {
    const spans: [number, string][] = [
      [0x05, 'particle_startActorEmitter'], [0x0a, 'particle_newFallingEmitter'], [0x0b, 'particle_newFallingEmitter'],
      [0x0f, 'blood_attachMirroredStrips'], [0x11, 'particle_newSpriteEmitter'], [0x21, 'blood_startShortTrail'],
      [0x32, 'beam_spawnLinkedQuad'], [0x36, 'trail_startMatrixTrail'], [0x39, 'particle_startSteamTrail'],
      [0x48, 'blood_spawnSplat'], [0x4c, 'particle_startActorEmitter'], [0x50, 'effect_attachBone8SegmentStrip'],
      [0x51, 'effect_attachDriftEmitter'], [0x53, 'blood_spawnTrail'], [0x5b, 'beam_spawnWavyBeam'],
      [0x5d, 'particle_attachBoneSideEmitter'], [0x65, 'particle_startObjDustEmitter'],
    ];
    for (const [cmd, fn] of spans) {
      const sub = cmd === 0x65 ? 20 : 0;
      expect(effectSpawn(ev(cmd, 0, sub), OBJ)).toBe(fn);
      expect(effectSpawn(ev(cmd, 1, sub), OBJ)).toBeUndefined();
    }
    // 0x2F, 0x22, 0x23 need the actor too.
    expect(effectSpawn(ev(0x2f), OBJ)).toBe('particle_spawnFireImpEmitter');
    expect(effectSpawn(ev(0x2f), NONE)).toBeUndefined();
    expect(effectSpawn(ev(0x2f, 1), OBJ)).toBeUndefined();
    // 0x5E: unk5 1 starts an untimed task whatever unk4 is.
    expect(effectSpawn(ev(0x5e, 1, 1), OBJ)).toBe('effect_startJointEmitterTask');
    expect(effectSpawn(ev(0x5e, 1, 0), OBJ)).toBeUndefined();
    expect(effectSpawn(ev(0x5e, 0, 0), OBJ)).toBe('effect_startJointEmitterTask');
  });

  it('fires a projectile for 0x1A with unk4 1, else a tracer', () => {
    expect(effectSpawn(ev(0x1a, 1))).toBe('particle_fireTrailProjectile');
    expect(effectSpawn(ev(0x1a, 0))).toBe('beam_spawnTracer');
    expect(effectSpawn(ev(0x1a, 2))).toBe('beam_spawnTracer');
  });

  it('picks the 0x5F case by unk4, and case 2 by the character', () => {
    expect(effectSpawn(ev(0x5f, 8))).toBe('particle_spawnBlast');
    expect(effectSpawn(ev(0x5f, 17), OBJ)).toBeUndefined(); // a rumble
    expect(effectSpawn(ev(0x5f, 10), OBJ)).toBe('weapon_spawnImpactBurst');
    expect(effectSpawn(ev(0x5f, 2), { ...OBJ, characterType: typeId('MODEL_TEDIZ') })).toBe('weapon_spawnSegmentBeam');
    expect(effectSpawn(ev(0x5f, 2), { ...OBJ, characterType: typeId('MODEL_DON_WEASO') })).toBe('effect_spawnBoneBeamAndDirParticle');
    expect(effectSpawn(ev(0x5f, 2), { ...OBJ, characterType: typeId('MODEL_SUBMARINE') })).toBe('effect_spawnSlotBoneBeam');
    expect(effectSpawn(ev(0x5f, 2), { ...OBJ, characterType: typeId('MODEL_BERRI_MATRIX_OUTFIT') })).toBe('effect_spawnCutsceneBoneBeam');
    expect(effectSpawn(ev(0x5f, 2), { ...OBJ, characterType: typeId('MODEL_WEASEL_BLACK_HELMET_AND_UNIFORM') })).toBe('effect_spawnGunMuzzleEffects');
    expect(effectSpawn(ev(0x5f, 2), { ...OBJ, characterType: typeId('MODEL_CONKER') })).toBeUndefined();
    expect(effectSpawn(ev(0x5f, 2), NONE)).toBeUndefined();
  });

  it('tells a world object track from an object track for 0x28, 0x29 and 0x2D, and the anchor characters for 0x4C', () => {
    expect(effectSpawn(ev(0x28), WORLD)).toBe('effect_spawnObjectRectangleParticles');
    expect(effectSpawn(ev(0x28), OBJ)).toBe('func_15171BF4');
    expect(effectSpawn(ev(0x28), NONE)).toBeUndefined();
    expect(effectSpawn(ev(0x29), WORLD)).toBe('effect_spawnLevelModelBurst');
    expect(effectSpawn(ev(0x29), OBJ)).toBe('effect_removeActorWithLavaBallBurst');
    expect(effectSpawn(ev(0x2d), WORLD)).toBe('trail_startObjectAfterimage');
    expect(effectSpawn(ev(0x2d), OBJ)).toBe('trail_startActorAfterimage');
    expect(effectSpawn(ev(0x2d, 1), OBJ)).toBeUndefined();
    expect(effectSpawn(ev(0x4c), { ...OBJ, characterType: typeId('MODEL_HIGGINS_BOAT') })).toBe('particle_startAnchorEmitter');
    expect(effectSpawn(ev(0x4c), { ...OBJ, characterType: typeId('MODEL_SHC_SOLDIER') })).toBe('particle_startAnchorEmitter');
    expect(effectSpawn(ev(0x4c), { ...OBJ, characterType: typeId('MODEL_COW') })).toBe('particle_startActorEmitter');
  });

  it('lists the 0x6C, 0x65 and 0x1B sub-commands that spawn effects', () => {
    expect([0, 1, 6, 8, 15].map((k) => effectSpawn(ev(0x6c, k)))).toEqual(['effect_spawnStatPickup', 'beam_spawnEmitterPreset', 'trail_startStream', 'effect_spawnScatterTrailVariant', 'effect_startLineEmitter']);
    expect(effectSpawn(ev(0x6c, 22), OBJ)).toBe('particle_attachBloodStrip');
    expect(effectSpawn(ev(0x6c, 22), NONE)).toBeUndefined();
    expect(effectSpawn(ev(0x6c, 4))).toBeUndefined(); // daylight
    expect(effectSpawn(ev(0x65, 0, 17))).toBeUndefined(); // a text box
    expect(effectSpawn(ev(0x1b, 0, 0, 3))).toBe('particle_startColorEmitter');
    expect(effectSpawn(ev(0x1b, 1, 0, 3))).toBeUndefined();
  });

  it('spawns nothing for other commands, markers and other event types', () => {
    expect(effectSpawn(ev(0x24))).toBe('particle_throwSplashes');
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
    expect({ scenes, functions: byFn.size }).toEqual({ scenes: 170, functions: 85 });
    // [events, scenes] of the spawns that the census in docs/formats/runtime.md ("Particles") lists first.
    expect(n('particle_throwSplashes')).toEqual([426, 60]);
    expect(n('beam_spawnTracer')).toEqual([315, 8]);
    expect(n('particle_fireTrailProjectile')).toEqual([14, 1]);
    expect(n('cutscene_spawnDebrisBurst')).toEqual([188, 20]);
    expect(n('blood_sprayFromBone')).toEqual([177, 17]);
    expect(n('particle_spawnBlast')).toEqual([104, 21]);
    expect(n('particle_attachOwnerEmitter')).toEqual([100, 3]);
    expect(n('weapon_spawnImpactBurst')).toEqual([87, 3]);
    expect(n('particle_spawnDroplets')).toEqual([75, 3]);
    expect(n('particle_spawnModelDroplets')).toEqual([66, 8]);
    expect(n('particle_newFallingEmitter')).toEqual([34, 15]);
    expect(n('weapon_spawnSegmentBeam')).toEqual([32, 3]);
    expect(n('trail_startActorAfterimage')).toEqual([30, 21]);
    expect(n('particle_startObjDustEmitter')).toEqual([19, 4]);
    // command 0x6C: the streams start (case 6) and stop (case 18)
    expect([n('trail_startStream'), n('trail_stopStream')]).toEqual([[5, 5], [5, 5]]);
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
