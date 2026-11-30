// The MP3 decoder's Huffman tables, which mp3_playStream loads from ROM the first time a stream
// starts (bank 0x17 entries 4, 5 and 6 on retail; one combined file, entry 4, on the debug ROM).
// Pure functions; no DOM.
//
//   src: src/game/Audio/Mp3Player/mp3player.c:mp3_playStream   (gMp3HuffTreeRoots = 0x17/4, gMp3HuffLookup = 0x17/5, gMp3HuffTrees = 0x17/6)
//   src: src/game/Audio/Mp3Decoder/mp3decoder.c:mp3_initTables (gMp3HuffTreeRoots[i] += gMp3HuffTrees for i = 1..33)
//   src: src/game/Audio/Mp3Decoder/mp3decoder.c:mp3_decodeHuffman (table 0 has offset 0: its lines are zero-filled)
//   src: src/game/Audio/Mp3Decoder/mp3huffman.s:mp3_decodeHuffCode (the fast lookup and the tree walk)
//
// Layout (retail):
//   0x17/4  s32 treeOffset[34] (+ 2 zero words): table i's tree at gMp3HuffTrees + treeOffset[i]
//   0x17/5  u8 fastValue[34][256], then u8 fastLength[34][256]: the next 8 bits of the stream, as
//           an index, give (y << 4 | x) and the code length; length 0 means "longer than 8 bits"
//   0x17/6  4-byte tree nodes {u8 child0, u8 child1, s8 x, s8 y}; x = -1 marks an inner node, whose
//           children sit child0 / child1 nodes (4 bytes each) after it, for bit 0 / bit 1
// The debug ROM packs the three into 0x17/4: treeOffset[34] at 0 (relative to the file), the fast
// tables at 0x88 and the trees at 0x4488.

import type { Range } from '../../core/bytes.ts';
import { s32 } from '../../core/bytes.ts';

export const NUM_TABLES = 34;
export const OFFSETS_SIZE = NUM_TABLES * 4; // 0x88
export const FAST_SIZE = NUM_TABLES * 256 * 2; // 0x4400
export const FAST_LENGTHS = NUM_TABLES * 256; // 0x2200: the s5 + 0x2200 in mp3_decodeHuffCode

// src: src/game/Audio/Mp3Decoder/mp3decoder.c:gMp3HuffLinbits  (code tables; -1 for the count1 tables A/B)
export const LINBITS: readonly number[] = [
  0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 2, 3, 4, 6, 8, 10, 13, 4, 5, 6, 7, 8, 9, 11, 13, -1, -1,
];

export interface HuffCode {
  x: number;
  y: number;
  /** The code bits, first bit first. */
  bits: string;
}

/** One row of the 8-bit lookup (gMp3HuffLookup): what mp3_decodeHuffCode gets for the next 8 bits. */
export interface FastEntry {
  /** Next 8 stream bits, first bit as the MSB. */
  peek: number;
  /** 0: the code is longer than 8 bits; mp3_decodeHuffCode walks the tree. */
  length: number;
  /** value & 15 (for the count1 tables 32/33: the vwxy bits). */
  x: number;
  /** value >> 4. */
  y: number;
}

export interface HuffTable {
  index: number;
  /** "Table 32 (count1 A)", "Table 16 (linbits 1)". */
  label: string;
  linbits: number;
  /** null for table 0 (no codes: its lines are zero). Relative to the tree data. */
  treeOffset: number | null;
  /** An earlier table with the same tree offset (tables 4 and 14 reuse 5 and 15 in the C list). */
  sameTreeAs?: number;
  nodes: number;
  codes: HuffCode[];
  maxLength: number;
  /** Fast-table entries that resolve a code (length != 0). */
  fastHits: number;
  /** Fast-table entries that differ from what the tree gives (0 when consistent). */
  fastMismatches: number;
  /** The table's 256 lookup rows, by peek. Only on the part that holds the lookup ('fast' or
   *  'combined'). */
  fast?: FastEntry[];
}

export type HuffPart = 'offsets' | 'fast' | 'trees' | 'combined';

export interface HuffTablesValue {
  part: HuffPart;
  /** Layout of the set this part belongs to. */
  layout: 'retail' | 'combined';
  tables: HuffTable[];
  /** Bytes of tree data (all tables), and the unreachable trailing node, if any. */
  treeBytes: number;
  sentinel: number[] | null;
}

interface Parts {
  offsets: Uint8Array;
  offsetsBase: number;
  fast: Uint8Array | null;
  trees: Uint8Array | null;
  /** Where offsets are measured from, within `trees`' own buffer (0: its start; for the combined
   *  file that is the file start). */
  treeBase: number;
  /** Where the tree data starts in `trees` (combined: 0x4488). */
  treesStart: number;
}

function label(i: number): string {
  if (i === 0) return 'Table 0 (no codes)';
  if (i === 32) return 'Table 32 (count1 A)';
  if (i === 33) return 'Table 33 (count1 B)';
  return LINBITS[i] ? `Table ${i} (linbits ${LINBITS[i]})` : `Table ${i}`;
}

interface Walk {
  codes: HuffCode[];
  nodes: Set<number>;
  errors: string[];
}

/** Every code of the tree rooted at byte `root` of `t`, by depth-first walk. */
export function walkTree(t: Uint8Array, root: number): Walk {
  // src: src/game/Audio/Mp3Decoder/mp3huffman.s:mp3_decodeHuffCode  (.L151F88E8: bit 0 -> node[0], bit 1 -> node[1],
  //      t7 += child * 4; a node with node[2] != -1 is a leaf giving x = node[2], y = node[3])
  const codes: HuffCode[] = [];
  const nodes = new Set<number>();
  const errors: string[] = [];
  const stack: { n: number; bits: string }[] = [{ n: root, bits: '' }];
  nodes.add(root);
  while (stack.length) {
    const { n, bits } = stack.pop()!;
    if (n + 4 > t.length) {
      errors.push(`node at 0x${n.toString(16)} is past the end`);
      continue;
    }
    const leaf = bits.length > 0 && t[n + 2] !== 0xff;
    if (leaf) {
      codes.push({ x: (t[n + 2] << 24) >> 24, y: (t[n + 3] << 24) >> 24, bits });
      continue;
    }
    if (bits.length >= 24) {
      errors.push(`tree at 0x${root.toString(16)} is deeper than 24 bits`);
      continue;
    }
    for (const bit of [1, 0]) {
      const d = t[n + bit];
      const c = n + d * 4;
      if (d === 0 || nodes.has(c)) {
        errors.push(`node at 0x${n.toString(16)} has a bad child ${d}`);
        continue;
      }
      nodes.add(c);
      stack.push({ n: c, bits: bits + bit });
    }
  }
  codes.sort((a, b) => a.bits.length - b.bits.length || (a.bits < b.bits ? -1 : 1));
  return { codes, nodes, errors };
}

/** What the fast table should hold for `peek` given the table's codes. */
function expectFast(codes: HuffCode[], peek: number): { length: number; value: number } {
  const s = peek.toString(2).padStart(8, '0');
  for (const c of codes) if (c.bits.length <= 8 && s.startsWith(c.bits)) return { length: c.bits.length, value: ((c.y & 15) << 4) | (c.x & 15) };
  return { length: 0, value: 0 };
}

export interface HuffDecode {
  value: HuffTablesValue;
  covered: Range[];
  padding: Range[];
  warnings: string[];
}

/** Decodes the whole set and reports the coverage of `part`'s own bytes. */
export function decodeHuffSet(p: Parts, part: HuffPart, layout: 'retail' | 'combined'): HuffDecode {
  const warnings: string[] = [];
  const covered: Range[] = [];
  const padding: Range[] = [];
  const own = (which: 'offsets' | 'fast' | 'trees') => part === which || part === 'combined';
  const offs: (number | null)[] = [];
  for (let i = 0; i < NUM_TABLES; i++) {
    const o = p.offsetsBase + i * 4;
    // src: src/game/Audio/Mp3Decoder/mp3decoder.c:mp3_initTables  (entry 0 is never relocated)
    offs.push(i === 0 ? null : s32(p.offsets, o) - p.treeBase);
  }
  if (own('offsets')) {
    covered.push({ start: p.offsetsBase + 4, end: p.offsetsBase + OFFSETS_SIZE });
    // treeOffset[0] is read by mp3_decodeHuffman (== 0: no codes); it is interpreted, so covered.
    covered.push({ start: p.offsetsBase, end: p.offsetsBase + 4 });
    if (s32(p.offsets, p.offsetsBase) !== 0) warnings.push('treeOffset[0] is not 0 (table 0 would be decoded)');
    // retail: two more zero words after the 34 the loops read (i < 34)
    if (layout === 'retail' && p.offsets.length > OFFSETS_SIZE) {
      const tail = p.offsets.subarray(OFFSETS_SIZE);
      if (tail.every((x) => x === 0)) padding.push({ start: OFFSETS_SIZE, end: p.offsets.length });
      else warnings.push('bytes after treeOffset[33] are not zero');
    }
  }

  const tables: HuffTable[] = [];
  const treeNodes = new Set<number>();
  let treeEnd = 0;
  const firstWithOffset = new Map<number, number>();
  for (let i = 0; i < NUM_TABLES; i++) {
    const off = offs[i];
    const t: HuffTable = { index: i, label: label(i), linbits: LINBITS[i], treeOffset: off, nodes: 0, codes: [], maxLength: 0, fastHits: 0, fastMismatches: 0 };
    tables.push(t);
    if (off === null || !p.trees) continue;
    if (firstWithOffset.has(off)) t.sameTreeAs = firstWithOffset.get(off);
    else firstWithOffset.set(off, i);
    const w = walkTree(p.trees, p.treeBase + off);
    for (const e of w.errors) warnings.push(`table ${i}: ${e}`);
    t.codes = w.codes;
    t.nodes = w.nodes.size;
    t.maxLength = Math.max(0, ...w.codes.map((c) => c.bits.length));
    for (const n of w.nodes) {
      treeNodes.add(n);
      treeEnd = Math.max(treeEnd, n + 4);
    }
    if (t.nodes !== 2 * t.codes.length - 1) warnings.push(`table ${i}: ${t.nodes} nodes for ${t.codes.length} codes`);
  }

  // Fast tables: check every entry against the trees.
  if (p.fast) {
    const fb = layout === 'combined' ? OFFSETS_SIZE : 0;
    for (const t of tables) {
      for (let peek = 0; peek < 256; peek++) {
        const v = p.fast[fb + t.index * 256 + peek];
        const len = p.fast[fb + FAST_LENGTHS + t.index * 256 + peek];
        if (len) t.fastHits++;
        if (own('fast')) (t.fast ??= []).push({ peek, length: len, x: v & 15, y: v >> 4 });
        if (!p.trees) continue;
        const e = t.index === 0 ? { length: 0, value: 0 } : expectFast(t.codes, peek);
        if (e.length !== len || e.value !== v) t.fastMismatches++;
      }
      if (t.fastMismatches) warnings.push(`table ${t.index}: ${t.fastMismatches} fast-table entries disagree with the tree`);
    }
    if (own('fast')) {
      // Table 0's rows are never read (mp3_decodeHuffman zero-fills table 0 before any lookup).
      const z0 = p.fast.subarray(fb, fb + 256).every((x) => x === 0) && p.fast.subarray(fb + FAST_LENGTHS, fb + FAST_LENGTHS + 256).every((x) => x === 0);
      if (z0) {
        padding.push({ start: fb, end: fb + 256 }, { start: fb + FAST_LENGTHS, end: fb + FAST_LENGTHS + 256 });
        covered.push({ start: fb + 256, end: fb + FAST_LENGTHS }, { start: fb + FAST_LENGTHS + 256, end: fb + FAST_SIZE });
      } else {
        warnings.push('table 0 fast rows are not zero');
        covered.push({ start: fb, end: fb + FAST_SIZE });
      }
      if (layout === 'retail' && p.fast.length !== FAST_SIZE) warnings.push(`fast tables are ${p.fast.length} bytes, expected ${FAST_SIZE}`);
    }
  }

  let sentinel: number[] | null = null;
  if (p.trees && own('trees')) {
    for (const n of treeNodes) covered.push({ start: n, end: n + 4 });
    // After the last tree: one node {0, 0, -1, -1} that no tree reaches (an end marker), then
    // (debug) zero fill. Checked byte by byte.
    let q = treeEnd;
    const t = p.trees;
    if (q + 4 <= t.length && t[q] === 0 && t[q + 1] === 0 && t[q + 2] === 0xff && t[q + 3] === 0xff) {
      sentinel = [0, 0, -1, -1];
      padding.push({ start: q, end: q + 4 });
      q += 4;
    }
    if (q < t.length) {
      if (t.subarray(q).every((x) => x === 0)) padding.push({ start: q, end: t.length });
      else warnings.push(`${t.length - q} bytes after the last tree are not understood`);
    }
    const holes = treeEnd - p.treesStart - treeNodes.size * 4;
    if (holes > 0) warnings.push(`${holes} bytes inside the tree data are not reached by any table`);
  }
  return {
    value: { part, layout, tables, treeBytes: treeEnd - p.treesStart, sentinel },
    covered,
    padding,
    warnings,
  };
}

export type { Parts as HuffParts };
