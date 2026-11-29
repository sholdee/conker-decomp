// Code assets: every code asset of every local ROM decodes, and its listing has a row for every byte.

import { describe, expect, it } from 'vitest';
import { u32 } from '../src/core/bytes.ts';
import { findUcodeTable } from '../src/core/ucode.ts';
import { rowExtent } from '../src/formats/code/analyze.ts';
import { code } from '../src/formats/code/index.ts';
import { Lister } from '../src/formats/code/render.ts';
import { codeSpace, entryBss } from '../src/formats/code/space.ts';
import { R, type CodeListing } from '../src/formats/code/types.ts';
import { US_SYMBOLS } from '../src/gen/symbols.us.ts';
import { MAP_NAMES, MAP_SYMBOLS } from '../src/gen/map.us.ts';
import { ALL, explorer, hasRom } from './roms.ts';

const codeAssets = (ex: Awaited<ReturnType<typeof explorer>>) => [...ex.assets.values()].filter((a) => a.format === 'code' || a.format === 'ucode');

/** VRAM of a map symbol by name (map.us.ts). */
function mapSymbol(name: string): number | undefined {
  const names = MAP_NAMES.split(' ');
  let v = 0;
  for (let i = 0; i < names.length; i++) {
    v += MAP_SYMBOLS[i * 2];
    if (names[i] === name) return v;
  }
  return undefined;
}

for (const v of ALL) {
  describe.skipIf(!hasRom(v))(`code ${v}`, () => {
    it('claims every code region', async () => {
      const ex = await explorer(v);
      const ids = codeAssets(ex).map((a) => a.id);
      for (const id of ['fixed/boot', 'fixed/init', 'fixed/init_data', 'fixed/debugger']) expect(ids).toContain(id);
      expect(ids).toContain(v === 'ects' ? 'game' : 'game/code');
      if (v !== 'ects') expect(ids).toContain('game/data');
      expect(ids.filter((id) => id.startsWith('fixed/ucode/')).length).toBe(18);
      // Nothing of category code is left to the raw format.
      expect([...ex.assets.values()].filter((a) => a.category === 'code' && a.format === 'raw').map((a) => a.id)).toEqual([]);
    });

    it('splits the microcode block by gUcodeRomTable', async () => {
      const ex = await explorer(v);
      expect(ex.ucode).toBeDefined();
      const uc = ex.version.fixed.find((r) => r.id === 'ucode')!;
      const parts = [...ex.assets.values()].filter((a) => a.id.startsWith('fixed/ucode/')).map((a) => a.rom).sort((a, b) => a.start - b.start);
      expect(parts[0].start).toBe(uc.start);
      for (let i = 1; i < parts.length; i++) expect(parts[i].start).toBe(parts[i - 1].end);
      expect(parts[parts.length - 1].end).toBe(uc.end);
      // The table is the same in every version.
      expect(ex.ucode!.entries[0]).toEqual({ textStart: 0x4560, textEnd: 0x5a70, dataStart: 0x10460, dataEnd: 0x10b20 });
      if (v === 'us') {
        // src: sequence.c gUcodeRomTable (static: its address comes from symbol_addrs.us.txt via map.us.ts)
        expect(ex.game.dataVram! + ex.ucode!.tableAt).toBe(mapSymbol('gUcodeRomTable'));
        expect(findUcodeTable(ex.game.data!)!.at).toBe(ex.ucode!.tableAt);
      }
    });

    it('decodes every code asset with a row for every byte', async () => {
      const ex = await explorer(v);
      for (const a of codeAssets(ex)) {
        const d = await ex.decode(a);
        const l = d.value as CodeListing;
        expect(d.warnings, a.id).toBeUndefined();
        expect(l.bytes.length, a.id).toBe(ex.unpacked(a).length);
        // Rows tile [0, length): each byte is on exactly one row, in order.
        let at = 0;
        for (let k = 0; k < l.rows.length; k += 3) {
          const n = rowExtent(l.rows[k], l.rows[k + 2]);
          if (!n) continue;
          expect(l.rows[k + 1], `${a.id} row ${k / 3}`).toBe(at);
          at += n;
        }
        expect(at, a.id).toBe(l.bytes.length);
        expect(l.stats.viewable).toBe(l.bytes.length);
        // Regions tile the asset too.
        for (let i = 1; i < l.regions.length; i++) expect(l.regions[i].start).toBe(l.regions[i - 1].end);
        expect(l.regions[l.regions.length - 1].end).toBe(l.bytes.length);
        for (const r of d.covered) expect(r.end).toBeLessThanOrEqual(l.bytes.length);
        // Every row renders.
        const x = new Lister(l);
        const step = Math.max(1, Math.floor(x.rowCount / 2000));
        for (let i = 0; i < x.rowCount; i += step) x.text(i);
      }
    });

    it('finds the boot .bss and the audio microcode layout', async () => {
      const ex = await explorer(v);
      const idata = ex.version.fixed.find((r) => r.id === 'init_data')!;
      const ucode = ex.version.fixed.find((r) => r.id === 'ucode')!;
      // src: entrypoint.s boot_romEntry clears .bss from init_data's end (= ucode_ROM_START, as VRAM).
      expect(entryBss(ex.rom).start).toBe(0x80000000 + ucode.start);
      expect(ucode.start).toBe(idata.end);
      const s = await codeSpace(ex);
      const regions = s.plans.get('fixed/init_data')!.regions;
      // rspboot, then the audio text pieces placed by the overlay table in its data, at IMEM 0x080 first.
      expect(regions[0]).toMatchObject({ kind: 'rsp', start: 0, end: 0xd0, vram: 0x04001000 });
      expect(regions[1]).toMatchObject({ kind: 'rsp', start: 0xd0, vram: 0x04001080 });
      expect(regions.filter((r) => r.kind === 'rsp' && r.vram < 0)).toEqual([]);
      // Every graphics microcode text piece is placed in IMEM by its overlay table.
      for (let i = 0; i < 8; i++) {
        const t = s.plans.get(`fixed/ucode/${i}.text`)!.regions;
        expect(t.filter((r) => r.kind === 'rsp' && r.vram < 0), `ucode ${i}`).toEqual([]);
        expect(t[0]).toMatchObject({ start: 0, end: 0xf80, vram: 0x04001080 });
      }
    });

    it('exports .s text', async () => {
      const ex = await explorer(v);
      const files = await ex.export('fixed/debugger', 'asm');
      expect(files.length).toBe(1);
      const text = files[0].data as string;
      expect(text.split('\n').length).toBeGreaterThan(4000);
      expect(text).toContain('glabel ');
      expect(text).toMatch(/\/\* [0-9A-F]{6} 16000000 [0-9A-F]{8} \*\//);
    });

    if (v === 'us') {
      it('names US code from the linker map', async () => {
        const ex = await explorer(v);
        const l = (await ex.decode('game/code')).value as CodeListing;
        expect(l.mapped).toBe(true);
        expect(l.local.filter((s) => s.kind === 'func' && !s.synthetic).length).toBeGreaterThan(5000);
        expect(l.local[0]).toMatchObject({ vram: 0x15000000, kind: 'func' });
        expect(l.objs[0].path).toMatch(/^src\/game\/.*\.c$/);
        expect(l.pairs.at.length).toBeGreaterThan(20000);
        // A jal into init resolves to its map name.
        const x = new Lister(l);
        let named = 0;
        for (let i = 0; i < 2000; i++) if (x.kind(i) === R.INSN && x.text(i).includes('jal ') && !x.text(i).includes('0x')) named++;
        expect(named).toBeGreaterThan(20);
        // .data symbols that are assets link to them.
        const dl = (await ex.decode('game/data')).value as CodeListing;
        const sizes = dl.local.find((s) => s.name === 'gTextureRomSizes')!;
        expect(sizes.vram).toBe(US_SYMBOLS.gTextureRomSizes);
        expect(sizes.links?.[0].id).toMatch(/^tex\//);
        expect(dl.local.find((s) => s.name === 'gUcodeRomTable')!.links!.length).toBe(16);
      });
    } else {
      it('matches the US microcode bytes and finds functions without a map', async () => {
        const ex = await explorer(v);
        if (hasRom('us')) {
          const us = await explorer('us');
          const a = us.version.fixed.find((r) => r.id === 'ucode')!;
          const b = ex.version.fixed.find((r) => r.id === 'ucode')!;
          expect(Buffer.compare(us.rom.subarray(a.start, a.end), ex.rom.subarray(b.start, b.end))).toBe(0);
          const ia = us.version.fixed.find((r) => r.id === 'init_data')!.start;
          const ib = ex.version.fixed.find((r) => r.id === 'init_data')!.start;
          // rspboot + the audio microcode text (0x1A00 bytes) are the same in every version.
          expect(Buffer.compare(us.rom.subarray(ia, ia + 0x1a00), ex.rom.subarray(ib, ib + 0x1a00))).toBe(0);
        }
        const l = (await ex.decode(v === 'ects' ? 'game' : 'game/code')).value as CodeListing;
        expect(l.mapped).toBe(false);
        expect(l.local.filter((s) => s.kind === 'func').length).toBeGreaterThan(3000);
        if (v !== 'ects') {
          // game .data VRAM derived from the boot .bss (checked against the code's references).
          const dl = (await ex.decode('game/data')).value as CodeListing;
          expect(dl.regions[0].vram).toBeGreaterThan(0x80000000);
          expect(l.pairs.at.length).toBeGreaterThan(10000);
        }
        expect(u32(l.bytes, 0)).not.toBe(0);
      });
    }
  });
}

describe('code format', () => {
  it('only claims code assets', () => {
    expect(code.match({ id: 't/1/2', category: 'characters' } as never, undefined as never)).toBe(false);
  });
});
