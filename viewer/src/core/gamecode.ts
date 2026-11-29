// The game code block (boot_mainThread, init/Boot/BootMain/bootmain.c):
//   +0      u32  offset of the compressed .data blob (relative to the block)
//   +4      u32  page offsets, XOR pageKey, relative to the block, 0-terminated; page i = [off[i], off[i+1])
//   pages   each an rzip of one 4 KB page of game code (VRAM 0x15000000 + i*0x1000, paged in by pagefault.s)
//   data    one rzip of the game's .data (game_data_VRAM)
// The extractor needs the .data: several asset tables (gTextureRomSizes, ...) live there.

import { u32, type Range } from './bytes.ts';
import { unrzip } from './rzip.ts';
import type { VersionInfo } from './versions.ts';

export const GAME_CODE_VRAM = 0x15000000;

export interface GameCode {
  /**
   * Decompressed game code (VRAM GAME_CODE_VRAM). Retail ROMs unpack the 500-odd pages on first use (the code
   * views, the sine table): indexing does not need them, and they are most of the unpack time at start-up.
   */
  readonly code: Uint8Array;
  /** False until `code` was read (Explorer.stats). */
  codeUnpacked(): boolean;
  /** Decompressed game .data (VRAM dataVram). Undefined for layouts we cannot locate yet. */
  data?: Uint8Array;
  dataVram?: number;
  /** ROM ranges, for coverage and the ROM tree. */
  parts: { id: string; label: string; range: Range; kind: 'code' | 'meta' | 'padding' | 'leftover'; compressed?: boolean }[];
}

export function unpackGameCode(rom: Uint8Array, v: VersionInfo): GameCode {
  if (v.gameRaw) {
    // ECTS: no page table and no compression. Its boot_mainThread copies .data [dataStart, end) to dataVram
    // with rom_read, and its pagefault handler DMAs 4 KB code pages straight from start + page * 0x1000.
    const { start, dataStart, end } = v.gameRaw;
    const code = rom.slice(start, dataStart);
    return {
      code,
      codeUnpacked: () => true,
      data: rom.slice(dataStart, end),
      dataVram: v.dataVram,
      parts: [
        { id: 'game/code', label: 'Game code (uncompressed)', range: { start, end: dataStart }, kind: 'code' },
        { id: 'game/data', label: 'Game .data (uncompressed)', range: { start: dataStart, end }, kind: 'code' },
      ],
    };
  }
  const base = v.gameRzip!;
  const end = v.debugger.start;
  const dataOff = u32(rom, base);
  const offs: number[] = [];
  for (let i = 1; ; i++) {
    const w = u32(rom, base + i * 4);
    if (w === 0) break;
    offs.push((w ^ v.pageKey) >>> 0);
  }
  const tableEnd = base + (offs.length + 2) * 4; // header word + offsets + terminator
  const pageCount = offs.length - 1;
  let code: Uint8Array | undefined;
  const unpackPages = (): Uint8Array => {
    const pages: Uint8Array[] = [];
    let codeLen = 0;
    for (let i = 0; i + 1 < offs.length; i++) {
      const p = unrzip(rom, base + offs[i], offs[i + 1] - offs[i]);
      pages.push(p);
      codeLen += p.length;
    }
    const out = new Uint8Array(codeLen);
    let at = 0;
    for (const p of pages) {
      out.set(p, at);
      at += p.length;
    }
    return out;
  };
  const data = unrzip(rom, base + dataOff, end - (base + dataOff));
  const lastPage = base + offs[offs.length - 1];
  const dataEnd = trimFill(rom, base + dataOff, end, 0);
  const padStart = trimFill(rom, lastPage, base + dataOff, 0) === lastPage ? lastPage : leadingJunkEnd(rom, lastPage, base + dataOff);
  const parts: GameCode['parts'] = [
    { id: 'game/header', label: 'Game code page table', range: { start: base, end: tableEnd }, kind: 'meta' },
    { id: 'game/table-pad', label: 'Page table padding', range: { start: tableEnd, end: base + offs[0] }, kind: 'padding' },
    { id: 'game/code', label: `Game code (${pageCount} compressed 4 KB pages)`, range: { start: base + offs[0], end: lastPage }, kind: 'code', compressed: true },
    // The reserved space after the last page starts with a stale word left in the packer's buffer (US:
    // 80060013, a repeat of the last page's final word; tools/pad_to.py keeps it in code_padding.bin).
    ...(padStart > lastPage
      ? [{ id: 'game/code-leftover', label: 'Packer leftover bytes', range: { start: lastPage, end: padStart }, kind: 'leftover' as const }]
      : []),
    { id: 'game/code-pad', label: 'Code padding', range: { start: padStart, end: base + dataOff }, kind: 'padding' },
    { id: 'game/data', label: 'Game .data (compressed)', range: { start: base + dataOff, end: dataEnd }, kind: 'code', compressed: true },
    { id: 'game/data-pad', label: 'Data padding', range: { start: dataEnd, end }, kind: 'padding' },
  ];
  return {
    get code() {
      return (code ??= unpackPages());
    },
    codeUnpacked: () => code !== undefined,
    data,
    dataVram: v.dataVram,
    parts,
  };
}

/** Reads a .data address. Throws if it falls outside the blob. */
export function dataOffset(g: GameCode, vram: number): number {
  if (!g.data || g.dataVram === undefined) throw new Error('game .data not available for this version');
  const o = vram - g.dataVram;
  if (o < 0 || o >= g.data.length) throw new Error(`VRAM ${vram.toString(16)} is outside .data`);
  return o;
}

/** End of [start, end) once trailing `fill` bytes are removed. */
export function trimFill(b: Uint8Array, start: number, end: number, fill: number): number {
  while (end > start && b[end - 1] === fill) end--;
  return end;
}

/** End of the leading non-zero bytes of [start, end): up to the first run of 16 zero bytes. */
function leadingJunkEnd(b: Uint8Array, start: number, end: number): number {
  for (let i = start; i + 16 <= end; i++) {
    let z = true;
    for (let k = 0; k < 16; k++) if (b[i + k] !== 0) { z = false; break; }
    if (z) return i;
  }
  return end;
}
