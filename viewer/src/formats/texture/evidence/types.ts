// The seam between the texture-info index (texinfo.ts) and the evidence modules of this folder. A module reads
// the ROM its own way and returns three things:
//  - readings: the format, size and palette of a pool texture, each with an evidence kind and a citation;
//  - load statuses (optional): what is known about whether the game ever loads a texture, each with its proof;
//  - doubts (optional): a known reason why a weak reading of a texture is ambiguous.
// buildTextureIndex runs every module of EVIDENCE_MODULES after its own sources and before it resolves the
// readings.
//
// The counting rule (WEAK_KINDS, loadVerdict; applied by texinfo.ts): a reading of kind 'same-bytes', 'prototype'
// or 'structure' says how a file reads, not that the game reads it. A texture that only such a reading decides is
// counted as covered only when
//  1. the load statuses prove that the game never draws it ('never-loaded' or 'loaded-never-drawn', with a proof,
//     and no status that contradicts it), and
//  2. the reading is unambiguous: the weak readings that fit the file all agree, and no module has a doubt.
// Otherwise the reading is shown with a badge, its bytes are not counted, and it is not a prior for the guesses of
// other files.
//
// Modules import types only from texinfo.ts (texinfo.ts imports the modules, so a value import would be a cycle)
// and helpers from here or from n64/.

import type { Explorer } from '../../../core/explorer.ts';
import type { GameTables } from '../../../runtime/tables.ts';
import { FMT, SIZ_BITS, type TlutType } from '../../../n64/texels.ts';
import type { EvidenceKind, TexInfo } from '../texinfo.ts';

/** What a module gets: the ROM, the unpacked size of every pool file, the game tables and a TexInfo maker. */
export interface EvidenceCtx {
  ex: Explorer;
  /** Unpacked size of every non-empty pool texture, by id. */
  sizes: ReadonlyMap<number, number>;
  tables: GameTables;
  /** VRAM of the game .data, when known or recovered from gSkyTextureSets. */
  dataVram?: number;
  /** A plain reading (one image, no mips, TMEM-padded rows, odd rows word-swapped); CI gets an RGBA16 palette unless told. */
  plain(fmt: number, siz: number, w: number, h: number, frames?: number, tlut?: TlutType): TexInfo;
}

/** One reading of one texture, with where it comes from. */
export interface Reading {
  id: number;
  kind: EvidenceKind;
  /** The citation: a C function, a table entry, a display list, a trace scenario, a test on the bytes. */
  src: string;
  info: TexInfo;
  note?: string;
  /**
   * The reading covers the file's first `at` bytes only, and the bytes from `at` to the end are never read by any
   * load of the game (`proof` says why: every load path of the file and how far each one reads). Such a reading
   * fits when the info takes exactly `at` bytes; the tail counts as identified dead data, never as decoded.
   */
  tail?: UnreadTail;
}

/** The end of a file that no load of the game reads (Reading.tail, TexIndexEntry.unreadTail). */
export interface UnreadTail {
  at: number;
  proof: string;
}

/**
 * Whether the game loads a texture. 'loaded': some path loads it (a trace saw it). 'never-loaded': every path that
 * could load it was enumerated and excluded. 'loaded-never-drawn': the game loads it, and no draw reads it.
 */
export interface LoadStatus {
  id: number;
  status: 'loaded' | 'never-loaded' | 'loaded-never-drawn';
  /** How the status is known: every reference path and how it is excluded, or the trace that saw the load. */
  proof: string;
  /** The module that gave it (set by texinfo.ts). */
  by?: string;
}

/** A reason why a weak reading of this texture is ambiguous (for example: the uses of its twin disagree). */
export interface Doubt {
  id: number;
  why: string;
  /** The module that gave it (set by texinfo.ts). */
  by?: string;
}

export interface EvidenceModule {
  key: string;
  readings(ctx: EvidenceCtx): Reading[];
  status?(ctx: EvidenceCtx): LoadStatus[];
  doubts?(ctx: EvidenceCtx): Doubt[];
}

/**
 * The evidence kinds that say how a file reads but not that the game reads it: 'same-bytes' (a byte-identical twin
 * of a decided texture), 'prototype' (the same bytes decided in another version) and 'structure' (a test on the
 * bytes alone). See the counting rule above.
 */
export const WEAK_KINDS: readonly EvidenceKind[] = ['same-bytes', 'prototype', 'structure'];

/** What the load statuses of one texture say together. */
export interface LoadVerdict {
  /** The combined status: 'loaded-never-drawn' refines 'loaded'. Not set without a status. */
  status?: LoadStatus['status'];
  /** The statuses prove that the game never draws the texture. */
  notDrawn: boolean;
  /** The proof of `notDrawn` (with the module that gave it), or why it is not proven. */
  why: string;
  /** The proof of the combined status, with the module that gave it (for the view). */
  proof?: string;
  /** Set when one status says 'never-loaded' and another says the game loads the texture. */
  contradiction?: string;
}

/**
 * Combines the load statuses of one texture. 'loaded-never-drawn' agrees with 'loaded' and says more, so it wins.
 * 'never-loaded' against a status that says the game loads the texture is a contradiction: one of the proofs is
 * wrong, so nothing is proven. A status without a proof text proves nothing.
 */
export function loadVerdict(st: readonly LoadStatus[] | undefined): LoadVerdict {
  const all = st ?? [];
  const tag = (s: LoadStatus) => `${s.proof}${s.by ? ` [${s.by}]` : ''}`;
  const never = all.filter((s) => s.status === 'never-loaded');
  const loaded = all.filter((s) => s.status === 'loaded');
  const undrawn = all.filter((s) => s.status === 'loaded-never-drawn');
  if (!all.length) return { notDrawn: false, why: 'no load status: nothing says whether the game loads it' };
  if (never.length && (loaded.length || undrawn.length)) {
    const other = loaded[0] ?? undrawn[0];
    const contradiction = `the load statuses contradict each other: never-loaded (${tag(never[0])}) against ${other.status} (${tag(other)})`;
    return { status: other.status, notDrawn: false, why: contradiction, proof: contradiction, contradiction };
  }
  const proven = (undrawn.length ? undrawn : never).find((s) => s.proof);
  if (undrawn.length) return { status: 'loaded-never-drawn', notDrawn: !!proven, why: proven ? tag(proven) : 'a loaded-never-drawn status without a proof', proof: tag(proven ?? undrawn[0]) };
  if (loaded.length) return { status: 'loaded', notDrawn: false, why: `the game loads it (${tag(loaded[0])}), and no use found gives the tile it is drawn with`, proof: tag(loaded[0]) };
  return { status: 'never-loaded', notDrawn: !!proven, why: proven ? tag(proven) : 'a never-loaded status without a proof', proof: tag(proven ?? never[0]) };
}

/** Whether the load statuses prove that the game never draws a texture (loadVerdict). */
export const provenNotDrawn = (st: readonly LoadStatus[] | undefined): boolean => loadVerdict(st).notDrawn;

/** A module that has nothing yet. */
export const stubModule = (key: string): EvidenceModule => ({ key, readings: () => [] });

/** '0x7E4': a texture id as the HUD tables write it. */
export const hexId = (n: number): string => `0x${n.toString(16).toUpperCase()}`;

/** '0x01AB': a texture id padded to four digits, as the docs and the id tables write it. */
export const hexId4 = (n: number): string => `0x${n.toString(16).toUpperCase().padStart(4, '0')}`;

/** Bytes per row once the TMEM rows are padded to whole 64-bit words (the same as texinfo.ts paddedRow). */
export const paddedRowBytes = (siz: number, w: number): number => Math.ceil((w * SIZ_BITS[siz]) / 64) * 8;

/** The plain-reading builder of EvidenceCtx, for the index and for tests. */
export function plainReading(fmt: number, siz: number, w: number, h: number, frames = 1, tlut?: TlutType): TexInfo {
  return { fmt, siz, w, h, frames, mips: 1, layout: 'plain', stride: paddedRowBytes(siz, w), interleaved: true, tlut: fmt === FMT.CI ? tlut ?? 'rgba16' : undefined };
}
