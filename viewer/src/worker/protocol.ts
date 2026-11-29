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
  /** Normalized (big-endian) ROM, returned once so the UI can cache it in OPFS. */
  normalized?: Uint8Array;
}

export interface AssetInfo extends Asset {
  unpackedSize: number;
  exporters: { id: string; label: string }[];
  /** Format module label. */
  formatLabel: string;
}

export interface Api {
  open(rom: Uint8Array): RomSummary;
  tree(kind: 'rom' | 'library'): TreeNode;
  asset(id: string): AssetInfo;
  bytes(id: string, which: 'stored' | 'unpacked', start: number, length: number): Uint8Array;
  decode(id: string): Decoded;
  export(id: string, exporter: string): ExportFile[];
  search(query: string, limit: number): Asset[];
  coverage(): CoverageReport;
  /** The ROM slices the game synth needs (src/audio/). Game data: stays in the browser. */
  audioPack(): AudioPack;
}

export type Method = keyof Api;

export type Request = { id: number; method: Method; args: unknown[] };
export type Response =
  | { id: number; ok: true; value: unknown }
  | { id: number; ok: false; error: string }
  | { id: number; progress: { done: number; total: number } };
