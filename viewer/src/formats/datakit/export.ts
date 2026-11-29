// Pure exporters shared by the data-bank formats: JSON and CSV. They run in the worker (no DOM).

import type { Asset, ExportFile } from '../../core/asset.ts';

/** 't/14/3' -> 't14_3'. */
export const baseName = (a: Asset): string => a.id.replace(/^t\//, 't').replace(/[^A-Za-z0-9._-]+/g, '_');

export function jsonFile(name: string, value: unknown): ExportFile {
  return { name, mime: 'application/json', data: JSON.stringify(value, null, 2) + '\n' };
}

const csvCell = (v: unknown): string => {
  if (v === null || v === undefined) return '';
  const s = typeof v === 'object' ? JSON.stringify(v) : String(v);
  return /[",\n]/.test(s) ? `"${s.replace(/"/g, '""')}"` : s;
};

/** CSV with a header row; `cols` are the keys of `rows` to write, in order. */
export function csvFile(name: string, rows: Record<string, unknown>[], cols?: string[]): ExportFile {
  const keys = cols ?? Object.keys(rows[0] ?? {});
  const lines = [keys.join(','), ...rows.map((r) => keys.map((k) => csvCell(r[k])).join(','))];
  return { name, mime: 'text/csv', data: lines.join('\n') + '\n' };
}

/** Wavefront OBJ of points and line strips (placement data for 3D tools; y up, game units). */
export function objFile(name: string, verts: [number, number, number][], lines: number[][], comment: string): ExportFile {
  const out = [`# ${comment}`, ...verts.map((v) => `v ${v[0]} ${v[1]} ${v[2]}`)];
  for (const l of lines) if (l.length >= 2) out.push('l ' + l.map((i) => i + 1).join(' '));
  if (lines.length === 0 && verts.length) out.push('p ' + verts.map((_, i) => i + 1).join(' '));
  return { name, mime: 'model/obj', data: out.join('\n') + '\n' };
}
