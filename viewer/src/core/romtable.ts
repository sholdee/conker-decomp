// The ROM asset table tree (game/Rom/RomTable/romtable.c, include/conker/rom.h).
//
// A table is an array of 8-byte RomTableEntry {s32 offset; s32 info} where offset is relative to the
// table's own start, info bits 0-27 = size (0 = missing), bits 28-30 = compression (1 = rzip), bit 31 =
// last entry. A table's first offset / 8 is its entry count. rom_findPath walks a path of indices from the
// root table (assets_offsets_table_ROM_START); each step adds the entry's offset to the current address.
// Whether an entry is a further ROM table or a leaf file is not stored: it is decided by how many indices
// the game's loader passes. We detect sub-tables structurally and pin the expected depth per bank (see
// BANK_DEPTH), which tests check against the heuristic for every ROM.

import { s32, type Range } from './bytes.ts';
import type { ProtoBank, VersionInfo } from './versions.ts';

export interface TableNode {
  /** Indices from the root table. [] is the root itself. */
  path: number[];
  /** Bytes in ROM: the table's own entries for tables, the stored (maybe compressed) file for leaves. */
  rom: Range;
  info: number;
  /** Stored size (info bits 0-27). */
  size: number;
  compressed: boolean;
  /** The entry exists but is missing (size 0 or offset -1). */
  empty: boolean;
  isTable: boolean;
  children?: TableNode[];
  /** For tables: ROM span covered by the entries' data (table start .. last data end). */
  span?: Range;
}

export const pathId = (path: number[]): string => 't/' + path.join('/');

/** Display form: bank in hex (as the C source writes it), deeper indices in decimal. */
export const pathLabel = (path: number[]): string =>
  path.length === 0
    ? 'root'
    : path.map((p, i) => (i === 0 ? p.toString(16).toUpperCase().padStart(2, '0') : String(p))).join(' / ');

/** Number of ROM-table levels below the root, per retail bank number (the US/EU layout). */
export const BANK_DEPTH: Record<number, number> = {
  0x00: 1, 0x01: 1, 0x02: 2, 0x03: 1, 0x04: 1, 0x05: 1, 0x06: 2, 0x07: 1, 0x08: 2, 0x09: 1,
  0x0a: 2, 0x0b: 1, 0x0c: 2, 0x0d: 1, 0x0e: 1, 0x0f: 1, 0x10: 1, 0x11: 1, 0x12: 1, 0x13: 3,
  0x14: 1, 0x15: 2, 0x16: 1, 0x17: 1, 0x18: 1, 0x19: 1, 0x1a: 3, 0x1b: 1, 0x1c: 2, 0x1d: 0,
};

/** Levels below the root of the prototype-only banks (both are one flat table of files). */
export const PROTO_BANK_DEPTH: Record<ProtoBank, number> = { before00: 1, after17: 1 };

/**
 * BANK_DEPTH re-keyed by the bank indices of one version's root table (versions.ts `banks`). A retail bank
 * keeps its depth in every version; the tests check this against the structural walk on all four ROMs.
 */
export function bankDepths(v: VersionInfo): Record<number, number> {
  const out: Record<number, number> = {};
  v.banks.forEach((k, i) => (out[i] = typeof k === 'number' ? BANK_DEPTH[k] : PROTO_BANK_DEPTH[k]));
  return out;
}

const entryCount = (rom: Uint8Array, base: number): number => {
  const off0 = s32(rom, base);
  return off0 > 0 && off0 % 8 === 0 ? off0 / 8 : 0;
};

/** Structural test: could the `size` bytes at `base` be an uncompressed RomTableEntry table? */
export function looksLikeTable(rom: Uint8Array, base: number, size: number): boolean {
  if (size < 8 || base + 8 > rom.length) return false;
  const n = entryCount(rom, base);
  if (n === 0 || n > 8192 || n * 8 > size) return false;
  let prev = n * 8;
  for (let i = 0; i < n; i++) {
    const off = s32(rom, base + i * 8);
    const info = s32(rom, base + i * 8 + 4);
    const sz = info & 0x0fffffff;
    const comp = (info >>> 28) & 7;
    if (comp > 1) return false;
    if (sz === 0 || off === -1) continue;
    if (off < prev || off + sz > size + 16) return false;
    prev = off;
  }
  return true;
}

export interface WalkOptions {
  /** Per-bank depth override; when absent the structural heuristic decides. */
  depth?: Record<number, number>;
}

/** Walks the whole table tree from the root at `root`. */
export function walkTables(rom: Uint8Array, root: number, opts: WalkOptions = {}): TableNode {
  const n = entryCount(rom, root);
  const top: TableNode = {
    path: [],
    rom: { start: root, end: root + n * 8 },
    info: 0,
    size: n * 8,
    compressed: false,
    empty: false,
    isTable: true,
  };
  top.children = readEntries(rom, root, n, [], (path, start, size) => {
    const bank = path[0];
    const want = opts.depth?.[bank];
    const level = path.length; // 1 = bank table itself
    if (want !== undefined) return level <= want;
    return looksLikeTable(rom, start, size);
  });
  top.span = spanOf(top);
  return top;
}

function readEntries(
  rom: Uint8Array,
  base: number,
  n: number,
  parent: number[],
  isTable: (path: number[], start: number, size: number) => boolean,
): TableNode[] {
  const out: TableNode[] = [];
  for (let i = 0; i < n; i++) {
    const off = s32(rom, base + i * 8);
    const info = s32(rom, base + i * 8 + 4);
    const size = info & 0x0fffffff;
    const compressed = ((info >>> 28) & 7) === 1;
    const path = [...parent, i];
    const start = base + off;
    const empty = size === 0 || off === -1;
    const node: TableNode = {
      path,
      rom: empty ? { start, end: start } : { start, end: start + size },
      info,
      size,
      compressed,
      empty,
      isTable: false,
    };
    if (!empty && !compressed && isTable(path, start, size)) {
      const m = entryCount(rom, start);
      node.isTable = true;
      node.rom = { start, end: start + m * 8 };
      node.children = readEntries(rom, start, m, path, isTable);
      node.span = spanOf(node, start + size);
    }
    out.push(node);
  }
  return out;
}

function spanOf(t: TableNode, declaredEnd?: number): Range {
  let end = t.rom.end;
  for (const c of t.children ?? []) end = Math.max(end, c.span?.end ?? c.rom.end);
  if (declaredEnd !== undefined) end = Math.max(end, declaredEnd);
  return { start: t.rom.start, end };
}

/** Depth-first iteration over every node. */
export function* allNodes(t: TableNode): Generator<TableNode> {
  yield t;
  for (const c of t.children ?? []) yield* allNodes(c);
}

/** rom_findPath: the node reached by following `path`, or undefined if any step is missing. */
export function findPath(root: TableNode, path: number[]): TableNode | undefined {
  let n: TableNode | undefined = root;
  for (const i of path) {
    n = n?.children?.[i];
    if (!n || n.empty) return undefined;
  }
  return n;
}

/**
 * rom_relocateTable over a file that is itself a table (rom_loadPathTable): entries relative to the
 * buffer. count 0 means "until the entry with bit 31 of info set". Missing entries come back undefined.
 */
export function fileTable(
  buf: Uint8Array,
  count = 0,
): ({ offset: number; size: number; compressed: boolean } | undefined)[] {
  if (count === 0) {
    while (count * 8 + 8 <= buf.length && (s32(buf, count * 8 + 4) & 0x80000000) === 0) count++;
    count++;
  }
  const out: ({ offset: number; size: number; compressed: boolean } | undefined)[] = [];
  for (let i = 0; i < count; i++) {
    const off = s32(buf, i * 8);
    const info = s32(buf, i * 8 + 4);
    const size = info & 0x0fffffff;
    out.push(off === -1 || size === 0 ? undefined : { offset: off, size, compressed: ((info >>> 28) & 7) === 1 });
  }
  return out;
}
