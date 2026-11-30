// Identified dead texture data (the owner's decision of 2026-11-29): a texture the game provably never draws,
// whose format no evidence fixes, counts as identified but never as decoded.
import { describe, expect, it } from 'vitest';
import type { TextureValue } from '../src/formats/texture/index.ts';
import { explorer, hasRom } from './roms.ts';

// US and EU: the never-drawn proofs exist for those two (EU: the US proofs carried to the EU code).
for (const v of ['us', 'eu'] as const)
  describe.skipIf(!hasRom(v))(`dead texture data (${v})`, () => {
    it('marks only never-drawn guesses as dead data, and never as decoded', async () => {
      const ex = await explorer(v);
      let dead = 0;
      for (const a of ex.assets.values()) {
        if (a.format !== 'texture') continue;
        const d = await ex.decode(a);
        const val = d.value as TextureValue;
        if (!d.dead?.length) continue;
        dead++;
        expect(val.guess || !!val.uncounted, a.id).toBe(true);
        expect(val.load?.status === 'never-loaded' || val.load?.status === 'loaded-never-drawn', a.id).toBe(true);
        expect(d.covered, a.id).toEqual([]);
      }
      expect(dead).toBeGreaterThan(400);
    });

    it('counts dead data as identified and not as decoded', async () => {
      const ex = await explorer(v);
      const r = await ex.coverage();
      expect(r.bytes.dead).toBeGreaterThan(0);
      expect(r.formats.texture.deadUnpacked).toBeGreaterThan(0);
      expect(r.formats.texture.coveredUnpacked + r.formats.texture.deadUnpacked).toBeLessThanOrEqual(r.formats.texture.unpacked);
    });
  });
