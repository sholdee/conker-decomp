// Finds a table in one version's .data (or any byte blob) from the same table of another version, usually US.
// The versions move tables around (EU +0x20, debug +0xC00, ECTS +0x1780 for gParticleTexInfos) and the
// prototypes change some records, so an exact search is tried first and then a record-wise fuzzy one.
//
// The needle is bytes the caller already has (in the tests: the US ROM's table). The browser has only one ROM,
// so the addresses this finds are recorded in versions.ts `symbols`, and test/versions.test.ts repeats the
// search on every local ROM to check them. No table bytes are stored in the repository.
//
// For a function in the game code of another version, see codesig.ts.

export interface TableMatch {
  /** Offset of the best match in the haystack. */
  at: number;
  /** Records (of `stride` bytes) that are equal to the needle's, out of `records`. */
  score: number;
  records: number;
  exact: boolean;
  /** The best score at any other offset (fuzzy search only; 0 for an exact match). */
  runnerUp: number;
}

export interface FindTableOptions {
  /** Record size in bytes: the fuzzy score counts whole equal records. Default 1 (bytes). */
  stride?: number;
  /** Alignment of candidate offsets. Default 2. */
  align?: number;
  /** Lowest accepted fraction of equal records (fuzzy). Default 0.75. */
  minScore?: number;
  /** The best score must beat the runner-up by this fraction of the records. Default 0.25. */
  minMargin?: number;
}

/** All offsets of `needle` in `hay` at the given alignment. */
export function findAll(hay: Uint8Array, needle: Uint8Array, align = 1): number[] {
  const out: number[] = [];
  if (needle.length === 0) return out;
  const first = needle[0];
  outer: for (let i = 0; i + needle.length <= hay.length; i += align) {
    if (hay[i] !== first) continue;
    for (let k = 1; k < needle.length; k++) if (hay[i + k] !== needle[k]) continue outer;
    out.push(i);
  }
  return out;
}

/**
 * Finds `needle` in `hay`. An exact match wins when it is unique. Otherwise every aligned offset is scored by
 * the number of `stride`-byte records equal to the needle's, and the best one is returned when it reaches
 * `minScore` and clearly beats every other offset. Returns undefined when nothing qualifies or the result is
 * ambiguous (two exact matches, or two offsets with close scores).
 */
export function findTable(hay: Uint8Array, needle: Uint8Array, opts: FindTableOptions = {}): TableMatch | undefined {
  const stride = opts.stride ?? 1;
  const align = opts.align ?? 2;
  const records = Math.floor(needle.length / stride);
  if (records === 0 || needle.length > hay.length) return undefined;
  const exact = findAll(hay, needle, align);
  if (exact.length === 1) return { at: exact[0], score: records, records, exact: true, runnerUp: 0 };
  if (exact.length > 1) return undefined;

  let best = -1;
  let bestAt = -1;
  let runnerUp = 0;
  for (let at = 0; at + records * stride <= hay.length; at += align) {
    let s = 0;
    for (let r = 0; r < records; r++) {
      const o = r * stride;
      let eq = true;
      for (let k = 0; k < stride; k++) {
        if (hay[at + o + k] !== needle[o + k]) {
          eq = false;
          break;
        }
      }
      if (eq) s++;
      // This offset can no longer change the best or the runner-up.
      else if (s + (records - r - 1) <= runnerUp) break;
    }
    if (s > best) {
      runnerUp = Math.max(runnerUp, best);
      best = s;
      bestAt = at;
    } else if (s > runnerUp) runnerUp = s;
  }
  const minScore = opts.minScore ?? 0.75;
  const minMargin = opts.minMargin ?? 0.25;
  if (best < minScore * records || best - runnerUp < minMargin * records) return undefined;
  return { at: bestAt, score: best, records, exact: false, runnerUp };
}
