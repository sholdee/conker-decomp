// The shared hook for texture evidence modules (one file per module in this folder). buildTextureIndex
// (texinfo.ts) runs every module of EVIDENCE_MODULES after its own sources and before it resolves the
// readings: each Reading is added like any other evidence, and each LoadStatus is attached to its entry.
//
// Modules import only types from texinfo.ts and helpers from this file, so that there is no import cycle.

import type { Explorer } from '../../../core/explorer.ts';
import type { TlutType } from '../../../n64/texels.ts';
import type { GameTables } from '../../../runtime/tables.ts';
import type { EvidenceKind, TexInfo } from '../texinfo.ts';

/** What a module gets: the ROM, the unpacked size of every pool texture, the game tables, the .data VRAM. */
export interface EvidenceCtx {
  ex: Explorer;
  sizes: ReadonlyMap<number, number>;
  tables: GameTables;
  dataVram?: number;
  /** A plain (one image, no mips, interleaved) reading; CI gets an RGBA16 palette unless `tlut` says otherwise. */
  plain(fmt: number, siz: number, w: number, h: number, frames?: number, tlut?: TlutType): TexInfo;
}

/** One reading of one texture, with where it comes from (`src`, a citation the view shows). */
export interface Reading {
  id: number;
  kind: EvidenceKind;
  src: string;
  info: TexInfo;
  note?: string;
}

/**
 * Whether the game can load a texture, with the proof. A texture decided only by 'same-bytes', 'prototype' or
 * 'structure' evidence is counted as covered only with a 'never-loaded' or 'loaded-never-drawn' status, and
 * no 'loaded' status (texinfo.ts provenNotDrawn).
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

/** 0x01AB: a texture id as the docs and the tables write it. */
export const hexId = (n: number): string => `0x${n.toString(16).toUpperCase().padStart(4, '0')}`;
