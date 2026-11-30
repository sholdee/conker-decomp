// The evidence sources that close the texture gap: segment-bound loads ('dl-runtime', 'dl-table'), the HUD
// sprite tables (hudtex.ts), the 2D sprite tiles (sprite2dtex.ts), the code-cited id tables and constants
// (codetex.ts) and the HUD models whose segments the HUD code binds (runtimetex.ts CODE_BINDS). Unit tests on
// synthetic bytes, then every local ROM: each source's evidence fits the files it names, the textures it decides
// decode with every byte read or zero fill, and the US totals. Holds no game data.

import { describe, expect, it } from 'vitest';
import { rangeBytes } from '../src/core/bytes.ts';
import type { DlImage, DlTile } from '../src/n64/dl.ts';
import { FMT, SIZ, SIZ_BITS } from '../src/n64/texels.ts';
import { walkTextureState, type TileUse } from '../src/n64/texwalk.ts';
import { dlEvidence, describeInfo, EVIDENCE_RANKS, imageReading, infoBytes, textureIndex, WEAK_KINDS } from '../src/formats/texture/texinfo.ts';
import { findHudIcons, findPlaceValues, hudSpriteDraws } from '../src/formats/texture/hudtex.ts';
import { sprite2dTiles } from '../src/formats/texture/sprite2dtex.ts';
import { CODE_BINDS, codeBindIds, codeBindModel } from '../src/formats/texture/runtimetex.ts';
import { CODE_TEXTURE_TABLES, codeTextureId, OTHER_CODE_IDS } from '../src/formats/texture/codetex.ts';
import { readGameTables, textureWord } from '../src/runtime/tables.ts';
import { ALL, explorer, hasRom } from './roms.ts';

const cmd = (w0: number, w1: number) => [w0 >>> 24, (w0 >>> 16) & 255, (w0 >>> 8) & 255, w0 & 255, w1 >>> 24, (w1 >>> 16) & 255, (w1 >>> 8) & 255, w1 & 255];

const tile = (p: Partial<DlTile> = {}): DlTile => ({
  fmt: 0, siz: 1, line: 4, tmem: 0, palette: 0, cmS: 0, cmT: 0, maskS: 0, maskT: 0, shiftS: 0, shiftT: 0, uls: 0, ult: 0, lrs: 0, lrt: 0, image: 0, ...p,
});

describe('segment-bound readings', () => {
  it('reads a slot image with its own palette as CI, capped by the tile size', () => {
    const img: DlImage = {
      ref: { kind: 'slot', id: 6, offset: 0 }, fmt: FMT.RGBA, siz: SIZ.b8, width: 32, height: 40, palette: 0, oddRowSwap: true, load: 'block',
      tlut: { ref: { kind: 'slot', id: 6, offset: 1024 }, count: 256, mode: 2 },
    };
    const r = imageReading(img, tile({ lrs: 31 << 2, lrt: 31 << 2 }), 256)!;
    expect(describeInfo(r.info)).toBe('CI8 32x32');
    expect(r.info.interleaved).toBe(true);
    expect(r.info.stride).toBe(32);
    // A 16-colour palette does not fit an 8-bit tile; a tile load is not read.
    expect(imageReading(img, undefined, 16)).toBeUndefined();
    expect(imageReading({ ...img, load: 'tile' }, undefined, 256)).toBeUndefined();
    // Without its palette an 8-bit RGBA tile is no format.
    expect(imageReading({ ...img, tlut: undefined }, undefined, false)).toBeUndefined();
  });

  it('reads a load from a bound segment, with the palette at the texture end or on the palette segment', () => {
    const dl = new Uint8Array([
      ...cmd(0xfd500000, 0x06000000), // G_SETTIMG CI 16b, segment 6
      ...cmd(0xf5500000, 0x07000000),
      ...cmd(0xf3000000, 0x071ff000), // G_LOADBLOCK 512 16-bit texels (1024 bytes)
      ...cmd(0xf5480800, 0x00000000), // tile 0: CI 8b, line 4
      ...cmd(0xf2000000, 0x0007c07c), // 32x32
      ...cmd(0xfd100000, 0x06000400), // palette: segment 6 + 0x400
      ...cmd(0xf5000100, 0x06000000),
      ...cmd(0xf0000000, 0x063fc000),
      ...cmd(0xef08ac3f, 0x00552230),
      ...cmd(0x1239a1ae, 0xd095214b),
      ...cmd(0xdf000000, 0),
    ]);
    const uses: TileUse[] = [];
    walkTextureState(dl, (u) => uses.push(u));
    expect(uses).toHaveLength(1);
    const sizes = new Map([[100, 1536], [101, 1024]]);
    const r = dlEvidence(uses[0], sizes, { id: 100, seg: 6 })!;
    expect(r.id).toBe(100);
    expect(describeInfo(r.info)).toBe('CI8 32x32');
    // Not segment 0: no texture index; another segment: nothing.
    expect(dlEvidence(uses[0], sizes)).toBeUndefined();
    expect(dlEvidence(uses[0], sizes, { id: 100, seg: 7 })).toBeUndefined();
    // A texture of another size: the CI tile still gives a reading, which the index rejects (1536 != 1024 bytes).
    expect(infoBytes(dlEvidence(uses[0], sizes, { id: 101, seg: 6 })!.info)).toBe(1536);
  });

  it('ranks the run-time segment evidence with the display lists, the table-only kind below it', () => {
    const rank = (k: string) => EVIDENCE_RANKS.findIndex((r) => (r as string[]).includes(k));
    expect(rank('dl-runtime')).toBe(rank('dl'));
    expect(rank('dl-table')).toBeGreaterThan(rank('dl'));
  });
});

describe('HUD tables by shape', () => {
  it('finds gHudIcons: the longest run of icon records', () => {
    const d = new Uint8Array(0x400);
    const dv = new DataView(d.buffer);
    for (let i = 0; i < 50; i++) {
      const o = 0x40 + i * 8;
      dv.setUint8(o, 1 + (i % 3));
      dv.setUint8(o + 1, 1);
      dv.setUint8(o + 2, 0x80);
      dv.setUint8(o + 3, i % 3);
      dv.setUint32(o + 4, 0x800 + i);
    }
    expect(findHudIcons(d, (id) => id >= 0x800 && id < 0x900)).toEqual({ at: 0x40, count: 50 });
    expect(findHudIcons(d, () => false)).toBeUndefined();
  });
  it('finds gPlaceValues', () => {
    const d = new Uint8Array(0x200);
    const dv = new DataView(d.buffer);
    [1, 10, 100, 1000, 10000, 100000, 1000000].forEach((v, k) => dv.setUint32(0x20 + k * 4, v));
    expect(findPlaceValues(d)).toBe(0x20);
  });
});

for (const v of ALL) {
  describe.skipIf(!hasRom(v))(`texture gap sources on ${v}`, () => {
    it('every new source names textures whose files its reading fits', async () => {
      const ex = await explorer(v);
      const idx = textureIndex(ex);
      expect(idx.issues).toEqual([]);
      const kinds: Record<string, { fit: number; all: number }> = {};
      for (const e of idx.entries.values())
        for (const x of e.evidence) {
          if (!['dl-runtime', 'dl-table', 'code'].includes(x.kind)) continue;
          const k = (kinds[x.kind] ??= { fit: 0, all: 0 });
          k.all++;
          if (x.fits) k.fit++;
        }
      console.log(`${v}: ${JSON.stringify(idx.stats)}; evidence ${JSON.stringify(kinds)}`);
      if (v === 'ects') return; // no retail model formats there: the run-time slots are not decoded
      for (const k of ['dl-runtime', 'dl-table', 'code']) expect(kinds[k].fit / kinds[k].all, k).toBeGreaterThan(0.9);
    });

    it('decodes every texture the new sources decide, reading every byte or zero fill', async () => {
      const ex = await explorer(v);
      const idx = textureIndex(ex);
      let n = 0;
      for (const e of idx.entries.values()) {
        const src = e.evidence.find((x) => x.fits && x.kind === e.decidedBy)?.src ?? '';
        const fresh = e.decidedBy === 'dl-runtime' || e.decidedBy === 'dl-table' || /hudtex|text_drawQueue|MenuOverlay|sprite_|beam_|spriteroutines|fadesprite|blobshadow|motiontrail|overlay\.c/.test(src);
        // an entry decided only by weak evidence without its proofs is shown, not counted (texinfo.ts WEAK_KINDS)
        if (!fresh || e.uncounted) continue;
        n++;
        const d = await ex.decode(`tex/${e.index}`);
        const size = ex.unpacked(`tex/${e.index}`).length;
        expect((d.value as { guess: boolean }).guess).toBe(false);
        // An unread tail (dead: no load reads it) and unread rows (no use found reads them; not counted) are the only
        // bytes left out (docs/formats/textures.md, the unread-tail rule).
        const left = (e.unreadTail ? size - e.unreadTail.at : 0) + (e.unreadRows ? e.unreadRows.end - e.unreadRows.start : 0);
        expect(rangeBytes([...d.covered, ...(d.padding ?? [])]), `tex ${e.index}`).toBe(size - left);
        if (e.unreadTail) expect(d.dead, `tex ${e.index}`).toEqual([{ start: e.unreadTail.at, end: size }]);
      }
      if (v !== 'ects') expect(n).toBeGreaterThan(300);
    });

    it('reads the HUD and 2D sprite grids, the clock and the cash model', async () => {
      const ex = await explorer(v);
      const idx = textureIndex(ex);
      const decided = (id: number | undefined) => id !== undefined && idx.entries.get(id)?.guess === false;
      // Every gHudIcons / menu-table grid starts on a pool texture.
      const draws = hudSpriteDraws(ex, (id) => idx.entries.has(id));
      if (v !== 'ects') expect(draws.filter((d) => d.src.includes('gHudIcons')).length).toBeGreaterThanOrEqual(90);
      for (const d of draws) expect(decided(d.first), `${d.src} first id ${d.first.toString(16)}`).toBe(true);
      // 2D sprites: each tile file is read at the tile size the draw loads.
      const tiles = sprite2dTiles(ex);
      if (v === 'us' || v === 'eu') {
        expect(tiles.length).toBeGreaterThanOrEqual(130);
        const geometry = tiles.filter((t) => t.src.includes('D_800918DC') && t.src.includes('frame 0,')).map((t) => `${t.w}x${t.h}`);
        expect(geometry).toEqual(['64x24', '64x64', '24x24', '24x64']); // 88 x 88 in 64 x 64 tiles
        for (const t of tiles) expect(decided(t.id), t.src).toBe(true);
      }
      if (v === 'us' || v === 'eu') for (const us of OTHER_CODE_IDS) expect(decided(codeTextureId(v, us)), us.toString(16)).toBe(true);
      if (v !== 'ects') {
        const tables = readGameTables(ex.game, ex.version);
        let n = 0;
        for (const b of CODE_BINDS) {
          const ids = codeBindIds(b, v, tables, ex.game.dataVram);
          expect(ids.length, b.src).toBeGreaterThan(0);
          for (const id of ids) {
            // Each bound texture is decided, and the bind's own reading is among its fitting evidence.
            expect(decided(id), `${b.src} ${id.toString(16)}`).toBe(true);
            if (idx.entries.get(id)!.evidence.some((x) => x.fits && x.src.includes(b.src))) n++;
          }
        }
        expect(n).toBeGreaterThan(0);
        // texturetables.c id words that code loads with its own tile setup (blob shadows, trails, the fontdraw frame lists).
        for (const t of CODE_TEXTURE_TABLES)
          for (let k = 0; k < t.count; k++) {
            const id = textureWord(tables, t.vram + k * 4);
            if (id !== undefined) expect(decided(id), `${t.name}[${k}]`).toBe(true);
          }
      }
    });

    it.skipIf(v === 'us' || v === 'ects')('finds the code-bound HUD models under this version\'s numbers', async () => {
      const us = await explorer('us');
      const ex = await explorer(v);
      for (const b of CODE_BINDS) {
        const a = us.unpacked(us.retailAsset([b.bank, b.index])!);
        const n = codeBindModel(v, b.index)!;
        const o = ex.unpacked(ex.retailAsset([b.bank, n])!);
        // The same model: the same size, apart in a few texture id bytes only.
        expect(o.length, `${b.src}: model 0x${n.toString(16)}`).toBe(a.length);
        let diff = 0;
        for (let k = 0; k < a.length; k++) if (a[k] !== o[k]) diff++;
        expect(diff, `${b.src}: model 0x${n.toString(16)}`).toBeLessThan(a.length / 100);
      }
    });

    it('takes evidence from the cutscene attachment table gCutsceneAttachTexIds only with the event that picks the entry', async () => {
      const ex = await explorer(v);
      for (const e of textureIndex(ex).entries.values())
        for (const x of e.evidence)
          if (x.kind === 'dl-runtime' || x.kind === 'dl-table') if (!/\(cutscene t\/6\/[0-9/]+ track \d+: part set \d+ seg[67]Id = gCutsceneAttachTexIds\[\d\]/.test(x.src)) expect(x.src, `tex ${e.index}`).not.toContain('gCutsceneAttachTexIds');
    });

    it.skipIf(v !== 'us')('leaves what no use explains guessed, and says why', async () => {
      const ex = await explorer(v);
      const idx = textureIndex(ex);
      // Not explained by a use: guessed, or decided only by evidence that is not a use by the game (same bytes, a
      // prototype, the file's structure: texinfo.ts WEAK_KINDS).
      const guessed = [...idx.entries.values()].filter((e) => e.guess || (e.decidedBy && WEAK_KINDS.includes(e.decidedBy)));
      // None has a use that fits. The only use such a texture has is a texturetables.c TextureDesc whose reading
      // the file contradicts (a misfit, shown in the view); everything else names it nowhere.
      expect(guessed.every((e) => e.evidence.every((x) => WEAK_KINDS.includes(x.kind) || (!x.fits && x.misfit && x.kind === 'table')))).toBe(true);
      const misfits = guessed.filter((e) => e.evidence.length);
      console.log(`US guesses with a misfit TextureDesc: ${misfits.map((e) => `${e.index.toString(16)} (${e.size} bytes; ${e.evidence[0].src})`).join('; ')}`);
      // A one-row desc reading decides a shorter file: the file is the start of the row.
      const row = [...idx.entries.values()].filter((e) => !e.guess && e.evidence.some((x) => x.fits && x.src.includes('one row of')));
      expect(row.length).toBeGreaterThan(0);
      for (const e of row) expect(e.info.h * e.info.w * SIZ_BITS[e.info.siz]).toBe(e.size * 8);
      // Sky set 4: the 2 x 72 textures between its faces are decided by their structure and proven never loaded
      // (evidence/sky4.ts, test/texture-evidence-sky4.test.ts): no use by the game, but counted.
      const sky4 = idx.skySets![4][0];
      const between = guessed.filter((e) => (e.index >= sky4 + 72 && e.index < sky4 + 144) || (e.index >= sky4 + 216 && e.index < sky4 + 288));
      expect(between.length).toBe(144);
      expect(between.every((e) => e.decidedBy === 'structure' && !e.uncounted && !!e.unused)).toBe(true);
      // The guesses that a texturetables.c word names: the two cutscene part-set textures no event picks
      // (gCutsceneAttachTexIds[1], [2]; evidence/named.ts) and the unread D_800917BC[7]. The two misfit descs now decide their
      // files (0x4B8: the file is texel 0 of row 0; 0xEBF: frame 0, and the rest is never read). Every other guess
      // is named by no word, so no table-driven bind reaches it.
      const words = new Set(readGameTables(ex.game, ex.version).textureWords);
      const named = guessed.filter((e) => words.has(e.index) && !between.includes(e));
      expect(named.length).toBe(9);
      const cutscene = [0, 1, 2, 3, 4].map((k) => textureWord(readGameTables(ex.game, ex.version), 0x80090214 + k * 4)!);
      expect(named.filter((e) => cutscene.includes(e.index)).length).toBe(2);
      expect(named.filter((e) => e.evidence.some((x) => x.misfit)).length).toBe(0);
      expect(guessed.length).toBeLessThanOrEqual(1000);
      const count = (list: typeof guessed) => `${list.length} (${list.reduce((s, e) => s + e.size, 0)} bytes)`;
      console.log(`US: ${count(guessed)} textures no use explains: ${count(guessed.filter((e) => e.guess))} guessed, ${count(guessed.filter((e) => e.uncounted))} read by weak evidence but not counted, ${count(guessed.filter((e) => e.unused))} read and counted (proven never drawn)`);
    });
  });
}
