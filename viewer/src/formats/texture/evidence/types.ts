// The seam between the texture-info index (texinfo.ts) and the evidence modules of this folder. Each module
// yields readings (a texture's format, size and palette, with the game-data source that fixes them) and may
// yield load statuses (whether the game ever loads or draws a texture, with the proof). buildTextureIndex runs
// every module of EVIDENCE_MODULES after its own sources and before it resolves the readings.
//
// Modules import only types from texinfo.ts (and helpers from here), so that there is no import cycle.

import type { Explorer } from '../../../core/explorer.ts';
import { FMT, SIZ_BITS, type TlutType } from '../../../n64/texels.ts';
import type { GameTables } from '../../../runtime/tables.ts';
import type { EvidenceKind, TexInfo } from '../texinfo.ts';

export interface EvidenceCtx {
  ex: Explorer;
  /** Unpacked size of each non-empty pool texture. */
  sizes: ReadonlyMap<number, number>;
  tables: GameTables;
  /** VRAM of the game .data, when known. */
  dataVram?: number;
  /** A plain reading (texinfo.ts plainInfo): rows padded to 64-bit words, interleaved, RGBA16 TLUT for CI. */
  plain(fmt: number, siz: number, w: number, h: number, frames?: number, tlut?: TlutType): TexInfo;
}

export interface Reading {
  id: number;
  kind: EvidenceKind;
  /** Where it was found: a file and offset, a table entry, a code site. */
  src: string;
  info: TexInfo;
  note?: string;
}

export interface LoadStatus {
  id: number;
  status: 'loaded' | 'never-loaded' | 'loaded-never-drawn';
  /** Every reference path enumerated and how each is excluded (or the trace that saw the load). */
  proof: string;
}

export interface EvidenceModule {
  key: string;
  readings(ctx: EvidenceCtx): Reading[];
  status?(ctx: EvidenceCtx): LoadStatus[];
}

/** Bytes per row once the TMEM rows are padded to whole 64-bit words (the same as texinfo.ts paddedRow). */
export const paddedRowBytes = (siz: number, w: number): number => Math.ceil((w * SIZ_BITS[siz]) / 64) * 8;

/** The plain-reading builder of EvidenceCtx, for the index and for tests. */
export function plainReading(fmt: number, siz: number, w: number, h: number, frames = 1, tlut?: TlutType): TexInfo {
  return { fmt, siz, w, h, frames, mips: 1, layout: 'plain', stride: paddedRowBytes(siz, w), interleaved: true, tlut: fmt === FMT.CI ? tlut ?? 'rgba16' : undefined };
}
