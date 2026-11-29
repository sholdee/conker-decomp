// The RSP microcode block (ucode_ROM_START, right after init_data) and the C that loads it.
//
// src: src/game/Cutscene/Sequence/sequence.c:cutscene_loadMicrocodes
//   static UcodeRomEntry gUcodeRomTable[8] = { {textStart, textEnd, dataStart, dataEnd}, ... };
//   rom_read(gUcodeRomTable[ucode].textStart + ucode_ROM_START, gUcodeText, textEnd - textStart, 1);
//   gUcodeData = gUcodeText + (textEnd - textStart);  rom_read(dataStart + ucode_ROM_START, gUcodeData, ...);
// Entries 0-3 go into gUcodeText, entries 4-7 into gAltUcodeText (the "alt" microcode of the same mode).
// The table is static, so the extractor finds it in .data by its shape: eight {textStart < textEnd <=
// dataStart < dataEnd} entries whose text ranges and data ranges each tile one contiguous span. The
// block is the same size (0x13A60, the largest dataEnd) in every version (undefined_syms.us.txt:
// font_ROM_START = ucode_ROM_START + 0x13A60).
//
// The bytes outside every table entry ([0, first text) and [last text, first data)) are not loaded by
// any C found so far; they are exposed as their own parts so that every byte stays viewable.

import { u32, type Range } from './bytes.ts';
import type { GameCode } from './gamecode.ts';

export interface UcodeEntry {
  textStart: number;
  textEnd: number;
  dataStart: number;
  dataEnd: number;
}

export interface UcodePart {
  /** Asset id suffix under fixed/ucode/. */
  id: string;
  label: string;
  kind: 'text' | 'data';
  /** Offsets relative to ucode_ROM_START. */
  range: Range;
  /** gUcodeRomTable index, when the part is a table entry's text or data. */
  entry?: number;
  note?: string;
}

export interface UcodeLayout {
  /** Offset of gUcodeRomTable in the game's .data. */
  tableAt: number;
  entries: UcodeEntry[];
  parts: UcodePart[];
  size: number;
}

/** Finds gUcodeRomTable in .data by its shape (see the header comment). */
export function findUcodeTable(data: Uint8Array): { at: number; entries: UcodeEntry[] } | undefined {
  for (let at = 0; at + 128 <= data.length; at += 4) {
    const entries: UcodeEntry[] = [];
    let ok = true;
    for (let i = 0; i < 8 && ok; i++) {
      const o = at + i * 16;
      const e = { textStart: u32(data, o), textEnd: u32(data, o + 4), dataStart: u32(data, o + 8), dataEnd: u32(data, o + 12) };
      ok = e.textStart < e.textEnd && e.textEnd <= e.dataStart && e.dataStart < e.dataEnd && e.dataEnd <= 0x40000 &&
        e.textEnd - e.textStart >= 0x400 && e.dataEnd - e.dataStart >= 0x100 && (e.textStart | e.textEnd | e.dataStart | e.dataEnd) % 8 === 0;
      entries.push(e);
    }
    if (!ok) continue;
    if (tiles(entries.map((e) => ({ start: e.textStart, end: e.textEnd }))) && tiles(entries.map((e) => ({ start: e.dataStart, end: e.dataEnd })))) {
      return { at, entries };
    }
  }
  return undefined;
}

/** True when the ranges, sorted, are back to back with no gap or overlap. */
function tiles(rs: Range[]): boolean {
  const s = [...rs].sort((a, b) => a.start - b.start);
  for (let i = 1; i < s.length; i++) if (s[i].start !== s[i - 1].end) return false;
  return true;
}

/** Splits the microcode block into its parts. `size` is the block's ROM length. */
export function ucodeLayout(game: GameCode, size: number): UcodeLayout | undefined {
  if (!game.data) return undefined;
  const t = findUcodeTable(game.data);
  if (!t) return undefined;
  const { entries } = t;
  const textLo = Math.min(...entries.map((e) => e.textStart));
  const textHi = Math.max(...entries.map((e) => e.textEnd));
  const dataLo = Math.min(...entries.map((e) => e.dataStart));
  const dataHi = Math.max(...entries.map((e) => e.dataEnd));
  if (dataHi !== size) return undefined;
  const role = (i: number) => (i < 4 ? `gUcodeText, mode ${i}` : `gAltUcodeText, mode ${i - 4}`);
  const parts: UcodePart[] = [];
  if (textLo > 0) {
    parts.push({ id: 'unref.text', label: 'Microcode text not in gUcodeRomTable', kind: 'text', range: { start: 0, end: textLo }, note: 'no loader found in the C; disassembled as RSP code' });
  }
  entries
    .map((e, i) => ({ e, i }))
    .sort((a, b) => a.e.textStart - b.e.textStart)
    .forEach(({ e, i }) => parts.push({ id: `${i}.text`, label: `Graphics microcode ${i} text (${role(i)})`, kind: 'text', range: { start: e.textStart, end: e.textEnd }, entry: i }));
  if (dataLo > textHi) {
    parts.push({ id: 'unref.data', label: 'Microcode data not in gUcodeRomTable', kind: 'data', range: { start: textHi, end: dataLo }, note: 'no loader found in the C' });
  }
  entries
    .map((e, i) => ({ e, i }))
    .sort((a, b) => a.e.dataStart - b.e.dataStart)
    .forEach(({ e, i }) => parts.push({ id: `${i}.data`, label: `Graphics microcode ${i} data (${role(i)})`, kind: 'data', range: { start: e.dataStart, end: e.dataEnd }, entry: i }));
  return { tableAt: t.at, entries, parts, size };
}
