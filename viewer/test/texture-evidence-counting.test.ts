// The counting rule on the real ROMs (texinfo.ts, evidence/types.ts): which textures that only weak evidence decides
// are counted as covered, and why the others are not. Holds no game data: ids, counts and reading names only.

import { describe, expect, it } from 'vitest';
import { describeInfo, loadVerdict, sameInfo, sizePriors, textureIndex, WEAK_KINDS, type TexIndexEntry } from '../src/formats/texture/texinfo.ts';
import { ALL, explorer, hasRom } from './roms.ts';

const weak = (e: TexIndexEntry) => !e.guess && WEAK_KINDS.includes(e.decidedBy!);
const tally = (list: TexIndexEntry[]) => {
  const out: Record<string, number> = {};
  for (const e of list) out[e.decidedBy!] = (out[e.decidedBy!] ?? 0) + 1;
  return out;
};

describe.skipIf(!hasRom('us'))('weak readings on US', () => {
  it('counts a weak reading only with a never-drawn proof and an unambiguous reading', async () => {
    const idx = textureIndex(await explorer('us'));
    const all = [...idx.entries.values()].filter(weak);
    const counted = all.filter((e) => e.unused);
    const uncounted = all.filter((e) => e.uncounted);
    expect(counted.length + uncounted.length).toBe(all.length);
    expect(tally(counted)).toEqual({ 'same-bytes': 21, prototype: 138, structure: 335 });
    expect(counted.reduce((n, e) => n + e.size, 0)).toBe(1001984);
    for (const e of counted) {
      const id = e.index.toString(16);
      // 1. The load statuses prove that the game never draws it, with no status against that.
      const v = loadVerdict(e.load);
      expect(v.notDrawn, id).toBe(true);
      expect(v.status, id).toBe('never-loaded');
      expect(e.load!.some((l) => l.status === 'loaded'), id).toBe(false);
      expect(e.unused, id).toBe(v.why);
      // 2. The reading is unambiguous: every weak reading that fits is the same, no conflict, no doubt.
      expect(e.conflict, id).toBeUndefined();
      expect(e.doubts, id).toBeUndefined();
      expect(e.evidence.filter((x) => x.fits && WEAK_KINDS.includes(x.kind) && !sameInfo(x.info, e.info)).length, id).toBe(0);
      // No use by the game fits the file (a use outranks every weak kind).
      expect(e.evidence.filter((x) => x.fits && !WEAK_KINDS.includes(x.kind)).length, id).toBe(0);
    }
    // The three that are read but not counted, with the reason. 0x11AA counts now: gHudClockTime is never negative, so
    // hud_drawClock never loads it (census.ts CLOCK_NOT_NEGATIVE).
    const why = Object.fromEntries(uncounted.map((e) => [e.index.toString(16), `${describeInfo(e.info)}: ${/nothing proves/.test(e.uncounted!) ? 'not proven' : /in doubt/.test(e.uncounted!) ? 'doubt' : 'other'}`]));
    expect(why).toEqual({ '6d3': 'CI8 64x32: doubt', '7b5': 'CI8 48x44: not proven', dde: 'CI8 64x32: doubt' });
    expect(idx.entries.get(0x11aa)!.unused).toContain('gHudClockTime is never negative');
    expect(idx.entries.get(0x7b5)!.uncounted).toContain('the game loads it');
    expect(idx.stats.uncounted).toBe(3);
    // No texture has load statuses that contradict each other.
    expect(idx.issues.filter((x) => x.includes('contradict'))).toEqual([]);
    console.log(`US weak readings: counted ${JSON.stringify(tally(counted))}, not counted ${JSON.stringify(why)}`);
  });

  it('keeps every weak reading out of the guess priors', async () => {
    const idx = textureIndex(await explorer('us'));
    const priors = sizePriors(idx.entries.values());
    const described = [...idx.entries.values()].filter((e) => !e.guess && !weak(e) && e.info.frames === 1);
    let n = 0;
    for (const list of priors.values()) for (const p of list) n += p.n;
    expect(n).toBe(described.length);
  });
});

describe('weak readings on the other versions', () => {
  for (const v of ALL) {
    if (v === 'us') continue;
    it.skipIf(!hasRom(v))(`${v}: shown, never counted (the load proofs are about the US code)`, async () => {
      const idx = textureIndex(await explorer(v));
      const all = [...idx.entries.values()].filter(weak);
      expect(all.length).toBeGreaterThan(300);
      expect(all.filter((e) => e.unused).length).toBe(0);
      expect(all.filter((e) => !e.uncounted).length).toBe(0);
      expect([...idx.entries.values()].filter((e) => e.load?.length).length).toBe(0);
    });
  }
});
