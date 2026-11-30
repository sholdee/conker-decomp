// The lights that follow something (src/runtime/lightattach.ts): the world objects' sway and swing, the lamps, the disco
// ball and the ray cast, against the C they port; and the level start's daylight switch and the floor's ambient
// dimming (src/runtime/lights.ts). The positions were also checked against the captures of tools/fidelity
// (docs/formats/runtime.md, "Lights"); those are game data and stay out of the tests.

import { describe, expect, it } from 'vitest';
import { LIGHT_ATTACH } from '../src/gen/lighttables.ts';
import { castRayWorld, createAttachFx, initialObject, rotateRPY, stepAttachFx, stepObject, transformPoint, type LightObject, type Vec3 } from '../src/runtime/lightattach.ts';
import { actorLights, defaultLightSetup, levelLightSetup, type LevelLightSetup, type LevelPointLight } from '../src/runtime/lights.ts';
import { initialLights, stepLights } from '../src/runtime/pointlights.ts';
import { GameRandom } from '../src/runtime/random.ts';
import { floorMaterialAt } from '../src/formats/level/assemble.ts';
import type { DecodedModel } from '../src/formats/model/common.ts';
import { initialRuntimeState, stepRuntime } from '../src/runtime/model.ts';
import { explorer, hasRom } from './roms.ts';

const f = Math.fround;
const close = (a: number[], b: number[], eps = 1e-4) => a.forEach((x, i) => expect(Math.abs(x - b[i])).toBeLessThan(eps));
const object = (o: Partial<LightObject>): LightObject => ({ id: 1, index: 0, pos: [0, 0, 0], rot: [0, 0, 0], moveProc: '', data: 0, alwaysUpdates: true, ...o });
const target = () => ({ pos: [0, 0, 0] as Vec3, radius: 5, disabled: false });

/** A box from (-s, -s, -s) to (s, s, s) moved by `o`, two triangles a face. */
function box(s: number, o: Vec3 = [0, 0, 0]): Float32Array {
  const c = (x: number, y: number, z: number) => [x * s + o[0], y * s + o[1], z * s + o[2]];
  const quads = [
    [c(-1, -1, -1), c(1, -1, -1), c(1, -1, 1), c(-1, -1, 1)], // floor
    [c(-1, 1, -1), c(1, 1, -1), c(1, 1, 1), c(-1, 1, 1)],
    [c(-1, -1, -1), c(-1, 1, -1), c(-1, 1, 1), c(-1, -1, 1)],
    [c(1, -1, -1), c(1, 1, -1), c(1, 1, 1), c(1, -1, 1)],
    [c(-1, -1, -1), c(1, -1, -1), c(1, 1, -1), c(-1, 1, -1)],
    [c(-1, -1, 1), c(1, -1, 1), c(1, 1, 1), c(-1, 1, 1)],
  ];
  return new Float32Array(quads.flatMap((q) => [...q[0], ...q[1], ...q[2], ...q[0], ...q[2], ...q[3]]));
}

describe('math_mtxRotateRPYF and math_transformPoint', () => {
  it('gives the rows of mtxrotaterpyf.s', () => {
    close(rotateRPY(0, 0, 0).flat(), [1, 0, 0, 0, 1, 0, 0, 0, 1]);
    // x = 90: row 1 is (sx sy cz - cx sz, sx sy sz + cx cz, sx cy) = (0, 0, 1)
    close(rotateRPY(90, 0, 0)[1], [0, 0, 1]);
    // z = 90: row 0 (cy cz, cy sz, -sy) = (0, 1, 0), row 1 = (-1, 0, 0)
    close(rotateRPY(0, 0, 90)[0], [0, 1, 0]);
    close(rotateRPY(0, 0, 90)[1], [-1, 0, 0]);
    // y = 90: row 0 = (0, 0, -1)
    close(rotateRPY(0, 90, 0)[0], [0, 0, -1]);
  });
  it('transforms row vectors: x m0 + y m1 + z m2 + t', () => {
    close(transformPoint(rotateRPY(0, 0, 90), [10, 20, 30], 0, -150, 0), [160, 20, 30]);
  });
});

describe('the world objects (propupdates.c)', () => {
  it('prop_sway: t and v are 16 sin of phases that advance 0.073 and 0.065 a frame unit', () => {
    const o = object({ moveProc: 'prop_sway', alwaysUpdates: false });
    const r = initialObject(o);
    const rng = new GameRandom();
    let px = 0;
    let pz = 0;
    for (let i = 0; i < 50; i++) {
      stepObject(o, r, 2, rng);
      // the rotation is set from the phases before they advance
      expect(r.t).toBeCloseTo(Math.sin(px) * 16, 3);
      expect(r.v).toBeCloseTo(Math.sin(pz) * 16, 3);
      px = (px + 0.073) % (2 * Math.PI);
      pz = (pz + 0.065) % (2 * Math.PI);
    }
  });
  it('prop_swingHinge variant 11: v = 10 sin(phase), the phase 0.04 a tick; others stay home', () => {
    const o = object({ moveProc: 'prop_swingHinge', data: 0xb0000, rot: [0, 0, 3] });
    const r = initialObject(o);
    const rng = new GameRandom(99n);
    for (let i = 1; i <= 20; i++) {
      stepObject(o, r, 2, rng);
      expect(r.v).toBeCloseTo(Math.sin(0.08 * i) * 10, 3);
    }
    // past 4 pi the phase drops by 4 pi or 20 pi: the sine goes on
    for (let i = 21; i <= 400; i++) stepObject(o, r, 2, rng);
    expect(r.phaseZ).toBeLessThan(4 * Math.PI + 0.1);
    expect(r.v).toBeCloseTo(Math.sin(0.08 * 400) * 10, 1);
    const hinge = object({ moveProc: 'prop_swingHinge', data: 0x20000, rot: [0, 30, 0] });
    const h = initialObject(hinge);
    for (let i = 0; i < 10; i++) stepObject(hinge, h, 2, rng);
    expect([h.t, h.u, h.v]).toEqual([0, 30, 0]);
  });
});

describe('the lights that follow (light.c, lampparticle.c, swinginglamp.c, rayspinner.c)', () => {
  it('light_updateSwing: (0, offset, 0) rotated by (t * scale, 0, v * scale) about the pivot', () => {
    const fx = createAttachFx({ kind: 'swing', object: 0, offset: -150, scale: 4.5, pivot: [2833, -1686, -662] }, new GameRandom());
    const l = target();
    const rec = { t: 0, u: 0, v: 8, phaseX: 0, phaseZ: 0 };
    stepAttachFx(fx, l, 2, [rec], () => [0, 0, 0], undefined);
    const a = (8 * 4.5 * Math.PI) / 180;
    // s16 truncation of the f32 point
    expect(l.pos).toEqual([Math.trunc(2833 + 150 * Math.sin(a)), Math.trunc(-1686 - 150 * Math.cos(a)), -662]);
  });
  it('light_updateMounted: gLightMountOffset (0, -415, 0) in the object frame', () => {
    expect(LIGHT_ATTACH.mountOffset).toEqual([0, -415, 0]);
    const fx = createAttachFx({ kind: 'mount', object: 0, offset: [0, -415, 0] }, new GameRandom());
    const l = target();
    stepAttachFx(fx, l, 2, [{ t: 10, u: 0, v: -12, phaseX: 0, phaseZ: 0 }], () => [5, 396, -1927], undefined);
    expect(Math.hypot(l.pos[0] - 5, l.pos[1] - 396, l.pos[2] + 1927)).toBeCloseTo(415, -0.5);
    expect(l.pos[1]).toBeLessThan(396 - 380);
  });
  it('light_updateLampParticleLight: 150 * size under the lamp, rolled by 17.3 sin(phase)', () => {
    expect(LIGHT_ATTACH.lampSizes).toEqual([1, 1, 2, 2, 2, 2]);
    const rng = new GameRandom(7n);
    const fx = createAttachFx({ kind: 'lamp', lamp: 2 }, rng);
    if (fx.kind !== 'lamp') throw new Error('lamp');
    const p = LIGHT_ATTACH.lampPositions[2];
    const l = target();
    for (let i = 0; i < 100; i++) {
      stepAttachFx(fx, l, 2, [], () => [0, 0, 0], undefined);
      const a = (fx.out * Math.PI) / 180;
      expect(Math.abs(fx.out)).toBeLessThanOrEqual(17.32);
      // (0, -150, 0) by the rows (-sin, cos, 0) * sizeY, from the lamp; z stays
      expect(Math.abs(l.pos[0] - (p[0] + 300 * Math.sin(a)))).toBeLessThanOrEqual(1);
      expect(Math.abs(l.pos[1] - (p[1] - 300 * Math.cos(a)))).toBeLessThanOrEqual(1);
      expect(l.pos[2]).toBe(Math.trunc(p[2]));
    }
  });
  it('light_updateLampLight: where the ray down the lamp meets the floor, from the swing of the frame before', () => {
    // (off centre: a point on the diagonal of a quad is on an edge of both triangles, which the test rejects)
    const floor = box(2000, [300, 0, 200]);
    const fx = createAttachFx({ kind: 'swingLamp' }, new GameRandom());
    if (fx.kind !== 'swingLamp') throw new Error('swingLamp');
    const l = target();
    for (let i = 0; i < 40; i++) {
      const before = { x: fx.swingX, z: fx.swingZ };
      stepAttachFx(fx, l, 2, [], () => [0, 0, 0], floor);
      expect(Math.abs(l.pos[1] + 2000)).toBeLessThanOrEqual(1); // (the f32 hit, truncated)
      // the ray along -(row 1) of the lamp frame from (0, 226, 0), down to y = -2000
      const m = rotateRPY(before.x, 0, before.z);
      const t = (226 + 2000) / m[1][1];
      expect(Math.abs(l.pos[0] - Math.trunc(-m[1][0] * t))).toBeLessThanOrEqual(1);
      expect(Math.abs(l.pos[2] - Math.trunc(-m[1][2] * t))).toBeLessThanOrEqual(1);
    }
    expect(fx.swingX).toBeCloseTo(Math.sin(0.0857 * 40) * 7.105, 3);
  });
  it('effect_updateRaySpinner: each light where its ray meets a wall, radius = intensity * the length', () => {
    const room = box(1000);
    const a = { kind: 'disco' as const, zone: 0, child: 4, position: [0, 0, 0] as Vec3, angularVelocity: [0, 0, 0] as Vec3, intensity: f(0.03) };
    const fx = createAttachFx(a, new GameRandom(), [0, 0, 0]);
    const l = target();
    stepAttachFx(fx, l, 2, [], () => [0, 0, 0], room);
    // ray 4 is (0, 0, 10): the wall at z = 1000, 1000 units away
    expect(l.pos).toEqual([0, 0, 1000]);
    expect(l.radius).toBe(30);
    expect(l.disabled).toBe(false);
    // turned 90 degrees about y (90 a frame unit, one unit a frame of 2 ticks) it points along +x; with no wall the light is off
    const spin = createAttachFx({ ...a, angularVelocity: [0, 90, 0] }, new GameRandom(), [0, 0, 0]);
    const l2 = target();
    stepAttachFx(spin, l2, 2, [], () => [0, 0, 0], room);
    close(l2.pos, [1000, 0, 0], 1.01);
    const miss = target();
    stepAttachFx(createAttachFx(a, new GameRandom(), [0, 0, 0]), miss, 2, [], () => [0, 0, 0], new Float32Array(0));
    expect(miss.disabled).toBe(true);
  });
});

describe('collision_castRayWorld (the triangle test of rayworld.s)', () => {
  const tri = (y: number) => [-100, y, -100, 100, y, -100, 0, y, 100];
  it('takes the nearest hit along the ray, at any distance, and none behind', () => {
    const t = new Float32Array([...tri(-50), ...tri(-20), ...tri(30)]);
    const h = castRayWorld(t, [0, 0, 0], [0, -1, 0]);
    expect(h?.hit).toEqual([0, -20, 0]);
    expect(h?.dist).toBe(20);
    expect(castRayWorld(t, [0, 0, 0], [0, 1, 0])?.hit).toEqual([0, 30, 0]);
    expect(castRayWorld(new Float32Array(tri(-50)), [0, 0, 0], [0, 1, 0])).toBeNull();
  });
  it('misses outside the triangle, from either side of it', () => {
    const t = new Float32Array(tri(-50));
    expect(castRayWorld(t, [90, 0, 90], [0, -1, 0])).toBeNull();
    expect(castRayWorld(t, [0, -100, 0], [0, 1, 0])?.hit).toEqual([0, -50, 0]);
  });
});

describe('level start (levellights.c, light.c, zonespawn.c)', () => {
  const zone = (type: number, d1: number, d2 = 0, d3 = 0, pos: Vec3 = [0, 0, 0]) => {
    const b = new Uint8Array(0x34);
    const dv = new DataView(b.buffer);
    pos.forEach((v, i) => dv.setInt16(i * 2, v));
    b[0x15] = type << 2;
    dv.setUint32(0x18, d1);
    dv.setUint32(0x1c, d2);
    dv.setUint32(0x20, d3);
    return b;
  };
  const cat = (...z: Uint8Array[]) => {
    const out = new Uint8Array(z.length * 0x34);
    z.forEach((b, i) => out.set(b, i * 0x34));
    return out;
  };
  it('light_setDaylight(1): the windmill turns group 10 off and its ambient white', () => {
    const zones = cat(zone(10, 0x102030), zone(9, 0x03ffffff, 0x4000, (10 << 16) | 0), zone(9, 0x03ffffff, 0x4000, (3 << 16) | 0));
    const windmill = levelLightSetup(zones, undefined, { level: 6, objects: [] });
    expect(windmill.points.map((p) => p.disabled)).toEqual([true, false]);
    expect(windmill.ambient).toEqual([255, 255, 255]);
    const other = levelLightSetup(zones, undefined, { level: 12, objects: [] });
    expect(other.points.map((p) => p.disabled)).toEqual([false, false]);
    expect(other.ambient).toEqual([0x30, 0x20, 0x10]);
  });
  it('callbacks 73-75 hang the light under the objects of func_1500A6D8 (other ids in the windmill)', () => {
    const objs = [object({ id: 7, pos: [100, 0, 0], moveProc: 'prop_swingHinge', data: 0xb0000 }), object({ id: 8, pos: [200, 0, 0], moveProc: 'prop_swingHinge', data: 0xb0000 })];
    const zones = cat(zone(9, 0x03ffffff, 0x4000, 73));
    const a = levelLightSetup(zones, undefined, { level: 59, objects: objs }).points[0].attach;
    expect(a).toMatchObject({ kind: 'swing', offset: -150, scale: 4.5, pivot: [100, 0, 0] });
    const b = levelLightSetup(zones, undefined, { level: 6, objects: objs }).points[0].attach;
    expect(b).toMatchObject({ kind: 'swing', pivot: [200, 0, 0] });
    // no such object: light_cbSwingOnObject makes no effect
    const c = levelLightSetup(cat(zone(9, 0x03ffffff, 0x4000, 84)), undefined, { level: 65, objects: objs }).points[0];
    expect(c.attach).toBeUndefined();
    expect(c.driver?.status).toBe('static');
  });
  it('the disco ball zone makes six lights after the zone lights, spinning from one random start', () => {
    const zones = cat(zone(22, 0x4dd68914, 0x97b480dd, 0, [0, 0, 0]), zone(9, 0x03ffffff, 0x4000));
    const s: LevelLightSetup = levelLightSetup(zones, undefined, { level: 49, objects: [], rayTris: () => box(1000) });
    expect(s.points.length).toBe(7);
    expect(s.points[0].source).toBe('zone 1');
    expect(s.points.slice(1).map((p) => p.colour)).toEqual(LIGHT_ATTACH.rayColours.slice(0, 6));
    const d = s.points[1].attach;
    if (d?.kind !== 'disco') throw new Error('disco');
    expect(d.angularVelocity[0]).toBeCloseTo(0x8914 * 0.152587890625 * 0.001, 5);
    expect(d.intensity).toBeCloseTo(0x97b4 * 0.457763671875e-6, 7);
    const rng = new GameRandom(5n);
    const st = initialLights(s, rng);
    for (let i = 0; i < 30; i++) stepLights(st, 2, rng, s);
    for (let i = 1; i < 7; i++) {
      const l = st.lights[i];
      expect(l.disabled).toBe(false);
      expect(Math.max(...l.pos.map(Math.abs))).toBeGreaterThanOrEqual(999);
    }
    // the six rays are three axes of one rotation: opposite lights are opposite
    const p = st.lights.slice(1).map((l) => l.pos);
    close(p[0], p[1].map((x) => -x), 2.5);
  });
  it('light_getAmbientAt: bits 5-6 of the floor material dim the actor ambient by a quarter each', () => {
    const s = { ...defaultLightSetup(), ambient: [200, 100, 40] as [number, number, number], dirColour: [255, 255, 255] as [number, number, number], dirAmount: 0, ambientAmount: 0 };
    expect(actorLights(s, true, 0).ambient).toEqual([199, 99, 39]);
    // scale 0x100 - 2 * 0x40 = 128: c = 100, 50, 20
    expect(actorLights(s, true, 2 << 5).directional).toEqual([99, 49, 19]);
    expect(actorLights(s, true, 3 << 5).directional).toEqual([49, 24, 9]);
    // the world (arg5 = 0, no flags & 2) is not dimmed
    expect(actorLights(s, false, 3 << 5).ambient).toEqual([200, 100, 40]);
  });
  it('the floor under a placement: the highest triangle at most 50 above it', () => {
    const t = new Float32Array([-100, 0, -100, 100, 0, -100, 0, 0, 100, -100, 40, -100, 100, 40, -100, 0, 40, 100, -100, 500, -100, 100, 500, -100, 0, 500, 100]);
    const map = { triangles: t, materials: new Uint32Array([1, 2 << 5, 3]) };
    expect(floorMaterialAt(map, [0, 0, 0])).toBe(2 << 5);
    expect(floorMaterialAt(map, [0, -20, 0])).toBe(1);
    expect(floorMaterialAt(map, [500, 0, 0])).toBe(0);
  });
});

describe.skipIf(!hasRom('us'))('the lights that follow, in the US levels', () => {
  const geometry = async (level: number) => {
    const ex = await explorer('us');
    return ((await ex.decode(ex.asset(`t/4/${level}`)!)).value as DecodedModel).runtime!;
  };
  const followed = (rt: { lights: LevelLightSetup }) => rt.lights.points.filter((p: LevelPointLight) => p.attach);
  it('the windmill: three lights swing 150 under hinge objects 8, 9 and 10, off by daylight', async () => {
    const rt = await geometry(6);
    const l = followed(rt);
    expect(l.map((p) => [p.callback, p.disabled, p.driver?.status])).toEqual([[75, true, 'ported'], [73, true, 'ported'], [74, true, 'ported']]);
    expect(rt.lights.points.every((p) => p.group !== 10 || p.disabled)).toBe(true);
    let s = initialRuntimeState(rt);
    for (let i = 0; i < 100; i++) s = stepRuntime(rt, s);
    rt.lights.points.forEach((p, i) => {
      if (p.attach?.kind !== 'swing') return;
      const q = s.lights!.lights[i].pos;
      expect(Math.hypot(q[0] - p.attach.pivot[0], q[1] - p.attach.pivot[1], q[2] - p.attach.pivot[2])).toBeCloseTo(150, -0.5);
      expect(q[2]).toBe(p.attach.pivot[2]);
    });
  });
  it('every follow callback of the US zones and every disco ball runs', async () => {
    const counts = { ported: 0, other: 0 };
    for (const level of [6, 10, 27, 33, 38, 49, 59, 64, 65]) for (const p of followed(await geometry(level))) counts[p.driver?.status === 'ported' ? 'ported' : 'other']++;
    expect(counts).toEqual({ ported: 3 + 1 + 2 + 1 + 4 + 6 + 3 + 6 + 6, other: 0 });
  });
});
