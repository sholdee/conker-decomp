// The cartridge header (fixed/header) and the game code page table (game/header): docs/formats/containers.md.

import { execFileSync } from 'node:child_process';
import { resolve } from 'node:path';
import { describe, expect, it } from 'vitest';
import type { PageTable, RomHeader } from '../src/formats/rom/index.ts';
import { checkAll } from './fullcover.ts';
import { ALL, explorer, hasRom, romPath } from './roms.ts';

const PAGES: Record<string, number> = { us: 507, eu: 507, debug: 524 };

for (const v of ALL) {
  describe.skipIf(!hasRom(v))(`ROM structure on ${v}`, () => {
    it('decodes the header and the page table with 100% coverage', async () => {
      const ex = await explorer(v);
      const counts = await checkAll(ex, ['romheader', 'pagetable']);
      expect(counts).toEqual(v === 'ects' ? { romheader: 1 } : { romheader: 1, pagetable: 1 });
    });

    it('header: the CRCs match tools/n64crc.py and the fields read as the cartridge has them', async () => {
      const ex = await explorer(v);
      const h = (await ex.decode(ex.asset('fixed/header')!)).value as RomHeader;
      expect(h.crc.ok).toBe(true);
      // The Python tool computes the same pair (its --check exits 0 only on a match).
      const out = execFileSync('python3', [resolve(import.meta.dirname, '../../tools/n64crc.py'), romPath(v), '--check'], { encoding: 'utf8' });
      const hx = (n: number) => n.toString(16).toUpperCase().padStart(8, '0');
      expect(out).toContain(`computed ${hx(h.crc.computed[0])} ${hx(h.crc.computed[1])}: OK`);
      expect(h.gameCode).toBe(v === 'eu' ? 'NFUP' : 'NFUE');
      expect(h.title.startsWith(v === 'ects' ? 'CBFD ECTS' : 'CONKER BFD')).toBe(true);
      // IPL3 jumps to the entry point: init_VRAM's KSEG0 alias, where boot_romEntry starts.
      expect(h.entry).toBe(0x80001000);
      expect(h.clockRate).toBe(0);
      expect(h.pi).toEqual({ latency: 0x40, pulseWidth: 0x12, pageSize: 7, release: 3 });
    });

    it.skipIf(v === 'ects')('page table: one offset per page, increasing, ending where the pages end', async () => {
      const ex = await explorer(v);
      const a = ex.asset('game/header')!;
      const t = (await ex.decode(a)).value as PageTable;
      expect(t.pages).toHaveLength(PAGES[v]);
      const code = ex.asset('game/code')!;
      expect(t.pages[0].rom).toBe(code.rom.start);
      expect(a.rom.start + t.endOffset).toBe(code.rom.end);
      expect(t.dataRom).toBe(ex.asset('game/data')!.rom.start);
      for (const p of t.pages) {
        expect(p.vram).toBe(0x15000000 + p.index * 0x1000);
        expect(p.stored).toBeGreaterThan(0);
        if (p.index + 1 < t.pages.length) expect(p.unpacked).toBe(0x1000);
      }
      // The pages unpack to the game code (gamecode.ts reads the same table); the last one is short.
      expect(t.pages.reduce((n, p) => n + p.unpacked, 0)).toBe(ex.game.code.length);
    });
  });
}
