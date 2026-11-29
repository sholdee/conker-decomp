// The Explorer: one loaded ROM, indexed into assets, with decode caches, the ROM/Library trees and the
// coverage engine. Runs in the worker (and in Node for tests and `npm run coverage`).

import type { Asset, CoverageReport, Decoded, ExportFile, TreeNode, ByteStatus } from './asset.ts';
import { CATEGORY_LABELS } from './asset.ts';
import { BANKS, enumNameOf, prettyEnum } from './banks.ts';
import { DATA_ASSETS } from './dataassets.ts';
import { hex, mergeRanges, type Range } from './bytes.ts';
import type { FormatModule } from './format.ts';
import { unpackGameCode, type GameCode } from './gamecode.ts';
import type { LoadedRom } from './rom.ts';
import { allNodes, BANK_DEPTH, findPath, pathId, pathLabel, walkTables, type TableNode } from './romtable.ts';
import { unrzip } from './rzip.ts';
import { readTexturePool, type TexturePool } from './texpool.ts';
import type { VersionInfo } from './versions.ts';

class Lru<V> {
  private map = new Map<string, { v: V; cost: number }>();
  private total = 0;
  private budget: number;
  constructor(budget: number) {
    this.budget = budget;
  }
  get(k: string): V | undefined {
    const e = this.map.get(k);
    if (!e) return undefined;
    this.map.delete(k);
    this.map.set(k, e);
    return e.v;
  }
  set(k: string, v: V, cost: number) {
    const old = this.map.get(k);
    if (old) this.total -= old.cost;
    this.map.set(k, { v, cost });
    this.total += cost;
    for (const [key, e] of this.map) {
      if (this.total <= this.budget) break;
      this.map.delete(key);
      this.total -= e.cost;
    }
  }
}

export class Explorer {
  readonly rom: Uint8Array;
  readonly version: VersionInfo;
  readonly sha1: string;
  readonly game: GameCode;
  readonly tables: TableNode;
  readonly pool?: TexturePool;
  readonly assets = new Map<string, Asset>();
  /** Problems found while indexing (shown in the UI; tests require none for verified versions). */
  readonly issues: string[] = [];
  private formats: FormatModule[];
  private byId = new Map<string, FormatModule>();
  private unpackedCache = new Lru<Uint8Array>(96 << 20);
  private decodedCache = new Lru<Decoded>(256);
  private memos = new Map<string, unknown>();
  /** Parent asset id -> ids of the assets derived from it (FormatModule.derive). */
  private derived = new Map<string, string[]>();

  constructor(loaded: LoadedRom, formats: FormatModule[]) {
    this.rom = loaded.bytes;
    this.version = loaded.version;
    this.sha1 = loaded.sha1;
    this.formats = formats;
    for (const f of formats) this.byId.set(f.id, f);
    const v = this.version;

    this.game = unpackGameCode(this.rom, v);
    const retail = v.id === 'us' || v.id === 'eu';
    this.tables = walkTables(this.rom, v.rootTable, retail ? { depth: BANK_DEPTH } : {});
    try {
      this.pool = readTexturePool(this.game, v);
    } catch (e) {
      this.issues.push(`texture pool: ${(e as Error).message}`);
    }
    this.index();
  }

  // ---- indexing ---------------------------------------------------------------------------------

  private add(a: Asset) {
    if (this.assets.has(a.id)) throw new Error(`duplicate asset id ${a.id}`);
    this.assets.set(a.id, a);
  }

  private index() {
    const v = this.version;
    for (const r of v.fixed) {
      this.add({
        id: `fixed/${r.id}`,
        label: r.label,
        category: r.kind === 'asset' ? 'fonts' : r.kind,
        format: 'raw',
        rom: { start: r.start, end: r.end },
        compressed: false,
        note: r.note,
      });
    }
    for (const p of this.game.parts) {
      this.add({
        id: p.id,
        label: p.label,
        category: p.kind === 'padding' || p.kind === 'leftover' ? 'meta' : p.kind,
        format: p.kind === 'padding' ? 'padding' : p.kind === 'leftover' ? 'leftover' : 'raw',
        rom: p.range,
        compressed: false,
      });
    }
    // Assets inside the game's .data (core/dataassets.ts).
    const dataPart = this.game.parts.find((p) => p.id === 'game/data');
    const dataRom = dataPart?.range ?? v.gameRaw ?? { start: 0, end: 0 };
    for (const def of DATA_ASSETS) {
      let r;
      try {
        r = def.locate(this.game, v);
      } catch (e) {
        this.issues.push(`game/data/${def.id}: ${(e as Error).message}`);
      }
      if (!r) continue;
      this.add({
        id: `game/data/${def.id}`,
        label: def.label,
        category: def.category,
        format: 'raw',
        rom: { start: dataRom.start, end: dataRom.start },
        compressed: false,
        inData: r,
        src: def.src,
        note: def.note,
      });
    }
    this.add({
      id: 'fixed/debugger',
      label: 'Debugger segment',
      category: 'code',
      format: 'raw',
      rom: v.debugger,
      compressed: false,
      note: 'debugger_VRAM 0x16000000; holds the base spawn tables D_1A33F0/D_1A34E0',
    });
    if (this.pool) {
      for (const t of this.pool.items) {
        if (t.empty) continue;
        this.add({
          id: `tex/${t.index}`,
          label: `Texture ${t.index}`,
          category: 'textures',
          format: 'raw',
          rom: t.rom,
          compressed: true,
          src: ['src/game/Texture/TextureLoad/textureload.c:texture_getRomAddress'],
        });
      }
    }
    for (const n of allNodes(this.tables)) {
      if (n.isTable || n.empty || n.path.length === 0) continue;
      const bank = BANKS[n.path[0]];
      const name = enumNameOf(n.path);
      const sub = n.path.slice(1).join(' / ');
      const what = name ? prettyEnum(name.split(' ')[0]) + (n.path.length > 2 ? ` / ${n.path.slice(2).join(' / ')}` : '') : sub;
      this.add({
        id: pathId(n.path),
        name,
        label: `${bank?.label ?? 'Bank ' + hex(n.path[0], 2)} · ${what}`,
        category: bank?.category ?? 'data',
        format: 'raw',
        rom: n.rom,
        compressed: n.compressed,
        path: n.path,
        src: bank?.src,
        note: bank?.note,
      });
    }
    // Claims, then descriptions.
    for (const a of this.assets.values()) {
      if (a.format === 'padding' || a.format === 'leftover') continue;
      const f = this.formats.find((m) => m.match(a, this));
      if (f) {
        a.format = f.id;
        if (f.category) a.category = f.category;
      }
    }
    // Derived assets (FormatModule.derive), then descriptions for everything.
    for (const a of [...this.assets.values()]) {
      const f = this.byId.get(a.format);
      if (!f?.derive) continue;
      // A derived asset reads ROM bytes directly (stored()), so a compressed parent cannot have any.
      if (a.compressed) {
        this.issues.push(`${a.id}: derive skipped: the parent is compressed`);
        continue;
      }
      let kids: Asset[];
      try {
        kids = f.derive(a, this);
      } catch (e) {
        this.issues.push(`${a.id}: derive: ${(e as Error).message}`);
        continue;
      }
      for (const k of kids) {
        if (k.compressed || k.rom.start < a.rom.start || k.rom.end > a.rom.end || !this.byId.has(k.format)) {
          this.issues.push(`${a.id}: derived asset ${k.id} is compressed, outside its parent or has no format`);
          continue;
        }
        if (this.assets.has(k.id)) {
          this.issues.push(`${a.id}: derived asset ${k.id}: duplicate asset id`);
          continue;
        }
        k.parent = a.id;
        this.add(k);
        (this.derived.get(a.id) ?? this.derived.set(a.id, []).get(a.id)!).push(k.id);
      }
    }
    for (const a of this.assets.values()) {
      const d = this.byId.get(a.format)?.describe?.(a, this);
      if (d) Object.assign(a, Object.fromEntries(Object.entries(d).filter(([, x]) => x !== undefined)));
    }
  }

  // ---- data access (for decoders) ---------------------------------------------------------------

  asset(id: string): Asset | undefined {
    return this.assets.get(id);
  }

  format(id: string): FormatModule | undefined {
    return this.byId.get(id);
  }

  /** Ids of the assets derived from `id` (FormatModule.derive), in derive order. */
  children(id: string): string[] {
    return this.derived.get(id) ?? [];
  }

  /**
   * Per-ROM memo for a structure several assets share (e.g. a sound bank that every derived sound
   * reads). `fn` runs once per key; keep the value immutable. An error is not cached.
   */
  memo<T>(key: string, fn: (ex: Explorer) => T): T {
    if (this.memos.has(key)) return this.memos.get(key) as T;
    const v = fn(this);
    this.memos.set(key, v);
    return v;
  }

  /** The ROM table node at `path` (rom_findPath), or undefined if missing. */
  node(path: number[]): TableNode | undefined {
    return findPath(this.tables, path);
  }

  /** Stored bytes (a view into the ROM; do not mutate). An asset inside .data is stored there. */
  stored(a: Asset): Uint8Array {
    if (a.inData) return this.unpacked(a);
    return this.rom.subarray(a.rom.start, a.rom.end);
  }

  /** Unpacked bytes: decompressed if the asset is compressed (cached; do not mutate). */
  unpacked(a: Asset | string): Uint8Array {
    const asset = typeof a === 'string' ? this.assets.get(a) : a;
    if (!asset) throw new Error(`no asset ${a}`);
    if (asset.inData) {
      if (!this.game.data) throw new Error('game .data not available');
      return this.game.data.subarray(asset.inData.start, asset.inData.end);
    }
    if (!asset.compressed) return this.stored(asset);
    const hit = this.unpackedCache.get(asset.id);
    if (hit) return hit;
    const out = unrzip(this.rom, asset.rom.start, asset.rom.end - asset.rom.start);
    this.unpackedCache.set(asset.id, out, out.length);
    return out;
  }

  /** Decodes an asset with its format module (cached). */
  async decode(a: Asset | string): Promise<Decoded> {
    const asset = typeof a === 'string' ? this.assets.get(a) : a;
    if (!asset) throw new Error(`no asset ${a}`);
    const hit = this.decodedCache.get(asset.id);
    if (hit) return hit;
    const f = this.byId.get(asset.format);
    if (!f) throw new Error(`no format module "${asset.format}"`);
    const d = await f.decode(this.unpacked(asset), asset, this);
    this.decodedCache.set(asset.id, d, 1);
    return d;
  }

  async export(id: string, exporterId: string): Promise<ExportFile[]> {
    const a = this.assets.get(id);
    if (!a) throw new Error(`no asset ${id}`);
    const f = this.byId.get(a.format);
    const x = f?.exporters?.find((e) => e.id === exporterId);
    if (!x) throw new Error(`no exporter ${exporterId} for ${a.format}`);
    return x.run((await this.decode(a)).value, a, this);
  }

  /** Exporters available for an asset (raw ones are always offered by the UI). */
  exporters(id: string): { id: string; label: string }[] {
    const f = this.byId.get(this.assets.get(id)?.format ?? '');
    return (f?.exporters ?? []).map((e) => ({ id: e.id, label: e.label }));
  }

  // ---- trees ------------------------------------------------------------------------------------

  /** The raw ROM structure, in ROM order. */
  romTree(): TreeNode {
    const leaf = (a: Asset): TreeNode => {
      const kids = this.derived.get(a.id);
      const n: TreeNode = { id: a.id, label: a.label, asset: a.id, bytes: a.rom.end - a.rom.start };
      if (kids?.length) n.children = kids.map((k) => leaf(this.assets.get(k)!));
      return n;
    };
    const kids: TreeNode[] = [];
    for (const r of this.version.fixed) kids.push(leaf(this.assets.get(`fixed/${r.id}`)!));
    kids.push({
      id: 'grp/game',
      label: 'Game code block',
      children: [
        ...this.game.parts.map((p) => leaf(this.assets.get(p.id)!)),
        ...[...this.assets.values()].filter((a) => a.inData).map(leaf),
      ],
    });
    kids.push(leaf(this.assets.get('fixed/debugger')!));
    if (this.pool) {
      const items = this.pool.items.filter((t) => !t.empty);
      const groups: TreeNode[] = [];
      for (let i = 0; i < items.length; i += 256) {
        const slice = items.slice(i, i + 256);
        groups.push({
          id: `grp/tex/${i}`,
          label: `${slice[0].index}–${slice[slice.length - 1].index}`,
          children: slice.map((t) => leaf(this.assets.get(`tex/${t.index}`)!)),
        });
      }
      kids.push({ id: 'grp/tex', label: `Texture pool (${items.length})`, children: groups });
    }
    const tableNode = (n: TableNode): TreeNode => {
      if (!n.isTable) {
        const a = this.assets.get(pathId(n.path));
        return a ? leaf(a) : { id: pathId(n.path), label: `${pathLabel(n.path)} (empty)` };
      }
      const bank = n.path.length === 1 ? BANKS[n.path[0]] : undefined;
      return {
        id: 'tbl/' + n.path.join('/'),
        label: n.path.length === 0 ? 'Asset tables' : `${pathLabel(n.path)}${bank ? ' · ' + bank.label : ''}`,
        children: n.children!.map(tableNode),
        bytes: n.span ? n.span.end - n.span.start : undefined,
      };
    };
    kids.push(tableNode(this.tables));
    return { id: 'rom', label: this.version.name, children: kids };
  }

  /** Assets grouped by meaning: category -> asset. */
  libraryTree(): TreeNode {
    const by = new Map<string, Asset[]>();
    for (const a of this.assets.values()) {
      if (a.category === 'meta') continue;
      (by.get(a.category) ?? by.set(a.category, []).get(a.category)!).push(a);
    }
    const order = Object.keys(CATEGORY_LABELS);
    return {
      id: 'lib',
      label: 'Library',
      children: [...by.entries()]
        .sort((x, y) => order.indexOf(x[0]) - order.indexOf(y[0]))
        .map(([cat, list]) => ({
          id: `cat/${cat}`,
          label: CATEGORY_LABELS[cat as keyof typeof CATEGORY_LABELS],
          badge: String(list.length),
          children: list.map((a) => ({ id: a.id, label: a.label, asset: a.id })),
        })),
    };
  }

  // ---- coverage ---------------------------------------------------------------------------------

  /**
   * Classifies every ROM byte. Decodes every asset (slow: seconds to minutes). Uncompressed assets map
   * their covered ranges exactly onto ROM bytes; compressed ones count stored bytes in proportion.
   */
  async coverage(onProgress?: (done: number, total: number) => void): Promise<CoverageReport> {
    const S: Record<ByteStatus, number> = { unknown: 0, undecoded: 1, decoded: 2, padding: 3, code: 4, meta: 5 };
    const map = new Uint8Array(this.rom.length); // all unknown
    const paint = (r: Range, s: number) => map.fill(s, r.start, r.end);
    const formats: CoverageReport['formats'] = {};
    const errors: CoverageReport['errors'] = [];

    // 1. Code and structure.
    for (const a of this.assets.values()) {
      if (a.category === 'code') paint(a.rom, S.code);
      else if (a.format === 'leftover') paint(a.rom, S.padding);
      else if (a.format === 'padding') {
        const b = this.stored(a);
        if (b.every((x) => x === b[0]) && (b[0] === 0 || b[0] === 0xff)) paint(a.rom, S.padding);
        else errors.push({ id: a.id, message: 'declared padding is not uniform 00/FF fill' });
      }
    }
    for (const n of allNodes(this.tables)) if (n.isTable) paint(n.rom, S.meta);
    paint({ start: 0, end: 0x40 }, S.meta);

    // 2. Assets.
    // Derived assets are skipped: their parent's decoder accounts for their bytes.
    const list = [...this.assets.values()].filter(
      (a) => a.category !== 'code' && a.format !== 'padding' && a.format !== 'leftover' && !a.parent,
    );
    let done = 0;
    for (const a of list) {
      const stored = a.rom.end - a.rom.start;
      const f = (formats[a.format] ??= { assets: 0, stored: 0, decodedStored: 0, unpacked: 0, coveredUnpacked: 0, errors: 0 });
      f.assets++;
      f.stored += stored;
      let covered: Range[] = [];
      let unpackedLen = stored;
      try {
        const bytes = this.unpacked(a);
        unpackedLen = bytes.length;
        if (a.format !== 'raw') {
          const d = await this.decode(a);
          covered = mergeRanges([...d.covered, ...(d.padding ?? [])].map((r) => ({
            start: Math.max(0, r.start),
            end: Math.min(unpackedLen, r.end),
          })));
        }
      } catch (e) {
        f.errors++;
        errors.push({ id: a.id, message: (e as Error).message });
      }
      const cov = covered.reduce((s, r) => s + r.end - r.start, 0);
      f.unpacked += unpackedLen;
      f.coveredUnpacked += cov;
      // An asset inside .data has no ROM bytes of its own (they belong to the game/data code asset).
      if (a.inData) {
        // no ROM bytes to paint
      } else if (a.compressed) {
        paint(a.rom, S.undecoded);
        const k = unpackedLen ? Math.round((stored * cov) / unpackedLen) : 0;
        f.decodedStored += k;
        paint({ start: a.rom.start, end: a.rom.start + k }, S.decoded);
      } else {
        paint(a.rom, S.undecoded);
        for (const r of covered) paint({ start: a.rom.start + r.start, end: a.rom.start + r.end }, S.decoded);
        f.decodedStored += cov;
      }
      if (++done % 64 === 0) {
        onProgress?.(done, list.length);
        await new Promise((r) => setTimeout(r, 0));
      }
    }
    onProgress?.(list.length, list.length);

    // 3. Gaps: runs of 0x00 or 0xFF fill are padding; anything else stays unknown.
    const unknown: Range[] = [];
    for (let i = 0; i < map.length; ) {
      if (map[i] !== S.unknown) {
        i++;
        continue;
      }
      let j = i;
      while (j < map.length && map[j] === S.unknown) j++;
      // Split the gap into fill runs and non-fill runs.
      let k = i;
      while (k < j) {
        const fill = this.rom[k];
        let e = k;
        while (e < j && this.rom[e] === fill) e++;
        // A fill run is padding when it is the whole gap or at least 16 bytes long; a stray 00 inside
        // unknown data is not.
        if ((fill === 0 || fill === 0xff) && (e - k >= 16 || (k === i && e === j))) map.fill(S.padding, k, e);
        else unknown.push({ start: k, end: e });
        k = e;
      }
      i = j;
    }
    const bytes: Record<ByteStatus, number> = { unknown: 0, undecoded: 0, decoded: 0, padding: 0, code: 0, meta: 0 };
    const names = Object.keys(S) as ByteStatus[];
    const counts = new Array(6).fill(0);
    for (let i = 0; i < map.length; i++) counts[map[i]]++;
    names.forEach((n) => (bytes[n] = counts[S[n]]));
    return {
      version: this.version.id,
      romSize: this.rom.length,
      bytes,
      formats,
      unknown: mergeRanges(unknown).slice(0, 2000),
      errors: errors.slice(0, 2000),
    };
  }
}
