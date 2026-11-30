// The counting rule on the real ROMs (texinfo.ts, evidence/types.ts): which textures that only weak evidence decides
// are counted as covered, and why the others are not. Holds no game data: ids, counts and reading names only.

import { describe, expect, it } from 'vitest';
import { describeInfo, loadVerdict, sameInfo, sizePriors, textureIndex, WEAK_KINDS, type TexIndexEntry } from '../src/formats/texture/texinfo.ts';
import { censusId } from '../src/formats/texture/evidence/census.ts';
import { ALL, explorer, hasRom } from './roms.ts';

const weak = (e: TexIndexEntry) => !e.guess && WEAK_KINDS.includes(e.decidedBy!);
const tally = (list: TexIndexEntry[]) => {
  const out: Record<string, number> = {};
  for (const e of list) out[e.decidedBy!] = (out[e.decidedBy!] ?? 0) + 1;
  return out;
};

// US, and EU: the EU proofs are the US ones carried to the EU code (test/texture-evidence-census-eu.test.ts), and the
// EU pool holds the same files, at the US id or 2 past it.
for (const ver of ['us', 'eu'] as const) {
  describe.skipIf(!hasRom(ver))(`weak readings on ${ver}`, () => {
    it('counts a weak reading only with a never-drawn proof and an unambiguous reading', async () => {
      const idx = textureIndex(await explorer(ver));
      const key = (us: number) => censusId(ver, us).toString(16);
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
      expect(why).toEqual({ [key(0x6d3)]: 'CI8 64x32: doubt', [key(0x7b5)]: 'CI8 48x44: not proven', [key(0xdde)]: 'CI8 64x32: doubt' });
      expect(idx.entries.get(censusId(ver, 0x11aa))!.unused).toContain('gHudClockTime is never negative');
      // US: the sweep saw 0x7B5 loaded. EU: no trace ran, and model_load can load it (no never-loaded status).
      expect(idx.entries.get(0x7b5)!.uncounted).toContain(ver === 'us' ? 'the game loads it' : 'no load status');
      expect(idx.stats.uncounted).toBe(3);
      // No texture has load statuses that contradict each other.
      expect(idx.issues.filter((x) => x.includes('contradict'))).toEqual([]);
      console.log(`${ver} weak readings: counted ${JSON.stringify(tally(counted))}, not counted ${JSON.stringify(why)}`);
    });

    it('keeps every weak reading out of the guess priors', async () => {
      const idx = textureIndex(await explorer(ver));
      const priors = sizePriors(idx.entries.values());
      const described = [...idx.entries.values()].filter((e) => !e.guess && !weak(e) && e.info.frames === 1);
      let n = 0;
      for (const list of priors.values()) for (const p of list) n += p.n;
      expect(n).toBe(described.length);
    });
  });
}

describe('weak readings on the prototypes', () => {
  // The two prototypes have their own census (evidence/protocensus.ts): a weak reading counts there with a
  // never-loaded status of that version.
  const COUNTED: Record<string, number> = { debug: 14, ects: 11 };
  for (const v of ALL) {
    if (v === 'us' || v === 'eu') continue;
    it.skipIf(!hasRom(v))(`${v}: counted only with a load proof of that version`, async () => {
      const idx = textureIndex(await explorer(v));
      const all = [...idx.entries.values()].filter(weak);
      expect(all.length).toBeGreaterThan(300);
      const counted = all.filter((e) => !e.uncounted);
      expect(counted.length).toBe(COUNTED[v]);
      expect(all.filter((e) => e.unused).length).toBe(COUNTED[v]);
      // Every counted one has the census's never-loaded status, and no status says the game loads it.
      for (const e of counted) expect(e.load?.map((s) => `${s.by}:${s.status}`), `tex ${e.index}`).toEqual(['census:never-loaded']);
      const statuses = [...idx.entries.values()].filter((e) => e.load?.length);
      expect(statuses.every((e) => e.load!.every((s) => s.by === 'census' && s.status === 'never-loaded'))).toBe(true);
      expect(idx.issues.filter((x) => x.includes('contradict'))).toEqual([]);
    });
  }
});
