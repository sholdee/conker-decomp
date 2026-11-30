// Evidence module 'hudfront' (src/formats/texture/evidence/hudfront.ts): the HUD and front-end id range. Checks
// the prototype table against the ECTS ROM, the byte identity of the files it names in every local version, the
// dyntrace draws against the index (a positive control), and pins the US results of the package. Holds no game data.

import { createHash } from 'node:crypto';
import { describe, expect, it } from 'vitest';
import { describeInfo, textureIndex } from '../src/formats/texture/texinfo.ts';
import { HUD_PROTOTYPE_DRAWS, HUD_TRACE_DRAWS, HUD_TRACE_SWEEP, hudfront } from '../src/formats/texture/evidence/hudfront.ts';
import { ALL, explorer, hasRom } from './roms.ts';

const u32 = (b: Uint8Array, o: number) => ((b[o] << 24) | (b[o + 1] << 16) | (b[o + 2] << 8) | b[o + 3]) >>> 0;
const sha1 = (b: Uint8Array) => createHash('sha1').update(b).digest('hex');

/** The US ids of the package (guessed.tsv of the tex100 scout: group hud-range). */
const PACKAGE: number[] = [
  [0x7e4, 3], [0x820, 2], [0x829, 6], [0x875, 1], [0x879, 2], [0x87d, 3], [0x883, 1], [0x898, 2], [0x8a9, 1], [0x8ad, 1], [0x8af, 1], [0x98a, 40],
].flatMap(([f, n]) => Array.from({ length: n }, (_, k) => f + k));

describe('hudfront evidence', () => {
  it('names 63 package ids', () => expect(PACKAGE).toHaveLength(63));

  it.skipIf(!hasRom('ects'))('the ECTS page-image table holds the prototype ids, drawn with an RGBA32 32x32 gHudSprite', async () => {
    const ex = await explorer('ects');
    const d = ex.game.data!;
    const base = ex.game.dataVram!;
    for (const p of HUD_PROTOTYPE_DRAWS) expect(u32(d, p.ectsWord - base)).toBe(p.ids.ects);
    // gHudSprite at 0x800773F8: {texId, 0x100, 32, 32, G_IM_FMT_RGBA, G_IM_SIZ_32b}
    expect(u32(d, 0x800773fc - base)).toBe(0x01000020);
    expect(u32(d, 0x80077400 - base)).toBe(0x00200003);
  });

  for (const v of ALL)
    it.skipIf(!hasRom(v) || !hasRom('ects'))(`${v}: the prototype files are byte-identical to the ECTS ones`, async () => {
      const ex = await explorer(v);
      const ects = await explorer('ects');
      for (const p of HUD_PROTOTYPE_DRAWS)
        for (let k = 0; k < p.columns * p.rows; k++)
          expect(sha1(ex.unpacked(`tex/${p.ids[v] + k}`)), `${v} ${p.ids[v] + k}`).toBe(sha1(ects.unpacked(`tex/${p.ids.ects + k}`)));
    });

  it.skipIf(!hasRom('us'))('us: every traced hud_drawSprite draw agrees with the index', async () => {
    const ex = await explorer('us');
    const idx = textureIndex(ex);
    expect(HUD_TRACE_DRAWS.length).toBeGreaterThan(40);
    let tiles = 0;
    for (const t of HUD_TRACE_DRAWS) {
      const first = t.texId + Math.max(t.frame, 0);
      for (let k = 0; k < t.columns * t.rows; k++) {
        const e = idx.entries.get(first + k)!;
        expect(e.guess, `tex ${first + k}`).toBe(false);
        expect(e.info.fmt).toBe(t.fmt);
        expect(e.info.siz).toBe(t.siz);
        expect([e.info.w, e.info.h]).toEqual([t.w, t.h]);
        expect(PACKAGE).not.toContain(first + k);
        tiles++;
      }
    }
    expect(tiles).toBeGreaterThan(100);
    expect(HUD_TRACE_SWEEP.packageIdsLoaded).toBe(0);
  });

  it.skipIf(!hasRom('us'))('us: the package results', async () => {
    const ex = await explorer('us');
    const idx = textureIndex(ex);
    const proto = PACKAGE.filter((id) => idx.entries.get(id)!.decidedBy === 'prototype');
    expect(proto).toEqual([0x829, 0x82a, 0x82b]);
    for (const id of proto) {
      const e = idx.entries.get(id)!;
      expect(describeInfo(e.info)).toBe('RGBA32 32x32');
      // The load census proves that US never loads them (no hud_drawSprite call reaches the ids): counted.
      expect(e.uncounted).toBeUndefined();
      expect(e.unused).toContain('no call of texture_getAddress');
    }
    expect(PACKAGE.filter((id) => idx.entries.get(id)!.guess)).toHaveLength(60);
    // Every file of the package is one the US game never loads (evidence/census.ts: the hud_drawSprite calls, one by one).
    for (const id of PACKAGE) expect(idx.entries.get(id)!.load?.map((s) => `${s.by}:${s.status}`), `tex ${id}`).toEqual(['census:never-loaded']);
    // the module gives no load statuses
    expect(hudfront.status).toBeUndefined();
  });

  it.skipIf(!hasRom('ects'))('ects: its own code draws the files', async () => {
    const ex = await explorer('ects');
    const idx = textureIndex(ex);
    for (let k = 0; k < 3; k++) {
      const e = idx.entries.get(0x81e + k)!;
      expect(e.guess).toBe(false);
      expect(e.decidedBy).toBe('code');
      expect(describeInfo(e.info)).toBe('RGBA32 32x32');
    }
  });
});
