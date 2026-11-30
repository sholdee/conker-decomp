import { createHash } from 'node:crypto';
import { existsSync, readFileSync } from 'node:fs';
import { resolve } from 'node:path';
import { describe, expect, it } from 'vitest';
import { mergeRanges, rangeBytes } from '../src/core/bytes.ts';
import { buildBoneMatrices, QUARTER_SINE, type Bone } from '../src/formats/anim/eval.ts';
import { sampleClipTRS } from '../src/formats/anim/export.ts';
import { parseAnimHeader } from '../src/formats/anim/header.ts';
import type { AnimClipValue, AnimTableValue } from '../src/formats/anim/index.ts';
import { INSTANCE_MODELS, bank09Id, instanceModelId, instanceModels, usBank09Id } from '../src/formats/anim/instance.ts';
import { attachSkeleton, characterSkeleton } from '../src/formats/anim/skeleton.ts';
import { sineTable } from '../src/formats/anim/sine.ts';
import { decodeAnimTable } from '../src/formats/anim/table.ts';
import { ALL, explorer, hasRom } from './roms.ts';

const FORMATS = ['anim-clip', 'anim-table', 'vertex-morph'];
const BANKS: Record<number, string> = { 0x02: 'anim-clip', 0x0a: 'anim-clip', 0x0f: 'anim-table', 0x13: 'vertex-morph' };
/**
 * The tables whose HitReaction pad +0x21 is not 0 (one byte each). The byte is dead (table.ts, docs/formats/anim.md
 * "Anomalies") and counts as padding.
 */
const PAD21_DEBUG = [0, 1, 2, 3, 4, 59, 117, 128, 130, 136, 144, 150, 152, 156, 157, 159, 160, 176, 177, 178, 180];
const PAD21_TABLES: Record<string, number[]> = { us: [0, 128], eu: [0, 128], debug: PAD21_DEBUG, ects: PAD21_DEBUG };
/** Clips with the early header layout (header.ts parseAnimHeader), as retail [bank 02, character, header entry]. */
const EARLY_CLIPS: Record<string, [number, number][]> = {
  us: [[82, 0]],
  eu: [[82, 0]],
  debug: [[82, 0]],
  ects: [[0, 310], [0, 312], [0, 314], [21, 4], [24, 4], [30, 4], [82, 0]],
};
/** Clips with proven dead bytes (docs/formats/anim.md, "Anomalies"): the raptor clip's frame tails, 2/33/20's 0xC-0xD. */
const DEAD_CLIPS: Record<string, [number, number, string][]> = {
  us: [[83, 37, '8 frames have non-zero bytes past the 59'], [33, 20, 'header bytes 0xC-0xD are not 0']],
  ects: [[83, 43, '8 frames have non-zero bytes past the 59'], [33, 20, 'header bytes 0xC-0xD are not 0']],
};
DEAD_CLIPS.eu = DEAD_CLIPS.us;
DEAD_CLIPS.debug = DEAD_CLIPS.us;

const f32 = (bits: number) => {
  const d = new DataView(new ArrayBuffer(4));
  d.setUint32(0, bits);
  return d.getFloat32(0);
};

for (const v of ALL) {
  describe.skipIf(!hasRom(v))(`anim ${v}`, () => {
    it('claims every asset of retail banks 02, 0A, 0F and 13, and nothing else', async () => {
      const ex = await explorer(v);
      for (const a of ex.assets.values()) {
        if (!a.path) continue;
        const want = typeof a.bank === 'number' ? BANKS[a.bank] : undefined;
        if (want) expect(a.format, a.id).toBe(want);
        else expect(FORMATS, a.id).not.toContain(a.format);
      }
    });

    it('decodes every asset with the expected coverage', { timeout: 240_000 }, async () => {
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
      // Every byte of every clip, table and morph is decoded or proven padding.
      expect(short).toEqual({});
      expect(count['anim-clip']).toBeGreaterThan(v === 'ects' ? 5000 : 6000);
      expect(count['anim-table']).toBeGreaterThan(150);
      expect(count['vertex-morph']).toBe(69);
    });

    it('counts the dead bytes as padding only where they are proven dead', async () => {
      const ex = await explorer(v);
      for (const t of PAD21_TABLES[v]) {
        const d = await ex.decode(ex.retailId([0x0f, t])!);
        const hits = (d.value as AnimTableValue).table.hits;
        expect(hits.filter((h) => h.pad21 !== 0).length, `table ${t}`).toBeGreaterThan(0);
      }
      for (const [c, e, what] of DEAD_CLIPS[v]) {
        const d = await ex.decode(ex.retailId([0x02, c, e])!);
        expect((d.value as AnimClipValue).dead.join('; '), `2/${c}/${e}`).toContain(what);
      }
    });

    it('decodes the early-layout clips whole: step 1, descriptors from 0x8, every stored frame', async () => {
      const ex = await explorer(v);
      const early: string[] = [];
      for (const a of ex.assets.values()) {
        if (a.format !== 'anim-clip' || a.path![2] & 1) continue;
        if (parseAnimHeader(ex.unpacked(a)).layout === 'early') early.push(a.id);
      }
      expect(early.sort()).toEqual(EARLY_CLIPS[v].map(([c, e]) => ex.retailId([0x02, c, e])!).sort());
      for (const [c, e] of EARLY_CLIPS[v]) {
        const d = await ex.decode(ex.retailId([0x02, c, e])!);
        const cv = d.value as AnimClipValue;
        expect(cv.header.layout).toBe('early');
        expect(cv.header.step).toBe(1);
        expect(cv.header.overrun).toBe(0);
        expect(cv.header.frameBytes).toBe(cv.header.frameSize);
        // Every frame the header counts is in the entry (the rest of it is zero fill), and the game would read them all.
        if (cv.header.frameSize) {
          expect(cv.playedFrames, `2/${c}/${e}`).toBe(cv.numFrames);
          expect(cv.storedFrames - cv.numFrames).toBeLessThanOrEqual(1);
        }
        expect(d.warnings?.some((w) => w.startsWith('frames entry'))).toBeFalsy();
        // No anim table of the ROM plays these clips.
        expect(cv.uses).toEqual([]);
      }
    });

    it('finds the quarter sine table in the game code', async () => {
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

    it('pairs each 0A set of the C with a model of the clips\' bone count', async () => {
      const ex = await explorer(v);
      // The prototypes number bank 09 differently (instance.ts BANK09_IDS).
      expect(instanceModelId(ex, 0x83)).toBe({ us: 0x83, eu: 0x83, debug: 0x82, ects: 0x7c }[v]);
      expect(instanceModelId(ex, 0xa3)).toBe({ us: 0xa3, eu: 0xa3, debug: 0xa2, ects: undefined }[v]);
      for (const set of Object.keys(INSTANCE_MODELS)) {
        const models = instanceModels(ex, Number(set));
        const t = ex.retailNode([0x0a, Number(set)]);
        if (!t) continue;
        expect(models, `set ${set}`).toBeDefined();
        const nbs = new Map<number, number>();
        for (let k = 0; k < t.children!.length; k += 2) {
          const n = t.children![k];
          if (!n.empty) nbs.set(ex.rom[n.rom.start + 1] - 1, (nbs.get(ex.rom[n.rom.start + 1] - 1) ?? 0) + 1);
        }
        const common = [...nbs.entries()].sort((x, y) => y[1] - x[1])[0][0];
        for (const m of models!) expect(attachSkeleton(ex, m)?.bones.length, `set ${set} model 0x${m.toString(16)}`).toBe(common);
      }
    });

    it.skipIf(v === 'us' || v === 'eu')('maps bank 09 ids one to one, to files with the same header (instance.ts BANK09_IDS)', async () => {
      const us = await explorer('us');
      const ex = await explorer(v);
      const seen = new Map<number, number>();
      let mapped = 0;
      const differ: number[] = [];
      for (let m = 0; us.retailAsset([0x09, m]); m++) {
        const id = bank09Id(ex, m);
        if (id === undefined) continue;
        mapped++;
        expect(seen.has(id), `ids 0x${m.toString(16)} and 0x${seen.get(id)?.toString(16)} both map to 0x${id.toString(16)}`).toBe(false);
        seen.set(id, m);
        expect(usBank09Id(ex, id)).toBe(m);
        const a = us.unpacked(us.retailAsset([0x09, m])!);
        const b = ex.unpacked(ex.retailAsset([0x09, id])!);
        if (!(a.length === b.length && a.subarray(0, 0x20).every((x, i) => x === b[i]))) differ.push(m);
      }
      console.log(`${v}: ${mapped} bank 09 ids mapped; header differs for ${differ.map((m) => m.toString(16))}`);
      // The pairs whose header differs are changed files paired by bone count (see instance.ts).
      expect(mapped).toBe({ debug: 479, ects: 360 }[v as 'debug' | 'ects']);
      expect(differ.length).toBe({ debug: 3, ects: 4 }[v as 'debug' | 'ects']);
    });

    it('reads the anim table that the player capture uses', async () => {
      const ex = await explorer(v);
      const d = await ex.decode(ex.retailId([0x0f, 0])!);
      const t = (d.value as AnimTableValue).table;
      expect(t.entries.length).toBe({ us: 857, eu: 857, debug: 849, ects: 670 }[v]);
      expect(d.warnings ?? []).toEqual([]);
      // Every entry below 30000 names a header in bank 02 [0]; two of them (entries 569 and 846; ECTS: 569) have an
      // empty frames entry after it.
      const noFrames: number[] = [];
      for (const [i, e] of t.entries.entries()) {
        if (e.asset >= 30000) continue;
        expect(ex.retailAsset([0x02, 0, e.asset]), `entry ${i}`).toBeDefined();
        if (!ex.retailAsset([0x02, 0, e.asset + 1])) noFrames.push(i);
      }
      expect(noFrames).toEqual(v === 'ects' ? [569] : [569, 846]);
    });

    it('exports a clip as JSON and as a glTF animation', async () => {
      const ex = await explorer(v);
      const clip = ex.retailId([0x02, 0, 0])!;
      const files = await ex.export(clip, 'clip-gltf');
      const g = JSON.parse(files[0].data as string);
      expect(g.nodes.length).toBe(28);
      expect(g.animations[0].channels.length).toBe(28 * 3);
      for (const acc of g.accessors) expect(acc.count).toBeGreaterThan(0);
      const j = JSON.parse((await ex.export(clip, 'clip-json'))[0].data as string);
      expect(j.frames.length).toBe(j.numFrames);
      const value = (await ex.decode(clip)).value as AnimClipValue;
      const trs = sampleClipTRS(value, value.skeleton!.bones);
      for (const b of trs.bones) for (let i = 0; i < b.r.length; i += 4) expect(Math.hypot(b.r[i], b.r[i + 1], b.r[i + 2], b.r[i + 3])).toBeCloseTo(1, 5);
    });
  });
}


// The game's own bone matrices: viewer/scripts/anim-capture (tools/dyntrace) logs the inputs of anim_buildBoneMatrices
// (actor_computeBones for bank 02 clips, anim_updateInstance for bank 0A clips) and one hash per matrix it wrote. The
// port must give the same hash for every bone, except in the subtree of a bone with a remap handler (gBoneRemapLists:
// the head turn, run-time code this port does not run); the number of such mismatches is pinned.
interface Capture {
  run: string;
  scenario: string;
  frame: number;
  kind: 'actor' | 'instance';
  index: number;
  type: number;
  baseType: number;
  anim: number;
  prevAnim: number;
  frameRom: number;
  prevFrameRom: number;
  frameBits: number;
  numFramesBits: number;
  prevFrameBits: number;
  prevNumFramesBits: number;
  blendTimer: number;
  flags: number;
  prevFlags: number;
  numParts: number;
  scale: number;
  remap: boolean;
  root: string;
  commands: number[];
  remapBones: number[][];
  modAngle: number;
  rootMotion: [number, number];
  bones: string;
}

/** The first 8 hex digits of the SHA-1 of 12 u32 (big-endian), as scripts/anim-capture/fixture.ts writes them. */
function boneHash(words: ArrayLike<number>): string {
  const b = Buffer.alloc(48);
  for (let i = 0; i < 12; i++) b.writeUInt32BE(words[i] >>> 0, i * 4);
  return createHash('sha1').update(b).digest('hex').slice(0, 8);
}

/** One hash per matrix slot of an EvalResult (rows 0..3, columns 0..2). */
function resultHashes(m: Float32Array, n: number): string[] {
  const w = new Uint32Array(m.buffer, m.byteOffset, m.length);
  const out: string[] = [];
  for (let s = 0; s < n; s++) {
    const words: number[] = [];
    for (let r = 0; r < 4; r++) for (let k = 0; k < 3; k++) words.push(w[s * 16 + r * 4 + k]);
    out.push(boneHash(words));
  }
  return out;
}

const fixture = resolve(import.meta.dirname, 'fixtures/anim-capture.json');
describe.skipIf(!hasRom('us') || !existsSync(fixture))('anim: the game\'s bone matrices (dyntrace capture)', () => {
  it('matches every captured matrix; only the head-turn subtree differs, as often as pinned', { timeout: 120_000 }, async () => {
    const ex = await explorer('us');
    const raw = JSON.parse(readFileSync(fixture, 'utf8'));
    const caps: Capture[] = raw.captures.map((row: unknown[]) => Object.fromEntries(raw.fields.map((f: string, i: number) => [f, row[i]])));
    const sine = sineTable(ex)!;
    // The frames entry of a clip by its ROM address (AnimInstance.frameRom); the header is the entry before it.
    const byRom = new Map<number, string>();
    for (const a of ex.assets.values()) if (a.path?.length === 3 && (a.path[0] === 0x02 || a.path[0] === 0x0a) && a.path[2] & 1) byRom.set(a.rom.start, a.id);
    const tables = new Map<number, ReturnType<typeof decodeAnimTable>['table']>();
    const tableOf = (t: number) => tables.get(t) ?? tables.set(t, decodeAnimTable(ex.unpacked(ex.asset(`t/15/${t}`)!)).table).get(t)!;
    // The clip by its anim id: bank 02 [baseCharacterType] through the model's anim table, or bank 0A [set] [anim * 2].
    const clipOf = (c: Capture, anim: number) =>
      c.kind === 'actor' ? `t/2/${c.baseType}/${tableOf(c.baseType).entries[anim & 0x7fff].asset + 1}` : `t/10/${c.index}/${(anim & 0x7fff) * 2 + 1}`;
    const channel = (id: string, frameRom: number, frameBits: number, nfBits: number, where: string) => {
      // frameRom is 1 for a static clip (no frames); else it must be the frames entry that the anim id names.
      if (frameRom !== 1) expect(byRom.get(frameRom), `${where}: frameRom 0x${frameRom.toString(16)}`).toBe(id);
      const p = id.split('/').map(Number);
      return {
        id,
        h: parseAnimHeader(ex.unpacked(ex.asset(`t/${p[1]}/${p[2]}/${p[3] - 1}`)!)),
        frames: ex.asset(id) ? ex.unpacked(ex.asset(id)!) : new Uint8Array(0),
        numFrames: f32(nfBits),
        frame: f32(frameBits),
      };
    };
    // The bank 09 models an AnimInstance of a set can have: the C's pairs, then every model with the bone count.
    const attach = new Map<number, Bone[]>();
    for (let i = 0; i < (ex.node([9])?.children?.length ?? 0); i++) {
      try {
        const s = attachSkeleton(ex, i);
        if (s) attach.set(i, s.bones);
      } catch {
        // not a model with a bone table
      }
    }
    const paths: Record<string, number> = {};
    const tally = (k: string) => (paths[k] = (paths[k] ?? 0) + 1);
    const mismatched: Record<string, number> = {};
    const instanceModel: Record<number, Set<number>> = {};
    expect(caps.length).toBeGreaterThan(250);
    for (const c of caps) {
      const where = `${c.run} ${c.scenario} frame ${c.frame} ${c.kind} ${c.index} anim ${c.anim}`;
      const ch0 = channel(clipOf(c, c.anim), c.frameRom, c.frameBits, c.numFramesBits, where);
      expect(ch0.h.flags, where).toBe(c.flags);
      const blend = c.blendTimer > 0;
      const prev = blend ? channel(clipOf(c, c.prevAnim), c.prevFrameRom, c.prevFrameBits, c.prevNumFramesBits, `${where} (previous)`) : undefined;
      if (prev) expect(prev.h.flags, where).toBe(c.prevFlags);
      const root = new Array(16).fill(0);
      for (let k = 0; k < 12; k++) root[(k / 3 | 0) * 4 + (k % 3)] = f32(parseInt(c.root.slice(k * 8, k * 8 + 8), 16));
      root[15] = 1;
      const want = c.bones.match(/.{8}/g)!;
      expect(want.length, where).toBe(c.numParts);
      const run = (bones: Bone[]) =>
        buildBoneMatrices(ch0, bones, {
          previous: prev,
          blendTimer: c.blendTimer,
          root,
          scale: c.kind === 'actor' ? c.scale : 0,
          commands: c.kind === 'actor' ? [...c.commands, 0x1000] : [0x1000],
          sine,
        });
      let bones: Bone[];
      let res: ReturnType<typeof buildBoneMatrices>;
      if (c.kind === 'actor') {
        bones = characterSkeleton(ex, c.type)!.bones.slice(0, c.numParts);
        res = run(bones);
      } else {
        // Nothing in the capture names the model: take the candidate (with numParts bones) whose matrices all match.
        const sets = instanceModels(ex, c.index) ?? [];
        const cands = [...sets, ...[...attach.keys()].filter((m) => !sets.includes(m))].filter((m) => attach.get(m)!.length === c.numParts);
        const hit = cands.find((m) => resultHashes(run(attach.get(m)!).matrices, c.numParts).every((h, s) => h === want[s]));
        expect(hit, `${where}: no bank 09 model with ${c.numParts} bones gives the captured matrices`).toBeDefined();
        (instanceModel[c.index] ??= new Set()).add(hit!);
        bones = attach.get(hit!)!;
        res = run(bones);
      }
      const got = resultHashes(res.matrices, c.numParts);
      // Bones under a remap handler: the handler's bone and everything below it (records are parent-first).
      const handled = new Set<number>(c.remapBones.map((x) => x[0]));
      for (const b of bones.slice(1)) if (handled.has(b.parent)) handled.add(b.matrix);
      const diff: number[] = [];
      for (let s = 0; s < c.numParts; s++) {
        if (got[s] === want[s]) continue;
        expect(handled.has(s), `${where}: matrix ${s} differs (not under a remap handler)`).toBe(true);
        diff.push(s);
      }
      if (diff.length) {
        const k = `${c.kind === 'actor' ? `type ${c.type}` : `set ${c.index}`} (remap ${c.remapBones.map((x) => `${x[0]}:${x[1]}`).join(' ')}): matrices ${diff[0]}-${diff[diff.length - 1]}`;
        expect(diff.length, k).toBe(diff[diff.length - 1] - diff[0] + 1);
        mismatched[k] = (mismatched[k] ?? 0) + 1;
      }
      // The globals the call leaves for actor_computeBones: gAnimModAngle and the root motion (gAnimRootMotion/8).
      const last = blend ? prev!.h : ch0.h;
      // gAnimModAngle is 0 after a call without flag 0x20; gAnimRootMotionEnd is 0 without flag 0x40 (gAnimRootMotion keeps its
      // last value then, so only the end is compared).
      expect(res.modAngle, `${where}: gAnimModAngle`).toBe(c.modAngle);
      if (c.kind === 'actor' && c.flags & 0x40) expect([res.rootMotion?.value, res.rootMotion?.end], `${where}: root motion`).toEqual(c.rootMotion);
      else if (c.kind === 'actor') expect(c.rootMotion[1], `${where}: gAnimRootMotionEnd`).toBe(0);
      // Which evaluator paths the captures went through.
      const quat = !blend && (c.flags & 0x10) !== 0;
      tally(c.kind);
      tally(blend ? 'blend' : quat ? 'quaternion lerp (0x10)' : 'single pose');
      if (c.flags & 0x80 || (blend && c.prevFlags & 0x80)) tally('translations (0x80)');
      if (blend && c.flags & 0x80 && c.prevFlags & 0x80) tally('blended translations (func_150A8538)');
      if (last.flags & 0x20) tally('end turn (0x20)');
      if (c.flags & 0x40) tally('root motion (0x40)');
      if (quat && c.flags & 0x40) tally('0x10 root motion re-weighting');
      if (c.commands.some((v, i) => i % 2 === 1 && v !== 0)) tally('bone commands');
      if (c.kind === 'actor' && c.scale) tally('height scale');
    }
    // Captures with a difference, by model and the matrices that differ: only the subtree of the handler's bone (the
    // head, 12, of Conker's models; bone 4 of MODEL_SHC_SOLDIER and bone 5 of MODEL_RAPTOR_RED, value 2). The subtree of
    // Conker's bone 7 (remap value 1, the arm) matches in every capture.
    expect(mismatched).toEqual({
      'type 0 (remap 7:1 12:1): matrices 12-15': 18,
      'type 4 (remap 7:1 12:1): matrices 12-15': 1,
      'type 88 (remap 4:2): matrices 4-15': 6,
      'type 165 (remap 5:2): matrices 5-7': 5,
    });
    for (const k of ['actor', 'instance', 'single pose', 'blend', 'quaternion lerp (0x10)', 'translations (0x80)', 'blended translations (func_150A8538)', 'end turn (0x20)', 'root motion (0x40)', '0x10 root motion re-weighting', 'bone commands'])
      expect(paths[k] ?? 0, k).toBeGreaterThan(0);
    console.log('anim capture paths', paths, 'instance models', Object.fromEntries(Object.entries(instanceModel).map(([k, v]) => [k, [...v].map((m) => `0x${m.toString(16)}`)])));
  });
});
