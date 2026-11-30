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

/**
 * The least dead-data count each version must keep (a drop means a proof was lost). Now: US and EU 486, debug 43,
 * ECTS 37 (the prototype census proves little while the icon index of text_drawQueue and the HUD menu table indices
 * are not bounded; the menu indices cost debug 2 and ECTS 5).
 */
const MIN_DEAD: Record<VersionId, number> = { us: 486, eu: 486, debug: 43, ects: 37 };
/**
 * Files whose only load path reads a prefix, so that the rest is dead: census.ts SINGLE_ID_DESC_TAILS (0xEBF, EU
 * 0xEC1), the id after a bank 1D image (0xBB8, EU 0xBBA: one 64x22 tile) and bank 1D entry 6 (0xBCA, EU 0xBCC: two
 * tiles). Debug 0xBED (its entry 6) has another source in the reachable set, so its rows past 44 are only not counted.
 */
const TAILS: Record<VersionId, number> = { us: 3, eu: 3, debug: 0, ects: 0 };

for (const v of ALL)
  describe.skipIf(!hasRom(v))(`dead texture data (${v})`, () => {
    it('marks only never-drawn guesses as dead data, and never as decoded', async () => {
      const ex = await explorer(v);
      let dead = 0;
      let tails = 0;
      for (const a of ex.assets.values()) {
        if (a.format !== 'texture') continue;
        const d = await ex.decode(a);
        if (!d.dead?.length) continue;
        const val = d.value as TextureValue;
        if (val.unreadTail) {
          // A file whose only load path reads a prefix: the reading covers the prefix, the tail is dead.
          expect(d.dead, a.id).toEqual([{ start: val.unreadTail.at, end: val.size }]);
          expect(d.covered?.every((r) => r.end <= val.unreadTail!.at), a.id).toBe(true);
          tails++;
          continue;
        }
        dead++;
        expect(val.guess || !!val.uncounted, a.id).toBe(true);
        expect(val.load?.status === 'never-loaded' || val.load?.status === 'loaded-never-drawn', a.id).toBe(true);
        expect(d.covered, a.id).toEqual([]);
      }
      expect(dead).toBeGreaterThanOrEqual(MIN_DEAD[v]);
      expect(tails).toBe(TAILS[v]);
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
