// Synthetic tests for core/signature.ts. They need no ROM, so they run in CI. The ROM-backed searches for
// real tables (gParticleTexInfos on every version) are in versions.test.ts.

import { describe, expect, it } from 'vitest';
import { findAll, findTable } from '../src/core/signature.ts';

const STRIDE = 4;
const RECORDS = 8;

/** Deterministic noise (xorshift32), so that a random record almost never equals a needle record. */
function noise(n: number, seed = 0x1234567): Uint8Array {
  const out = new Uint8Array(n);
  let x = seed;
  for (let i = 0; i < n; i++) {
    x ^= x << 13;
    x ^= x >>> 17;
    x ^= x << 5;
    out[i] = x & 0xff;
  }
  return out;
}

/** A needle of RECORDS records of STRIDE bytes, unlike the noise. */
const NEEDLE = Uint8Array.from({ length: RECORDS * STRIDE }, (_, i) => 0x80 | (i & 0x7f));

/** Copies the needle into `hay` at `at`, with the records in `changed` altered in their last byte. */
function plant(hay: Uint8Array, at: number, changed: number[] = []): void {
  hay.set(NEEDLE, at);
  for (const r of changed) hay[at + r * STRIDE + STRIDE - 1] ^= 0xff;
}

describe('findAll', () => {
  it('finds every occurrence at the given alignment', () => {
    const hay = new Uint8Array([1, 2, 3, 1, 2, 3, 0, 1, 2, 3]);
    const needle = new Uint8Array([1, 2, 3]);
    expect(findAll(hay, needle)).toEqual([0, 3, 7]);
    expect(findAll(hay, needle, 3)).toEqual([0, 3]);
    expect(findAll(hay, new Uint8Array())).toEqual([]);
  });
});

describe('findTable', () => {
  it('returns a unique exact match', () => {
    const hay = noise(4096);
    plant(hay, 1000);
    expect(findTable(hay, NEEDLE, { stride: STRIDE })).toEqual({ at: 1000, score: RECORDS, records: RECORDS, exact: true, runnerUp: 0 });
  });

  it('returns undefined for two exact matches', () => {
    const hay = noise(4096);
    plant(hay, 1000);
    plant(hay, 3000);
    expect(findTable(hay, NEEDLE, { stride: STRIDE })).toBeUndefined();
  });

  it('finds a copy with 2 of 8 records changed, with score 6', () => {
    const hay = noise(4096);
    plant(hay, 1000, [2, 5]);
    const m = findTable(hay, NEEDLE, { stride: STRIDE })!;
    expect(m).toMatchObject({ at: 1000, score: RECORDS - 2, records: RECORDS, exact: false });
    expect(m.runnerUp).toBeLessThanOrEqual(1);
  });

  it('reports the runner-up of a weaker second copy, before or after the best one', () => {
    for (const [best, weak] of [
      [1000, 3000],
      [3000, 1000],
    ]) {
      const hay = noise(4096);
      plant(hay, best, [0]);
      plant(hay, weak, [1, 3, 5, 7]);
      expect(findTable(hay, NEEDLE, { stride: STRIDE })).toMatchObject({ at: best, score: 7, runnerUp: 4, exact: false });
    }
  });

  it('returns undefined when two offsets have the same score (no margin)', () => {
    const hay = noise(4096);
    plant(hay, 1000, [1, 6]);
    plant(hay, 3000, [0, 4]);
    expect(findTable(hay, NEEDLE, { stride: STRIDE })).toBeUndefined();
    // A close runner-up is also rejected: 7 against 6 is a margin of 1/8 < minMargin 0.25.
    const close = noise(4096);
    plant(close, 1000, [1]);
    plant(close, 3000, [0, 4]);
    expect(findTable(close, NEEDLE, { stride: STRIDE })).toBeUndefined();
    expect(findTable(close, NEEDLE, { stride: STRIDE, minMargin: 0.1 })).toMatchObject({ at: 1000, score: 7, runnerUp: 6 });
  });

  it('returns undefined when the best score is below minScore', () => {
    const hay = noise(4096);
    plant(hay, 1000, [0, 3, 6]); // 5 of 8 = 0.625 < 0.75
    expect(findTable(hay, NEEDLE, { stride: STRIDE })).toBeUndefined();
    expect(findTable(hay, NEEDLE, { stride: STRIDE, minScore: 0.6 })).toMatchObject({ at: 1000, score: 5 });
  });

  it('only tries offsets at the given alignment', () => {
    const hay = noise(4096);
    plant(hay, 1001, [2]);
    expect(findTable(hay, NEEDLE, { stride: STRIDE })).toBeUndefined();
    expect(findTable(hay, NEEDLE, { stride: STRIDE, align: 1 })).toMatchObject({ at: 1001, score: 7 });
  });

  it('returns undefined for a needle longer than the haystack, or shorter than one record', () => {
    expect(findTable(NEEDLE.subarray(0, 16), NEEDLE, { stride: STRIDE })).toBeUndefined();
    expect(findTable(noise(64), NEEDLE.subarray(0, 3), { stride: STRIDE })).toBeUndefined();
  });
});
