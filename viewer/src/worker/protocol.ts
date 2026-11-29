// Messages between the UI and the explorer worker.

import type { Asset, CoverageReport, Decoded, ExportFile, TreeNode } from '../core/asset.ts';
import type { ByteOrder } from '../core/rom.ts';
import type { VersionId } from '../core/versions.ts';
import type { AudioPack } from '../audio/locate.ts';

export interface RomSummary {
  version: VersionId;
  versionName: string;
  verified: boolean;
  sha1: string;
  title: string;
  order: ByteOrder;
  assets: number;
  issues: string[];
  /** True when open() was asked to keep the ROM and the worker saved it in OPFS (src/ui/romcache.ts). */
  cached?: boolean;
  /** Milliseconds per startup phase: normalize, sha1 (core/rom.ts), then Explorer.timings, total. */
  timings: Record<string, number>;
}

/** What the worker holds (Explorer.stats) and the startup timings, for the e2e tour and the QA report. */
export interface WorkerStats extends ReturnType<import('../core/explorer.ts').Explorer['stats']> {
  timings: Record<string, number>;
}

export interface AssetInfo extends Asset {
  unpackedSize: number;
  exporters: { id: string; label: string }[];
  /** Format module label. */
  formatLabel: string;
}

export interface Api {
  /**
   * Loads a ROM: bytes (transferred) or a File/Blob, which the worker reads itself so that the page never holds
   * the 64 MB. With `save`, the worker also keeps it in OPFS for the next visit.
   */
  open(rom: Uint8Array | Blob, save?: boolean): RomSummary;
  /** Loads the ROM saved in OPFS, or returns null when there is none. A saved ROM that fails to load is deleted. */
  openCached(): RomSummary | null;
  tree(kind: 'rom' | 'library'): TreeNode;
  asset(id: string): AssetInfo;
  bytes(id: string, which: 'stored' | 'unpacked', start: number, length: number): Uint8Array;
  decode(id: string): Decoded;
  export(id: string, exporter: string): ExportFile[];
  search(query: string, limit: number): Asset[];
  coverage(): CoverageReport;
  /** Assets for a bulk export (all, or one category), in index order. */
  assetList(category: string | null): { id: string; label: string; category: string; format: string }[];
  /** An asset's files for a bulk export: its format's first exporter, else the raw unpacked .bin; plus the stored .rzip when asked. */
  exportBundle(id: string, includeStored: boolean): ExportFile[];
  /** The ROM slices the game synth needs (src/audio/). Game data: stays in the browser. */
  audioPack(): AudioPack;
  /** Memory held by the worker and the startup timings. */
  stats(): WorkerStats;
}

export type Method = keyof Api;

export type Request = { id: number; method: Method; args: unknown[] };
export type Response =
  | { id: number; ok: true; value: unknown }
  | { id: number; ok: false; error: string }
  | { id: number; progress: { done: number; total: number } };
