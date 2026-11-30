// Bank 0x05: the quadtree node bitmap of each level, two files per level (collision_loadQuadNodeBitmap,
// src/game/Collision/QuadTree/quadtree.c). Entry 2*level is a Huffman-coded bit matrix, entry 2*level+1 the
// code table it is coded with. The matrix has one row per leaf of the map-0 collision quadtree and one bit per
// quadtree node: for a camera in leaf L (gViewCameraZones, collision_updateCameraZone in
// src/game/Collision/Floor/floor.c), collision_applyCameraZoneVisibility (src/game/Collision/PropBoxQuery/propboxquery.s) decodes row L
// and copies bit j into bit `view` of node j's first halfword (QuadNode.minY / ZoneNode.hiddenViews, whose low bits
// collision_collectBoxTris leaves clear). gfx_copyLevelDlCulled (src/game/Gfx/CullLevelDl/cullleveldl.s) skips a
// node, and so its subtree, when that bit is set: a set bit hides node j from a camera in leaf L.
//
// Code table (entry 2*level+1):
//   +0       u32  bytes to allocate for the decoding tree (6 bytes per node)
//   +4       256 x { u32 code; u32 length }  the code of each byte value, MSB first; length 0 = unused
//   +0x804   u32  0 (not read)
// Bitmap (entry 2*level): one bit stream, MSB first. Row r is `stride` Huffman-coded bytes, stride =
// roundup16(ceil(nodeCount / 8)) (gQuadNodeBitmapStride); within a decoded byte, node bits go LSB first, in
// tree order (pre-order, the order collision_newQuadNode allocates them).
//
// The node and leaf counts are not stored: the game builds the quadtree from the level geometry at load
// (collision_buildQuadTree). Every split makes four children, so nodeCount = (4 * leafCount - 1) / 3, and the
// row count is the one that uses up the stream (checked: the bits left over are the final byte's padding).

import type { Range } from '../../core/bytes.ts';
import { u32 } from '../../core/bytes.ts';
import { newParts, type Parts } from './structs.ts';

export interface PvsCodes {
  /** u32 at +0: bytes the game allocates for the decoding tree (gBitmapCodeTree). */
  treeBytes: number;
  /** code and length for each byte value 0..255 (length 0: unused). */
  codes: { symbol: number; code: number; length: number }[];
  /** Number of byte values with a code. */
  used: number;
  /** Nodes in the decoding tree the game builds (each 6 bytes). */
  treeNodes: number;
}

/** A node of the decoding tree, as zone_buildCodeTree lays it out: value (-1: internal), child 0, child 1. */
interface TreeNode {
  value: number;
  zero: number;
  one: number;
}

// src: src/game/Zone/CodeTree/codetree.s:zone_buildCodeTree (reads the table), src/game/Collision/QuadTree/quadtree.c:collision_loadQuadNodeBitmap
export function readPvsCodes(b: Uint8Array, p: Parts = newParts()): PvsCodes {
  if (b.length < 4 + 256 * 8) throw new Error(`PVS code table is ${b.length} bytes, expected 0x808`);
  const codes = [];
  let used = 0;
  for (let s = 0; s < 256; s++) {
    const code = u32(b, 4 + s * 8);
    const length = u32(b, 8 + s * 8);
    if (length) used++;
    if (length > 32) p.warnings.push(`code of byte ${s} has length ${length}`);
    codes.push({ symbol: s, code, length });
  }
  p.covered.push({ start: 0, end: 4 + 256 * 8 });
  // The word after the 256 entries is not read by zone_buildCodeTree.
  if (b.length > 0x804) {
    let zero = true;
    for (let i = 0x804; i < b.length; i++) if (b[i]) zero = false;
    if (zero) p.padding.push({ start: 0x804, end: b.length });
    else p.warnings.push('code table tail is not zero');
  }
  const tree = buildCodeTree(codes);
  const treeBytes = u32(b, 0);
  if (tree.length * 6 > treeBytes) p.warnings.push(`decoding tree needs ${tree.length * 6} bytes, the table allocates ${treeBytes}`);
  return { treeBytes, codes, used, treeNodes: tree.length };
}

/**
 * Builds the decoding tree exactly as zone_buildCodeTree does: codes are walked MSB first; a new symbol becomes
 * a leaf at the first free child, and a leaf in the way is pushed down until the two codes differ.
 */
// src: src/game/Zone/CodeTree/codetree.s:zone_buildCodeTree
function buildCodeTree(codes: { code: number; length: number }[]): TreeNode[] {
  const t: TreeNode[] = [{ value: -1, zero: 0, one: 0 }];
  const child = (n: TreeNode, bit: number) => (bit ? n.one : n.zero);
  const setChild = (n: TreeNode, bit: number, v: number) => (bit ? (n.one = v) : (n.zero = v));
  for (let sym = 0; sym < 256; sym++) {
    const { code, length } = codes[sym];
    if (length === 0) continue;
    let bitIx = length - 1;
    let node = 0;
    for (;;) {
      const bit = (code >>> (bitIx & 31)) & 1;
      const n = t[node];
      if (n.value === -1) {
        const next = child(n, bit);
        if (next === 0) {
          t.push({ value: sym, zero: 0, one: 0 });
          setChild(n, bit, t.length - 1);
          break;
        }
        node = next;
        if (bitIx === 0) break; // the code ends on an internal node: the game drops the symbol
        bitIx--;
        continue;
      }
      // A leaf is in the way: push it down while its code agrees with ours.
      const other = codes[n.value];
      let depth = length - bitIx; // bits of ours consumed + 1
      for (;;) {
        const mine = (code >>> (bitIx & 31)) & 1;
        const theirs = (other.code >>> ((other.length - depth) & 31)) & 1;
        if (mine === theirs) {
          depth++;
          bitIx--;
          t.push({ ...t[node] });
          const copy = t.length - 1;
          t[node] = { value: -1, zero: 0, one: 0 };
          setChild(t[node], theirs, copy);
          node = copy;
          continue;
        }
        t.push({ ...t[node] });
        const moved = t.length - 1;
        t.push({ value: sym, zero: 0, one: 0 });
        const added = t.length - 1;
        t[node] = { value: -1, zero: 0, one: 0 };
        setChild(t[node], theirs, moved);
        setChild(t[node], mine, added);
        break;
      }
      break;
    }
  }
  return t;
}

export interface PvsBitmap {
  /** Rows = leaves of the map-0 quadtree (gMap0QuadLeafCount). */
  leafCount: number;
  /** Columns = all nodes of the map-0 quadtree (gMap0QuadNodeCount). */
  nodeCount: number;
  /** Bytes per row (gQuadNodeBitmapStride). */
  stride: number;
  /** Bit offset of each row in the stream (D_800BE5D4 holds byte and bit). */
  rowBits: number[];
  /** Decoded matrix, leafCount rows of `stride` bytes; bit j of the row is (row[j >> 3] >> (j & 7)) & 1. */
  rows: Uint8Array;
  /** Per row: how many nodes have their bit set. */
  rowSetCounts: number[];
  /** Set bits in the unread whole bytes at the end of the rows (stale encoder bytes). */
  rowPadSet: number;
  /** Bits after the last row (the final byte's padding). */
  tailBits: number;
}

/** gQuadNodeBitmapStride for a node count (collision_loadQuadNodeBitmap). */
export const pvsStride = (nodeCount: number): number => ((((nodeCount + 7) / 8) | 0) + 15) & 0xfff0;

/**
 * Decodes the bitmap. Without the quadtree the row count is found from the stream: the largest leaf count whose
 * rows fit, which must leave fewer than 8 bits (the last byte's padding) or a run of zero bits that no code starts.
 */
// src: src/game/Zone/CodeTree/codetree.s:func_150183D0 (row index), src/game/Collision/PropBoxQuery/propboxquery.s:collision_applyCameraZoneVisibility (row decode)
export function decodePvs(bitmap: Uint8Array, codesFile: Uint8Array, p: Parts, leafCountHint?: number): PvsBitmap {
  const codes = readPvsCodes(codesFile, newParts());
  const tree = buildCodeTree(codes.codes);
  // Decode the whole stream into symbols, remembering where each starts.
  const totalBits = bitmap.length * 8;
  const symbols: number[] = [];
  const starts: number[] = [];
  let bit = 0;
  for (;;) {
    let node = 0;
    const start = bit;
    let ok = true;
    while (tree[node].value < 0) {
      if (bit >= totalBits) {
        ok = false;
        break;
      }
      const v = (bitmap[bit >> 3] >> (7 - (bit & 7))) & 1;
      bit++;
      node = v ? tree[node].one : tree[node].zero;
      if (node === 0) {
        ok = false;
        break;
      }
    }
    if (!ok) {
      bit = start;
      break;
    }
    symbols.push(tree[node].value);
    starts.push(start);
  }
  const fits = (leaves: number) => pvsStride(((4 * leaves - 1) / 3) | 0) * leaves;
  let leafCount = leafCountHint ?? 0;
  if (!leafCountHint) {
    // Leaf counts of a quadtree are 1 + 3k.
    for (let l = 1; fits(l) <= symbols.length; l += 3) leafCount = l;
  }
  const nodeCount = ((4 * leafCount - 1) / 3) | 0;
  const stride = pvsStride(nodeCount);
  const used = stride * leafCount;
  if (used > symbols.length) throw new Error(`PVS stream holds ${symbols.length} bytes, ${leafCount} rows need ${used}`);
  const endBit = used < symbols.length ? starts[used] : bit;
  // Every bit after the last row must be zero (the final byte's fill and any run the encoder flushed).
  let tailZero = true;
  for (let i = endBit; i < totalBits; i++) if ((bitmap[i >> 3] >> (7 - (i & 7))) & 1) tailZero = false;
  if (!tailZero) p.warnings.push(`PVS: bits after row ${leafCount} are not zero`);
  // The unpacked size is rounded up to 16 bytes, so up to 15 zero bytes follow the stream's last byte.
  if (bitmap.length - Math.ceil(endBit / 8) >= 16) p.warnings.push(`PVS: ${totalBits - endBit} bits left after the last row`);
  const rows = new Uint8Array(used);
  for (let i = 0; i < used; i++) rows[i] = symbols[i];
  const rowBits: number[] = [];
  const rowSetCounts: number[] = [];
  // collision_applyCameraZoneVisibility stops after nodeCount bits, so the rest of each row is never looked at. The bits up to the next
  // byte boundary are zero in every ROM (a check on nodeCount); the whole bytes after that hold stale encoder
  // bytes in a few levels (rowPadSet counts their set bits).
  let partialSet = 0;
  let rowPadSet = 0;
  const byteEnd = Math.ceil(nodeCount / 8) * 8;
  for (let r = 0; r < leafCount; r++) {
    rowBits.push(starts[r * stride]);
    let n = 0;
    for (let j = 0; j < nodeCount; j++) if ((rows[r * stride + (j >> 3)] >> (j & 7)) & 1) n++;
    rowSetCounts.push(n);
    for (let j = nodeCount; j < stride * 8; j++) {
      if (!((rows[r * stride + (j >> 3)] >> (j & 7)) & 1)) continue;
      if (j < byteEnd) partialSet++;
      else rowPadSet++;
    }
  }
  if (partialSet) p.warnings.push(`PVS: ${partialSet} bits set between node ${nodeCount} and the byte boundary (node count wrong?)`);
  const lastByte = Math.ceil(endBit / 8);
  const ranges: Range[] = [{ start: 0, end: lastByte }];
  p.covered.push(...ranges);
  if (lastByte < bitmap.length && tailZero) p.padding.push({ start: lastByte, end: bitmap.length });
  return { leafCount, nodeCount, stride, rowBits, rows, rowSetCounts, rowPadSet, tailBits: totalBits - endBit };
}

/** Bit j of row r. */
export const pvsBit = (m: PvsBitmap, r: number, j: number): number => (m.rows[r * m.stride + (j >> 3)] >> (j & 7)) & 1;
