// The explorer worker: owns the ROM and does all decompression and decoding off the UI thread.

import { Explorer } from '../core/explorer.ts';
import { loadRom } from '../core/rom.ts';
import { FORMATS } from '../formats/index.ts';
import type { ExportFile } from '../core/asset.ts';
import { loadAudioPack } from '../audio/locate.ts';
import { forgetCachedRom, loadCachedRom, saveCachedRom } from '../ui/romcache.ts';
import type { Api, AssetInfo, Request, Response, RomSummary } from './protocol.ts';

let ex: Explorer | undefined;
let startup: Record<string, number> = {};

const need = (): Explorer => {
  if (!ex) throw new Error('no ROM loaded');
  return ex;
};

/** Collects the buffers of a fresh result so they move instead of copying. */
function transferables(v: unknown, out: Transferable[] = [], seen = new Set<unknown>()): Transferable[] {
  if (v === null || typeof v !== 'object' || seen.has(v)) return out;
  seen.add(v);
  if (ArrayBuffer.isView(v)) {
    if (v.byteOffset === 0 && v.byteLength === v.buffer.byteLength) out.push(v.buffer as ArrayBuffer);
    return out;
  }
  for (const k of Object.keys(v)) transferables((v as Record<string, unknown>)[k], out, seen);
  return out;
}
// Only these methods return freshly sliced arrays; decode/export results may share cached buffers, so they are copied.
const FRESH = new Set(['bytes', 'open', 'audioPack']);

type Impl = { [K in keyof Api]: (...args: Parameters<Api[K]>) => ReturnType<Api[K]> | Promise<ReturnType<Api[K]>> };

/** Loads a ROM (bytes or a File) into a new Explorer; with `save`, also keeps it in OPFS. */
async function openRom(rom: Uint8Array | Blob, save?: boolean): Promise<RomSummary> {
  const t0 = performance.now();
  const bytes = rom instanceof Uint8Array ? rom : new Uint8Array(await rom.arrayBuffer());
  const read = performance.now() - t0;
  const loaded = await loadRom(bytes);
  ex = new Explorer(loaded, FORMATS);
  startup = { read, ...loaded.timings, ...ex.timings, total: performance.now() - t0 };
  // Saved here, from the bytes the explorer keeps, so the page needs no copy of the ROM (romcache.ts).
  const cached = save ? await saveCachedRom(loaded.bytes) : undefined;
  if (save) startup.save = performance.now() - t0 - startup.total;
  const s: RomSummary = {
    version: loaded.version.id,
    versionName: loaded.version.name,
    verified: loaded.version.verified,
    sha1: loaded.sha1,
    title: loaded.title,
    order: loaded.order,
    assets: ex.assets.size,
    issues: ex.issues,
    cached,
    timings: startup,
  };
  return s;
}

const impl = (progress: (done: number, total: number) => void): Impl => ({
  open: openRom,
  async openCached() {
    const t0 = performance.now();
    const bytes = await loadCachedRom();
    if (!bytes) return null;
    const read = performance.now() - t0;
    try {
      const s = await openRom(bytes, false);
      s.timings.read = read;
      return s;
    } catch (e) {
      await forgetCachedRom();
      throw e;
    }
  },
  tree: (kind) => (kind === 'rom' ? need().romTree() : need().libraryTree()),
  asset(id) {
    const e = need();
    const a = e.asset(id);
    if (!a) throw new Error(`no asset ${id}`);
    let unpackedSize = a.rom.end - a.rom.start;
    try {
      unpackedSize = e.unpacked(a).length;
    } catch {
      /* reported by decode */
    }
    const info: AssetInfo = {
      ...a,
      unpackedSize,
      exporters: e.exporters(id),
      formatLabel: e.format(a.format)?.label ?? a.format,
    };
    return info;
  },
  bytes(id, which, start, length) {
    const e = need();
    const a = e.asset(id);
    if (!a) throw new Error(`no asset ${id}`);
    const b = which === 'stored' ? e.stored(a) : e.unpacked(a);
    return b.slice(start, Math.min(b.length, start + length));
  },
  decode: (id) => need().decode(id),
  export: (id, exporter) => need().export(id, exporter),
  search(query, limit) {
    const q = query.trim().toLowerCase();
    const out = [];
    if (!q) return [];
    for (const a of need().assets.values()) {
      if (a.category === 'meta') continue;
      const hay = `${a.id} ${a.label} ${a.name ?? ''} ${a.format}`.toLowerCase();
      if (hay.includes(q)) {
        out.push(a);
        if (out.length >= limit) break;
      }
    }
    return out;
  },
  coverage: () => need().coverage(progress),
  assetList(category) {
    const out = [];
    for (const a of need().assets.values()) {
      // Everything but verified padding: leftover pieces are the bytes nothing explains yet, so they go in
      // (as raw .bin) with the meta category.
      if (a.format === 'padding' || (category !== null && a.category !== category)) continue;
      out.push({ id: a.id, label: a.label, category: a.category, format: a.format });
    }
    return out;
  },
  async exportBundle(id, includeStored) {
    const e = need();
    const a = e.asset(id);
    if (!a) throw new Error(`no asset ${id}`);
    const base = id.replace(/[^A-Za-z0-9._-]+/g, '_');
    let files: ExportFile[] = [];
    const first = e.exporters(id)[0];
    if (first) {
      try {
        files = await e.export(id, first.id);
      } catch (err) {
        files = [{ name: `${base}.error.txt`, mime: 'text/plain', data: `${first.label} export failed: ${(err as Error).message}\n` }];
      }
    }
    if (!files.some((f) => !f.name.endsWith('.error.txt'))) files.push({ name: `${base}.bin`, mime: 'application/octet-stream', data: e.unpacked(a).slice() });
    if (includeStored && a.compressed) files.push({ name: `${base}.rzip`, mime: 'application/octet-stream', data: e.stored(a).slice() });
    return files;
  },
  stats: () => ({ ...need().stats(), timings: startup }),
  audioPack: () => loadAudioPack((start, length) => need().rom.slice(start, start + length), need().version.rootTable, need().version.id === 'eu'),
});

self.onmessage = async (ev: MessageEvent<Request>) => {
  const { id, method, args } = ev.data;
  const post = (r: Response, t: Transferable[] = []) => (self as unknown as Worker).postMessage(r, t);
  try {
    const fn = impl((done, total) => post({ id, progress: { done, total } }))[method] as (...a: unknown[]) => unknown;
    const value = await fn(...args);
    post({ id, ok: true, value }, FRESH.has(method) ? transferables(value) : []);
  } catch (e) {
    post({ id, ok: false, error: (e as Error).message ?? String(e) });
  }
};
