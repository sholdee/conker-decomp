// The load census (src/formats/texture/evidence/census.ts): which pool textures the game can load. Unit tests of
// the walks on synthetic bytes, then the US ROM: the dyntrace sweep's ids all lie in the enumerated set (the check
// on the enumeration), and the package's counts. Holds no game data: ids, counts and reading names only.

import { describe, expect, it } from 'vitest';
import {
  census,
  CALL_SITES,
  gameTextHasIconMarks,
  hudSpriteCalls,
  hudTileIds,
  LOADED_US,
  modelDlParts,
  NUM_TEXTURES,
  parseIdRanges,
  reachableIds,
  resolveScan,
  settimgSuperset,
  UNIT_HUD_SPRITES,
} from '../src/formats/texture/evidence/census.ts';
import { HUD_TRACE_DRAWS } from '../src/formats/texture/evidence/hudfront.ts';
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

  it('bounds the ids of a hud_drawSprite call: at most one more per tile', () => {
    expect(hudTileIds(10, 3)).toEqual([10, 11, 12]);
    expect(hudTileIds(20, 1)).toEqual([20]);
    expect(hudTileIds(20, 0)).toEqual([]);
  });

  it('parses the id list', () => {
    expect([...parseIdRanges('1-3 a 1E51')]).toEqual([1, 2, 3, 10, 0x1e51]);
  });

  it('finds the display-list parts of a bank 1 model, and refuses other bytes', () => {
    // ModelHeader: seven (offset, size) sections; section 1 (dlists) holds one offset per part.
    const b = new Uint8Array(0x80);
    const w = (o: number, v: number) => b.set([v >>> 24, (v >>> 16) & 255, (v >>> 8) & 255, v & 255], o);
    for (let i = 0; i < 7; i++) w(i * 8, 0xffffffff);
    w(0x08, 0x38); // dlists at 0x38 ...
    w(0x0c, 8); // ... 8 bytes: two parts
    w(0x38, 0x40);
    w(0x3c, 0x60);
    expect(modelDlParts(b)).toEqual([0x40, 0x60]);
    w(0x3c, 0x64); // a part that is not 8-aligned: not a model
    expect(modelDlParts(b)).toBeUndefined();
    expect(modelDlParts(new Uint8Array(16))).toBeUndefined();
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

  it('enumerates the dead call, the bank 1 walks and the gHudSprite draws exactly', async () => {
    const ex = await explorer('us');
    const ctx = ctxOf(ex);
    const reach = reachableIds(ctx);
    // One dead call: the sky preload (gExpansionPak is only ever cleared). It gives no id.
    expect(CALL_SITES.filter((c) => c.dead).map((c) => c.at)).toEqual(['Collision/MapBackground/mapbackground.c:collision_initMapBackground']);
    expect(CALL_SITES.filter((c) => !c.dead && !c.via.length)).toEqual([]);
    expect([...reach.values()].some((why) => [...why].some((w) => w.includes('mapbackground')))).toBe(false);
    // Every bank 1 file is a model whose parts are walked as model_load walks them.
    const models = [...ex.assets.values()].filter((a) => a.bank === 0x01 && a.path?.length === 2);
    expect(models.length).toBeGreaterThan(150);
    expect(models.filter((a) => !modelDlParts(ex.unpacked(a))).map((a) => a.id)).toEqual([]);
    // 0x1D7: named only by vertex bytes of t/1/129 that look like a G_SETTIMG at a 4-aligned offset.
    expect(settimgSuperset(ex.unpacked('t/1/129'))).toContain(0x1d7);
    expect(reach.has(0x1d7)).toBe(false);
    // Every hud_drawSprite call that the hudfront trace saw is one of the enumerated calls, with its grid and frame.
    const calls = hudSpriteCalls(ctx);
    const unit = readGameTables(ex.game, ex.version);
    const structs = UNIT_HUD_SPRITES.map(([vram, tiles]) => ({ texId: unit.textureWords![(vram - 0x80090150) / 4], tiles }));
    const missing = HUD_TRACE_DRAWS.filter((t) => {
      const tiles = t.columns * t.rows;
      const viaGlobal = calls.some((c) => c.texId === t.texId && c.tiles === tiles && c.frames.includes(t.frame));
      const viaStruct = t.frame === 0 && structs.some((x) => x.texId === t.texId && x.tiles === tiles);
      return !viaGlobal && !viaStruct;
    });
    expect(missing).toEqual([]);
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
    // All but 0xBCA (bank 1D entry 6, which hud_drawImagePanel can load) and 0xBB8 (the id after bank 1D entry 0xBB7,
    // which a failed load can step to) are never loaded.
    expect({ never: count('never-loaded'), loaded: count('loaded'), none: count(undefined) }).toEqual({ never: 130, loaded: 0, none: 2 });
    expect(st(0x0bca)).toBeUndefined();
    expect(st(0x0bb8)).toBeUndefined();
    // The clock digits below &D_11AD: hud_drawClock reaches them with a negative gHudClockTime.
    for (const id of [0x11aa, 0x11ab, 0x11ac]) expect(st(id)).toBeUndefined();
    // Never loaded and so still guessed: the runs before the TextureDesc list and the mode-menu icons.
    for (const id of [0x0083, 0x008e, 0x0305, 0x0c5b, 0x1267, 0x07b6]) {
      expect(st(id)).toBe('never-loaded');
      expect(ix.entries.get(id)!.guess).toBe(true);
    }
    // Only the dead sky preload of mapbackground.c (gExpansionPak) names these: never loaded, still guessed.
    for (const id of [0x1e0e, 0x1e16, 0x1e17, 0x1e18]) {
      expect(st(id)).toBe('never-loaded');
      expect(ix.entries.get(id)!.guess).toBe(true);
    }
    // Bank 1D entry 6: hud_drawImagePanel reads it as RGBA16, 64 wide; the height comes from the size.
    const bca = ix.entries.get(0x0bca)!;
    expect(bca.guess).toBe(false);
    expect(bca.decidedBy).toBe('code');
    expect(describeInfo(bca.info)).toBe('RGBA16 64x63');
    // A guessed texture the game loads: a model texture table entry (model_loadTextures).
    expect(st(0x07b5)).toBe('loaded');
    // Over the whole pool: the textures no use by the game explains (guessed, or read only by weak evidence).
    const unexplained = [...ix.entries.values()].filter((e) => e.guess || WEAK_KINDS.includes(e.decidedBy!));
    const g = (s: string | undefined) => unexplained.filter((e) => censusOf(e) === s).length;
    const tally = { unexplained: unexplained.length, never: g('never-loaded'), loaded: g('loaded'), none: g(undefined) };
    console.log(`census on US: ${JSON.stringify(tally)}`);
    expect(tally.never + tally.loaded + tally.none).toBe(tally.unexplained);
    expect(tally).toEqual({ unexplained: 993, never: 968, loaded: 5, none: 20 });
    // No texture has contradicting statuses.
    expect([...ix.entries.values()].filter((e) => loadVerdict(e.load).contradiction).map((e) => e.index)).toEqual([]);
    expect(census.status!(ctxOf(ex)).filter((s) => s.status === 'never-loaded').length).toBe(968);
  });
});
