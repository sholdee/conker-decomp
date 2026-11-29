// RSP microcode overlay tables. A microcode's text is usually larger than IMEM (0xF80 bytes from
// IMEM 0x080), so its data (the DMEM image) holds a table of the pieces it DMAs into IMEM on demand:
//   struct { u32 textOffset; u16 sizeMinus1; u16 imemAddress; }
// This is the convention of Nintendo's F3DEX-family and audio microcodes (general N64 knowledge); the
// extractor finds the table by its shape, so it needs no per-microcode constants.

import { u16, u32 } from '../core/bytes.ts';

export interface Overlay {
  /** Byte offset in the text. */
  offset: number;
  size: number;
  /** IMEM address the piece runs at (0x04001000-based). */
  imem: number;
  /** Where the entry sits in the data (table entries only). */
  pos?: number;
}

export interface OverlayTable {
  /** Offset of the table in the data. */
  at: number;
  entries: Overlay[];
}

const entryAt = (d: Uint8Array, o: number, textLen: number): Overlay | undefined => {
  const offset = u32(d, o);
  const size = u16(d, o + 4) + 1;
  const imem = u16(d, o + 6);
  if (offset % 8 || size % 8 || size < 8) return undefined;
  if (imem < 0x1000 || imem + size > 0x2000 || imem % 8) return undefined;
  if (offset + size > textLen) return undefined;
  return { offset, size, imem: 0x04000000 | imem, pos: o };
};

/**
 * Finds the longest run of table entries in `data` whose text pieces follow each other with no gap
 * (each offset = the previous offset + size). Needs at least two entries.
 */
export function findOverlayTable(data: Uint8Array, textLen: number): OverlayTable | undefined {
  let best: OverlayTable | undefined;
  for (let at = 0; at + 16 <= data.length; at += 8) {
    const entries: Overlay[] = [];
    for (let o = at; o + 8 <= data.length; o += 8) {
      const e = entryAt(data, o, textLen);
      if (!e) break;
      const prev = entries[entries.length - 1];
      if (prev && e.offset !== prev.offset + prev.size) break;
      entries.push(e);
    }
    if (entries.length >= 2 && (!best || entries.length > best.entries.length)) best = { at, entries };
  }
  if (!best) return undefined;
  // Some tables keep a later piece elsewhere in DMEM (US graphics microcodes: the last piece sits 0x1A0
  // bytes after the run). Extend the chain with any entry that starts exactly where it ends.
  for (;;) {
    const last = best.entries[best.entries.length - 1];
    const end = last.offset + last.size;
    if (end >= textLen) break;
    let next: Overlay | undefined;
    for (let o = 0; o + 8 <= data.length && !next; o += 4) {
      const e = entryAt(data, o, textLen);
      if (e && e.offset === end) next = e;
    }
    if (!next) break;
    best.entries.push(next);
  }
  return best;
}

/** Text pieces with their IMEM address (-1: not placed by the table), covering [0, textLen). */
export function placeText(textLen: number, table: OverlayTable | undefined): Overlay[] {
  const pieces: Overlay[] = [];
  const entries = table ? [...table.entries] : [];
  // Without an entry for offset 0, the boot code (rspboot) loads the start of the text at IMEM 0x080.
  if (!entries.some((e) => e.offset === 0)) {
    const first = entries.length ? entries[0].offset : Math.min(textLen, 0xf80);
    if (first > 0) entries.unshift({ offset: 0, size: Math.min(first, 0xf80), imem: 0x04001080 });
  }
  entries.sort((a, b) => a.offset - b.offset);
  let at = 0;
  for (const e of entries) {
    if (e.offset < at) continue;
    if (e.offset > at) pieces.push({ offset: at, size: e.offset - at, imem: -1 });
    pieces.push(e);
    at = e.offset + e.size;
  }
  if (at < textLen) pieces.push({ offset: at, size: textLen - at, imem: -1 });
  return pieces;
}
