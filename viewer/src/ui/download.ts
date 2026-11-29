// Saving exports. One file downloads directly; several are zipped (fflate) first.

import type { ExportFile } from '../core/asset.ts';

const enc = new TextEncoder();
const bytesOf = (f: ExportFile) => (typeof f.data === 'string' ? enc.encode(f.data) : f.data);

export function saveBlob(name: string, data: Uint8Array | Blob, mime = 'application/octet-stream') {
  const blob = data instanceof Blob ? data : new Blob([data as Uint8Array<ArrayBuffer>], { type: mime });
  const url = URL.createObjectURL(blob);
  const a = document.createElement('a');
  a.href = url;
  a.download = name;
  a.click();
  setTimeout(() => URL.revokeObjectURL(url), 10_000);
}

export async function saveFiles(files: ExportFile[], zipName: string): Promise<void> {
  if (files.length === 1) return saveBlob(files[0].name, bytesOf(files[0]), files[0].mime);
  // fflate loads on the first zip, not with the page.
  const { zipSync } = await import('fflate');
  const tree: Record<string, Uint8Array> = {};
  for (const f of files) tree[f.name] = bytesOf(f);
  saveBlob(zipName, zipSync(tree, { level: 6 }), 'application/zip');
}

/** File-system-safe version of an asset id: 't/1/42' -> 't_1_42'. */
export const safeName = (id: string) => id.replace(/[^A-Za-z0-9._-]+/g, '_');
