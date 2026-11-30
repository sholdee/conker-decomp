// The mip-chain evidence module (src/formats/texture/evidence/mipchain.ts): the layout helpers against texinfo.ts, the
// rule on synthetic chains, then on every local ROM the controls (every decided chain texture must be read as the
// game reads it or abstained on; no decided plain texture of the package's sizes may be read as a chain), the
// derived MIP_CHAIN_READINGS and the index entries they make. Holds no game data: ids, sizes and format numbers only.

import { describe, expect, it } from 'vitest';
import { FMT, SIZ, decodePalette } from '../src/n64/texels.ts';
import { EVIDENCE_RANKS, WEAK_KINDS, describeInfo, infoBytes, mipLevel, sameInfo, textureIndex, type TexInfo } from '../src/formats/texture/texinfo.ts';
import {
  MIP_CHAIN_READINGS,
  chainBytes,
  chainLevels,
  decideChain,
  infoRow,
  layoutKey,
  mipCandidates,
  rowInfo,
  type ChainRow,
} from '../src/formats/texture/evidence/mipchain.ts';
import { ALL, explorer, hasRom } from './roms.ts';
import { censusId } from '../src/formats/texture/evidence/census.ts';

/** The US ids of the mip-chain package of the texture gap (docs/formats/textures.md, "What is still guessed"). */
const PACKAGE_US: number[] = (
  [
    [0x2, 0x6], [0xb8], [0x111], [0x131], [0x177], [0x18b], [0x190], [0x1fb], [0x267], [0x276], [0x295], [0x2de], [0x2f0], [0x32b],
    [0x37a], [0x3d4, 0x3d6], [0x454, 0x456], [0x458, 0x45b], [0x460, 0x463], [0x49d], [0x4eb], [0x5ad, 0x5ae], [0x5cc, 0x5d7],
    [0x5dc], [0x698], [0x69b], [0x6a0], [0x6aa], [0x6df], [0x6f6, 0x6f9], [0x75a, 0x75d], [0x762, 0x763], [0x7b3], [0xb37],
    [0xb7f], [0xb83], [0xba8], [0xce8, 0xce9], [0xd43], [0xe9f], [0xee3], [0x11ab], [0x1256], [0x1c11], [0x1df7], [0x1e09, 0x1e0b],
    [0x1e0d], [0x1e13],
  ] as number[][]
).flatMap(([a, b = a]) => Array.from({ length: b - a + 1 }, (_, k) => a + k));

/** The file sizes of the package (bytes). */
const PACKAGE_SIZES = [88, 120, 880, 1184, 1216, 1248, 1408, 1440, 1856, 1888, 1920, 1984, 2752];

/** Seeded generator for the synthetic chains. */
function lcg(seed: number) {
  let s = seed >>> 0;
  return () => ((s = (Math.imul(s, 1664525) + 1013904223) >>> 0) / 2 ** 32);
}

/**
 * A CI8 chain made the way the game's are (measured: each level the 2x2 box average of the level above, in colour,
 * then mapped to the palette): a smooth colour field over a random 256-colour palette, rows padded, odd rows swapped.
 */
function syntheticCi8(w: number, h: number, mips: number, seed: number): { bytes: Uint8Array; info: TexInfo } {
  const rnd = lcg(seed);
  const pal16 = Array.from({ length: 256 }, () => (Math.floor(rnd() * 0x8000) << 1) | 1);
  const palBytes = new Uint8Array(512);
  pal16.forEach((v, i) => ((palBytes[i * 2] = v >> 8), (palBytes[i * 2 + 1] = v & 255)));
  const pal = decodePalette(palBytes, 0, 256);
  const near = (c: number[]) => {
    let best = 0, bd = Infinity;
    for (let i = 0; i < 256; i++) {
      const d = (pal[i * 4] - c[0]) ** 2 + (pal[i * 4 + 1] - c[1]) ** 2 + (pal[i * 4 + 2] - c[2]) ** 2;
      if (d < bd) [best, bd] = [i, d];
    }
    return best;
  };
  const info: TexInfo = { fmt: FMT.CI, siz: SIZ.b8, w, h, frames: 1, mips, layout: 'plain', stride: Math.ceil(w / 8) * 8, interleaved: true, tlut: 'rgba16' };
  const lv = chainLevels(info);
  const bytes = new Uint8Array(chainBytes(info));
  bytes.set(palBytes, bytes.length - 512);
  let colour: number[][] = [];
  for (let y = 0; y < h; y++)
    for (let x = 0; x < w; x++)
      colour.push([128 + 100 * Math.sin(x / 5 + seed), 128 + 100 * Math.cos(y / 4), 128 + 90 * Math.sin((x + y) / 7)]);
  lv.forEach((l, k) => {
    if (k > 0) {
      const P = lv[k - 1];
      const fx = P.w / l.w, fy = P.h / l.h;
      const next: number[][] = [];
      for (let y = 0; y < l.h; y++)
        for (let x = 0; x < l.w; x++) {
          const c = [0, 0, 0];
          for (let j = 0; j < fy; j++)
            for (let i = 0; i < fx; i++) {
              const q = colour[(y * fy + j) * P.w + x * fx + i];
              for (let ch = 0; ch < 3; ch++) c[ch] += q[ch] / (fx * fy);
            }
          next.push(c);
        }
      colour = next;
    }
    const idx = colour.map(near);
    // The stored level is the palette colour of each index, which the next level averages.
    colour = idx.map((i) => [pal[i * 4], pal[i * 4 + 1], pal[i * 4 + 2]]);
    for (let y = 0; y < l.h; y++) for (let x = 0; x < l.w; x++) bytes[l.at + y * l.stride + (y & 1 ? x ^ 4 : x)] = idx[y * l.w + x];
  });
  return { bytes, info };
}

describe('mip-chain structure', () => {
  it('lays out every candidate as texinfo.ts does', () => {
    for (const size of PACKAGE_SIZES) {
      const cands = mipCandidates(size);
      for (const c of cands) {
        expect(chainBytes(c)).toBe(size);
        expect(infoBytes(c)).toBe(size);
        chainLevels(c).forEach((l, k) => expect(l).toEqual(mipLevel(c, k)));
        expect(sameInfo(rowInfo(infoRow(7, c)), c)).toBe(true);
      }
    }
    // The decided readings of the package's sizes are among the candidates.
    const has = (size: number, s: string) => mipCandidates(size).some((c) => describeInfo(c) === s && c.interleaved);
    expect(has(1920, 'CI8 32x32 +6 mips')).toBe(true);
    expect(has(1440, 'CI4 64x32 +6 mips')).toBe(true);
    expect(has(1408, 'CI4 64x32 +3 mips')).toBe(true);
    expect(has(2752, 'RGBA16 32x32 +6 mips')).toBe(true);
    // A width whose texels leave part of each stored row unread is not a reading of its own.
    expect(mipCandidates(1440).some((c) => c.fmt === FMT.CI && c.siz === SIZ.b4 && c.w === 56)).toBe(false);
  });

  it('reads a synthetic chain, and abstains on noise and on a flat image', () => {
    for (const seed of [1, 2, 3]) {
      const { bytes, info } = syntheticCi8(32, 32, 6, seed);
      const d = decideChain(bytes);
      expect(d.pick && describeInfo(d.pick), `seed ${seed}: ${d.abstain}`).toBe(describeInfo(info));
      expect(sameInfo(d.pick!, info)).toBe(true);
      // Level 1 replaced by other texels: no reading passes.
      const broken = bytes.slice();
      const l1 = chainLevels(info)[1];
      const rnd = lcg(seed + 9);
      for (let i = 0; i < l1.stride * l1.h; i++) broken[l1.at + i] = Math.floor(rnd() * 256);
      expect(decideChain(broken).pick).toBeUndefined();
    }
    const rnd = lcg(5);
    expect(decideChain(Uint8Array.from({ length: 1920 }, () => Math.floor(rnd() * 256))).pick).toBeUndefined();
    const flat = decideChain(new Uint8Array(1920).fill(0x11));
    expect(flat.pick).toBeUndefined();
    // Too few texels: the 120-byte files of the package.
    expect(decideChain(Uint8Array.from({ length: 120 }, () => Math.floor(rnd() * 256))).abstain).toMatch(/texels|flat|ratio|layout/);
  });

  it("ranks 'structure' last and counts it only with a never-loaded proof", () => {
    expect(EVIDENCE_RANKS.at(-1)).toEqual(['structure']);
    expect(WEAK_KINDS).toContain('structure');
  });
});

for (const v of ALL) {
  describe.skipIf(!hasRom(v))(`mip chains on ${v}`, () => {
    it('reads every decided chain as the game does, or abstains; reads no decided plain texture as a chain', async () => {
      const ex = await explorer(v);
      const idx = textureIndex(ex);
      const sizes = new Set(PACKAGE_SIZES);
      const conf: Record<string, number> = {};
      const wrong: string[] = [];
      for (const e of idx.entries.values()) {
        if (e.guess || e.decidedBy === 'structure') continue;
        const chain = e.info.mips > 1 && e.info.layout === 'plain' && e.info.frames === 1;
        if (!chain && !sizes.has(e.size)) continue;
        const d = decideChain(ex.unpacked(`tex/${e.index}`));
        const k = `${chain ? 'chain' : 'plain'}:${d.pick ? (sameInfo(d.pick, e.info) ? 'correct' : 'wrong') : 'abstain'}`;
        conf[k] = (conf[k] ?? 0) + 1;
        if (d.pick && !sameInfo(d.pick, e.info)) wrong.push(`tex ${e.index}: ${describeInfo(e.info)} read as ${describeInfo(d.pick)}`);
      }
      console.log(`mip-chain controls on ${v}: ${JSON.stringify(conf)}`);
      expect(wrong).toEqual([]);
      expect(conf['chain:correct']).toBeGreaterThan(200);
    });

    it('derives MIP_CHAIN_READINGS from the ROM', async () => {
      const ex = await explorer(v);
      const idx = textureIndex(ex);
      const rows: ChainRow[] = [];
      const why: Record<string, number> = {};
      const read = new Map<number, string>();
      // EU holds the same files, at the US id or 2 past it (census.ts EU_POOL_INSERT)
      const pkg = v === 'us' ? PACKAGE_US : v === 'eu' ? PACKAGE_US.map((id) => censusId('eu', id)) : [];
      for (const id of pkg) {
        const e = idx.entries.get(id);
        if (!e || !(e.guess || e.decidedBy === 'structure')) continue;
        const d = decideChain(ex.unpacked(`tex/${id}`));
        if (d.pick) {
          rows.push(infoRow(id, d.pick));
          read.set(id, describeInfo(d.pick));
        }
        const k = d.pick ? 'read' : d.abstain!.replace(/[0-9.]+/g, 'N');
        why[k] = (why[k] ?? 0) + 1;
      }
      expect(rows).toEqual(MIP_CHAIN_READINGS[v] ?? []);
      if (v === 'us') {
        console.log(`mip-chain package on us: ${JSON.stringify(why)}`);
        expect(rows.length).toBe(25);
        expect(why['only N texels in the smaller levels']).toBe(6);
        expect(why['another layout scores N, within Nx of N']).toBe(38);
        expect(why['another meaning of the same texels scores N, within Nx of N']).toBe(4);
        expect(why['best ratio N is above N']).toBe(11);
        expect(read.get(0x37a)).toBe('RGBA16 32x32 +6 mips');
        expect(read.get(0x3d4)).toBe('CI8 64x16 +2 mips');
        expect(read.get(0x6a0)).toBe('CI8 16x32 +2 mips');
        expect(read.get(0xd43)).toBe('CI4 64x32 +6 mips');
        expect(read.get(0x1e09)).toBe('CI8 32x32 +6 mips');
        // The 120- and 88-byte files have too few texels to judge.
        for (const id of [2, 3, 4, 5, 6, 0xb8]) expect(read.has(id)).toBe(false);
      }
    });

    it('decides the listed textures by structure, counted only with a never-loaded proof', async () => {
      const ex = await explorer(v);
      const idx = textureIndex(ex);
      const listed = MIP_CHAIN_READINGS[v] ?? [];
      for (const r of listed) {
        const e = idx.entries.get(r[0])!;
        expect(e.decidedBy, `tex ${r[0]}`).toBe('structure');
        expect(sameInfo(e.info, rowInfo(r))).toBe(true);
        const proven = e.load?.some((s) => s.status !== 'loaded' && s.proof);
        expect(!!e.uncounted, `tex ${r[0]}`).toBe(!proven);
      }
      const mine = [...idx.entries.values()].filter((e) => e.decidedBy === 'structure' && e.evidence.some((x) => x.kind === 'structure' && x.src.startsWith('evidence/mipchain.ts')));
      expect(mine.length).toBe(listed.length);
      if (v === 'us') {
        // The package's ids stay where the rule leaves them: decided by structure or still guessed.
        for (const id of PACKAGE_US) expect(idx.entries.get(id)!.guess || idx.entries.get(id)!.decidedBy === 'structure', `tex ${id}`).toBe(true);
        expect(PACKAGE_US.length).toBe(84);
      }
    });
  });
}

/** A decided CI chain stored again as RGBA16 (the colours of its palette) or with an IA16 palette (luminance, alpha). */
function transplant(b: Uint8Array, info: TexInfo, to: 'rgba16' | 'ia16pal'): { bytes: Uint8Array; want: TexInfo } {
  const pb = info.siz === SIZ.b8 ? 0x200 : 0x20;
  const pal = decodePalette(b, b.length - pb, pb / 2);
  const lum = (p: number) => Math.round((pal[p] * 299 + pal[p + 1] * 587 + pal[p + 2] * 114) / 1000);
  if (to === 'ia16pal') {
    const bytes = b.slice();
    for (let i = 0; i < pb / 2; i++) [bytes[b.length - pb + i * 2], bytes[b.length - pb + i * 2 + 1]] = [lum(i * 4), pal[i * 4 + 3]];
    return { bytes, want: { ...info, tlut: 'ia16' } };
  }
  const want: TexInfo = { ...info, fmt: FMT.RGBA, siz: SIZ.b16, tlut: undefined, stride: Math.ceil(info.w / 4) * 8 };
  const lv = chainLevels(want), src = chainLevels(info);
  const bytes = new Uint8Array(chainBytes(want));
  lv.forEach((l, k) => {
    const s = src[k];
    for (let y = 0; y < l.h; y++)
      for (let x = 0; x < l.w; x++) {
        // The index of texel (x, y), with the odd-row word swap undone.
        const bx = (n: number) => (y & 1 ? n ^ 4 : n);
        const i = info.siz === SIZ.b8 ? b[s.at + y * s.stride + bx(x)] : (b[s.at + y * s.stride + bx(x >> 1)] >> (x & 1 ? 0 : 4)) & 15;
        const p = i * 4;
        const c = ((pal[p] >> 3) << 11) | ((pal[p + 1] >> 3) << 6) | ((pal[p + 2] >> 3) << 1) | (pal[p + 3] >= 128 ? 1 : 0);
        bytes[l.at + y * l.stride + bx(x * 2)] = c >> 8;
        bytes[l.at + y * l.stride + bx(x * 2 + 1)] = c & 255;
      }
  });
  return { bytes, want };
}

describe.skipIf(!hasRom('us'))('mip chains in other formats (transplant controls, US)', () => {
  it('reads each decided CI chain stored as RGBA16 or with an IA16 palette as such, or abstains', async () => {
    const ex = await explorer('us');
    const conf: Record<string, number> = {};
    const wrong: string[] = [];
    for (const e of textureIndex(ex).entries.values()) {
      if (e.guess || e.decidedBy === 'structure' || e.info.fmt !== FMT.CI || e.info.mips < 2 || !e.info.interleaved) continue;
      for (const to of ['rgba16', 'ia16pal'] as const) {
        const t = transplant(ex.unpacked(`tex/${e.index}`), e.info, to);
        const d = decideChain(t.bytes);
        const k = `${to}:${d.pick ? (sameInfo(d.pick, t.want) ? 'correct' : 'wrong') : 'abstain'}`;
        conf[k] = (conf[k] ?? 0) + 1;
        if (d.pick && !sameInfo(d.pick, t.want)) wrong.push(`tex ${e.index} as ${to}: read as ${describeInfo(d.pick)}`);
      }
    }
    console.log(`mip-chain transplant controls on us: ${JSON.stringify(conf)}`);
    expect(wrong).toEqual([]);
    expect(conf['rgba16:correct']).toBeGreaterThan(150);
    expect(conf['ia16pal:correct']).toBeGreaterThan(150);
  });
});

describe('layout keys', () => {
  it('group the meanings of the same texels', () => {
    const a = mipCandidates(1920).filter((c) => c.fmt === FMT.CI && c.siz === SIZ.b8 && c.w === 32 && c.h === 32 && c.interleaved);
    expect(a.length).toBe(2);
    expect(layoutKey(a[0])).toBe(layoutKey(a[1]));
  });
});
