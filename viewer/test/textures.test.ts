import { describe, expect, it } from 'vitest';
import { unzlibSync } from 'fflate';
import { rangeBytes } from '../src/core/bytes.ts';
import { crc32, encodePng } from '../src/core/png.ts';
import { walkTextureState, type TileUse } from '../src/n64/texwalk.ts';
import { FMT, SIZ, decodePalette, decodeTexels, formatName, interleave, parseFormat, texelBytes } from '../src/n64/texels.ts';
import { blockLoad, decodeColourI4, decodeTexture, pickReading, roughness } from '../src/formats/texture/decode.ts';
import {
  decide,
  frameBytes,
  guessCandidates,
  infoBytes,
  mipLevel,
  sameInfo,
  shapesFor,
  sizePriors,
  textureIndex,
  withMips,
  WEAK_KINDS,
  type Evidence,
  type TexInfo,
} from '../src/formats/texture/texinfo.ts';
import { CODE_TEXTURES, CODE_TEXTURE_IDS, codeReadingId } from '../src/formats/texture/codetex.ts';
import type { ParticleValue, TextureValue } from '../src/formats/texture/index.ts';
import { ALL, explorer, hasRom } from './roms.ts';

const px = (rgba: Uint8Array, i: number) => [...rgba.subarray(i * 4, i * 4 + 4)];

describe('texels', () => {
  it('RGBA16 5551', () => {
    const b = new Uint8Array([0xf8, 0x01, 0x07, 0xc0, 0x00, 0x3e, 0xff, 0xfe]);
    const o = decodeTexels(b, 0, FMT.RGBA, SIZ.b16, 4, 1);
    expect(px(o, 0)).toEqual([255, 0, 0, 255]);
    expect(px(o, 1)).toEqual([0, 255, 0, 0]);
    expect(px(o, 2)).toEqual([0, 0, 255, 0]);
    expect(px(o, 3)).toEqual([255, 255, 255, 0]);
  });
  it('RGBA32', () => {
    const o = decodeTexels(new Uint8Array([1, 2, 3, 4, 5, 6, 7, 8]), 0, FMT.RGBA, SIZ.b32, 2, 1);
    expect([...o]).toEqual([1, 2, 3, 4, 5, 6, 7, 8]);
  });
  it('IA4, IA8, IA16', () => {
    // IA4: 3-bit intensity + 1-bit alpha per nibble
    const ia4 = decodeTexels(new Uint8Array([0xf0]), 0, FMT.IA, SIZ.b4, 2, 1);
    expect(px(ia4, 0)).toEqual([255, 255, 255, 255]);
    expect(px(ia4, 1)).toEqual([0, 0, 0, 0]);
    const ia8 = decodeTexels(new Uint8Array([0xf3]), 0, FMT.IA, SIZ.b8, 1, 1);
    expect(px(ia8, 0)).toEqual([255, 255, 255, 51]);
    const ia16 = decodeTexels(new Uint8Array([0x80, 0x40]), 0, FMT.IA, SIZ.b16, 1, 1);
    expect(px(ia16, 0)).toEqual([128, 128, 128, 64]);
  });
  it('I4, I8 (intensity also as alpha)', () => {
    const i4 = decodeTexels(new Uint8Array([0x1f]), 0, FMT.I, SIZ.b4, 2, 1);
    expect(px(i4, 0)).toEqual([17, 17, 17, 17]);
    expect(px(i4, 1)).toEqual([255, 255, 255, 255]);
    const i8 = decodeTexels(new Uint8Array([0x7f]), 0, FMT.I, SIZ.b8, 1, 1);
    expect(px(i8, 0)).toEqual([127, 127, 127, 127]);
  });
  it('CI4 and CI8 with RGBA16 and IA16 palettes', () => {
    const pal = new Uint8Array(32);
    pal.set([0xf8, 0x01], 2); // entry 1: opaque red
    pal.set([0x80, 0xff], 30); // entry 15: (as IA16) grey 128, alpha 255
    const rgba = decodePalette(pal, 0, 16, 'rgba16');
    const ia = decodePalette(pal, 0, 16, 'ia16');
    const ci4 = decodeTexels(new Uint8Array([0x1f]), 0, FMT.CI, SIZ.b4, 2, 1, { palette: rgba });
    expect(px(ci4, 0)).toEqual([255, 0, 0, 255]);
    const ci8 = decodeTexels(new Uint8Array([15]), 0, FMT.CI, SIZ.b8, 1, 1, { palette: ia });
    expect(px(ci8, 0)).toEqual([128, 128, 128, 255]);
  });
  it('undoes the TMEM odd-row swap (4 bytes for 16-bit, 8 bytes for 32-bit texels)', () => {
    for (const siz of [SIZ.b8, SIZ.b16, SIZ.b32]) {
      const w = 8, h = 4;
      const linear = Uint8Array.from({ length: texelBytes(siz, w, h) }, (_, i) => (i * 7 + 3) & 0xff);
      const stored = interleave(linear, siz, w, h);
      expect(stored).not.toEqual(linear);
      const fmt = siz === SIZ.b8 ? FMT.I : FMT.RGBA;
      expect(decodeTexels(stored, 0, fmt, siz, w, h, { interleaved: true })).toEqual(decodeTexels(linear, 0, fmt, siz, w, h));
    }
  });
  it('names formats', () => {
    expect(formatName(FMT.CI, SIZ.b8)).toBe('CI8');
    expect(parseFormat('rgba16')).toEqual({ fmt: FMT.RGBA, siz: SIZ.b16 });
  });
});

describe('png', () => {
  it('crc32 matches the IEND constant', () => {
    expect(crc32(new TextEncoder().encode('IEND'))).toBe(0xae426082);
  });
  it('round-trips pixels through IDAT', () => {
    const rgba = Uint8Array.from({ length: 3 * 2 * 4 }, (_, i) => i * 9);
    const png = encodePng(rgba, 3, 2);
    expect([...png.subarray(0, 8)]).toEqual([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a]);
    const dv = new DataView(png.buffer);
    expect(dv.getUint32(16)).toBe(3);
    expect(dv.getUint32(20)).toBe(2);
    const idatLen = dv.getUint32(33);
    const raw = unzlibSync(png.subarray(41, 41 + idatLen));
    expect(raw.length).toBe(2 * (3 * 4 + 1));
    expect([...raw.subarray(1, 13)]).toEqual([...rgba.subarray(0, 12)]);
  });
});

describe('texture readings', () => {
  const base: TexInfo = { fmt: FMT.CI, siz: SIZ.b4, w: 64, h: 32, frames: 1, mips: 1, layout: 'plain', stride: 32, interleaved: true, tlut: 'rgba16' };
  it('sizes a CI4 texture with its palette and a mip chain padded to whole TMEM words', () => {
    expect(infoBytes(base)).toBe(1024 + 0x20);
    // 64x32, 32x16, 16x8, 8x4 (4-byte rows padded to 8), 4x2, 2x1, 1x1
    expect(withMips(base, 1408 + 0x20)?.mips).toBe(7);
    const m = mipLevel({ ...base, mips: 7 }, 3);
    expect(m).toEqual({ at: 1024 + 256 + 64, w: 8, h: 4, stride: 8 });
    expect(withMips(base, 1000)).toBeUndefined();
  });
  it('sizes the colour+I4 layout of TextureDesc fmt 5', () => {
    expect(frameBytes({ ...base, fmt: FMT.RGBA, siz: SIZ.b16, w: 32, h: 32, layout: 'colour+i4', stride: 64 })).toBe(2560);
  });
  it('proposes shapes that use every byte', () => {
    for (const s of shapesFor(0xa00)) expect(infoBytes(s)).toBe(0xa00);
    expect(shapesFor(0xa00).some((s) => s.fmt === FMT.CI && s.siz === SIZ.b8 && s.w === 64 && s.h === 32)).toBe(true);
    // Widths that are not powers of two are reachable (hud_drawImagePanel's 48x32 RGBA16).
    expect(shapesFor(3072).some((s) => s.fmt === FMT.RGBA && s.siz === SIZ.b16 && s.w === 48 && s.h === 32)).toBe(true);
  });
  it('decides between disagreeing uses by count, folds tall readings into a mip chain', () => {
    const ci8 = (w: number, h: number, mips = 1): TexInfo => ({ ...base, siz: SIZ.b8, w, h, stride: w, mips });
    const ev = (info: TexInfo, uses: number): Evidence => ({ kind: 'dl', src: 'x', info, fits: true, uses });
    const a = ev(ci8(64, 32), 3), b = ev(ci8(32, 64), 2);
    const r = decide([b, a], () => undefined);
    expect(r.pick).toBe(a);
    expect(r.conflict).toMatch(/conflicting evidence/);
    // 32x43 (one block, no tile height) and 32x32 + 3 mips cover the same 1376 bytes.
    const tall = ev(ci8(32, 43), 2), chain = ev(ci8(32, 32, 4), 1);
    expect(decide([tall, chain], () => undefined)).toEqual({ pick: chain });
  });
  it('prefers the reading whose image is smooth', () => {
    // A 32x32 RGBA16 gradient, stored interleaved; the 16-wide reading turns it to noise.
    const lin = new Uint8Array(32 * 32 * 2);
    for (let y = 0; y < 32; y++) for (let x = 0; x < 32; x++) {
      const v = ((x >> 1) << 11) | ((y >> 1) << 6) | 1;
      lin[(y * 32 + x) * 2] = v >> 8;
      lin[(y * 32 + x) * 2 + 1] = v & 0xff;
    }
    const b = interleave(lin, SIZ.b16, 32, 32);
    const right: TexInfo = { ...base, fmt: FMT.RGBA, siz: SIZ.b16, w: 32, h: 32, stride: 64, tlut: undefined };
    const wrong: TexInfo = { ...right, w: 16, h: 64, stride: 32 };
    const r = pickReading(b, [{ info: wrong }, { info: right }]);
    expect(r.pick.info).toBe(right);
    expect(roughness(decodeTexture(b, right).frames[0])).toBeLessThan(roughness(decodeTexture(b, wrong).frames[0]));
  });
  it('simulates a dxt G_LOADBLOCK: odd load lines are word-swapped', () => {
    const src = Uint8Array.from({ length: 16 }, (_, i) => i);
    expect([...blockLoad(src, 0, 16, 8)]).toEqual([0, 1, 2, 3, 4, 5, 6, 7, 12, 13, 14, 15, 8, 9, 10, 11]);
  });
  it('combines colour and I4 alpha', () => {
    const tmem = new Uint8Array(16 * 16 * 2 + 16 * 8);
    tmem.fill(0xff, 0, 512); // white, alpha bit set
    tmem.fill(0x88, 512); // I4 = 8 -> alpha 136 (odd rows swapped but uniform)
    const img = decodeColourI4(tmem, 0, 16, 16);
    expect(px(img.rgba, 0)).toEqual([255, 255, 255, 136]);
  });
});

describe('display-list walk', () => {
  const cmd = (w0: number, w1: number) => [w0 >>> 24, (w0 >>> 16) & 255, (w0 >>> 8) & 255, w0 & 255, w1 >>> 24, (w1 >>> 16) & 255, (w1 >>> 8) & 255, w1 & 255];
  it('ties a CI8 load, its palette and the render tile together at the draw', () => {
    const dl = new Uint8Array([
      ...cmd(0xfd500000, 0x00000145), // G_SETTIMG CI 16b, texture 0x145
      ...cmd(0xf5500000, 0x07000000), // G_SETTILE load tile
      ...cmd(0xf3000000, 0x0707f000), // G_LOADBLOCK 128 16-bit texels, dxt 0
      ...cmd(0xf5480400, 0x00010040), // G_SETTILE 0: CI 8b, line 2, tmem 0
      ...cmd(0xf2402402, 0x0043e43e), // G_SETTILESIZE 16x16
      ...cmd(0xfd100000, 0x00400145), // G_SETTIMG palette of 0x145 (flag 1: size - 0x200)
      ...cmd(0xf5000100, 0x06000000), // G_SETTILE 6 at tmem 256
      ...cmd(0xf0000000, 0x063fc000), // G_LOADTLUT 256 entries
      ...cmd(0xef08ac3f, 0x00552230), // othermode: TLUT RGBA16
      ...cmd(0x1239a1ae, 0xd095214b), // Conker microcode draw
      ...cmd(0xdf000000, 0),
    ]);
    const uses: TileUse[] = [];
    walkTextureState(dl, (u) => uses.push(u));
    expect(uses).toHaveLength(1);
    const u = uses[0];
    expect(u.load.image.addr).toBe(0x145);
    expect(u.load.texels).toBe(128);
    expect(u.load.dxt).toBe(0);
    expect({ fmt: u.tile.fmt, siz: u.tile.siz, line: u.tile.line, w: u.tile.w, h: u.tile.h }).toEqual({ fmt: 2, siz: 1, line: 2, w: 16, h: 16 });
    expect(u.tlut?.image.addr).toBe(0x00400145);
    expect(u.tt).toBe(2);
  });
});

describe.skipIf(!hasRom('us'))('the guesser, measured', () => {
  // Leave-one-out: re-guess textures the game describes (sky tiles left out: their size alone gives them
  // away), with that texture's own vote removed from the priors, and count exact hits.
  it('picks the game\'s reading for most described textures', async () => {
    const ex = await explorer('us');
    const idx = textureIndex(ex);
    const priors = sizePriors(idx.entries.values());
    let n = 0, hits = 0, fmtHits = 0, i = 0;
    for (const e of idx.entries.values()) {
      // Described by the game: not guessed, and not decided only by weak evidence (a twin, a prototype, the file's
      // structure: texinfo.ts WEAK_KINDS), which is no prior either.
      if (e.guess || e.conflict || e.info.frames !== 1 || (e.decidedBy && WEAK_KINDS.includes(e.decidedBy))) continue;
      if (e.evidence.find((x) => x.fits && sameInfo(x.info, e.info))?.kind === 'sky') continue;
      if (i++ % 5) continue;
      const own = (priors.get(e.size) ?? []).map((p) => ({ ...p, n: p.n - (sameInfo(p.info, e.info) ? 1 : 0) })).filter((p) => p.n > 0);
      const r = pickReading(ex.unpacked(`tex/${e.index}`), guessCandidates(e.size, own.sort((a, b) => b.n - a.n)));
      const p = r.pick.info;
      n++;
      if (p.fmt === e.info.fmt && p.siz === e.info.siz) {
        fmtHits++;
        if (p.w === e.info.w && p.h === e.info.h && p.mips === e.info.mips && p.layout === e.info.layout) hits++;
      }
    }
    console.log(`guesser leave-one-out on US: ${hits}/${n} exact (${((100 * hits) / n).toFixed(1)}%), ${((100 * fmtHits) / n).toFixed(1)}% right format`);
    expect(hits / n).toBeGreaterThan(0.8);
  });
});

describe.skipIf(!hasRom('us'))('code-cited texture ids per version', () => {
  for (const v of ['eu', 'debug', 'ects'] as const) {
    it.skipIf(!hasRom(v))(`${v}: each mapped id holds the same texture as on US`, async () => {
      const us = await explorer('us');
      const ex = await explorer(v);
      for (const [from, to] of Object.entries(CODE_TEXTURE_IDS[v]!)) {
        const a = us.unpacked(`tex/${Number(from)}`), b = ex.unpacked(`tex/${to}`);
        expect(b.length, `${v} tex ${to}`).toBe(a.length);
        expect(b.every((x, k) => x === a[k]), `${v} tex ${to} = US ${Number(from).toString(16)}`).toBe(true);
      }
    });
  }
});

for (const v of ALL) {
  describe.skipIf(!hasRom(v))(`textures on ${v}`, () => {
    it('builds the texture index', async () => {
      const ex = await explorer(v);
      const idx = textureIndex(ex);
      expect(idx.issues).toEqual([]);
      // ECTS has nine sky sets (texinfo.ts findSkySets); the other versions have seven.
      expect(idx.skySets?.length).toBe(v === 'ects' ? 9 : 7);
      const total = idx.entries.size;
      expect(total).toBe(ex.pool!.items.filter((t) => !t.empty).length);
      // Most textures are read from the game's own descriptions.
      expect((idx.stats.guess ?? 0) / total).toBeLessThan(v === 'ects' ? 0.35 : 0.25);
      expect(idx.particles?.length).toBeGreaterThanOrEqual(69);
      // gParticleTexInfos is read where versions.ts puts it (ECTS: the fuzzy findTable match).
      expect(ex.version.dataVram + idx.particleAt!).toBe(ex.version.symbols.gParticleTexInfos);
      // Every code-cited texture this version has, and draws (codetex.ts CODE_TEXTURES_NOT_DRAWN), is read from its call site.
      for (const c of CODE_TEXTURES) {
        const id = codeReadingId(v, c.id);
        if (id === undefined) continue;
        const e = idx.entries.get(id)!;
        expect(e.guess, `tex ${id} (${c.src})`).toBe(false);
        expect(e.evidence.some((x) => x.kind === 'code')).toBe(true);
      }
    });

    it('reads the C-cited textures as the call sites set them up', async () => {
      const ex = await explorer(v);
      const idx = textureIndex(ex);
      const want: [number, string][] = [
        [0x7fb, 'RGBA16 48x32'], // hud_drawImagePanel
        [0xd14, 'RGBA32 32x32'], // hud_drawTeamScores, hud_drawMultiplayerHud
        [0xd17, 'CI4 64x64'], // AssetSym_0D16 + 1: hud_drawScorePips
        [0x7a4, 'I4 128x16'], // gBarTopEdgeTexId: screen_drawLetterbox, 16 rows stored
        [0xd11, 'RGBA32 16x32'], // AssetSym_0D10 + 1: hud_drawTeamTotals
      ];
      for (const [us, summary] of want) {
        const id = codeReadingId(v, us);
        if (id === undefined) continue;
        const d = (await ex.decode(`tex/${id}`)) as { value: { summary: string; guess: boolean } };
        expect(d.value.summary, `tex ${id} (US ${us.toString(16)})`).toBe(summary);
        expect(d.value.guess).toBe(false);
        expect(idx.entries.get(id)!.info.interleaved).toBe(true);
      }
    });

    it('decodes every texture-format asset, covering every byte the reading reads', async () => {
      const ex = await explorer(v);
      const byFormat: Record<string, number> = {};
      let guessed = 0, uncounted = 0, unexplained = 0, unreadRows = 0;
      for (const a of ex.assets.values()) {
        if (!['texture', 'particle-texture', 'hud-image-ids'].includes(a.format)) continue;
        const d = await ex.decode(a);
        const size = ex.unpacked(a).length;
        const covered = rangeBytes(d.covered);
        const cov = rangeBytes([...d.covered, ...(d.padding ?? []), ...(a.format === 'texture' ? (d.dead ?? []) : [])]);
        byFormat[a.format] = (byFormat[a.format] ?? 0) + 1;
        if (a.format === 'texture' && (d.value as { guess?: boolean }).guess) {
          // A guessed reading is shown, not counted.
          expect(covered, a.id).toBe(0);
          expect(d.warnings?.some((w) => /not counted as covered/.test(w))).toBe(true);
          guessed++;
          continue;
        }
        if (a.format === 'texture' && (d.value as { uncounted?: string }).uncounted) {
          // Decided only by weak evidence (texinfo.ts WEAK_KINDS) without the proofs that the counting rule needs
          // (never drawn by the game, an unambiguous reading): shown, not counted.
          expect(covered, a.id).toBe(0);
          expect(d.warnings?.some((w) => /not counted as covered/.test(w))).toBe(true);
          uncounted++;
          continue;
        }
        // Padding is only ever zero fill, apart from the dead particle frames (below).
        if (a.format !== 'particle-texture' || !(d.value as ParticleValue).extraFrames)
          for (const r of d.padding ?? []) expect(ex.unpacked(a).subarray(r.start, r.end).every((x) => x === 0), `${a.id} padding`).toBe(true);
        // Rows of a reading that no use found reads (texinfo.ts unreadRows) are left out on purpose: counted apart.
        const ur = a.format === 'texture' ? (d.value as TextureValue).unreadRows : undefined;
        if (ur) {
          expect(rangeBytes([...d.covered, ...(d.padding ?? [])].filter((r) => r.start < ur.end && r.end > ur.start)), `${a.id} unread rows`).toBe(0);
          unreadRows += ur.end - ur.start;
        }
        if (cov + (ur ? ur.end - ur.start : 0) !== size) {
          expect(d.warnings?.length, `${a.id} leaves ${size - cov} bytes without a warning`).toBeGreaterThan(0);
          unexplained += size - cov - (ur ? ur.end - ur.start : 0);
        }
      }
      // The readings whose height came from the file size while their uses read fewer rows (docs/formats/textures.md,
      // the unread-tail rule): US/EU tex 0, 0x475, 0xA81 (EU 0xA83), 0xAAD (0xAAF), 0xDC5 (0xDC7); debug adds 0x1C94 and
      // bank 1D entry 6 (0xBED); ECTS adds 0xA3E.
      expect(unreadRows, 'bytes of readings that no use found reads').toBe({ us: 4256, eu: 4256, debug: 10784, ects: 5792 }[v]);
      expect(guessed).toBe(textureIndex(ex).stats.guess ?? 0);
      expect(uncounted).toBe(textureIndex(ex).stats.uncounted ?? 0);
      expect(unexplained, 'bytes of described textures that are neither read nor zero fill').toBe(0);
      expect(byFormat.texture).toBe(ex.pool!.items.filter((t) => !t.empty).length);
      expect(byFormat['particle-texture']).toBe(v === 'us' || v === 'eu' ? 56 : 60);
      expect(byFormat['hud-image-ids']).toBe(1);
    });

    // docs/formats/textures.md, "Particle sprite textures": every particle file is covered whole. The only frames past
    // the frameCount of the version's own gParticleTexInfos are ECTS 17 and 18 (1 and 3 frames of 3520 bytes), and they
    // count as dead data because no ECTS level's particle slot list (bank 0C [level][10], the only source of bank 00
    // ids) names either file.
    it('covers every particle-texture byte; the extra ECTS frames are in files no level loads', async () => {
      const ex = await explorer(v);
      const dead: Record<number, number> = {};
      for (const a of ex.assets.values()) {
        if (a.format !== 'particle-texture') continue;
        const d = await ex.decode(a);
        const pv = d.value as ParticleValue;
        expect(rangeBytes([...d.covered, ...(d.padding ?? [])]), a.id).toBe(ex.unpacked(a).length);
        expect(d.warnings ?? [], a.id).toEqual(a.compressed ? [] : ['stored uncompressed; the game passes every particle file to boot_decompress']);
        if (pv.extraFrames) {
          expect(pv.inUse, a.id).toBe(false);
          expect(rangeBytes(d.padding ?? [])).toBe(pv.extraFrames.length * pv.info.frameSize);
          dead[pv.id] = pv.extraFrames.length;
        }
      }
      expect(dead).toEqual(v === 'ects' ? { 17: 1, 18: 3 } : {});
      if (v === 'ects') {
        // ECTS's own table says 5 frames for both; the retail table says 6 and 8, the frames the ECTS files hold.
        const p = textureIndex(ex).particles!;
        expect([p[17].frameCount, p[18].frameCount]).toEqual([5, 5]);
      }
    });

    it('exports PNGs', async () => {
      const ex = await explorer(v);
      const sample = [...ex.assets.values()].filter((a) => a.format === 'texture' || a.format === 'particle-texture').filter((_, i) => i % 401 === 0);
      for (const a of sample) {
        const files = await ex.export(a.id, 'png');
        expect(files.length).toBeGreaterThan(0);
        for (const f of files) expect([...(f.data as Uint8Array).subarray(1, 4)]).toEqual([0x50, 0x4e, 0x47]);
      }
    });
  });
}
