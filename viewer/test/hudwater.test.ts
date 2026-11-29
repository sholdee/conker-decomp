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
      expect(d.links?.[0]?.id).toMatch(/^t\/\d+\/185$/);
    });
  });
}
