// Fallback formats. `raw` owns anything no decoder has claimed yet (it covers nothing, so the
// coverage meter counts it as undecoded); `padding` owns verified fill.

import type { FormatModule } from '../core/format.ts';
import { isFill } from '../core/bytes.ts';

export const raw: FormatModule<null> = {
  id: 'raw',
  label: 'Raw bytes',
  match: () => true,
  decode: () => ({ value: null, covered: [] }),
};

export const padding: FormatModule<{ fill: number | null }> = {
  id: 'padding',
  label: 'Padding',
  match: (a) => a.format === 'padding',
  decode: (b) => {
    const fill = !b.length ? null : isFill(b, 0, b.length, 0) ? 0 : isFill(b, 0, b.length, 0xff) ? 0xff : null;
    return {
      value: { fill },
      covered: [],
      padding: fill === null ? [] : [{ start: 0, end: b.length }],
      warnings: fill === null ? ['region is not uniform fill'] : undefined,
    };
  },
};

/** Stale bytes a build tool left in reserved space (identified, not game data). */
export const leftover: FormatModule<null> = {
  id: 'leftover',
  label: 'Build leftover',
  match: (a) => a.format === 'leftover',
  decode: (b) => ({ value: null, covered: [], padding: [{ start: 0, end: b.length }] }),
};
