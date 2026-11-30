// The load census (src/formats/texture/evidence/census.ts): which pool textures the game can load. Unit tests of
// the walks on synthetic bytes, then the US ROM: the dyntrace sweep's ids all lie in the enumerated set (the check
// on the enumeration), and the package's counts. Holds no game data: ids, counts and reading names only.

import { describe, expect, it } from 'vitest';
import {
  census,
  censusId,
  CALL_SITES,
  CLOCK_CONSTANT_CALLS,
  CLOCK_VARIABLE_CALLS,
  SINGLE_ID_DESC_TAILS,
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
import { looksLikeSeqFile, parseSeqFile } from '../src/formats/cutscene/seqfile.ts';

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
    // 0xBB8: the second tile of the image panel is its only load path, so the game reads rows 0-21 as RGBA16 64 wide
    // (one tile, 2816 bytes); the other 2816 bytes are an unread tail.
    const bb8 = ix.entries.get(0x0bb8)!;
    expect(`${bb8.decidedBy} ${describeInfo(bb8.info)}`).toBe('code RGBA16 64x22');
    expect(bb8.unreadTail?.at).toBe(2816);
    // The clock digits below AssetSym_11AD: gHudClockTime is never negative, so hud_drawClock never loads them.
    for (const id of [0x11aa, 0x11ab, 0x11ac]) expect(st(id)).toBe('never-loaded');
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
    // Bank 1D entry 6: hud_drawImagePanel reads its rows 0-43 as RGBA16, 64 wide (two tiles); the image panel is its
    // only load path, so bytes 5632-8063 are an unread tail.
    const bca = ix.entries.get(0x0bca)!;
    expect(bca.guess).toBe(false);
    expect(bca.decidedBy).toBe('code');
    expect(describeInfo(bca.info)).toBe('RGBA16 64x44');
    expect(bca.unreadTail?.at).toBe(5632);
    // A guessed texture the game loads: a model texture table entry (model_loadTextures).
    expect(st(0x07b5)).toBe('loaded');
    // Over the whole pool: the textures no use by the game explains (guessed, or read only by weak evidence).
    const unexplained = [...ix.entries.values()].filter((e) => e.guess || WEAK_KINDS.includes(e.decidedBy!));
    const g = (s: string | undefined) => unexplained.filter((e) => censusOf(e) === s).length;
    const tally = { unexplained: unexplained.length, never: g('never-loaded'), loaded: g('loaded'), none: g(undefined) };
    console.log(`census on US: ${JSON.stringify(tally)}`);
    expect(tally.never + tally.loaded + tally.none).toBe(tally.unexplained);
    expect(tally).toEqual({ unexplained: 990, never: 971, loaded: 5, none: 14 });
    // No texture has contradicting statuses.
    expect([...ix.entries.values()].filter((e) => loadVerdict(e.load).contradiction).map((e) => e.index)).toEqual([]);
    expect(census.status!(ctxOf(ex)).filter((s) => s.status === 'never-loaded').length).toBe(971);
  });
});

// The clock proof and the single-id desc tail, on US and on EU. EU runs the US code relinked (the census on EU), its task
// scripts make the same command calls at the same offsets (the EU files differ in PAL counts and zone ids: task 163
// stores 3000, 6750 and 25 in bss[0] where US stores 3600, 8100 and 30), and its cutscenes give the same clock values.
for (const ver of ['us', 'eu'] as const)
  describe.skipIf(!hasRom(ver))(`census proofs on ${ver}`, () => {
    it('finds every writer of gHudClockTime in the scripts and the cutscenes as reviewed (CLOCK_NOT_NEGATIVE)', async () => {
      const ex = await explorer(ver);
      const f = ex.format('taskscript')!;
      const constant: string[] = [];
      const variable: string[] = [];
      let scripts = 0;
      for (const a of ex.assets.values()) {
        if (a.format !== 'taskscript') continue;
        const v = (f.decode(ex.unpacked(a), a, ex) as { value: { insns: { off: number; call?: { name: string; values: (number | null)[] } }[] } }).value;
        scripts++;
        for (const r of v.insns) {
          const c = r.call;
          // The interpreter (scriptinterp.s) sends `command` to gScriptCommandHandlers[((word >> 12) & 0xF) - 1]; class
          // 15 is script_miscCommand, whose opcode (the second word) 2 sets gHudClockTime = a[0].
          if (!c || c.name !== 'command') continue;
          const [word, op] = c.values;
          const opcode2 = op === 2 || op === null || op === undefined;
          if (word !== null && word !== undefined) {
            if (((word >> 12) & 0xf) === 15 && opcode2) constant.push(`${a.id} ${r.off.toString(16)} ${c.values.slice(2).join(',')}`);
          } else if (opcode2) variable.push(`${a.id} ${r.off.toString(16)}`);
        }
      }
      expect(scripts).toBeGreaterThan(150);
      // Task 163 sends bss[0] (not a constant) in all three.
      expect(constant).toEqual(CLOCK_CONSTANT_CALLS.map(([id, o]) => `${id} ${o.toString(16)} `));
      expect(variable.sort()).toEqual(CLOCK_VARIABLE_CALLS.map(([id, o]) => `${id} ${o.toString(16)}`).sort());
      // Cutscene event 0x81 of type 5: gHudClockTime = unk6 (s16) * 30, never negative.
      const values: number[] = [];
      // Every file of bank 6 is a cutscene file that parses: a file the scan skipped could hold another clock event.
      let files = 0;
      const skipped: string[] = [];
      for (const a of ex.assets.values()) {
        if (a.bank !== 0x06 || !a.path) continue;
        files++;
        let events;
        try {
          const b = ex.unpacked(a);
          if (!looksLikeSeqFile(b)) {
            skipped.push(`${a.id}: not a cutscene file`);
            continue;
          }
          events = parseSeqFile(b).file.events;
        } catch (e) {
          skipped.push(`${a.id}: ${(e as Error).message}`);
          continue;
        }
        for (const list of events) for (const e of list ?? []) if (e.type === 5 && e.value === 0x81) values.push(e.a6 << 16 >> 16);
      }
      expect(files).toBe(483);
      expect(skipped).toEqual([]);
      expect(values.length).toBe(18);
      expect(Math.min(...values)).toBe(0);
      expect(Math.max(...values)).toBe(270);
    });

    it('reads 0xEBF (EU 0xEC1) with its single-id desc and marks the rest never read', async () => {
      const ex = await explorer(ver);
      expect(SINGLE_ID_DESC_TAILS.map((t) => t.name)).toEqual(['D_80091858']);
      const reach = reachableIds(ctxOf(ex));
      expect([...reach.get(censusId(ver, 0xebf))!]).toEqual(['unit: texturetables.c word @0x80091858']);
      const e = textureIndex(ex).entries.get(censusId(ver, 0xebf))!;
      expect(`${e.decidedBy} ${describeInfo(e.info)} ${e.unreadTail?.at}`).toBe('table I4 64x64 2048');
    });
  });
