// The twins evidence module (src/formats/texture/evidence/twins.ts): US textures read like a byte-identical copy
// that US or a prototype ROM decides. On the US ROM: what the package decides, and that none of it counts as
// covered without a never-loaded proof. With the debug and ECTS ROMs present too: the table is recomputed from
// the ROMs (hashes in memory only) and must match. The interleave test that pins the width of the near twin 0x047D
// runs on its controls first. Holds no game data.

import { createHash } from 'node:crypto';
import { describe, expect, it } from 'vitest';
import type { Explorer } from '../src/core/explorer.ts';
import type { VersionId } from '../src/core/versions.ts';
import { decodeTexture, roughness } from '../src/formats/texture/decode.ts';
import { NEAR_TWINS, TWINS, TWINS_DROPPED } from '../src/formats/texture/evidence/twins.ts';
import { censusId } from '../src/formats/texture/evidence/census.ts';
import { describeInfo, provenNotDrawn, sameInfo, textureIndex, WEAK_KINDS, type TexIndexEntry, type TexInfo } from '../src/formats/texture/texinfo.ts';
import { FMT, SIZ } from '../src/n64/texels.ts';
import { explorer, hasRom } from './roms.ts';

const hex = (n: number) => `0x${n.toString(16).toUpperCase().padStart(4, '0')}`;
const ci8 = (w: number, h: number, interleaved = true): TexInfo => ({ fmt: FMT.CI, siz: SIZ.b8, w, h, frames: 1, mips: 1, layout: 'plain', stride: w, interleaved, tlut: 'rgba16' });

/** Roughness of the linear reading over that of the interleaved one, at width w: above 1 when the swap helps. */
const swapGain = (b: Uint8Array, w: number) => {
  const h = (b.length - 0x200) / w;
  return roughness(decodeTexture(b, ci8(w, h, false)).frames[0]) / roughness(decodeTexture(b, ci8(w, h)).frames[0]);
};

describe('the counting rule for weak evidence', () => {
  it('counts a weak reading only with a not-drawn proof and no loaded status', () => {
    expect(provenNotDrawn(undefined)).toBe(false);
    expect(provenNotDrawn([])).toBe(false);
    expect(provenNotDrawn([{ id: 1, status: 'never-loaded', proof: '' }])).toBe(false);
    expect(provenNotDrawn([{ id: 1, status: 'never-loaded', proof: 'sweep' }])).toBe(true);
    expect(provenNotDrawn([{ id: 1, status: 'loaded-never-drawn', proof: 'trace' }])).toBe(true);
    expect(provenNotDrawn([{ id: 1, status: 'never-loaded', proof: 'refs' }, { id: 1, status: 'loaded', proof: 'trace' }])).toBe(false);
  });
});

describe.skipIf(!hasRom('us'))('twins on US', () => {
  it('decides the package with the twin readings, and counts none of it without a load proof', async () => {
    const ex = await explorer('us');
    const idx = textureIndex(ex);
    const kinds: Record<string, number> = {};
    for (const [id, , , , format, w, h, mips] of TWINS) {
      const e = idx.entries.get(id)!;
      expect(e.guess, hex(id)).toBe(false);
      expect(`${describeInfo(e.info)}`, hex(id)).toBe(`${format} ${w}x${h}${mips > 1 ? ` +${mips - 1} mips` : ''}`);
      kinds[e.decidedBy!] = (kinds[e.decidedBy!] ?? 0) + 1;
      // Counted only with a never-loaded proof from a load-status module.
      expect(!!e.uncounted, hex(id)).toBe(!provenNotDrawn(e.load));
    }
    expect(kinds).toEqual({ 'same-bytes': 21, prototype: 135 });
    for (const n of NEAR_TWINS) {
      const e = idx.entries.get(n.id)!;
      expect(e.decidedBy).toBe('structure');
      expect(describeInfo(e.info)).toBe(`${n.format} ${n.w}x${n.h}`);
    }
    // A dropped id gets no twin reading and a doubt: if another module reads it from its structure, that reading
    // is never counted (the uses of its byte-identical copies disagree).
    for (const [id] of TWINS_DROPPED) {
      const e = idx.entries.get(id)!;
      expect(e.evidence.some((x) => x.kind === 'same-bytes' || x.kind === 'prototype'), hex(id)).toBe(false);
      expect(e.doubts?.map((d) => d.by), hex(id)).toEqual(['twins']);
      expect(e.guess || !!e.uncounted, hex(id)).toBe(true);
      if (!e.guess) expect(e.uncounted, hex(id)).toMatch(/nothing proves|in doubt/);
    }
    // Pinned readings, among them the ones the size guesser got wrong.
    const pin: [number, string][] = [
      [0x0166, 'CI8 32x64'],
      [0x02c2, 'RGBA16 32x64'],
      [0x0fb3, 'IA8 64x64'],
      [0x0fb4, 'IA8 64x64'],
      [0x0175, 'CI4 64x32 +6 mips'],
      [0x047d, 'CI8 32x64'],
      [0x0b3c, 'CI8 16x16'],
      [0x1222, 'RGBA32 32x32'],
    ];
    for (const [id, r] of pin) expect(describeInfo(idx.entries.get(id)!.info), hex(id)).toBe(r);
    const counted = [...TWINS.map((t) => t[0]), ...NEAR_TWINS.map((n) => n.id)].filter((id) => !idx.entries.get(id)!.uncounted);
    console.log(`twins: ${TWINS.length + NEAR_TWINS.length} decided (${kinds['same-bytes']} same-bytes, ${kinds.prototype} prototype, ${NEAR_TWINS.length} structure), ${TWINS_DROPPED.length} left guessed; ${counted.length} counted (never-loaded proof)`);
  });

  it('the decoded texture of an uncounted twin covers no bytes and says why', async () => {
    const ex = await explorer('us');
    const d = await ex.decode(ex.asset('tex/358')!); // 0x0166
    const e = textureIndex(ex).entries.get(0x0166)!;
    if (e.uncounted) {
      expect(d.covered).toEqual([]);
      expect(d.warnings?.some((w) => w.includes('not counted as covered'))).toBe(true);
    } else expect(d.covered.length).toBeGreaterThan(0);
  });

  it('the interleave test: passes at the true width of every control, picks 32 for the near twin 0x047D', async () => {
    const ex = await explorer('us');
    const idx = textureIndex(ex);
    // Controls: CI8 2560-byte textures that the game's display lists, tables or code read (the sky tiles, drawn by
    // their own path, are counted apart).
    let n = 0, fail = 0, otherFails = 0, other = 0, sky = 0, skyFail = 0;
    for (const e of idx.entries.values()) {
      if (e.guess || e.conflict || WEAK_KINDS.includes(e.decidedBy!) || e.size !== 2560 || e.info.fmt !== FMT.CI || e.info.siz !== SIZ.b8 || e.info.mips !== 1 || !e.info.interleaved) continue;
      const b = ex.unpacked(`tex/${e.index}`);
      if (!Number.isFinite(swapGain(b, e.info.w))) continue;
      if (e.decidedBy === 'sky') {
        sky++;
        if (!(swapGain(b, e.info.w) > 1)) skyFail++;
        continue;
      }
      n++;
      if (!(swapGain(b, e.info.w) > 1)) fail++;
      if (e.info.w === 32 || e.info.w === 64) {
        other++;
        if (!(swapGain(b, 96 - e.info.w) > 1)) otherFails++;
      }
    }
    console.log(
      `interleave test controls: ${n} CI8 2560-byte textures read by display lists, tables or code, ${fail} fail at their true width; at the transposed width ${otherFails} of ${other} fail; sky tiles: ${skyFail} of ${sky} fail at their true width`,
    );
    expect(n).toBeGreaterThan(1000);
    expect(fail).toBe(0);
    for (const t of NEAR_TWINS) {
      const b = ex.unpacked(`tex/${t.id}`), c = ex.unpacked(`tex/${t.twin}`);
      expect(b.length).toBe(c.length);
      let differ = 0;
      for (let k = 0; k < b.length; k++) if (b[k] !== c[k]) differ++;
      expect(differ).toBe(t.differ);
      expect(b.subarray(b.length - 0x200)).toEqual(c.subarray(c.length - 0x200));
      expect(swapGain(b, t.w)).toBeGreaterThan(1);
      expect(swapGain(b, t.failsAt)).toBeLessThanOrEqual(1);
      const tw = idx.entries.get(t.twin)!;
      expect(tw.decidedBy).toBe(t.kind);
      expect(describeInfo(tw.info)).toBe(`${t.format} ${t.w}x${t.h}`);
      expect(tw.evidence.some((x) => x.kind === t.kind && x.src === t.src)).toBe(true);
    }
  });
});

const PROTOS: VersionId[] = ['debug', 'ects'];
/**
 * Guessed US textures with decided byte-identical twins that another module of the texture work covers, all in the
 * HUD id range (evidence/hudfront.ts): 0x09A6 and 0x09A9 are byte-identical to many code-read RGBA32 32x32 HUD
 * textures; 0x0829-0x082B are the page image that the ECTS HUD code draws (hudfront gives them a 'prototype'
 * reading from that draw).
 */
const OTHER_PACKAGE = new Set([0x09a6, 0x09a9, 0x0829, 0x082a, 0x082b]);

describe.skipIf(!hasRom('us') || !hasRom('eu'))('twins on EU', () => {
  it('reads the same files the same way: the EU ids are the US ids moved past the pool insert', async () => {
    const us = await explorer('us'), eu = await explorer('eu');
    const ui = textureIndex(us), ei = textureIndex(eu);
    const kinds: Record<string, number> = {};
    for (const [id, rom, twin, kind, format, w, h, mips] of TWINS) {
      const e = ei.entries.get(censusId('eu', id))!, u = ui.entries.get(id)!;
      expect(describeInfo(e.info), hex(id)).toBe(`${format} ${w}x${h}${mips > 1 ? ` +${mips - 1} mips` : ''}`);
      expect(e.decidedBy, hex(id)).toBe(u.decidedBy);
      expect(!!e.uncounted, hex(id)).toBe(!!u.uncounted);
      kinds[e.decidedBy!] = (kinds[e.decidedBy!] ?? 0) + 1;
      // A US twin: the EU game decides its EU copy itself, with the row's reading and kind.
      if (rom === 'us') {
        const t = ei.entries.get(censusId('eu', twin))!;
        expect(!t.guess && !t.conflict && !WEAK_KINDS.includes(t.decidedBy!), hex(twin)).toBe(true);
        expect(t.decidedBy, hex(twin)).toBe(kind);
        expect(sameInfo(t.info, e.info), hex(twin)).toBe(true);
      }
    }
    expect(kinds).toEqual({ 'same-bytes': 21, prototype: 135 });
    for (const [id] of TWINS_DROPPED) expect(ei.entries.get(censusId('eu', id))!.doubts?.map((d) => d.by), hex(id)).toEqual(['twins']);
    for (const n of NEAR_TWINS) expect(describeInfo(ei.entries.get(censusId('eu', n.id))!.info)).toBe(`${n.format} ${n.w}x${n.h}`);
  });
});
describe.skipIf(!hasRom('us') || !PROTOS.every(hasRom))('twins table recomputed from the ROMs', () => {
  it('every pair, reading and citation; complete; dropped ids disagree', async () => {
    const sha = (b: Uint8Array) => createHash('sha1').update(b).digest('hex');
    const roms: { v: VersionId; ex: Explorer; byHash: Map<string, number[]> }[] = [];
    for (const v of ['us', 'eu', ...PROTOS] as VersionId[]) {
      if (!hasRom(v)) continue;
      const ex = await explorer(v);
      const byHash = new Map<string, number[]>();
      for (const id of textureIndex(ex).entries.keys()) {
        const h = sha(ex.unpacked(`tex/${id}`));
        (byHash.get(h) ?? byHash.set(h, []).get(h)!).push(id);
      }
      roms.push({ v, ex, byHash });
    }
    const us = roms[0];
    const usIdx = textureIndex(us.ex);
    // Decided by the game's own evidence in that ROM (not by a twin), and without a conflict.
    const decided = (e: TexIndexEntry | undefined) => !!e && !e.guess && !e.conflict && !WEAK_KINDS.includes(e.decidedBy!);
    const twinsOf = (id: number) => {
      const h = sha(us.ex.unpacked(`tex/${id}`));
      const out: { v: VersionId; id: number; e: TexIndexEntry }[] = [];
      let anyConflict = false;
      for (const r of roms)
        for (const x of r.byHash.get(h) ?? []) {
          if (r.v === 'us' && x === id) continue;
          const e = textureIndex(r.ex).entries.get(x)!;
          if (!e.guess && e.conflict) anyConflict = true;
          // A height taken from the file size while another use of that kind reads another format or width: the
          // pick depends on the order of the uses, so it counts as a disagreement.
          if (decided(e) && e.notes.some((n) => n.includes('taken from the file size')) && e.evidence.some((y) => y.kind === e.decidedBy && (y.info.fmt !== e.info.fmt || y.info.siz !== e.info.siz || y.info.w !== e.info.w)))
            anyConflict = true;
          if (decided(e)) out.push({ v: r.v, id: x, e });
        }
      return { out, anyConflict };
    };
    const rows = new Map(TWINS.map((t) => [t[0], t]));
    const dropped = new Map(TWINS_DROPPED);
    const problems: string[] = [];
    // Each row: the named twin is byte-identical, decided that way, and every decided twin agrees.
    for (const [id, rom, twin, kind, format, w, h, mips, src] of TWINS) {
      const { out, anyConflict } = twinsOf(id);
      const t = out.find((x) => x.v === rom && x.id === twin);
      if (!t) {
        problems.push(`${hex(id)}: ${rom} ${hex(twin)} is not a decided byte-identical twin`);
        continue;
      }
      const reading = `${format} ${w}x${h}${mips > 1 ? ` +${mips - 1} mips` : ''}`;
      if (describeInfo(t.e.info) !== reading || t.e.decidedBy !== kind) problems.push(`${hex(id)}: twin reads ${t.e.decidedBy} ${describeInfo(t.e.info)}, row says ${kind} ${reading}`);
      if (!t.e.evidence.some((x) => x.kind === kind && x.src === src && x.info.fmt === t.e.info.fmt && x.info.siz === t.e.info.siz && x.info.w === t.e.info.w)) problems.push(`${hex(id)}: ${src} is not a deciding use of ${rom} ${hex(twin)}`);
      if (anyConflict || out.some((x) => !sameInfo(x.e.info, t.e.info))) problems.push(`${hex(id)}: the twins disagree`);
      // Prefer a twin of the same ROM, then debug, then ECTS.
      const pref = ['us', 'debug', 'ects', 'eu'];
      if (pref.indexOf(out.map((x) => x.v).sort((a, b) => pref.indexOf(a) - pref.indexOf(b))[0]) !== pref.indexOf(rom)) problems.push(`${hex(id)}: a twin in a preferred ROM exists`);
    }
    // Complete: every texture of US that no game evidence decides and that has a decided twin is a row or dropped.
    let candidates = 0;
    for (const e of usIdx.entries.values()) {
      if (!e.guess && !WEAK_KINDS.includes(e.decidedBy!)) continue;
      if (OTHER_PACKAGE.has(e.index)) continue;
      // A file of less than one TMEM word says nothing by its bytes: the one-byte placeholders hold the same zero byte
      // as 0x4B8, which only its TextureDesc decides (the file is texel 0 of that desc's image).
      if (e.size < 8) continue;
      const { out, anyConflict } = twinsOf(e.index);
      if (!out.length && !anyConflict) continue;
      candidates++;
      const agree = !anyConflict && out.every((x) => sameInfo(x.e.info, out[0].e.info));
      if (agree && !rows.has(e.index)) problems.push(`${hex(e.index)}: missing row (${out.map((x) => `${x.v} ${hex(x.id)} ${x.e.decidedBy} ${describeInfo(x.e.info)}`).join(', ')})`);
      if (!agree && !dropped.has(e.index)) problems.push(`${hex(e.index)}: twins disagree but the id is not in TWINS_DROPPED`);
    }
    for (const id of dropped.keys()) if (rows.has(id)) problems.push(`${hex(id)}: both a row and dropped`);
    expect(problems).toEqual([]);
    expect(candidates).toBe(TWINS.length + TWINS_DROPPED.length);
  });
});

describe.skipIf(!PROTOS.every(hasRom))('twins on the prototypes', () => {
  it('adds nothing on a ROM other than US', async () => {
    for (const v of PROTOS) {
      const idx = textureIndex(await explorer(v));
      // (evidence/hudfront.ts gives the debug copy of the ECTS page image a 'prototype' reading; that is not a twin row.)
      const fromTwins = (e: TexIndexEntry) => e.evidence.some((x) => (x.kind === 'same-bytes' || x.kind === 'prototype') && x.src.includes('(byte-identical), decided by'));
      expect([...idx.entries.values()].filter(fromTwins).length, v).toBe(0);
    }
  });
});
