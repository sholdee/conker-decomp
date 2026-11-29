// The load census (src/formats/texture/evidence/census.ts): which pool textures the game can load. Unit tests of
// the walks on synthetic bytes, then the US ROM: the dyntrace sweep's ids all lie in the enumerated set (the check
// on the enumeration), and the package's counts. Holds no game data: ids, counts and reading names only.

import { describe, expect, it } from 'vitest';
import { census, CALL_SITES, gameTextHasIconMarks, hudStream, LOADED_US, NUM_TEXTURES, parseIdRanges, reachableIds, resolveScan, settimgSuperset } from '../src/formats/texture/evidence/census.ts';
import { describeInfo, loadVerdict, textureIndex, WEAK_KINDS, type TexIndexEntry } from '../src/formats/texture/texinfo.ts';
import { readGameTables } from '../src/runtime/tables.ts';
import { rzipSize } from '../src/core/rzip.ts';
import type { Explorer } from '../src/core/explorer.ts';
import type { EvidenceCtx } from '../src/formats/texture/evidence/types.ts';
import { explorer, hasRom } from './roms.ts';

const cmd = (w0: number, w1: number) => [w0 >>> 24, (w0 >>> 16) & 255, (w0 >>> 8) & 255, w0 & 255, w1 >>> 24, (w1 >>> 16) & 255, (w1 >>> 8) & 255, w1 & 255];

describe('census walks', () => {
  it('walks a display list as texture_resolveDl does: segment 0 only, flag bits dropped, up to G_ENDDL', () => {
    const b = new Uint8Array([
      ...cmd(0xfd100000, 0x00000123), // segment 0: texture 0x123
      ...cmd(0xfd100000, 0x00c00456), // flag bits 22-23 (palette offset): texture 0x456
      ...cmd(0xfd100000, 0x06000010), // segment 6: left alone
      ...cmd(0xdf000000, 0),
      ...cmd(0xfd100000, 0x00000789), // after the end: not walked
    ]);
    expect(resolveScan(b, 0)).toEqual([0x123, 0x456]);
    // The superset sees every 4-aligned pair, the one after G_ENDDL too.
    expect(settimgSuperset(b)).toEqual([0x123, 0x456, 0x789]);
  });

  it('streams HUD sprite tiles as hud_drawSprite does', () => {
    const sizes = new Map([
      [10, 0x1000], // one 4096-byte tile per file
      [11, 0x1000],
      [20, 0x1600], // two 2816-byte tiles in one file
      [21, 0x1600],
    ]);
    expect(hudStream(10, 3, 0x1000, sizes)).toEqual([10, 11, 12]);
    expect(hudStream(20, 2, 0xb00, sizes)).toEqual([20]);
    expect(hudStream(20, 4, 0xb00, sizes)).toEqual([20, 21]);
  });

  it('parses the id list', () => {
    expect([...parseIdRanges('1-3 a 1E51')]).toEqual([1, 2, 3, 10, 0x1e51]);
  });
});

function ctxOf(ex: Explorer): EvidenceCtx {
  const ix = textureIndex(ex);
  const sizes = new Map<number, number>();
  for (const t of ex.pool?.items ?? []) if (!t.empty) sizes.set(t.index, rzipSize(ex.rom, t.rom.start));
  return { ex, sizes, tables: readGameTables(ex.game, ex.version), dataVram: ix.dataVram, plain: () => { throw new Error('unused'); } };
}

// The package's ids (tex100 load-census).
const OWN = parseIdRanges(
  '1 54-59 61 83-8E BC 130 164 1D6 2E2-2E3 305-30E 31A-31D 341 361 404 409 53E 54A 632-633 656 69C 6BA 71B 744 7B6-7B8 93F 96A A39 A57 A5F-A60 A62 B10 B31 B87 BAA-BAB BB8 BCA C06 C5B-C63 C65-C66 C71 C81 C92 C9B-C9E CE4 CE7 CF0 D15 D31 D33-D36 D38 D61 DB8 DF3-DF4 DFC E10 E3F FDC 1053 1082-1083 1095 10B1 1126 1223 1247 1267-1269 1C29 1C34-1C36 1C5A-1C5B 1C6F-1C72 1E0E 1E16-1E18',
);

describe.skipIf(!hasRom('us'))('census on the US ROM', () => {
  it('lists every call site, and every id the game was seen loading is one the call sites can give', async () => {
    const ex = await explorer('us');
    expect(CALL_SITES.length).toBe(34);
    const reach = reachableIds(ctxOf(ex));
    const loaded = parseIdRanges(LOADED_US);
    expect(loaded.size).toBeGreaterThan(4000);
    expect([...loaded].filter((id) => id >= NUM_TEXTURES || !reach.has(id))).toEqual([]);
    // Every texture a display list or a table decides is one the game can load.
    const ix = textureIndex(ex);
    expect([...ix.entries.values()].filter((e) => !e.guess && !WEAK_KINDS.includes(e.decidedBy!) && !reach.has(e.index)).map((e) => e.index)).toEqual([]);
    // The HUD icon ids come only from the C's "#" formats: no game text holds an icon mark.
    expect(gameTextHasIconMarks(ex)).toBe(false);
  });

  it('gives the load status of the package and of the guessed textures', async () => {
    const ex = await explorer('us');
    const ix = textureIndex(ex);
    expect(OWN.size).toBe(132);
    // The census's own status of a texture (other modules give statuses too: sky4, named).
    const censusOf = (e: TexIndexEntry) => e.load?.find((l) => l.by === 'census')?.status;
    const st = (id: number) => censusOf(ix.entries.get(id)!);
    const own = [...OWN];
    const count = (s: string | undefined) => own.filter((id) => st(id) === s).length;
    expect({ never: count('never-loaded'), loaded: count('loaded'), none: count(undefined) }).toEqual({ never: 127, loaded: 0, none: 5 });
    // Never loaded and so still guessed: the runs before the TextureDesc list and the mode-menu icons.
    for (const id of [0x0083, 0x008e, 0x0305, 0x0c5b, 0x1267, 0x07b6]) {
      expect(st(id)).toBe('never-loaded');
      expect(ix.entries.get(id)!.guess).toBe(true);
    }
    // The sky preload of mapbackground.c can load these (gExpansionPak): no status, still guessed.
    for (const id of [0x1e0e, 0x1e16, 0x1e17, 0x1e18]) expect(st(id)).toBeUndefined();
    // Bank 1D entry 6: hud_drawImagePanel reads it as RGBA16, 64 wide; the height comes from the size.
    const bca = ix.entries.get(0x0bca)!;
    expect(bca.guess).toBe(false);
    expect(bca.decidedBy).toBe('code');
    expect(describeInfo(bca.info)).toBe('RGBA16 64x63');
    // A guessed texture the game loads: a model texture table entry (model_loadTextures).
    expect(st(0x07b5)).toBe('loaded');
    // Over the whole pool.
    // Over the whole pool: the textures no use by the game explains (guessed, or read only by weak evidence).
    const unexplained = [...ix.entries.values()].filter((e) => e.guess || WEAK_KINDS.includes(e.decidedBy!));
    const g = (s: string | undefined) => unexplained.filter((e) => censusOf(e) === s).length;
    const tally = { unexplained: unexplained.length, never: g('never-loaded'), loaded: g('loaded'), none: g(undefined) };
    console.log(`census on US: ${JSON.stringify(tally)}`);
    expect(tally.never + tally.loaded + tally.none).toBe(tally.unexplained);
    expect(tally).toEqual({ unexplained: 993, never: 766, loaded: 5, none: 222 });
    // No texture has contradicting statuses.
    expect([...ix.entries.values()].filter((e) => loadVerdict(e.load).contradiction).map((e) => e.index)).toEqual([]);
    expect(census.status!(ctxOf(ex)).filter((s) => s.status === 'never-loaded').length).toBe(766);
  });
});
