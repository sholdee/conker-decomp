// The seam between the texture-info index (texinfo.ts) and the evidence modules in this folder. Each module
// adds readings for some textures and, optionally, a load status (whether the game ever loads or draws them).
// Modules import types only from texinfo.ts and helpers from this file, so that texinfo.ts can import the
// modules without an import cycle.

import type { Explorer } from '../../../core/explorer.ts';
import type { GameTables } from '../../../runtime/tables.ts';
import type { TlutType } from '../../../n64/texels.ts';
import type { EvidenceKind, TexInfo } from '../texinfo.ts';

export interface EvidenceCtx {
  ex: Explorer;
  /** Unpacked size of every non-empty texture-pool file, by pool index. */
  sizes: ReadonlyMap<number, number>;
  tables: GameTables;
  /** VRAM of the game .data, when known or recovered from gSkyTextureSets. */
  dataVram?: number;
  /** The plain reading (TMEM-padded rows, odd rows word-swapped, CI palette appended) of a format and shape. */
  plain(fmt: number, siz: number, w: number, h: number, frames?: number, tlut?: TlutType): TexInfo;
}

/** One reading of one texture, with where it comes from (a citation). */
export interface Reading {
  id: number;
  kind: EvidenceKind;
  src: string;
  info: TexInfo;
  note?: string;
}

/**
 * Whether the game loads a texture: 'loaded' (some path loads it), 'never-loaded' (every path that could load it
 * was enumerated and excluded) or 'loaded-never-drawn' (it is loaded, and no draw path reads it). `proof` says how
 * that was shown.
 */
export interface LoadStatus {
  id: number;
  status: 'loaded' | 'never-loaded' | 'loaded-never-drawn';
  proof: string;
}

export interface EvidenceModule {
  key: string;
  readings(ctx: EvidenceCtx): Reading[];
  status?(ctx: EvidenceCtx): LoadStatus[];
}

/** The evidence kinds whose readings count as covered only with a 'never-loaded' or 'loaded-never-drawn' status. */
export const UNPROVEN_USE_KINDS: readonly EvidenceKind[] = ['same-bytes', 'prototype', 'structure'];
