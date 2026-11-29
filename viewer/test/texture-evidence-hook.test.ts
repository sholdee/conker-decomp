// The shared hook of the texture evidence modules (src/formats/texture/evidence/types.ts) and the counting rule of
// texinfo.ts: what load statuses prove together, and that a reading only weak evidence decides is no prior for
// the guesser. No ROM needed.

import { describe, expect, it } from 'vitest';
import { hexId, hexId4, loadVerdict, plainReading, provenNotDrawn, WEAK_KINDS, type LoadStatus } from '../src/formats/texture/evidence/types.ts';
import { EVIDENCE_RANKS, sizePriors, type TexIndexEntry } from '../src/formats/texture/texinfo.ts';
import { FMT, SIZ } from '../src/n64/texels.ts';

const st = (status: LoadStatus['status'], proof = 'p', by?: string): LoadStatus => ({ id: 1, status, proof, by });

describe('texture evidence hook', () => {
  it('ranks the weak kinds below every use by the game', () => {
    const rank = (k: string) => EVIDENCE_RANKS.findIndex((r) => (r as string[]).includes(k));
    expect([...WEAK_KINDS]).toEqual(['same-bytes', 'prototype', 'structure']);
    for (const k of ['table', 'code', 'sky', 'dl', 'dl-runtime', 'trace', 'dl-table']) for (const w of WEAK_KINDS) expect(rank(k)).toBeLessThan(rank(w));
    expect(rank('trace')).toBe(rank('dl'));
    expect(rank('same-bytes')).toBe(rank('prototype'));
    expect(rank('prototype')).toBeLessThan(rank('structure'));
  });

  it('combines load statuses: a proof is needed, loaded-never-drawn refines loaded, never-loaded against a load proves nothing', () => {
    expect(provenNotDrawn(undefined)).toBe(false);
    expect(provenNotDrawn([])).toBe(false);
    expect(provenNotDrawn([st('never-loaded', '')])).toBe(false);
    expect(provenNotDrawn([st('never-loaded')])).toBe(true);
    expect(provenNotDrawn([st('loaded-never-drawn')])).toBe(true);
    expect(provenNotDrawn([st('loaded')])).toBe(false);
    // The trace saw the load, and another module proves that nothing draws it: consistent.
    const refined = loadVerdict([st('loaded', 'sweep', 'census'), st('loaded-never-drawn', 'only the preload', 'sky4')]);
    expect(refined).toMatchObject({ status: 'loaded-never-drawn', notDrawn: true, why: 'only the preload [sky4]' });
    expect(refined.contradiction).toBeUndefined();
    // One module's never-loaded proof against a load another one saw: one proof is wrong.
    for (const other of ['loaded', 'loaded-never-drawn'] as const) {
      const v = loadVerdict([st('never-loaded', 'refs', 'named'), st(other, 'trace', 'census')]);
      expect(v.notDrawn).toBe(false);
      expect(v.status).toBe(other);
      expect(v.contradiction).toContain('contradict');
    }
    expect(loadVerdict([st('never-loaded', 'a', 'x'), st('never-loaded', 'b', 'y')])).toMatchObject({ status: 'never-loaded', notDrawn: true, why: 'a [x]' });
    expect(loadVerdict([st('loaded', 'sweep')]).why).toContain('the game loads it');
    expect(loadVerdict([st('loaded', 'sweep', 'census')]).proof).toBe('sweep [census]');
  });

  it('takes guess priors only from readings the game describes', () => {
    const info = plainReading(FMT.CI, SIZ.b8, 32, 32);
    const entry = (index: number, more: Partial<TexIndexEntry>): TexIndexEntry => ({ index, size: 1536, info, guess: false, evidence: [], notes: [], ...more });
    const priors = sizePriors([
      entry(1, { decidedBy: 'dl' }),
      entry(2, { decidedBy: 'table' }),
      entry(3, { guess: true }),
      entry(4, { decidedBy: 'structure', uncounted: 'no proof' }), // read, not counted
      entry(5, { decidedBy: 'structure', unused: 'never loaded' }), // read and counted: still not a use by the game
      entry(6, { decidedBy: 'prototype', unused: 'never loaded' }),
      entry(7, { decidedBy: 'same-bytes', uncounted: 'no proof' }),
    ]);
    expect(priors.get(1536)!.map((p) => p.n)).toEqual([2]);
  });

  it('writes ids', () => {
    expect(hexId(0x7e4)).toBe('0x7E4');
    expect(hexId4(0x1ab)).toBe('0x01AB');
  });
});
