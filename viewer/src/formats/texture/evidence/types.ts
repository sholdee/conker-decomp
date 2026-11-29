// The shared hook for the evidence modules that close the texture gap (evidence/*.ts). Each module yields readings
// for texture-pool ids, each with a citation, and may also say whether the game loads a texture at all. texinfo.ts
// runs every module of EVIDENCE_MODULES after its own sources and before it resolves the readings.
//
// Modules import only types from texinfo.ts (texinfo.ts imports the modules, so a value import would be a cycle)
// and their helpers from here or from n64/.

import type { Explorer } from '../../../core/explorer.ts';
import type { GameTables } from '../../../runtime/tables.ts';
import type { TlutType } from '../../../n64/texels.ts';
import type { EvidenceKind, TexInfo } from '../texinfo.ts';

/** What a module gets: the ROM, the unpacked size of every pool file, the game tables and a TexInfo maker. */
export interface EvidenceCtx {
  ex: Explorer;
  /** Unpacked size of every non-empty pool file, by id. */
  sizes: ReadonlyMap<number, number>;
  tables: GameTables;
  /** VRAM of the game .data, when known. */
  dataVram?: number;
  /** A plain reading (rows padded to 8 bytes, odd rows word-swapped, one mip level), as texinfo.ts makes them. */
  plain(fmt: number, siz: number, w: number, h: number, frames?: number, tlut?: TlutType): TexInfo;
}

/** One reading of one texture, with where it comes from. */
export interface Reading {
  id: number;
  kind: EvidenceKind;
  /** The citation: a code site, a table entry, a display list, a trace, a test. */
  src: string;
  info: TexInfo;
  note?: string;
}

/**
 * Whether the game loads a texture. A texture decided only by 'same-bytes', 'prototype' or 'structure' counts as
 * covered only with a 'never-loaded' or 'loaded-never-drawn' status (see texinfo.ts, WEAK_KINDS).
 */
export interface LoadStatus {
  id: number;
  status: 'loaded' | 'never-loaded' | 'loaded-never-drawn';
  /** What proves it (every reference path and how it was excluded, or the trace). */
  proof: string;
}

export interface EvidenceModule {
  key: string;
  readings(ctx: EvidenceCtx): Reading[];
  status?(ctx: EvidenceCtx): LoadStatus[];
}
