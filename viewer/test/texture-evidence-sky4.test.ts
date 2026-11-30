// The sky-set-4 blocks (src/formats/texture/evidence/sky4.ts): the 144 files after faces 0 and 1 of sky set 4.
// Unit tests on synthetic tiles, then every local ROM: the module's palette and overlap checks, the structure test
// against the other readings of the same bytes with the decided sky faces as controls, and what the index decides.
// Holds no game data: ids, counts and reading names only.

import { describe, expect, it } from 'vitest';
import { FMT, interleave, SIZ } from '../src/n64/texels.ts';
import { decodeTexture, type Image } from '../src/formats/texture/decode.ts';
import { describeInfo, paddedRow, textureIndex, type TexInfo } from '../src/formats/texture/texinfo.ts';
import { ci8PaletteFits, rgba16Opaque, sky4Blocks, sky4Overlap, sky4Structure, SKY4_TILES } from '../src/formats/texture/evidence/sky4.ts';
import { levelDataTables } from '../src/formats/leveldata/datatables.ts';
import type { Explorer } from '../src/core/explorer.ts';
import { ALL, explorer, hasRom } from './roms.ts';

/** A CI8 32x32 tile file: texels (stored interleaved) then a 256-entry RGBA16 palette with `colours` entries. */
function tileFile(texel: (x: number, y: number) => number, colours: number): Uint8Array {
  const t = new Uint8Array(32 * 32);
  for (let y = 0; y < 32; y++) for (let x = 0; x < 32; x++) t[y * 32 + x] = texel(x, y);
  const b = new Uint8Array(0x600);
  b.set(interleave(t, SIZ.b8, 32, 32), 0);
  for (let e = 0; e < colours; e++) {
    // Grey level e: 5-bit channels, alpha bit set.
    const g = Math.min(31, e);
    const v = (g << 11) | (g << 6) | (g << 1) | 1;
    b[0x400 + e * 2] = v >> 8;
    b[0x400 + e * 2 + 1] = v & 255;
  }
  return b;
}

describe('sky4 checks on synthetic tiles', () => {
  it('checks the RGBA16 alpha bit of every non-zero palette entry', () => {
    expect(rgba16Opaque(tileFile((x) => x % 20, 20))).toBe(true);
    const b = tileFile((x) => x % 20, 20);
    b[0x400 + 5 * 2 + 1] &= ~1;
    expect(rgba16Opaque(b)).toBe(false);
  });

  it('accepts a palette whose non-zero entries are exactly the indices used', () => {
    expect(ci8PaletteFits(tileFile((x) => x % 20, 20))).toBe(true);
    // An unused non-zero entry, or a used zero entry, fails.
    expect(ci8PaletteFits(tileFile((x) => x % 20, 21))).toBe(false);
    expect(ci8PaletteFits(tileFile((x) => x % 20, 19))).toBe(false);
  });

  it('finds the 2-texel overlap of a 30-texel tile grid, and only at that pitch', () => {
    // One picture cut into 6 x 12 tiles of 30x30 texels, each stored 32x32 (index = col * 12 + row).
    const pic = (X: number, Y: number) => (X * 7 + Y * 11) % 30;
    const grid = (pitch: number) =>
      Array.from({ length: SKY4_TILES }, (_, k) => tileFile((x, y) => pic(Math.floor(k / 12) * pitch + x, (k % 12) * pitch + y), 30));
    const ok = sky4Overlap(grid(30));
    expect(ok.pairs).toEqual({ h: 60, v: 66 });
    expect(ok.hMin).toBe(1);
    expect(ok.vMin).toBe(1);
    const off = sky4Overlap(grid(32));
    expect(off.hMin).toBeLessThan(0.9);
    expect(off.vMin).toBeLessThan(0.9);
  });
});

// ---- the structure test on the ROMs -------------------------------------------------------------------------

const ci = (siz: number, w: number, h: number, interleaved: boolean): TexInfo => ({
  fmt: FMT.CI, siz, w, h, frames: 1, mips: 1, layout: 'plain', stride: paddedRow(siz, w), interleaved, tlut: 'rgba16',
});
/** Row-major shapes of n texels, 16 to 256 wide, at least 4 rows. */
const shapes = (n: number) => [16, 32, 64, 128, 256].filter((w) => n % w === 0 && n / w >= 4).map((w) => [w, n / w]);
interface Cand {
  name: string;
  of(size: number): TexInfo;
}
/** The readings of a sky face (each file by its own size: CI8 0xA00 or CI4 0x420): every shape of 2048 texels. */
const FACE_CANDS: Cand[] = [true, false].flatMap((il) =>
  shapes(2048).map(([w, h]) => ({ name: `${w}x${h}${il ? '' : ' linear'}`, of: (size: number) => ci(size === 0xa00 ? SIZ.b8 : SIZ.b4, w, h, il) })),
);
/** The readings of a block file: CI8 (1024 texels, palette at 0x400) or CI4 (2048 texels, 16 colours at 0x400). */
const BLOCK_CANDS: Cand[] = [true, false].flatMap((il) => [
  ...shapes(1024).map(([w, h]) => ({ name: `CI8 ${w}x${h}${il ? '' : ' linear'}`, of: () => ci(SIZ.b8, w, h, il) })),
  ...shapes(2048).map(([w, h]) => ({ name: `CI4 ${w}x${h}${il ? '' : ' linear'}`, of: () => ci(SIZ.b4, w, h, il) })),
]);

const colDiff = (a: Image, xa: number, b: Image, xb: number): number => {
  let s = 0;
  for (let y = 0; y < a.h; y++) {
    const p = (y * a.w + xa) * 4, q = (y * b.w + xb) * 4;
    s += Math.abs(a.rgba[p] - b.rgba[q]) + Math.abs(a.rgba[p + 1] - b.rgba[q + 1]) + Math.abs(a.rgba[p + 2] - b.rgba[q + 2]);
  }
  return s / a.h;
};
const median = (xs: number[]) => [...xs].sort((a, b) => a - b)[Math.floor(xs.length / 2)];

/**
 * Left-right seams of a 6 x 12 grid (tile k and k + 12) under each reading: the mean |dRGB| between column
 * w - 1 - k of the left tile and column j of the right one (k 0-3, j 0-1), with the one alignment per grid and
 * reading whose median over the grid is lowest. Also says whether each pair joins two CI8 files.
 */
function seams(ex: Explorer, first: number, cands: Cand[]): { ci8: boolean; cost: number[] }[] {
  const files = Array.from({ length: SKY4_TILES }, (_, k) => ex.unpacked(`tex/${first + k}`));
  const pairs: [number, number][] = [];
  for (let c = 0; c < 5; c++) for (let r = 0; r < 12; r++) pairs.push([c * 12 + r, (c + 1) * 12 + r]);
  const costs = cands.map((cand) => {
    const img = files.map((b) => decodeTexture(b, cand.of(b.length)).frames[0]);
    let best: number[] | undefined;
    let bestMedian = Infinity;
    for (let k = 0; k <= 3; k++)
      for (let j = 0; j <= 1; j++) {
        const c = pairs.map(([a, b]) => colDiff(img[a], img[a].w - 1 - k, img[b], j));
        const m = median(c);
        if (m < bestMedian) [best, bestMedian] = [c, m];
      }
    return best!;
  });
  return pairs.map(([a, b], i) => ({ ci8: files[a].length === 0xa00 && files[b].length === 0xa00, cost: costs.map((c) => c[i]) }));
}

/** Ties: within this many RGB units (sum of three channels) of the reading under test. */
const EPS = 0.5;
/**
 * The decision rule: a reading decides a seam when it beats every other reading by at least MARGIN RGB units and
 * RATIO times (a cost below 0.25 counts as 0.25). The blocks' weakest seam is won by 4.0 units and 9.3 times.
 */
const MARGIN = 4;
const RATIO = 9;
const decides = (cost: number[]): number => {
  const order = cost.map((c, i) => ({ c, i })).sort((a, b) => a.c - b.c);
  const [best, next] = order;
  return next.c - best.c >= MARGIN && next.c / Math.max(best.c, 0.25) >= RATIO ? best.i : -1;
};

for (const v of ALL) {
  describe.skipIf(!hasRom(v))(`sky4 blocks (${v})`, () => {
    it('finds the two blocks and passes the palette and overlap checks', async () => {
      const ex = await explorer(v);
      const idx = textureIndex(ex);
      const sizes = new Map([...idx.entries.values()].map((e) => [e.index, e.size]));
      const blocks = sky4Blocks(ex, sizes)!;
      expect(blocks.map((b) => b.face)).toEqual([0, 1]);
      const sets = levelDataTables(ex).skyTextureSets!;
      for (const b of blocks) expect(b.first).toBe(sets[b.set][b.face] + 72);
      if (v === 'us') expect(blocks.map((b) => b.first)).toEqual([0x14c3, 0x1553]);
      // The RGBA16 alpha-bit check on the controls, the CI8 sky faces (palette at 0x800, drawn with G_TT_RGBA16): all
      // of them pass in US, EU and debug; in ECTS 5 faces have a few transparent entries (bit 0 clear).
      let faces = 0, opaque = 0;
      for (const set of idx.skySets!)
        for (const first of set)
          for (let k = 0; k < 72; k++) {
            const f = ex.unpacked(`tex/${first + k}`);
            if (f.length !== 0xa00) continue;
            faces++;
            opaque += +rgba16Opaque(f, 0x800);
          }
      expect(faces).toBeGreaterThan(500);
      if (v === 'ects') expect(faces - opaque).toBeLessThanOrEqual(5);
      else expect(opaque).toBe(faces);
      const s = sky4Structure(ex, sizes)!;
      expect(s.ok).toBe(true);
      for (const b of s.blocks) {
        expect(b.paletteFits).toBe(72);
        expect(b.opaque).toBe(72);
        expect(b.overlap.hEqual).toBeGreaterThan(0.99);
        expect(b.overlap.vEqual).toBeGreaterThan(0.99);
      }
    });

    it('CI8 32x32 is the only reading that joins the left-right seams; the sky faces are the controls', { timeout: 120_000 }, async () => {
      const ex = await explorer(v);
      const idx = textureIndex(ex);
      const sizes = new Map([...idx.entries.values()].map((e) => [e.index, e.size]));
      // Controls: every face of every set, decided by the sky tables as CI8 or CI4 64x32.
      const truth = FACE_CANDS.findIndex((c) => c.name === '64x32');
      // n: seams; err: a wrong reading below the true one (by more than EPS); wrong: the rule decides a wrong
      // reading; right: the rule decides the true one.
      const tally = { ci8: { n: 0, err: 0, wrong: 0, right: 0 }, other: { n: 0, err: 0, wrong: 0, right: 0 } };
      for (const set of idx.skySets!)
        for (const first of set) {
          for (let k = 0; k < 72; k++) expect(describeInfo(idx.entries.get(first + k)!.info)).toMatch(/^CI[48] 64x32$/);
          for (const p of seams(ex, first, FACE_CANDS)) {
            const t = tally[p.ci8 ? 'ci8' : 'other'];
            t.n++;
            if (p.cost.some((c, i) => i !== truth && c < p.cost[truth] - EPS)) t.err++;
            const d = decides(p.cost);
            if (d === truth) t.right++;
            else if (d >= 0) t.wrong++;
          }
        }
      console.log(`sky4 controls (${v}): ${JSON.stringify(tally)}`);
      // The rule never decides a wrong reading on any control seam.
      expect(tally.ci8.n).toBeGreaterThan(400);
      expect(tally.ci8.wrong + tally.other.wrong).toBe(0);
      // A wrong reading below the true one at all: rare (flat or noisy seams), and the rule decides none of them.
      expect((tally.ci8.err + tally.other.err) / (tally.ci8.n + tally.other.n)).toBeLessThan(0.02);
      // The blocks (all CI8): the rule decides CI8 32x32 on every seam.
      const win = BLOCK_CANDS.findIndex((c) => c.name === 'CI8 32x32');
      for (const b of sky4Blocks(ex, sizes)!) {
        const ps = seams(ex, b.first, BLOCK_CANDS);
        expect(ps).toHaveLength(60);
        expect(ps.filter((p) => decides(p.cost) === win)).toHaveLength(60);
      }
    });

    it('decides the 144 files as CI8 32x32 by structure, counted only with a load proof (US, debug)', async () => {
      const ex = await explorer(v);
      const idx = textureIndex(ex);
      const sizes = new Map([...idx.entries.values()].map((e) => [e.index, e.size]));
      let n = 0;
      for (const b of sky4Blocks(ex, sizes)!)
        for (let k = 0; k < 72; k++) {
          const e = idx.entries.get(b.first + k)!;
          expect(e.guess).toBe(false);
          expect(e.decidedBy).toBe('structure');
          expect(describeInfo(e.info)).toBe('CI8 32x32');
          expect(e.info.interleaved).toBe(true);
          expect(e.info.tlut).toBe('rgba16');
          if (v === 'us') {
            // Two proofs: this module's (the sky code and the sky4 trace) and the load census (no call site gives the id).
            expect(e.load?.map((s) => `${s.by}:${s.status}`).sort()).toEqual(['census:never-loaded', 'sky4:never-loaded']);
            expect(e.uncounted).toBeUndefined();
            expect(e.unused).toBeTruthy();
          } else if (v === 'debug' && ![0x1500, 0x1506, 0x1580].includes(e.index)) {
            // The debug census proves the same: its sky preload never runs (protocensus.ts skyPreload). Three ids
            // of the blocks are also the value of a .data word, and the prototype census counts every such word
            // as loadable, so those three stay uncounted.
            expect(e.load?.map((s) => `${s.by}:${s.status}`)).toEqual(['census:never-loaded']);
            expect(e.uncounted).toBeUndefined();
          } else expect(e.uncounted).toBeDefined(); // EU has no census; the ECTS preload loads the blocks
          n++;
        }
      expect(n).toBe(144);
      expect(idx.stats.structure).toBeGreaterThanOrEqual(144);
      // Spot checks: first and last of each US block decode with every byte read.
      if (v === 'us')
        for (const id of [0x14c3, 0x150a, 0x1553, 0x159a]) {
          const d = await ex.decode(`tex/${id}`);
          expect(d.covered?.reduce((s, r) => s + r.end - r.start, 0)).toBe(0x600);
        }
    });
  });
}
