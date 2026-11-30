// The 'ciplain' evidence module: the structure test (odd-row word swap) on synthetic files, its calibration on the
// decided textures of every local ROM, and its readings of the ci-plain package of US.

import { describe, expect, it } from 'vitest';
import { FMT, SIZ, decodePalette, decodeTexels, interleave } from '../src/n64/texels.ts';
import { interpret, shapes, structureVerdict, STRUCTURE_RULE } from '../src/formats/texture/evidence/ciplain.ts';
import { describeInfo, textureIndex, type EvidenceKind } from '../src/formats/texture/texinfo.ts';
import { ALL, explorer, hasRom } from './roms.ts';

/** A smooth, non-periodic index image: a diagonal ramp with a slow bend. */
function ramp(w: number, h: number, levels: number): Uint8Array {
  const out = new Uint8Array(w * h);
  for (let y = 0; y < h; y++)
    for (let x = 0; x < w; x++) out[y * w + x] = Math.min(levels - 1, Math.floor(((x / w) * 0.4 + (y / h) * 0.5 + 0.1 * Math.sqrt((x * y) / (w * h))) * levels));
  return out;
}

/** A palette whose entries change gradually with the index (RGBA16, alpha set). */
function gradientPalette(n: number): Uint8Array {
  const out = new Uint8Array(n * 2);
  for (let i = 0; i < n; i++) {
    const t = i / (n - 1);
    const r = Math.round(31 * t), g = Math.round(31 * (1 - t)), b = Math.round(31 * Math.abs(0.5 - t) * 2);
    const v = (r << 11) | (g << 6) | (b << 1) | 1;
    out[i * 2] = v >> 8;
    out[i * 2 + 1] = v & 255;
  }
  return out;
}

/**
 * A CI file as the pool stores it: texels (odd rows swapped, or linear), then the palette. As in a quantised
 * image, the palette order does not follow the colours: the stored index of shade v is a fixed shuffle of v.
 */
function ciFile(w: number, h: number, bits: 4 | 8, swapped = true): Uint8Array {
  const n = bits === 8 ? 256 : 16;
  const shuffle = Array.from({ length: n }, (_, i) => (i * (n === 256 ? 167 : 7) + 3) % n);
  const idx = ramp(w, h, n).map((v) => shuffle[v]);
  let texels: Uint8Array = idx;
  if (bits === 4) {
    texels = new Uint8Array((w * h) / 2);
    for (let i = 0; i < w * h; i += 2) texels[i >> 1] = (idx[i] << 4) | idx[i + 1];
  }
  if (swapped) texels = interleave(texels, bits === 8 ? SIZ.b8 : SIZ.b4, w, h);
  const shades = gradientPalette(n);
  const pal = new Uint8Array(n * 2);
  for (let v = 0; v < n; v++) pal.set(shades.subarray(v * 2, v * 2 + 2), shuffle[v] * 2);
  const out = new Uint8Array(texels.length + pal.length);
  out.set(texels);
  out.set(pal, texels.length);
  return out;
}

const reading = (b: Uint8Array) => {
  const v = structureVerdict(b)!;
  const s = v.best.shape;
  return { accepted: v.accepted, text: `${s.fmt}/${s.siz} ${s.w}x${s.h}${s.mips > 1 ? `+${s.mips - 1}` : ''}` };
};

describe('ciplain: the structure test', () => {
  it('reads the format, row length and height of synthetic CI files', () => {
    expect(reading(ciFile(64, 32, 8))).toEqual({ accepted: true, text: `${FMT.CI}/${SIZ.b8} 64x32` });
    expect(reading(ciFile(32, 64, 8))).toEqual({ accepted: true, text: `${FMT.CI}/${SIZ.b8} 32x64` });
    expect(reading(ciFile(64, 64, 4))).toEqual({ accepted: true, text: `${FMT.CI}/${SIZ.b4} 64x64` });
    expect(reading(ciFile(48, 44, 8))).toEqual({ accepted: true, text: `${FMT.CI}/${SIZ.b8} 48x44` });
  });

  it('abstains on files with no odd-row swap, flat files and non-CI files', () => {
    expect(reading(ciFile(64, 32, 8, false)).accepted).toBe(false);
    const flat = ciFile(64, 32, 8);
    flat.fill(7, 0, 2048);
    expect(structureVerdict(flat)!.accepted).toBe(false);
    // An RGBA16 64x20 ramp (2560 bytes, the size of a CI8 64x32 file): the RGBA16 reading wins, so nothing is emitted.
    const w = 64, h = 20;
    const idx = ramp(w, h, 32);
    const px = new Uint8Array(w * h * 2);
    for (let i = 0; i < w * h; i++) {
      const v = (idx[i] << 11) | ((31 - idx[i]) << 6) | (idx[i] << 1) | 1;
      px[i * 2] = v >> 8;
      px[i * 2 + 1] = v & 255;
    }
    const v = structureVerdict(interleave(px, SIZ.b16, w, h))!;
    expect(v.accepted).toBe(false);
    expect(v.best.shape.fmt).toBe(FMT.RGBA);
  });

  it('reads texels as decodeTexels does, in every format', () => {
    const b = new Uint8Array(1024);
    for (let i = 0; i < b.length; i++) b[i] = (i * 2654435761) >>> 24;
    const pal = decodePalette(b, 512, 256);
    for (const [fmt, siz] of [[FMT.CI, SIZ.b8], [FMT.CI, SIZ.b4], [FMT.RGBA, SIZ.b16], [FMT.IA, SIZ.b16], [FMT.IA, SIZ.b8], [FMT.I, SIZ.b8], [FMT.IA, SIZ.b4], [FMT.I, SIZ.b4], [FMT.RGBA, SIZ.b32]]) {
      const n = (512 * 8) / [4, 8, 16, 32][siz];
      const want = decodeTexels(b, 0, fmt, siz, n, 1, { palette: fmt === FMT.CI ? pal : undefined });
      expect(interpret(b, 0, 512, fmt, siz, fmt === FMT.CI ? pal : undefined), `${fmt}/${siz}`).toEqual(want);
    }
  });

  it('offers every reading that fills the file, mip chains included', () => {
    const s = shapes(2560).map((x) => `${x.fmt}/${x.siz} ${x.w}x${x.h}+${x.mips - 1}`);
    for (const want of ['2/1 64x32+0', '2/1 32x64+0', '2/1 128x16+0', '2/1 16x128+0', '0/2 32x40+0', '0/2 64x20+0', '4/1 64x40+0']) expect(s).toContain(want);
    expect(shapes(1536).map((x) => `${x.fmt}/${x.siz} ${x.w}x${x.h}+${x.mips - 1}`)).toContain('2/0 32x64+4');
  });
});

/** Kinds that are the game's own use of a texture: the controls. */
const GAME_KINDS: EvidenceKind[] = ['table', 'code', 'sky', 'dl', 'dl-runtime', 'trace', 'dl-table'];

for (const v of ALL) {
  describe.skipIf(!hasRom(v))(`ciplain on ${v}`, () => {
    it('never misreads a texture the game itself describes (calibration)', async () => {
      const ex = await explorer(v);
      const idx = textureIndex(ex);
      let controls = 0, accepted = 0;
      const wrong: string[] = [];
      for (const e of idx.entries.values()) {
        if (e.guess || e.conflict || !e.decidedBy || !GAME_KINDS.includes(e.decidedBy) || e.size > 0x2000) continue;
        controls++;
        const s = structureVerdict(ex.unpacked(`tex/${e.index}`));
        if (!s?.accepted) continue;
        accepted++;
        const b = s.best.shape;
        const i = e.info;
        const same = i.layout === 'plain' && i.frames === 1 && i.mips === 1 && i.interleaved && i.fmt === b.fmt && i.siz === b.siz && i.w === b.w && i.h === b.h;
        if (!same) wrong.push(`${e.index}: ${describeInfo(i)} read as ${b.w}x${b.h}`);
      }
      console.log(`ciplain ${v}: ${accepted} of ${controls} decided textures pass STRUCTURE_RULE ${JSON.stringify(STRUCTURE_RULE)}; ${wrong.length} misread`);
      expect(wrong).toEqual([]);
      expect(accepted).toBeGreaterThan(1400);
    }, 120_000);
  });
}

// The ci-plain package: US ids of unreferenced single-level files whose size fits a CI image with a palette tail.
const PACKAGE =
  '002C 0044 006D 006F 0074 00B7 0114 011D 012F 017B-017C 0193-0194 019A-019B 019F-01A2 01B6 01F3-01F6 0203 0205 020B 020D 0213 0218-0219 021C 021F 0223-0224 0238 023D 023F 0244 024B 025C 0266 0268-0269 026B-026C 0279 027D 0280 0282 028C-028F 02AC 02B0 02B8 0363 0383-0384 03B8 03D3 03E5 03E9-03EC 0419 0440-0441 0444 047B-047C 049A 04CF 04F0 04F7 04F9-04FB 04FE 052A 052D 0551 05A6-05A7 05DF 05EC 05FC-05FE 0623-0624 0654 065D 0671 0677 0684-0687 069A 06A9 06AD 06B6 06C7 06DE 0722 0724 073B 074E 0752 0758-0759 0764-0765 0786-0788 07AA-07AC 07B4 08B5-08B8 08CA-08CB 08EE 090F 0915 0937 0946 0954-0955 0959 095B 095D 0960-0967 0A41 0A47 0A61 0A6B 0A80 0A9B 0AA5 0AB3-0AB4 0AC4-0AC6 0AC8-0AC9 0AEF-0AF0 0AF4-0AF6 0B3A 0B47 0B85 0BB4 0BF7 0BF9 0BFB-0BFC 0C07-0C08 0C41-0C44 0C4E-0C51 0C68-0C6A 0C6C-0C6D 0C7E 0C84-0C87 0C94-0C95 0C99 0C9F 0CAD 0D04 0D18-0D19 0D20 0D23-0D2B 0D41 0D54-0D56 0D5C 0D71-0D72 0D77-0D78 0D83 0D94-0D97 0D9D 0DAA-0DAD 0DB9 0DBB-0DBC 0DC6 0DF0 0EA3 0EA7 0EAC 0ED5 0F06 0F11 0F1C-0F33 0F3A 0F52 0F60-0F61 0F75 0F82-0F83 0F89-0F8A 0F95 0FAA-0FAD 0FC1 0FC9 0FCB 0FCE 1014 1019-101B 1023 1025 1027-1028 1054-105A 1061 10A7-10A8 10DB-10DD 10E9-10EC 10F2 1104 1125 1131 119D 119F-11A0 11AA 11AC 11E9 11F5-11F6 11FB 1200 1215-121B 1237-123A 1249 124B 124D 124F 1253 12B8-12BB 12C0-12C1 1BED-1BEE 1BFA 1C25 1C2E-1C31 1DEF-1DF0 1DF9-1DFB 1E0C 1E0F-1E12 1E14-1E15 1E19-1E1A 1E26-1E2D 1E31 1E35 1E38 1E4C'
    .split(' ')
    .flatMap((t) => {
      const [a, b] = t.split('-').map((x) => parseInt(x, 16));
      return Array.from({ length: (b ?? a) - a + 1 }, (_, k) => a + k);
    });

describe.skipIf(!hasRom('us'))('ciplain: the ci-plain package of US', () => {
  it('reads 159 of the 379 package textures from their structure, and abstains on the rest', async () => {
    const ex = await explorer('us');
    const idx = textureIndex(ex);
    expect(PACKAGE.length).toBe(379);
    const read = new Map<string, number>();
    let abstained = 0;
    for (const id of PACKAGE) {
      const e = idx.entries.get(id)!;
      const s = e.evidence.find((x) => x.kind === 'structure' && x.fits);
      if (!s) {
        abstained++;
        continue;
      }
      const k = describeInfo(s.info);
      read.set(k, (read.get(k) ?? 0) + 1);
      expect(s.info.interleaved).toBe(true);
      // No use by the game decides these files, so the structure does, and only a never-loaded proof makes it count.
      if (e.decidedBy === 'structure' && !e.load?.some((l) => l.status !== 'loaded' && l.proof)) expect(e.uncounted).toBeTruthy();
    }
    expect(Object.fromEntries([...read].sort())).toEqual({
      'CI4 64x64': 27,
      'CI8 16x128': 2,
      'CI8 16x64': 1,
      'CI8 32x32': 8,
      'CI8 32x64': 83,
      'CI8 48x44': 2,
      'CI8 64x32': 34,
      'CI8 64x64': 2,
    });
    expect(abstained).toBe(220);
    const pin: [number, string][] = [
      [0x0f1c, 'CI8 32x64'],
      [0x01a2, 'CI8 64x32'],
      [0x00b7, 'CI4 64x64'],
      [0x012f, 'CI8 32x32'],
      [0x0383, 'CI8 48x44'],
      [0x0a61, 'CI8 64x64'],
      [0x10dc, 'CI8 16x128'],
      [0x10dd, 'CI8 16x64'],
    ];
    for (const [id, want] of pin) expect(describeInfo(idx.entries.get(id)!.evidence.find((x) => x.kind === 'structure')!.info), `tex ${id}`).toBe(want);
    // Abstentions: 0x0960-0x0967 (no reading beats the others by the margins).
    for (let id = 0x0960; id <= 0x0967; id++) expect(idx.entries.get(id)!.evidence.some((x) => x.kind === 'structure')).toBe(false);
  }, 120_000);
});
