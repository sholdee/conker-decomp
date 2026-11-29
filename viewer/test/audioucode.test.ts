// The audio-ucode format (src/formats/audio-ucode): rspboot, the audio microcode text and its data, on
// every local ROM. It needs no WebAssembly module: the decoder only reads the two tables of the data.

import { describe, expect, it } from 'vitest';
import { DATA_TOTAL } from '../src/audio/locate.ts';
import type { AudioUcode } from '../src/formats/audio-ucode/index.ts';
import { ALL, explorer, hasRom } from './roms.ts';

// Handler addresses of the 16 commands (IMEM). The microcode is the same in all four ROMs.
const DISPATCH = [0x1ab0, 0x140c, 0x1240, 0x1d40, 0x1268, 0x1ae8, 0x129c, 0x1214, 0x13fc, 0x12fc, 0x13b4, 0x12d0, 0x1fa4, 0x1340, 0x16b8, 0x13ec];

for (const v of ALL) {
  describe.skipIf(!hasRom(v))(`audio microcode on ${v}`, () => {
    it('decodes the three regions with no warnings; only the tables of the data are covered', async () => {
      const ex = await explorer(v);
      const mine = [...ex.assets.values()].filter((a) => a.format === 'audio-ucode').map((a) => a.id).sort();
      expect(mine).toEqual(['fixed/audio_ucode', 'fixed/audio_ucode_data', 'fixed/rspboot']);

      const boot = ex.asset('fixed/rspboot')!;
      const text = ex.asset('fixed/audio_ucode')!;
      const data = ex.asset('fixed/audio_ucode_data')!;
      // src: init/Audio/AudioMgr/audiomgr.c:audio_handleFrame: rspboot is 0xD0 bytes and the text follows it.
      expect(boot.rom.end - boot.rom.start).toBe(0xd0);
      expect(text.rom.start).toBe(boot.rom.end);
      expect(data.rom.end - data.rom.start).toBe(DATA_TOTAL);

      for (const a of [boot, text]) {
        const d = await ex.decode(a);
        const u = d.value as AudioUcode;
        expect(d.warnings ?? []).toEqual([]);
        expect(u.part).toBe(a === boot ? 'boot' : 'text');
        expect(u.words).toBe((a.rom.end - a.rom.start) / 4);
        expect(d.covered).toEqual([]); // code: not decoded
        // The RSP disassembly is part of the view (src/formats/code/space.ts plans the region).
        const rsp = u.listing!.regions.filter((r) => r.kind === 'rsp');
        expect(rsp.length).toBeGreaterThan(0);
        expect(rsp.reduce((n, r) => n + r.end - r.start, 0)).toBe(a.rom.end - a.rom.start);
        expect((await ex.export(a.id, 'asm'))[0].name.endsWith('.s')).toBe(true);
        structuredClone(d);
      }

      const d = await ex.decode(data);
      const u = d.value as AudioUcode;
      expect(d.warnings ?? []).toEqual([]);
      expect(u.part).toBe('data');
      expect(u.overlays).toEqual([{ offset: 0, size: 0xf70, address: 0x1080 }, { offset: 0xf70, size: 0x9c0, address: 0x1238 }]);
      expect(u.dispatch).toEqual(DISPATCH);
      expect(d.covered).toEqual([{ start: 0, end: 0x10 }, { start: 0x10, end: 0x30 }]);
      expect(d.links).toEqual([{ id: 'fixed/audio_ucode', rel: 'microcode text' }]);
      structuredClone(d);
      // The text region holds both parts of the text.
      expect(text.rom.end - text.rom.start).toBeGreaterThanOrEqual(0xf70 + 0x9c0);
    });
  });
}
