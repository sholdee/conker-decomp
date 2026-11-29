import { existsSync, readFileSync } from 'node:fs';
import { resolve } from 'node:path';
import { describe, expect, it } from 'vitest';
import { mergeRanges, rangeBytes } from '../src/core/bytes.ts';
import { buildBoneMatrices, QUARTER_SINE, type Bone } from '../src/formats/anim/eval.ts';
import { sampleClipTRS } from '../src/formats/anim/export.ts';
import { parseAnimHeader } from '../src/formats/anim/header.ts';
import type { AnimClipValue, AnimTableValue } from '../src/formats/anim/index.ts';
import { INSTANCE_MODELS, instanceModels, instanceModelShift } from '../src/formats/anim/instance.ts';
import { attachSkeleton, characterSkeleton } from '../src/formats/anim/skeleton.ts';
import { sineTable } from '../src/formats/anim/sine.ts';
import { decodeAnimTable } from '../src/formats/anim/table.ts';
import { ALL, explorer, hasRom } from './roms.ts';

const FORMATS = ['anim-clip', 'anim-table', 'vertex-morph'];
const BANKS: Record<number, string> = { 0x02: 'anim-clip', 0x0a: 'anim-clip', 0x0f: 'anim-table', 0x13: 'vertex-morph' };
/** Bytes the decoder cannot claim (docs/formats/anim.md, "Anomalies"): the game never reads them either. */
const UNCOVERED: Record<string, number> = { 't/2/82/1': 450, 't/2/83/37': 16 };

const f32 = (bits: number) => {
  const d = new DataView(new ArrayBuffer(4));
  d.setUint32(0, bits);
  return d.getFloat32(0);
};

for (const v of ALL) {
  describe.skipIf(!hasRom(v))(`anim ${v}`, () => {
    it(v === 'ects' ? 'claims nothing in the unmapped ECTS banks' : 'claims every asset of banks 02, 0A, 0F and 13', async () => {
      const ex = await explorer(v);
      for (const a of ex.assets.values()) {
        if (!a.path) continue;
        if (v === 'ects') expect(FORMATS).not.toContain(a.format);
        else if (BANKS[a.path[0]]) expect(a.format, a.id).toBe(BANKS[a.path[0]]);
      }
    });

    it.skipIf(v === 'ects')('decodes every asset with the expected coverage', { timeout: 240_000 }, async () => {
      const ex = await explorer(v);
      const short: Record<string, number> = {};
      const count: Record<string, number> = {};
      for (const a of ex.assets.values()) {
        if (!FORMATS.includes(a.format)) continue;
        count[a.format] = (count[a.format] ?? 0) + 1;
        const len = ex.unpacked(a).length;
        const d = await ex.decode(a);
        const c = rangeBytes(mergeRanges([...d.covered, ...(d.padding ?? [])].map((r) => ({ start: Math.max(0, r.start), end: Math.min(len, r.end) }))));
        if (c < len) short[a.id] = len - c;
      }
      expect(short).toEqual(UNCOVERED);
      expect(count['anim-clip']).toBeGreaterThan(6000);
      expect(count['anim-table']).toBeGreaterThan(150);
      expect(count['vertex-morph']).toBe(69);
    });

    it.skipIf(v === 'ects')('finds the quarter sine table in the game code', async () => {
      const ex = await explorer(v);
      const t = sineTable(ex)!;
      expect(t).not.toBeNull();
      let diff = 0;
      for (let i = 0; i <= 512; i++) {
        expect(Math.abs(t[i] - QUARTER_SINE[i])).toBeLessThan(1.5e-6);
        if (t[i] !== QUARTER_SINE[i]) diff++;
      }
      expect(diff).toBe(12);
    });

    it.skipIf(v === 'ects')('pairs each 0A set of the C with a model of the clips\' bone count', async () => {
      const ex = await explorer(v);
      expect(instanceModelShift(ex)).toBe(v === 'debug' ? -1 : 0);
      for (const set of Object.keys(INSTANCE_MODELS)) {
        const models = instanceModels(ex, Number(set))!;
        const t = ex.node([0x0a, Number(set)])!;
        const nbs = new Map<number, number>();
        for (let k = 0; k < t.children!.length; k += 2) {
          const n = t.children![k];
          if (!n.empty) nbs.set(ex.rom[n.rom.start + 1] - 1, (nbs.get(ex.rom[n.rom.start + 1] - 1) ?? 0) + 1);
        }
        const common = [...nbs.entries()].sort((x, y) => y[1] - x[1])[0][0];
        for (const m of models) expect(attachSkeleton(ex, m)?.bones.length, `set ${set} model 0x${m.toString(16)}`).toBe(common);
      }
    });

    it.skipIf(v === 'ects')('reads the anim table that the player capture uses', async () => {
      const ex = await explorer(v);
      const d = await ex.decode('t/15/0');
      const t = (d.value as AnimTableValue).table;
      expect(t.entries.length).toBeGreaterThan(800);
      expect(d.warnings ?? []).toEqual(['hit 7: HitReaction pad +0x21 is not 0']);
      // Every entry below 30000 names a header in bank 02 [0]; two of them (entries 569 and 846) have an empty frames
      // entry after it.
      const noFrames: number[] = [];
      for (const [i, e] of t.entries.entries()) {
        if (e.asset >= 30000) continue;
        expect(ex.asset(`t/2/0/${e.asset}`), `entry ${i}`).toBeDefined();
        if (!ex.asset(`t/2/0/${e.asset + 1}`)) noFrames.push(i);
      }
      expect(noFrames).toEqual([569, 846]);
    });

    it.skipIf(v === 'ects')('exports a clip as JSON and as a glTF animation', async () => {
      const ex = await explorer(v);
      const files = await ex.export('t/2/0/0', 'clip-gltf');
      const g = JSON.parse(files[0].data as string);
      expect(g.nodes.length).toBe(28);
      expect(g.animations[0].channels.length).toBe(28 * 3);
      for (const acc of g.accessors) expect(acc.count).toBeGreaterThan(0);
      const j = JSON.parse((await ex.export('t/2/0/0', 'clip-json'))[0].data as string);
      expect(j.frames.length).toBe(j.numFrames);
      const value = (await ex.decode('t/2/0/0')).value as AnimClipValue;
      const trs = sampleClipTRS(value, value.skeleton!.bones);
      for (const b of trs.bones) for (let i = 0; i < b.r.length; i += 4) expect(Math.hypot(b.r[i], b.r[i + 1], b.r[i + 2], b.r[i + 3])).toBeCloseTo(1, 5);
    });
  });
}

// The game's own bone matrices: viewer/scripts/anim-capture (tools/dyntrace) logs the player's inputs to
// anim_buildBoneMatrices and the matrices it wrote. The port must match them bit for bit, except in the subtree of a
// bone with a remap handler (gBoneRemapLists: the head turn and the like, run-time code this port does not run).
const fixture = resolve(import.meta.dirname, 'fixtures/anim-capture.json');
describe.skipIf(!hasRom('us') || !existsSync(fixture))('anim: the game\'s bone matrices (dyntrace capture)', () => {
  it('matches every captured matrix outside the remap-handler subtrees', async () => {
    const ex = await explorer('us');
    const cap = JSON.parse(readFileSync(fixture, 'utf8'));
    const sine = sineTable(ex)!;
    const table = decodeAnimTable(ex.unpacked(ex.asset('t/15/0')!)).table;
    const channel = (base: number, anim: number, frameBits: number, nfBits: number) => {
      const asset = table.entries[anim & 0x7fff].asset;
      return {
        h: parseAnimHeader(ex.unpacked(ex.asset(`t/2/${base}/${asset}`)!)),
        frames: ex.unpacked(ex.asset(`t/2/${base}/${asset + 1}`)!),
        numFrames: f32(nfBits),
        frame: f32(frameBits),
      };
    };
    let exact = 0;
    let blends = 0;
    expect(cap.captures.length).toBeGreaterThan(20);
    for (const c of cap.captures) {
      const bones: Bone[] = characterSkeleton(ex, c.type)!.bones.slice(0, c.numParts);
      const root = new Array(16).fill(0);
      for (let r = 0; r < 4; r++) for (let k = 0; k < 3; k++) root[r * 4 + k] = f32(c.root[r * 3 + k]);
      root[15] = 1;
      const res = buildBoneMatrices(channel(c.baseType, c.anim, c.frameBits, c.numFramesBits), bones, {
        previous: c.blendTimer > 0 ? channel(c.baseType, c.prevAnim, c.prevFrameBits, c.prevNumFramesBits) : undefined,
        blendTimer: c.blendTimer,
        root,
        scale: c.scale,
        commands: [...c.commands, 0x1000],
        sine,
      });
      // Bones under a remap handler: the handler's bone and everything below it.
      const skip = new Set<number>(c.remapBones.map((x: number[]) => x[0]));
      for (const b of bones) if (skip.has(b.parent)) skip.add(b.matrix);
      for (const b of bones) {
        if (skip.has(b.matrix)) continue;
        for (let r = 0; r < 4; r++)
          for (let k = 0; k < 3; k++) expect(res.matrices[b.matrix * 16 + r * 4 + k], `frame ${c.frame} bone ${b.matrix} [${r}][${k}]`).toBe(f32(c.matrices[(b.matrix * 4 + r) * 3 + k]));
      }
      exact++;
      if (c.blendTimer > 0) blends++;
    }
    expect(exact).toBe(cap.captures.length);
    expect(blends).toBeGreaterThan(0);
  });
});
