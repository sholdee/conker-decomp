// The seam for the texture-evidence modules (evidence/*.ts): each module reads the ROM its own way and yields
// readings (format, size and palette of a pool texture, with a citation) and, optionally, the load status of
// pool textures (whether the game ever loads them, with the proof). texinfo.ts runs every module after its own
// sources and before it resolves the readings. Modules import only types from texinfo.ts, so there is no cycle.

import type { Explorer } from '../../../core/explorer.ts';
import type { GameTables } from '../../../runtime/tables.ts';
import type { TlutType } from '../../../n64/texels.ts';
import type { EvidenceKind, TexInfo } from '../texinfo.ts';

export interface EvidenceCtx {
  ex: Explorer;
  /** Unpacked size of every non-empty pool texture, by id. */
  sizes: ReadonlyMap<number, number>;
  tables: GameTables;
  /** VRAM of the game .data, when known or recovered from gSkyTextureSets. */
  dataVram?: number;
  /** A plain (one image, no mips, TMEM-padded rows, interleaved) reading; CI gets an RGBA16 palette unless told. */
  plain(fmt: number, siz: number, w: number, h: number, frames?: number, tlut?: TlutType): TexInfo;
}

export interface Reading {
  id: number;
  kind: EvidenceKind;
  /** The citation: where the evidence is (a C function, a table entry, a trace scenario and frame). */
  src: string;
  info: TexInfo;
  note?: string;
}

export interface LoadStatus {
  id: number;
  /** 'loaded-never-drawn': loaded by the game, but nothing draws with it. */
  status: 'loaded' | 'never-loaded' | 'loaded-never-drawn';
  /** The proof, as text (the reference paths enumerated, the trace that saw it). */
  proof: string;
}

export interface EvidenceModule {
  key: string;
  readings(ctx: EvidenceCtx): Reading[];
  status?(ctx: EvidenceCtx): LoadStatus[];
}
