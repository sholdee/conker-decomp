// The contract every asset decoder implements. A format module lives in src/formats/<id>/ and is listed
// in src/formats/index.ts (worker side). Its view, if any, is listed in src/ui/views.ts (UI side).
//
// Rules for format modules:
//  - decode() is pure: bytes in, structured-clone-able value out. No DOM, no globals.
//  - Report `covered` honestly: only bytes the decoder interprets. This drives the 100% coverage gate.
//  - Cite the C you ported from in a `// src: <path>:<function>` comment next to the code.

import type { Asset, Category, Decoded, ExportFile } from './asset.ts';
import type { Explorer } from './explorer.ts';

export interface Exporter<T = unknown> {
  id: string;
  label: string;
  run(value: T, asset: Asset, ex: Explorer): ExportFile[] | Promise<ExportFile[]>;
}

export interface FormatModule<T = unknown> {
  id: string;
  label: string;
  /** Category for the Library view; overrides the bank's default. */
  category?: Category;
  /** Claims an asset. Modules are consulted in registry order; the first match wins. */
  match(asset: Asset, ex: Explorer): boolean;
  /** Optional display label / name for a claimed asset (runs after all claims are made). */
  describe?(asset: Asset, ex: Explorer): { label?: string; name?: string; note?: string } | undefined;
  /** Decodes the asset's unpacked bytes. */
  decode(bytes: Uint8Array, asset: Asset, ex: Explorer): Decoded<T> | Promise<Decoded<T>>;
  exporters?: Exporter<T>[];
  /**
   * Optional: derived ("virtual") assets inside an asset this module claimed, e.g. the sounds of a
   * wave ROM. Runs once per claimed asset while indexing, after all claims. The claimed asset must
   * be uncompressed (derive is not called for a compressed one: a derived asset is a raw ROM range).
   * Each returned asset must be uncompressed, have a `format` that names a registered module (no
   * match() pass is made for it), lie inside the claimed asset's ROM range and have an id no other
   * asset has; the Explorer sets `parent` to the claimed asset's id. A broken rule, or a throw here,
   * records an issue (the asset is not added) instead of failing the ROM.
   */
  derive?(asset: Asset, ex: Explorer): Asset[];
}
