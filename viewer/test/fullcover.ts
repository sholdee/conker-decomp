// Shared check for the data-bank and script formats: every asset of the given formats decodes on every local
// ROM, with no errors, and its covered + padding ranges account for every unpacked byte.

import { expect } from 'vitest';
import { mergeRanges } from '../src/core/bytes.ts';
import type { Explorer } from '../src/core/explorer.ts';

export async function checkAll(ex: Explorer, formats: string[], opts: { allowWarnings?: (id: string, w: string) => boolean; uncovered?: (id: string) => number } = {}) {
  const counts: Record<string, number> = {};
  for (const a of ex.assets.values()) {
    if (!formats.includes(a.format)) continue;
    counts[a.format] = (counts[a.format] ?? 0) + 1;
    const len = ex.unpacked(a).length;
    const d = await ex.decode(a);
    const cov = mergeRanges([...d.covered, ...(d.padding ?? [])]);
    const n = cov.reduce((s, r) => s + Math.min(r.end, len) - Math.max(r.start, 0), 0);
    expect(n, `${a.id} covers ${n} of ${len} bytes`).toBe(len - (opts.uncovered?.(a.id) ?? 0));
    for (const w of d.warnings ?? []) expect(opts.allowWarnings?.(a.id, w) ?? false, `${a.id}: ${w}`).toBe(true);
    // exporters are pure and must run
    for (const x of ex.exporters(a.id)) {
      const files = await ex.export(a.id, x.id);
      expect(files.length).toBeGreaterThan(0);
    }
    // structured-clone-able (it crosses the worker boundary)
    structuredClone(d);
  }
  return counts;
}
