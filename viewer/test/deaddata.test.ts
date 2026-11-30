// Identified dead texture data (the owner's decision of 2026-11-29): a texture the game provably never draws,
// whose format no evidence fixes, counts as identified but never as decoded.
import { describe, expect, it } from 'vitest';
import type { TextureValue } from '../src/formats/texture/index.ts';
import { explorer, hasRom } from './roms.ts';

describe.skipIf(!hasRom('us'))('dead texture data (US)', () => {
  it('marks only never-drawn guesses as dead data, and never as decoded', async () => {
    const ex = await explorer('us');
    let dead = 0;
    let tails = 0;
    for (const a of ex.assets.values()) {
      if (a.format !== 'texture') continue;
      const d = await ex.decode(a);
      const v = d.value as TextureValue;
      if (!d.dead?.length) continue;
      if (v.unreadTail) {
        // A file whose only load path reads a prefix (0xEBF): the reading covers the prefix, the tail is dead.
        expect(d.dead, a.id).toEqual([{ start: v.unreadTail.at, end: v.size }]);
        expect(d.covered?.every((r) => r.end <= v.unreadTail!.at), a.id).toBe(true);
        tails++;
        continue;
      }
      dead++;
      expect(v.guess || !!v.uncounted, a.id).toBe(true);
      expect(v.load?.status === 'never-loaded' || v.load?.status === 'loaded-never-drawn', a.id).toBe(true);
      expect(d.covered, a.id).toEqual([]);
    }
    expect(dead).toBeGreaterThan(400);
    expect(tails).toBe(1);
  });

  it('counts dead data as identified and not as decoded', async () => {
    const ex = await explorer('us');
    const r = await ex.coverage();
    expect(r.bytes.dead).toBeGreaterThan(0);
    expect(r.formats.texture.deadUnpacked).toBeGreaterThan(0);
    expect(r.formats.texture.coveredUnpacked + r.formats.texture.deadUnpacked).toBeLessThanOrEqual(r.formats.texture.unpacked);
  });
});
