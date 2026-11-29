import { describe, expect, it } from 'vitest';
import type { SaveLayout } from '../src/formats/savedata/index.ts';
import { checkAll } from './fullcover.ts';
import { ALL, explorer, hasRom } from './roms.ts';

for (const v of ALL) {
  describe.skipIf(!hasRom(v))(`save data layout on ${v}`, () => {
    it('decodes gSaveEntryBits with full coverage', async () => {
      const ex = await explorer(v);
      expect(await checkAll(ex, ['savedata'])).toEqual({ savedata: 1 });
    });

    it('fits the 69 bytes save_writeSlot clears, and gives one bit per cutscene of bank 0x06', async () => {
      const ex = await explorer(v);
      const a = [...ex.assets.values()].find((x) => x.format === 'savedata')!;
      const s = (await ex.decode(a)).value as SaveLayout;
      expect(s.entries).toHaveLength(69);
      expect(s.packedBytes).toBeLessThanOrEqual(69);
      // save_writeSlot never flushes the last partial byte
      expect(s.storedBits).toBe(Math.floor(s.totalBits / 8) * 8);
      expect(s.lostBits).toBe(s.totalBits % 8);
      expect(s.lost).toHaveLength(s.lostBits);
      expect(s.lostBits).toBe({ us: 2, eu: 2, debug: 2, ects: 3 }[v as string]);
      for (const e of s.entries) {
        expect(e.bits).toBeLessThanOrEqual(64);
        // 1 + the index of the level's last cutscene (0 when the level has none)
        expect(e.bits, `level ${e.level}`).toBe(e.cutscenes ?? 0);
      }
    });
  });
}
