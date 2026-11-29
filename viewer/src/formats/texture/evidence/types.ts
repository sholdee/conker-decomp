// The shared hook for texture evidence modules (one module per evidence source; see texinfo.ts
// EVIDENCE_MODULES). A module returns readings, which the index weighs like its own evidence, and may return
// load statuses: what is known about whether the game ever loads a texture, each with its proof.
// Modules import types only from texinfo.ts and helpers from here, so that there is no import cycle.

import type { Explorer } from '../../../core/explorer.ts';
import type { GameTables } from '../../../runtime/tables.ts';
import type { TlutType } from '../../../n64/texels.ts';
import type { EvidenceKind, TexInfo } from '../texinfo.ts';

export interface EvidenceCtx {
  ex: Explorer;
  /** Unpacked size of every non-empty pool texture, by id. */
  sizes: ReadonlyMap<number, number>;
  tables: GameTables;
  /** VRAM of the game .data, when known. */
  dataVram?: number;
  /** A single-level plain reading, stored ready for a dxt = 0 G_LOADBLOCK (odd rows word-swapped). */
  plain(fmt: number, siz: number, w: number, h: number, frames?: number, tlut?: TlutType): TexInfo;
}

export interface Reading {
  id: number;
  kind: EvidenceKind;
  /** The citation: where the evidence comes from. */
  src: string;
  info: TexInfo;
  note?: string;
}

export interface LoadStatus {
  id: number;
  status: 'loaded' | 'never-loaded' | 'loaded-never-drawn';
  /** How the status is known (every reference path enumerated, a dyntrace sweep, ...). */
  proof: string;
}

export interface EvidenceModule {
  key: string;
  readings(ctx: EvidenceCtx): Reading[];
  status?(ctx: EvidenceCtx): LoadStatus[];
}

/** A module that has nothing yet. */
export const stubModule = (key: string): EvidenceModule => ({ key, readings: () => [] });
