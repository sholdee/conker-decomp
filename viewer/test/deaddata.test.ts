// Identified dead texture data (the owner's decision of 2026-11-29): a texture the game provably never draws,
// whose format no evidence fixes, counts as identified but never as decoded.
import { describe, expect, it } from 'vitest';
import type { TextureValue } from '../src/formats/texture/index.ts';
import { loadVerdict, textureIndex } from '../src/formats/texture/texinfo.ts';
import type { VersionId } from '../src/core/versions.ts';
import { explorer, hasRom } from './roms.ts';

describe.skipIf(!hasRom('us'))('dead texture data (US)', () => {
  it('marks only never-drawn guesses as dead data, and never as decoded', async () => {
    const ex = await explorer('us');
    let dead = 0;
    for (const a of ex.assets.values()) {
      if (a.format !== 'texture') continue;
      const d = await ex.decode(a);
      const v = d.value as TextureValue;
      if (!d.dead?.length) continue;
      dead++;
      expect(v.guess || !!v.uncounted, a.id).toBe(true);
      expect(v.load?.status === 'never-loaded' || v.load?.status === 'loaded-never-drawn', a.id).toBe(true);
      expect(d.covered, a.id).toEqual([]);
    }
    expect(dead).toBeGreaterThan(400);
  });

  it('marks every never-drawn guess as dead data', async () => {
    // The other direction, from the texture index: every guessed or uncounted reading whose load statuses prove that
    // the game never draws the texture is dead data, over the whole file.
    const ex = await explorer('us');
    const idx = textureIndex(ex);
    let n = 0;
    for (const [id, e] of idx.entries) {
      if (!(e.guess || e.uncounted) || !loadVerdict(e.load).notDrawn) continue;
      const a = ex.asset(`tex/${id}`);
      expect(a, `tex/${id}`).toBeDefined();
      const d = await ex.decode(a!);
      const tv = d.value as TextureValue;
      expect(d.dead, a!.id).toEqual([{ start: 0, end: tv.size }]);
      expect(tv.deadData, a!.id).toBe(true);
      n++;
    }
    expect(n).toBeGreaterThan(400);
  });

  it('counts dead data as identified and not as decoded', async () => {
    const ex = await explorer('us');
    const r = await ex.coverage();
    expect(r.bytes.dead).toBeGreaterThan(0);
    expect(r.formats.texture.deadUnpacked).toBeGreaterThan(0);
    expect(r.formats.texture.coveredUnpacked + r.formats.texture.deadUnpacked).toBeLessThanOrEqual(r.formats.texture.unpacked);
  });
});

// The never-drawn proofs (the load census and evidence/named.ts) exist for US only, so no other version has dead data.
// When proofs reach a version (open-questions.md, T3), this test fails for it: then move that version into the US
// tests above.
for (const v of ['eu', 'debug', 'ects'] as VersionId[]) {
  describe.skipIf(!hasRom(v))(`dead texture data (${v})`, () => {
    it('has none, because the never-drawn proofs are for US only', async () => {
      const r = await (await explorer(v)).coverage();
      expect(
        r.bytes.dead,
        `${v} has ${r.bytes.dead} bytes of dead data: never-drawn proofs now reach ${v}. Update this test (move ${v} into the US tests) and the docs that say the proofs are for US only (textures.md, open-questions.md, AGENTS.md)`,
      ).toBe(0);
    });
  });
}
