// Code assets: every code asset of every local ROM decodes, and its listing has a row for every byte.

import { describe, expect, it } from 'vitest';
import { u32 } from '../src/core/bytes.ts';
import { findUcodeTable } from '../src/core/ucode.ts';
import { rowExtent } from '../src/formats/code/analyze.ts';
import { code } from '../src/formats/code/index.ts';
import { Lister } from '../src/formats/code/render.ts';
import { codeSpace, entryBss } from '../src/formats/code/space.ts';
import { pairTargets, scanPairs } from '../src/formats/code/pairs.ts';
import { covered } from '../src/formats/code/index.ts';
import { GAME_CODE_VRAM } from '../src/core/gamecode.ts';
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
      expect(ids).toContain('game/code');
      if (v !== 'ects') expect(ids).toContain('game/data');
      // 8 gUcodeRomTable entries + the 3 unreferenced microcodes A, B, C: text and data each.
      expect(ids.filter((id) => id.startsWith('fixed/ucode/')).length).toBe(22);
      for (const k of ['A', 'B', 'C']) for (const h of ['text', 'data']) expect(ids).toContain(`fixed/ucode/${k}.${h}`);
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

    it('places init at 0x10001000 and game .data where the code references gUcodeRomTable', async () => {
      const ex = await explorer(v);
      const init = ex.version.fixed.find((r) => r.id === 'init')!;
      expect(ex.version.initVram).toBe(0x10001000);
      // init's own %hi/%lo references mostly use the TLB view (0x1000xxxx), not KSEG0.
      const t = pairTargets(ex.rom, init.start, init.end, ex.version.initVram);
      const len = init.end - init.start;
      let tlb = 0;
      let kseg0 = 0;
      for (const [a, n] of t) {
        if (a >= 0x10001000 && a < 0x10001000 + len) tlb += n;
        if (a >= 0x80001000 && a < 0x80001000 + len) kseg0 += n;
      }
      expect(tlb, `${tlb} vs ${kseg0}`).toBeGreaterThan(Math.max(10, 5 * kseg0));
      if (v !== 'ects') {
        // src: sequence.c cutscene_loadMicrocodes reads gUcodeRomTable through a %hi/%lo pair.
        const g = ex.game;
        expect(g.dataVram).toBeDefined();
        expect(pairTargets(g.code, 0, g.code.length, GAME_CODE_VRAM).get(g.dataVram! + ex.ucode!.tableAt)).toBeGreaterThan(0);
      }
      // A game-code call into init resolves to an init function.
      const s = await codeSpace(ex);
      expect(s.segs.find((x) => x.id === 'fixed/init' && x.alias === undefined)!.vram).toBe(0x10001000);
    });

    it('splits the unreferenced microcodes by their overlay tables', async () => {
      const ex = await explorer(v);
      const s = await codeSpace(ex);
      for (const k of ['A', 'B', 'C']) {
        const text = ex.ucode!.parts.find((p) => p.id === `${k}.text`)!;
        const data = ex.ucode!.parts.find((p) => p.id === `${k}.data`)!;
        expect(data.range.end - data.range.start).toBe(0x800);
        const r = s.plans.get(`fixed/ucode/${k}.text`)!.regions;
        // Every piece placed in IMEM; any tail is checked zero padding.
        expect(r.filter((x) => x.kind === 'rsp' && x.vram < 0)).toEqual([]);
        for (const x of r.filter((x) => x.kind === 'hex')) {
          expect(x.label).toMatch(/^zero padding/);
          expect(ex.rom.subarray(ex.asset(`fixed/ucode/${k}.text`)!.rom.start + x.start, ex.asset(`fixed/ucode/${k}.text`)!.rom.start + x.end).every((b) => b === 0)).toBe(true);
        }
        expect(text.range.end - text.range.start - text.textLen!).toBeLessThan(16);
        const d = s.plans.get(`fixed/ucode/${k}.data`)!.regions;
        expect(d.some((x) => x.table === 'overlay' && x.start === 0)).toBe(true);
      }
    });

    it('finds the boot .bss and the audio microcode layout', async () => {
      const ex = await explorer(v);
      const adata = ex.version.fixed.find((r) => r.id === 'audio_ucode_data')!;
      const ucode = ex.version.fixed.find((r) => r.id === 'ucode')!;
      // src: entrypoint.s boot_romEntry clears .bss from init_data's end (= ucode_ROM_START, as VRAM).
      // init_data ends with the audio microcode data (its own asset, core/versions.ts bootRegions).
      expect(entryBss(ex.rom).start).toBe(0x80000000 + ucode.start);
      expect(ucode.start).toBe(adata.end);
      const s = await codeSpace(ex);
      const regions = [...s.plans.get('fixed/rspboot')!.regions, ...s.plans.get('fixed/audio_ucode')!.regions.map((r) => ({ ...r, start: r.start + 0xd0, end: r.end + 0xd0 }))];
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
        // Every non-empty pool texture, and gParticleTexInfos[i] -> asset [0, i].
        expect(sizes.links!.length).toBe(ex.pool!.items.filter((t) => !t.empty).length);
        const parts = dl.local.find((s) => s.name === 'gParticleTexInfos')!.links!;
        expect(parts.length).toBe([...Array(69).keys()].filter((i) => ex.asset(`t/0/${i}`)).length);
        for (const k of parts) expect(k.rel).toContain(`gParticleTexInfos[${k.id.split('/')[2]}]`);
        // gRomFiles[0] is the game code block: its parts are linked.
        const il = (await ex.decode('fixed/init_data')).value as CodeListing;
        const rf = il.local.find((s) => s.name === 'gRomFiles')!.links!.map((k) => k.id);
        expect(rf).toContain('game/code');
        expect(rf).toContain('game/data');
        // .data coverage: only map-symbol extents, never the bytes before an input section's first symbol.
        const dcov = covered(dl);
        const mapSyms = dl.local.filter((s) => !s.synthetic && s.obj !== undefined);
        for (const r of dcov) {
          for (let o = r.start; o < r.end; o += 0x40) expect(mapSyms.some((s) => o >= s.offset && o < s.offset + s.size), `0x${o.toString(16)}`).toBe(true);
        }
        // gAudioUcodeData (the audio microcode data) is shown as hex: only its overlay table is covered.
        const icov = covered(il);
        const asp = il.local.find((s) => s.name === 'gAudioUcodeData');
        if (asp) {
          const n = icov.reduce((t, r) => t + Math.max(0, Math.min(r.end, asp.offset + asp.size) - Math.max(r.start, asp.offset)), 0);
          expect(n).toBeLessThan(0x100);
        }
      });
    } else {
      it('matches the US microcode bytes and finds functions without a map', async () => {
        const ex = await explorer(v);
        if (hasRom('us')) {
          const us = await explorer('us');
          const a = us.version.fixed.find((r) => r.id === 'ucode')!;
          const b = ex.version.fixed.find((r) => r.id === 'ucode')!;
          expect(Buffer.compare(us.rom.subarray(a.start, a.end), ex.rom.subarray(b.start, b.end))).toBe(0);
          const ia = us.version.fixed.find((r) => r.id === 'rspboot')!.start;
          const ib = ex.version.fixed.find((r) => r.id === 'rspboot')!.start;
          // rspboot + the audio microcode text (0x1A00 bytes) are the same in every version.
          expect(Buffer.compare(us.rom.subarray(ia, ia + 0x1a00), ex.rom.subarray(ib, ib + 0x1a00))).toBe(0);
        }
        const l = (await ex.decode('game/code')).value as CodeListing;
        expect(l.mapped).toBe(false);
        expect(l.local.filter((s) => s.kind === 'func').length).toBeGreaterThan(3000);
        // symbol_addrs.<v>.txt names init functions (osCreateThread is in every list).
        const init = (await ex.decode('fixed/init')).value as CodeListing;
        expect(init.local.find((s) => s.name === 'osCreateThread')).toMatchObject({ kind: 'func', synthetic: undefined });
        expect(init.local[0].vram).toBe(0x10001000);
        // Game code calls into init resolve by name.
        const x = new Lister(l);
        let named = 0;
        for (let i = 0; i < x.rowCount && named < 5; i++) if (x.kind(i) === R.INSN && /jal\s+(osCreateThread|bzero|osSetThreadPri|osStartThread|osRecvMesg|osSendMesg)\b/.test(x.text(i))) named++;
        expect(named).toBeGreaterThan(0);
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

  it('pairs %hi/%lo through the IDO addu index form', () => {
    // lui $at, 0x8008 ; addu $at, $at, $t6 ; lw $t7, -0x1234($at) ; lui $v0, 0x8009 ; addu $v0, $v0, $v1 (x2) ; lw $a0, 0x10($v0) ; jr $ra ; nop
    const words = [0x3c018008, 0x002e0821, 0x8c2fedcc, 0x3c028009, 0x00431021, 0x00431021, 0x8c440010, 0x03e00008, 0];
    const b = new Uint8Array(words.length * 4);
    words.forEach((w, k) => new DataView(b.buffer).setUint32(k * 4, w));
    const got: [number, number, number][] = [];
    scanPairs(b, 0, b.length, 0x15000000, { pair: (l, o, a) => got.push([l, o, a]) });
    // The first pair survives `addu $at, $at, $t6`.
    expect(got[0]).toEqual([0, 8, 0x8007edcc]);
    // `addu $v0, $v0, $v1` keeps $v0's high half too, so a second index add still pairs.
    expect(got[1]).toEqual([12, 24, 0x80090010]);
    // addu $at, $t6, $at (the index first) is the same form.
    const c = new Uint8Array(12);
    [0x3c018008, 0x01c10821, 0x8c2f0004].forEach((w, k) => new DataView(c.buffer).setUint32(k * 4, w));
    expect([...pairTargets(c, 0, 12, 0x15000000).keys()]).toEqual([0x80080004]);
    // Any other write to the register ends the high half.
    const d = new Uint8Array(12);
    [0x3c018008, 0x00010840, 0x8c2f0004].forEach((w, k) => new DataView(d.buffer).setUint32(k * 4, w)); // sll $at, $at, 1
    expect(pairTargets(d, 0, 12, 0x15000000).size).toBe(0);
  });
});
