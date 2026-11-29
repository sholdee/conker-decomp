import { describe, expect, it } from 'vitest';
import type { WaterShape } from '../src/formats/hudwater/index.ts';
import { checkAll } from './fullcover.ts';
import { ALL, explorer, hasRom } from './roms.ts';

for (const v of ALL) {
  describe.skipIf(!hasRom(v))(`HUD water-stage shapes on ${v}`, () => {
    it('decodes the WaterBase array with full coverage and links model 0xB9', async () => {
      const ex = await explorer(v);
      expect(await checkAll(ex, ['hudwater'])).toEqual({ hudwater: 1 });
      const a = [...ex.assets.values()].find((x) => x.format === 'hudwater')!;
      const d = await ex.decode(a);
      const s = d.value as WaterShape;
      expect(ex.unpacked(a).length % 10).toBe(0);
      expect(s.verts.length).toBeGreaterThan(220); // hud_updateWaterSurface colours vertices up to 220+
      // US 0xB9 is debug 0xB8 and ECTS 0xB3 (anim/instance.ts bank09Id): the same 0x1688-byte file in every version.
      const id = { us: 0xb9, eu: 0xb9, debug: 0xb8, ects: 0xb3 }[v];
      expect(d.links?.[0]?.id).toBe(ex.retailId([0x09, id]));
      expect(ex.unpacked(d.links![0].id).length).toBe(0x1688);
    });
  });
}
