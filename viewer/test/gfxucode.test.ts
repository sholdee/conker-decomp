// The differential test of the display-list interpreter and the lighting rules against the game's own
// graphics microcodes, run from the ROM on the RSP interpreter (docs/formats/gfx-ucode.md).
//
// Needs the built harness module (npm run build:wasm) and a ROM; without a ROM the tests are skipped.
// The expected bytes in the hand-made cases below were measured on the microcode and are explained by
// the rules of src/n64/vertexlight.ts; they are colours of made-up vertices, not game data.

import { existsSync, readFileSync } from 'node:fs';
import { resolve } from 'node:path';
import { describe, expect, it } from 'vitest';
import { compareReplay, emptyCompare, mergeCompare, type CompareResult } from '../src/gfxrsp/compare.ts';
import { compareClip, perspective, runClipCase, type ClipCase, type ClipVertex } from '../src/gfxrsp/clipcase.ts';
import { mtxFixed } from '../src/gfxrsp/gbiw.ts';
import { GfxMachine, loadUcodePack } from '../src/gfxrsp/machine.ts';
import { parseRdp } from '../src/gfxrsp/rdp.ts';
import { REPLAY_LOOKAT, replay, type ReplayLights } from '../src/gfxrsp/replay.ts';
import { recordRuns, replayRun, SWEEP_LIGHTS, type SweepLights } from '../src/gfxrsp/sweep.ts';
import { clipTriangle } from '../src/n64/clip.ts';
import type { DlInitialState, Segment } from '../src/n64/dl.ts';
import { GM } from '../src/n64/gbi.ts';
import { lightingVariant, litShade, quantiseDirection } from '../src/n64/vertexlight.ts';
import type { VersionId } from '../src/core/versions.ts';
import { explorer, hasRom } from './roms.ts';

const wasmPath = resolve(import.meta.dirname, '../src/wasm/conker_gfx.wasm');
function hasWasm(): boolean {
  const ok = existsSync(wasmPath);
  if (!ok && process.env.CI) throw new Error(`${wasmPath} is missing: run scripts/build-wasm.sh before the tests`);
  return ok;
}
const machineFor = async (v: VersionId) => GfxMachine.create(readFileSync(wasmPath), loadUcodePack(await explorer(v)));

// ---- a hand-made model: one display list, three vertices, one normals block ----------------------------
interface Vtx {
  pos: [number, number, number];
  /** Vtx.flag: the high byte holds the unlit bit, the low byte the z of the normal. */
  flag: number;
  st: [number, number];
  rgba: [number, number, number, number];
  /** x and y of the normal (the G_MOVEMEM 14 block). */
  nxy: [number, number];
}
const VERTS: Vtx[] = [
  { pos: [-50, -40, 0], flag: 0x007f, st: [0, 0], rgba: [255, 0, 0, 255], nxy: [0, 0] },
  { pos: [60, -30, 10], flag: 0x0000, st: [1024, 0], rgba: [0, 200, 0, 128], nxy: [127, 0] },
  { pos: [10, 70, -20], flag: 0x0040, st: [512, 2048], rgba: [40, 80, 255, 64], nxy: [0, 110] },
];

/**
 * A file: the display list at 0, the vertices at 0x100, the normals at 0x200. The list is `before`,
 * the normals address, the vertex load, `commands`, the end.
 */
function tinyModel(verts: Vtx[], commands: [number, number][], before: [number, number][] = []): Uint8Array {
  const b = new Uint8Array(0x300);
  const dv = new DataView(b.buffer);
  const all: [number, number][] = [...before, [0xdc38000e, 0x200], [(0x01 << 24) | (verts.length << 12) | (verts.length * 2), 0x100], ...commands, [0xdf000000, 0]];
  all.forEach(([w0, w1], i) => {
    dv.setUint32(i * 8, w0 >>> 0);
    dv.setUint32(i * 8 + 4, w1 >>> 0);
  });
  verts.forEach((v, i) => {
    const o = 0x100 + i * 16;
    v.pos.forEach((p, k) => dv.setInt16(o + k * 2, p));
    dv.setUint16(o + 6, v.flag);
    dv.setInt16(o + 8, v.st[0]);
    dv.setInt16(o + 10, v.st[1]);
    b.set(v.rgba, o + 12);
    dv.setInt8(0x200 + i * 2, v.nxy[0]);
    dv.setInt8(0x200 + i * 2 + 1, v.nxy[1]);
  });
  return b;
}
const TRI1: [number, number] = [0x05000204, 0];
const BASE_GM = GM.ZBUFFER | GM.SHADE | GM.SHADING_SMOOTH;
/** Ambient (40, 50, 60), a directional light (100, 150, 200) along +z. */
const LIGHTS: ReplayLights = { ambient: [40, 50, 60], directional: { col: [100, 150, 200], dir: [0, 0, 127] }, points: [], lookAt: REPLAY_LOOKAT };

function runTiny(machine: GfxMachine, o: { ucode?: number; gm?: number; verts?: Vtx[]; commands?: [number, number][]; before?: [number, number][]; lights?: ReplayLights }) {
  const file: Segment = { kind: 'data', bytes: tinyModel(o.verts ?? VERTS, o.commands ?? [TRI1], o.before), base: 0, label: 'file' };
  const initial: DlInitialState = { geometryMode: o.gm ?? BASE_GM, ucode: o.ucode ?? 0 };
  const lights = o.lights ?? LIGHTS;
  const result = replay(machine, { segments: [file], initial, lists: [{ address: 0, index: 0 }], ucode: o.ucode ?? 0, lights });
  return { result, compare: compareReplay(result, lights, lightingVariant(o.ucode ?? 0), { integerView: true }) };
}
const rgb = (r: ReturnType<typeof runTiny>) => r.result.vertices.map((v) => v.rgba.slice(0, 3));

const FIRST = (['us', 'eu', 'debug', 'ects'] as VersionId[]).find(hasRom);

describe.skipIf(!hasWasm() || !FIRST)('the graphics microcodes on the RSP interpreter', () => {
  it('finds the eight microcodes of gUcodeRomTable and boots each one', async () => {
    const machine = await machineFor(FIRST!);
    // The names are the microcodes' own ID strings (DMEM 0x138): BG is the level mesh variant, BS the
    // one for levels with LevelHeader.ucode 1; the last four have near clipping.
    expect(machine.pack.ucodes.map((u) => u.name)).toEqual(['F3DEX.NoN', 'F3DEXBS.NoN', 'F3DEX', 'F3DEXBS', 'F3DEXBG.NoN', 'F3DEXBGBS.No', 'F3DEXBG', 'F3DEXBGBS']);
    for (let u = 0; u < 8; u++) {
      machine.resetHeap();
      // G_SETPRIMCOLOR and G_RDPFULLSYNC go to the RDP as they are.
      const dl = new Uint8Array(24);
      const dv = new DataView(dl.buffer);
      dv.setUint32(0, 0xfa000000);
      dv.setUint32(4, 0x11223344);
      dv.setUint32(8, 0xe9000000);
      dv.setUint32(16, 0xdf000000);
      const run = machine.run(machine.alloc(dl), dl.length, u);
      expect(run.done, `microcode ${u} finishes its task`).toBe(true);
      expect(parseRdp(run.rdp).map((c) => [c.w0, c.w1])).toEqual([[0xfa000000, 0x11223344], [0xe9000000, 0]]);
    }
  });

  it('without G_LIGHTING: the vertex colour, s and t times the G_TEXTURE scale, and an RDP triangle that says the same', async () => {
    const machine = await machineFor(FIRST!);
    const r = runTiny(machine, { commands: [[0xd7000002, 0x80008000], TRI1] });
    // G_TEXTURE comes after the vertex load here, so the vertices still have the default scale 0xFFFF.
    expect(r.result.vertices.map((v) => v.rgba)).toEqual(VERTS.map((v) => v.rgba));
    expect(r.result.vertices.map((v) => [v.s, v.t])).toEqual([[0, 0], [1023, 0], [511, 2047]]);
    const tri = r.result.triangles[0];
    expect(tri.rdp, 'the microcode drew the triangle').toBeDefined();
    tri.rdp!.v.forEach((v, i) => {
      // The RDP gets the colour with a fraction of one half.
      expect(v.r).toBeCloseTo(VERTS[i].rgba[0] + 0.5, 1);
      expect(v.g).toBeCloseTo(VERTS[i].rgba[1] + 0.5, 1);
      expect(v.a).toBeCloseTo(VERTS[i].rgba[3] + 0.5, 1);
      expect(Math.abs(v.s! - r.result.vertices[i].s)).toBeLessThan(1);
      expect(Math.abs(v.t! - r.result.vertices[i].t)).toBeLessThan(1);
    });
    expect(r.compare.shade.max).toBeLessThanOrEqual(0.5);
    expect(r.compare.position.max).toBeLessThan(1);
  });

  it('G_LIGHTING: the vertex colour times the light, with the normal from the G_MOVEMEM 14 block and Vtx.flag', async () => {
    const machine = await machineFor(FIRST!);
    const r = runTiny(machine, { gm: BASE_GM | GM.LIGHTING });
    // v0: colour (255, 0, 0), normal (0, 0, 127): light 40 + 100 * 127 * 127 / 16384 = 138.4; 255 * 138.4 / 256 = 137.9
    // v1: colour (0, 200, 0), normal (127, 0, 0): no N.L; 200 * 50 / 256 = 39.06
    // v2: colour (40, 80, 255), normal (0, 110, 64): N.L = 64 * 127 / 16384
    expect(rgb(r)).toEqual([[137, 0, 0], [0, 39, 0], [14, 38, 158]]);
    // Alpha stays the vertex alpha.
    expect(r.result.vertices.map((v) => v.rgba[3])).toEqual([255, 128, 64]);
    expect(r.compare.shade.max).toBeLessThanOrEqual(0.5);
  });

  it('bit 7 of the high byte of Vtx.flag keeps the vertex colour', async () => {
    const machine = await machineFor(FIRST!);
    const verts = VERTS.map((v, i) => (i === 2 ? { ...v, flag: v.flag | 0x8000 } : v));
    const r = runTiny(machine, { gm: BASE_GM | GM.LIGHTING, verts });
    expect(rgb(r)).toEqual([[137, 0, 0], [0, 39, 0], [40, 80, 255]]);
    // Bits 0-6 of that byte change nothing.
    const other = runTiny(machine, { gm: BASE_GM | GM.LIGHTING, verts: VERTS.map((v) => ({ ...v, flag: v.flag | 0x7f00 })) });
    expect(rgb(other)).toEqual([[137, 0, 0], [0, 39, 0], [14, 38, 158]]);
    expect(r.compare.shade.max).toBeLessThanOrEqual(0.5);
  });

  it('a normal longer than 127 that points at the light gets no directional light (VMULU saturates)', async () => {
    const machine = await machineFor(FIRST!);
    // Normal (0, 0, 127) is the limit: 127 * 127 / 16384 < 1. With the direction (0, 90, 90) the microcode
    // holds (0, 90, 90) and a normal (0, 92, 92) gives 16560 / 16384 >= 1.
    const lights: ReplayLights = { ...LIGHTS, directional: { col: [100, 150, 200], dir: [0, 90, 90] } };
    const verts: Vtx[] = VERTS.map((v) => ({ ...v, rgba: [255, 255, 255, 255] as [number, number, number, number], flag: 92, nxy: [0, 92] as [number, number] }));
    verts[1] = { ...verts[1], flag: 80, nxy: [0, 80] };
    const r = runTiny(machine, { gm: BASE_GM | GM.LIGHTING, verts, lights });
    expect(quantiseDirection([0, 90, 90])).toEqual([0, 90 / 128, 90 / 128]);
    // v0 and v2: ambient only (39, 49, 59). v1 (normal 80, 80): 14400 / 16384 of the light.
    expect(rgb(r)[0]).toEqual([39, 49, 59]);
    expect(rgb(r)[1]).toEqual([127, 181, 234]);
    expect(r.compare.shade.max).toBeLessThanOrEqual(0.5);
  });

  it('point lights: min(1, radius * 2048 / d^2), with N.L only under geometry mode bit 0x400000', async () => {
    const machine = await machineFor(FIRST!);
    const lights: ReplayLights = { ...LIGHTS, points: [{ col: [255, 255, 255], dir: [0, 127, 0], radius: 10, pos: [0, 0, 300] }] };
    const off = runTiny(machine, { gm: BASE_GM | GM.LIGHTING, lights });
    const on = runTiny(machine, { gm: BASE_GM | GM.LIGHTING | GM.RARE_400000, lights });
    // v0 is about 306 units from the light: 10 * 2048 / 306^2 = 0.22 of white on top of 138.4.
    expect(off.result.vertices[0].rgba[0]).toBeGreaterThan(185);
    expect(off.result.vertices[0].rgba[0]).toBeLessThan(200);
    // With the bit, the light counts by N.L with its own direction (0, 1, 0): nothing for v0 (normal +z)...
    expect(on.result.vertices[0].rgba.slice(0, 3)).toEqual([137, 0, 0]);
    // ...and for v2 (normal (0, 110, 64)) more than without the light.
    expect(on.result.vertices[2].rgba[2]).toBeGreaterThan(158);
    expect(off.compare.shade.max).toBeLessThan(1.5);
    expect(on.compare.shade.max).toBeLessThan(1.5);
  });

  it('the level mesh microcode (BG) lights without a normal: colour * (ambient + point lights)', async () => {
    const machine = await machineFor(FIRST!);
    const r = runTiny(machine, { ucode: 4, gm: BASE_GM | GM.LIGHTING });
    // No directional term: 255 * 40 / 256, 200 * 50 / 256, (40, 80, 255) * (40, 50, 60) / 256.
    expect(rgb(r)).toEqual([[39, 0, 0], [0, 39, 0], [6, 15, 59]]);
    // The unlit bit works there too.
    const unlit = runTiny(machine, { ucode: 4, gm: BASE_GM | GM.LIGHTING, verts: VERTS.map((v) => ({ ...v, flag: v.flag | 0x8000 })) });
    expect(rgb(unlit)).toEqual(VERTS.map((v) => v.rgba.slice(0, 3)));
    expect(r.compare.shade.max).toBeLessThanOrEqual(0.5);
  });

  it('the BS microcodes add the lights to colour * ambient unless bit 0x400000 is set', async () => {
    const machine = await machineFor(FIRST!);
    const bs = runTiny(machine, { ucode: 1, gm: BASE_GM | GM.LIGHTING });
    // v0: 255 * 40 / 256 + 98.4 = 138.3, 0 + 150 * 0.984 = 147.7, 0 + 200 * 0.984 = 196.9
    expect(rgb(bs)[0]).toEqual([138, 147, 196]);
    const withBit = runTiny(machine, { ucode: 1, gm: BASE_GM | GM.LIGHTING | GM.RARE_400000 });
    expect(rgb(withBit)).toEqual([[137, 0, 0], [0, 39, 0], [14, 38, 158]]);
    const bgbs = runTiny(machine, { ucode: 5, gm: BASE_GM | GM.LIGHTING | GM.RARE_400000 });
    expect(rgb(bgbs)).toEqual([[39, 0, 0], [0, 39, 0], [6, 15, 59]]);
    for (const r of [bs, withBit, bgbs]) expect(r.compare.shade.max).toBeLessThanOrEqual(0.5);
  });

  it('G_TEXTURE_GEN: s from the look-at x vector, t from the look-at y vector, no flip', async () => {
    const machine = await machineFor(FIRST!);
    const lights: ReplayLights = { ...LIGHTS, lookAt: [[127, 0, 0], [0, 127, 0]] };
    // gSPTexture(0x8000, 0x8000, 0, 0, G_ON) before the vertices load: the scale is applied at the load.
    const { result } = runTiny(machine, { gm: BASE_GM | GM.LIGHTING | GM.TEXTURE_GEN, lights, before: [[0xd7000002, 0x80008000]] });
    // s = (0.5 + 0.5 * N.x) and t = (0.5 + 0.5 * N.y), times 0x8000 and the scale 0.5:
    // v0 (0, 0, 127): the middle; v1 (127, 0, 0): s near the end; v2 (0, 110, 64): t grows with y.
    expect(result.vertices.map((v) => [v.s, v.t])).toEqual([[8192, 8192], [16256, 8192], [8192, 15177]]);
    const c = compareReplay(result, lights, lightingVariant(0));
    expect(c.st.max).toBeLessThanOrEqual(1);
  });

  it('G_TRI2 draws its second triangle first; the four-triangle commands draw in field order', async () => {
    const machine = await machineFor(FIRST!);
    const four: Vtx[] = [...VERTS, { pos: [-70, 60, 5], flag: 0x20, st: [0, 512], rgba: [9, 9, 9, 255], nxy: [50, 50] }];
    // gSP2Triangles(0, 1, 2, 0, 0, 2, 3, 0)
    const tri2 = runTiny(machine, { verts: four, commands: [[0x06000204, 0x00000406]] });
    expect(tri2.result.triangles.map((t) => t.rdp?.order)).toEqual([1, 0]);
    // 0x10-0x1F: triangle 1 in w1 bits 15-29, 2 in w1 bits 0-14, 3 in w0 bits 0-14, 4 in w0 bits 15-27 and w1 bits 30-31.
    const idx = (a: number, b: number, c: number) => (a << 10) | (b << 5) | c;
    const t4 = [idx(0, 1, 2), idx(0, 2, 3), idx(1, 2, 3), idx(0, 1, 3)];
    const w1 = ((t4[0] << 15) | t4[1] | ((t4[3] & 3) << 30)) >>> 0;
    const w0 = ((0x10 << 24) | ((t4[3] >> 2) << 15) | t4[2]) >>> 0;
    const r4 = runTiny(machine, { verts: four, commands: [[w0, w1]] });
    expect(r4.result.triangles.map((t) => t.slots)).toEqual([[0, 1, 2], [0, 2, 3], [1, 2, 3], [0, 1, 3]]);
    expect(r4.result.triangles.map((t) => t.rdp?.order)).toEqual([0, 1, 2, 3]);
    expect(r4.compare.rdpPosition.max).toBeLessThan(1);
  });

  it('the lighting rules agree with the microcode for random vertices on every microcode', async () => {
    const machine = await machineFor(FIRST!);
    let seed = 12345;
    const rnd = (n: number) => {
      seed = (Math.imul(seed, 1103515245) + 12345) >>> 0;
      return (seed >>> 8) % n;
    };
    let worst = 0;
    for (let round = 0; round < 40; round++) {
      const verts: Vtx[] = [0, 1, 2].map(() => ({
        pos: [rnd(400) - 200, rnd(400) - 200, rnd(400) - 200] as [number, number, number],
        flag: (rnd(8) === 0 ? 0x8000 : 0) | rnd(256),
        st: [rnd(4096) - 2048, rnd(4096) - 2048] as [number, number],
        rgba: [rnd(256), rnd(256), rnd(256), rnd(256)] as [number, number, number, number],
        nxy: [rnd(256) - 128, rnd(256) - 128] as [number, number],
      }));
      const lights: ReplayLights = {
        ambient: [rnd(256), rnd(256), rnd(256)],
        directional: { col: [rnd(256), rnd(256), rnd(256)], dir: [rnd(255) - 127, rnd(255) - 127, rnd(254) - 127 || 1] },
        points: round % 2 ? [{ col: [rnd(256), rnd(256), rnd(256)], dir: [rnd(255) - 127, rnd(255) - 127, 60], radius: 1 + rnd(120), pos: [rnd(600) - 300, rnd(600) - 300, rnd(600) - 300] }] : [],
        lookAt: REPLAY_LOOKAT,
      };
      for (const ucode of [0, 1, 4, 5]) {
        const gm = BASE_GM | GM.LIGHTING | (round % 3 ? GM.RARE_400000 : 0);
        const r = runTiny(machine, { ucode, gm, verts, lights });
        worst = Math.max(worst, r.compare.shade.max);
        expect(r.compare.alpha.max).toBe(0);
      }
    }
    // The microcode truncates; one more unit comes from its fixed-point reciprocal in the point lights.
    expect(worst).toBeLessThan(2.5);
  });

  it('litShade is the function the cases above describe', () => {
    const lights = { ambient: [40, 50, 60] as [number, number, number], directional: { col: [100, 150, 200] as [number, number, number], dir: quantiseDirection([0, 0, 127]) }, points: [] };
    const s = litShade(lightingVariant(0), GM.LIGHTING, [255, 0, 0, 255], [0, 0, 127], 0, [0, 0, 0], lights);
    expect(Math.floor(s[0])).toBe(137);
    expect(litShade(lightingVariant(0), GM.LIGHTING, [255, 0, 0, 255], [0, 0, 127], 0x80, [0, 0, 0], lights)).toEqual([255, 0, 0, 255]);
    expect(Math.floor(litShade(lightingVariant(4), GM.LIGHTING, [255, 0, 0, 255], [0, 0, 127], 0, [0, 0, 0], lights)[0])).toBe(39);
  });

  // ---- the clipper (docs/formats/gfx-ucode.md, "The clipper") ---------------------------------------------
  it('the clipper: no near plane; triangles are cut at w = 0, the far plane and three times the view, into a fan around the last corner', async () => {
    const machine = await machineFor(FIRST!);
    const p = perspective(45, 320 / 240, 20, 6000);
    const white: [number, number, number, number] = [200, 200, 200, 255];
    const v = (x: number, y: number, z: number, rgba = white): ClipVertex => ({ pos: [x, y, z], rgba });
    const one = (t: [ClipVertex, ClipVertex, ClipVertex], ucode = 0) => {
      const c: ClipCase = { ucode, proj: p.proj, perspNorm: p.perspNorm, width: 320, height: 240, triangles: [t] };
      const m = mtxFixed(p.proj);
      const clip = t.flatMap((q) => {
        const [x, y, z] = q.pos;
        return [x * m[0] + y * m[4] + z * m[8] + m[12], x * m[1] + y * m[5] + z * m[9] + m[13], x * m[2] + y * m[6] + z * m[10] + m[14], x * m[3] + y * m[7] + z * m[11] + m[15]];
      });
      return { c, drawn: runClipCase(machine, c)[0], fan: clipTriangle(clip) };
    };
    // In the view: not clipped, one triangle.
    let r = one([v(-50, -30, -400), v(50, -30, -400), v(0, 40, -400)]);
    expect(r.fan).toBe(null);
    expect(r.drawn.length).toBe(1);
    // Nearer than the near plane (z -5 to -15, near is 20), in front of the eye: drawn all the same, not clipped.
    r = one([v(-2, -1, -5), v(2, -1, -5), v(0, 2, -15)]);
    expect(r.fan).toBe(null);
    expect(r.drawn.length).toBe(1);
    // Behind the eye: nothing.
    r = one([v(-50, -30, 400), v(50, -30, 400), v(0, 40, 400)]);
    expect(r.fan).toEqual([]);
    expect(r.drawn.length).toBe(0);
    // A floor under the eye, from far in front to behind it. The clipper cuts it at w = 0, then at the guard band:
    // three times the view, so x from -320 to 640 and y to 480 for a view of 320 by 240. Of the fan's four triangles
    // the two below the screen are not drawn.
    r = one([v(-300, -60, -900, [250, 250, 250, 255]), v(300, -60, -900, [250, 250, 250, 255]), v(0, -60, 600, [10, 10, 10, 255])]);
    expect(r.fan!.length).toBe(4);
    expect(r.drawn.length).toBe(2);
    const xs = r.drawn.flatMap((t) => t.v.map((q) => q.x));
    expect(Math.abs(Math.min(...xs) - -320)).toBeLessThan(1);
    expect(Math.abs(Math.max(...xs) - 640)).toBeLessThan(1);
    // The shade at the cut is the mix along the edge in clip space, and the RDP steps it evenly from there: in the
    // middle of the bottom row of the screen the microcode and the model agree, and a plane over the whole
    // triangle (what a renderer without the clipper has) is far off.
    const cmp = compareClip(r.c, 0, r.drawn);
    expect(cmp.both).toBeGreaterThan(1000);
    expect(cmp.max).toBeLessThan(2.5);
    // Beyond the far plane: cut there (z = w).
    r = one([v(-300, -100, -5000), v(300, -100, -5000), v(0, 100, -7000)]);
    expect(r.fan!.length).toBe(2);
    expect(r.drawn.length).toBe(2);
  });

  it('the clipper model agrees with the microcode for random triangles around the eye, on the main and the level microcodes', async () => {
    const machine = await machineFor(FIRST!);
    const p = perspective(45, 292 / 216, 20, 6000);
    let seed = 12345;
    const rnd = () => (seed = (Math.imul(seed, 1103515245) + 12345) >>> 0) / 4294967296;
    for (const ucode of [0, 4]) {
      const triangles: ClipCase['triangles'] = [];
      for (let i = 0; i < 300; i++) {
        const q = (): ClipVertex => ({
          pos: [Math.round((rnd() - 0.5) * 1600), Math.round((rnd() - 0.5) * 600 - (i & 1 ? 150 : 0)), Math.round((rnd() - 0.6) * 2400)],
          rgba: [Math.round(rnd() * 255), Math.round(rnd() * 255), Math.round(rnd() * 255), 255],
        });
        triangles.push([q(), q(), q()]);
      }
      const c: ClipCase = { ucode, proj: p.proj, perspNorm: p.perspNorm, width: 320, height: 240, triangles };
      const drawn = runClipCase(machine, c);
      const m = mtxFixed(p.proj);
      let both = 0;
      let only = 0;
      let sum = 0;
      let max = 0;
      let clipped = 0;
      let wholeSum = 0;
      let wholeBoth = 0;
      triangles.forEach((t, ti) => {
        const clip = t.flatMap((q) => {
          const [x, y, z] = q.pos;
          return [x * m[0] + y * m[4] + z * m[8] + m[12], x * m[1] + y * m[5] + z * m[9] + m[13], x * m[2] + y * m[6] + z * m[10] + m[14], x * m[3] + y * m[7] + z * m[11] + m[15]];
        });
        const fan = clipTriangle(clip);
        if (!fan) return;
        clipped++;
        const r = compareClip(c, ti, drawn[ti]);
        both += r.both;
        only += r.onlyUcode + r.onlyModel;
        sum += r.mean * r.both;
        max = Math.max(max, r.max);
        if (clip[3] > 0 && clip[7] > 0 && clip[11] > 0) {
          const w = compareClip(c, ti, drawn[ti], 3, true);
          wholeSum += w.mean * w.both;
          wholeBoth += w.both;
        }
      });
      console.log(`clipper, microcode ${ucode}: ${clipped} of ${triangles.length} triangles clipped; ${both} sample points, ${only} on one side only; shade mean ${(sum / both).toFixed(3)} max ${max.toFixed(2)}; one plane over the triangle instead: mean ${(wholeSum / wholeBoth).toFixed(2)}`);
      expect(clipped).toBeGreaterThan(200);
      expect(both).toBeGreaterThan(200_000);
      // The same pixels: what differs is the edge (the RDP decoder gets a corner's x from the edge slopes).
      expect(only / both).toBeLessThan(0.01);
      // The microcode keeps whole bytes at each cut and has a 16-bit cut position: half a unit in the mean.
      expect(sum / both).toBeLessThan(0.6);
      expect(max).toBeLessThan(10);
      // Without the clipper the same triangles are 5 units off in the mean.
      expect(wholeSum / wholeBoth).toBeGreaterThan(3);
    }
  });
});

// ---- every model display list of a ROM ------------------------------------------------------------------
const MODEL_FORMATS = new Set(['model', 'modelasset', 'levelmodels', 'attachmodel', 'swarmmodel']);

async function sweep(v: VersionId, lights: SweepLights, o: { integerView?: boolean; bs?: boolean } = {}): Promise<{ total: CompareResult; failures: string[]; lists: number }> {
  const ex = await explorer(v);
  const machine = await machineFor(v);
  const total = emptyCompare();
  const failures: string[] = [];
  let lists = 0;
  for (const a of ex.assets.values()) {
    if (!MODEL_FORMATS.has(a.format ?? '')) continue;
    try {
      for (const run of await recordRuns(ex, a)) {
        for (const part of run.parts) {
          const r = replayRun(machine, run, part, SWEEP_LIGHTS[lights], { bs: o.bs });
          mergeCompare(total, compareReplay(r.result, r.lights, r.variant, { label: `${a.id} ${part.kind}`, integerView: o.integerView }));
          lists += part.lists.length;
        }
      }
    } catch (e) {
      failures.push(`${a.id}: ${(e as Error).message}`);
    }
  }
  return { total, failures, lists };
}

const report = (name: string, c: CompareResult, lists: number) =>
  console.log(
    `${name}: ${lists} display lists, ${c.vertices} vertex loads, ${c.trianglesDrawn} of ${c.trianglesKept} triangles drawn by the microcode\n` +
      `  vertex buffer vs viewer: shade ${c.shade}\n                           s, t  ${c.st}\n                           pos   ${c.position}\n` +
      `  RDP vs vertex buffer:    shade ${c.rdpShade}\n  RDP vs viewer:           shade ${c.triShade}\n                           s, t  ${c.triSt}`,
  );

for (const v of ['us', 'eu', 'debug'] as VersionId[]) {
  describe.skipIf(!hasWasm() || !hasRom(v))(`every model display list on the game's microcode (${v})`, () => {
    it('ambient and directional light: the viewer computes what the microcode does, to the last bit of every shade colour', async () => {
      const { total: c, failures, lists } = await sweep(v, 'test');
      report(`${v}, lights "test"`, c, lists);
      expect(failures).toEqual([]);
      expect(c.vertices).toBeGreaterThan(250_000);
      // The microcode truncates its bytes, so 0.5 is "the same byte". Its VMULF rounds where the rules
      // multiply exactly, which moves a value that is a hair from a whole number to the other side.
      expect(c.shade.max).toBeLessThan(0.52);
      expect(c.alpha.max).toBe(0);
      expect(c.st.max).toBeLessThanOrEqual(1 + 1e-6);
      expect(c.position.within(1)).toBeGreaterThan(0.999);
      expect(c.position.max).toBeLessThan(8);
      // Triangles: every one the interpreter drops, the microcode drops; nearly all the others it draws
      // (the rest have no area in the replay's projection).
      expect(c.drawnNotKept).toBe(0);
      expect(c.unmatchedRdp).toBe(0);
      expect(c.keptNotDrawn / c.trianglesKept).toBeLessThan(0.002);
      expect(c.tri2SecondFirst).toBe(c.tri2);
      expect(c.tri4InOrder).toBe(c.tri4);
      // The lighting state never changes between a vertex load and its triangles, and nothing is flat shaded.
      expect(c.stateSkew).toBe(0);
      expect(c.flatCorners).toBe(0);
      // The set commands the microcode sends to the RDP leave it, at every triangle, in the state of
      // the interpreter's material: other modes (the render mode tables on segment 8), combiner, the
      // four colours, textured or not, the tile and the mip level count.
      expect(c.rdpState).toEqual({});
      // The RDP triangles say what the vertex buffer says, and so what the viewer computes.
      expect(c.rdpShade.max).toBeLessThan(0.25);
      expect(c.rdpPosition.max).toBeLessThan(1);
      expect(c.triShade.max).toBeLessThan(0.75);
      expect(c.triSt.within(2)).toBeGreaterThan(0.999);
    });

    it('point lights and the BS microcodes', async () => {
      // Distances between whole view-space coordinates, as the microcode takes them.
      const exact = await sweep(v, 'points', { integerView: true });
      report(`${v}, lights "points", integer view space`, exact.total, exact.lists);
      expect(exact.failures).toEqual([]);
      expect(exact.total.shade.max).toBeLessThan(1.5);
      // What the renderer does (exact positions): the difference is the microcode's rounding near a light.
      const smooth = await sweep(v, 'points');
      report(`${v}, lights "points"`, smooth.total, smooth.lists);
      expect(smooth.total.shade.within(2)).toBeGreaterThan(0.99);
      const bs = await sweep(v, 'points', { integerView: true, bs: true });
      expect(bs.failures).toEqual([]);
      expect(bs.total.shade.max).toBeLessThan(1.5);
    });
  });
}
