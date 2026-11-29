// The seam between the texture-info index (texinfo.ts) and the evidence modules of this folder. Each module
// adds readings of pool textures (with the evidence kind and a citation) and, optionally, load statuses: what is
// known about whether the game ever loads a texture. buildTextureIndex runs every module of EVIDENCE_MODULES
// after its own sources and before it resolves the readings.
//
// Modules import types only from texinfo.ts and helpers from here, so that there is no import cycle.

import type { Explorer } from '../../../core/explorer.ts';
import type { TlutType } from '../../../n64/texels.ts';
import type { GameTables } from '../../../runtime/tables.ts';
import type { EvidenceKind, TexInfo } from '../texinfo.ts';

export interface EvidenceCtx {
  ex: Explorer;
  /** Unpacked size of every non-empty pool texture, by id. */
  sizes: ReadonlyMap<number, number>;
  tables: GameTables;
  /** VRAM of the game .data, when known or recovered from gSkyTextureSets. */
  dataVram?: number;
  /** A plain reading (interleaved rows a TMEM row apart; CI gets an RGBA16 palette unless `tlut` says IA16). */
  plain(fmt: number, siz: number, w: number, h: number, frames?: number, tlut?: TlutType): TexInfo;
}

export interface Reading {
  id: number;
  kind: EvidenceKind;
  /** Where the evidence is: a file and function of the decomp, a table, a ROM, a trace. */
  src: string;
  info: TexInfo;
  note?: string;
}

/**
 * What is known about whether the game loads a texture, with the proof. 'never-loaded': no path of the game
 * loads it. 'loaded-never-drawn': the game loads it, but nothing draws it.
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

/** '0x7E4' */
export const hexId = (n: number): string => `0x${n.toString(16).toUpperCase()}`;
