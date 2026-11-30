// Identified dead texture data (the owner's decision of 2026-11-29): a texture the game provably never draws, whose
// format no evidence fixes, counts as identified but never as decoded. The never-drawn proofs come from the load census
// (US: static enumeration plus dyntrace runs; EU: the US proofs carried to the EU code; debug and ECTS: their own code,
// textures.md), so each version has the dead data its proofs reach.
import { describe, expect, it } from 'vitest';
import { loadVerdict } from '../src/formats/texture/evidence/types.ts';
import type { TextureValue } from '../src/formats/texture/index.ts';
import { textureIndex } from '../src/formats/texture/texinfo.ts';
import type { VersionId } from '../src/core/versions.ts';
import { ALL, explorer, hasRom } from './roms.ts';

/** The least dead-data count each version must keep (a drop means a proof was lost). */
const MIN_DEAD: Record<VersionId, number> = { us: 400, eu: 400, debug: 0, ects: 0 };

for (const v of ALL)
  describe.skipIf(!hasRom(v))(`dead texture data (${v})`, () => {
    it('marks only never-drawn guesses as dead data, and never as decoded', async () => {
      const ex = await explorer(v);
      let dead = 0;
      for (const a of ex.assets.values()) {
        if (a.format !== 'texture') continue;
        const d = await ex.decode(a);
        if (!d.dead?.length) continue;
        const val = d.value as TextureValue;
        dead++;
        expect(val.guess || !!val.uncounted, a.id).toBe(true);
        expect(val.load?.status === 'never-loaded' || val.load?.status === 'loaded-never-drawn', a.id).toBe(true);
        expect(d.covered, a.id).toEqual([]);
      }
      expect(dead).toBeGreaterThanOrEqual(MIN_DEAD[v]);
    });

    it('marks every never-drawn guess as dead data', async () => {
      // The other direction, from the texture index: every guessed or uncounted reading whose load statuses prove that
      // the game never draws the texture is dead data, over the whole file.
      const ex = await explorer(v);
      const idx = textureIndex(ex);
      for (const [id, e] of idx.entries) {
        if (!(e.guess || e.uncounted) || !loadVerdict(e.load).notDrawn) continue;
        const a = ex.asset(`tex/${id}`);
        expect(a, `tex/${id}`).toBeDefined();
        const d = await ex.decode(a!);
        const tv = d.value as TextureValue;
        expect(d.dead, a!.id).toEqual([{ start: 0, end: tv.size }]);
        expect(tv.deadData, a!.id).toBe(true);
      }
    });

    it('counts dead data as identified and not as decoded', async () => {
      const r = await (await explorer(v)).coverage();
      if (MIN_DEAD[v] > 0) expect(r.bytes.dead).toBeGreaterThan(0);
      const t = r.formats.texture;
      expect(t.coveredUnpacked + t.deadUnpacked).toBeLessThanOrEqual(t.unpacked);
    });
  });
