// The run-time point lights: light_pickLights, the light callbacks' effects and the lab's sway lights
// (src/runtime/pointlights.ts). The selection was also checked against 16 captured frames of tools/fidelity
// (docs/formats/runtime.md, "Lights"); those frames are game data and stay out of the tests.

import { describe, expect, it } from 'vitest';
import { LIGHT_CALLBACKS } from '../src/gen/lighttables.ts';
import { defaultLightSetup, levelLightSetup, type LevelLightSetup, type LevelPointLight } from '../src/runtime/lights.ts';
import { initialRuntimeState, runtimeFrame, stepRuntime } from '../src/runtime/model.ts';
import { actorPick, createCallbackFx, initialLights, pickedLights, pickLights, stepLights, worldPick, type LightsState } from '../src/runtime/pointlights.ts';
import { GameRandom } from '../src/runtime/random.ts';
import type { DecodedModel } from '../src/formats/model/common.ts';
import { levelLightContext } from '../src/formats/model/lightcontext.ts';
import { explorer, hasRom } from './roms.ts';

const light = (pos: [number, number, number], radius: number, mask = 3, extra: Partial<LevelPointLight> = {}): LevelPointLight => ({
  pos, radius, colour: [255, 255, 255], mask, disabled: false, callback: 0, source: 'test', ...extra,
});
const setupOf = (points: LevelPointLight[]): LevelLightSetup => ({ ...defaultLightSetup(), points });
const stateOf = (s: LevelLightSetup): LightsState => ({ lights: s.points.map((p) => ({ pos: [...p.pos], radius: p.radius, colour: [...p.colour], disabled: p.disabled })), fx: s.points.map(() => null) });

describe('light_pickLights', () => {
  it('takes the maxLights - 1 nearest, nearest first; an equal distance keeps the earlier light', () => {
    const s = setupOf(Array.from({ length: 14 }, (_, i) => light([i * 100, 0, 0], 255)));
    s.points.push(light([100, 0, 0], 255)); // the same distance as light 1
    const st = stateOf(s);
    const got = pickLights(s, st, 0, 0, 0, { mask: 1, flags: 0x24, maxLights: 11 });
    expect(got).toEqual([0, 1, 14, 2, 3, 4, 5, 6, 7, 8]);
  });
  it('drops lights beyond radius << 17 unless flags & 4', () => {
    // radius 1: cut beyond d^2 = 131072 (362 units)
    const s = setupOf([light([300, 0, 0], 1), light([400, 0, 0], 1)]);
    const st = stateOf(s);
    expect(pickLights(s, st, 0, 0, 0, { mask: 1, flags: 0x20, maxLights: 11 })).toEqual([0]);
    expect(pickLights(s, st, 0, 0, 0, { mask: 1, flags: 0x24, maxLights: 11 })).toEqual([0, 1]);
  });
  it('measures in s32: a squared distance past 2^31 wraps', () => {
    // 50000^2 = 2.5e9 wraps to a negative s32: the far light sorts first, as on the console
    const s = setupOf([light([100, 0, 0], 255), light([-25000, 0, 0], 255)]);
    const st = stateOf(s);
    expect(pickLights(s, st, 25000, 0, 0, { mask: 1, flags: 0x24, maxLights: 11 })).toEqual([1, 0]);
  });
  it('measures the world pick from 1000 units ahead of the camera', () => {
    const s = setupOf([light([0, 0, 0], 255), light([0, 0, -1000], 255)]);
    const st = stateOf(s);
    expect(worldPick(s, st, { eye: [0, 0, 0], target: [0, 0, -10] })).toEqual([1, 0]);
    expect(worldPick(s, st, { eye: [0, 0, 0], target: [0, 0, 10] })).toEqual([0, 1]);
  });
  it('gives an actor a light with mask bit 0 only when the world pick took it', () => {
    const s = setupOf([light([10, 0, 0], 255, 3), light([20, 0, 0], 255, 2), light([30, 0, 0], 255, 1), light([40, 0, 0], 255, 0xff)]);
    const st = stateOf(s);
    expect(actorPick(s, st, [0, 0, 0], 5, new Set())).toEqual([1]);
    expect(actorPick(s, st, [0, 0, 0], 5, new Set([0, 2, 3]))).toEqual([0, 1, 3]);
    // maxLights 3: two point lights
    expect(actorPick(s, st, [0, 0, 0], 3, new Set([0, 2, 3]))).toEqual([0, 1]);
  });
  it('skips lights that are off', () => {
    const s = setupOf([light([10, 0, 0], 255, 3, { disabled: true }), light([20, 0, 0], 255)]);
    expect(worldPick(s, stateOf(s), { eye: [0, 0, 0], target: [0, 0, 1] })).toEqual([1]);
  });
  it('gives an actor the direction to each light times 127 (light_fillGfxLight)', () => {
    const s = setupOf([light([0, 100, 0], 255)]);
    const st = stateOf(s);
    expect(pickedLights(st, [0], [0, 0, 0])[0].dir).toEqual([0, 127, 0]);
    expect(pickedLights(st, [0])[0].dir).toEqual([0, 0, 127]);
  });
});

describe('light callbacks', () => {
  it('reads the callback table of levellights.c', () => {
    expect(LIGHT_CALLBACKS.length).toBe(89);
    expect(LIGHT_CALLBACKS[0]).toBeNull();
    expect(LIGHT_CALLBACKS[14]).toMatchObject({ fn: 'light_cbFlicker0', effect: 'flicker', kind: 0 });
    expect(LIGHT_CALLBACKS[58]).toMatchObject({ fn: 'light_cbPulse8', effect: 'pulse', kind: 8 });
    expect(LIGHT_CALLBACKS[76]).toMatchObject({ fn: 'light_cbJitter20', effect: 'jitter', kind: 20 });
    expect(LIGHT_CALLBACKS[77]).toMatchObject({ fn: 'light_cbPulse13', effect: 'pulse', kind: 13 });
    expect(LIGHT_CALLBACKS[87]).toMatchObject({ fn: 'light_cbFlickerSoundById', effect: 'flicker', kind: 7 });
  });
  const run = (id: number, frames: number) => {
    const s = setupOf([light([0, 0, 0], 11, 3, { callback: id })]);
    const rng = new GameRandom(12345n);
    const st = initialLights(s, rng);
    const radii = [st.lights[0].radius];
    for (let i = 1; i < frames; i++) radii.push(stepLights(st, 2, rng).lights[0].radius);
    return radii;
  };
  it('pulses: base + amplitude * sin(phase) (pulse 13: 5 to 30)', () => {
    const r = run(77, 600);
    expect(Math.min(...r)).toBeGreaterThanOrEqual(5);
    expect(Math.max(...r)).toBeLessThanOrEqual(30);
    expect(Math.max(...r) - Math.min(...r)).toBeGreaterThan(20);
  });
  it('jitters: from 127 down into its range (jitter 20: 3 to 18)', () => {
    const r = run(76, 900);
    expect(r[0]).toBeGreaterThan(90);
    const settled = r.slice(60);
    expect(Math.min(...settled)).toBeGreaterThanOrEqual(3);
    expect(Math.max(...settled)).toBeLessThanOrEqual(18);
  });
  it('flickers: the peak radius, now and then 0 (flicker 0: 70)', () => {
    const r = run(14, 3000);
    expect(r[0]).toBe(70);
    expect(r.filter((x) => x === 70).length).toBeGreaterThan(r.length / 2);
    expect(Math.min(...r)).toBe(0);
  });
  it('a flash light is dark until an event relights it', () => {
    expect(run(56, 10).every((x) => x === 0)).toBe(true);
  });
  it('labels the callbacks it does not run', () => {
    expect(createCallbackFx(7, new GameRandom()).info.status).toBe('not ported'); // light_createMounted
    expect(createCallbackFx(3, new GameRandom()).info.status).toBe('static'); // an effect with update -1
  });
});

describe.skipIf(!hasRom('us'))('level lights (US ROM)', () => {
  it('adds the three lab lights of level_setupLab, hanging under their models', async () => {
    const ex = await explorer('us');
    const v = (await ex.decode(ex.asset('t/4/47')!)).value as DecodedModel;
    const rt = v.runtime!;
    const lab = rt.lights.points.filter((p) => p.source.startsWith('level_setupLab'));
    expect(lab.map((p) => [p.radius, p.mask, p.colour])).toEqual([[12, 255, [255, 255, 255]], [12, 255, [255, 255, 255]], [12, 255, [255, 255, 255]]]);
    let s = initialRuntimeState(rt);
    for (let i = 0; i < 200; i++) s = stepRuntime(rt, s);
    rt.lights.points.forEach((p, i) => {
      if (!p.sway) return;
      const l = s.lights!.lights[i].pos;
      // 495 under the model, swung by at most 3 * 5.8 degrees
      expect(Math.abs(l[1] - (p.sway.pivot[1] - 495))).toBeLessThan(25);
      expect(Math.hypot(l[0] - p.sway.pivot[0], l[2] - p.sway.pivot[2])).toBeLessThan(150);
    });
    // The level view picks ten at most, from the camera.
    const f = runtimeFrame(rt, s, { camera: { eye: [4636, 177, -8], target: [3636, 0, -8] } });
    expect(f.lights.points.length).toBeLessThanOrEqual(10);
    expect(f.lights.picked?.length).toBe(f.lights.points.length);
  });
  it('runs a callback for every zone light that has one, or says why not', async () => {
    const ex = await explorer('us');
    let ported = 0;
    let other = 0;
    for (let lv = 0; lv < 100; lv++) {
      const a = ex.retailAsset([0x0c, lv, 5]);
      if (!a) continue;
      let z: Uint8Array;
      try {
        z = ex.unpacked(a);
      } catch {
        continue;
      }
      for (const p of levelLightSetup(z, undefined, levelLightContext(ex, lv)).points) {
        if (!p.callback) continue;
        expect(p.driver).toBeDefined();
        if (p.driver!.status === 'ported') ported++;
        else other++;
        // every callback runs, or has an effect without an update (an event starts it)
        expect(p.driver!.status, `level ${lv} ${p.source}: callback ${p.callback}`).not.toBe('not ported');
      }
    }
    console.log(`zone light callbacks: ${ported} ported, ${other} static`);
    expect(ported).toBeGreaterThan(other);
  });
});
