// The map-0 collision quadtree of a level, rebuilt the way the game builds it at load. The ROM does not store it;
// the quadtree node bitmap (bank 0x05, pvs.ts) is indexed by its nodes (columns) and leaves (rows).
//
//   triangles   collision_addDlTris walks level model 0's display list (src/game/Collision/QuadTree/quadtree.c)
//   tree        collision_buildQuadTree / collision_buildQuadNode: from the square of half size 0x8000 at the
//               origin, a node becomes a leaf when it overlaps fewer than 10 triangles or its half size is below
//               512; otherwise it gets four children (x-, z-), (x-, z+), (x+, z-), (x+, z+). Nodes are numbered
//               in allocation order (pre-order); leaves in the same order (collision_getZoneLeafIndex).
//   overlap     collision_collectBoxTris tests each triangle against the box [x +- half] x [-16000, 16000] x
//               [z +- half] with math_testTriBox (src/game/Math/TriBox/tribox.c), whose hand-written core
//               math_triBoxOverlap (TriBoxOverlap/triboxoverlap.s) is a Voorhies triangle-cube test. Here an
//               exact separating-axis test stands in for it; a touching triangle counts as overlapping in both.
//               The rebuilt leaf counts are checked against the bitmap's row counts (test/leveldata.test.ts).

import { s16, u32 } from '../../core/bytes.ts';
import type { Explorer } from '../../core/explorer.ts';
import { fileTable } from '../../core/romtable.ts';
import { unrzip } from '../../core/rzip.ts';

/** One leaf of the quadtree: a square cell of the XZ plane. */
export interface QuadCell {
  /** Leaf index in tree order (the bitmap row, collision_getZoneLeafIndex). */
  leaf: number;
  /** Node index in tree order (the bitmap column). */
  node: number;
  x: number;
  z: number;
  half: number;
  minY: number;
  maxY: number;
  tris: number;
}

/** A quadtree node in tree (pre-order) order. */
export interface QuadNode {
  node: number;
  /** Leaf index, or -1 for an inner node. */
  leaf: number;
  x: number;
  z: number;
  half: number;
  minY: number;
  maxY: number;
  depth: number;
}

export interface QuadTree {
  nodes: QuadNode[];
  cells: QuadCell[];
  triangles: number;
}

/** A collision triangle: three vertex positions and the y range (gCurMapTriYBounds). */
export interface MapTri {
  v: [number, number, number][];
  minY: number;
  maxY: number;
}

// ---- level geometry source ---------------------------------------------------------------------------------

/**
 * What the quadtree needs from the level geometry: the bytes of level model 0 (a ModelAsset: displayList offset at
 * +0, the Vtx array from +0x28 up to the display list; include/structs.h:ModelAsset).
 */
export interface LevelGeometrySource {
  map0Model(ex: Explorer, level: number): Uint8Array | null;
}

/**
 * TEMPORARY stand-in for the level model decoder (bank 0x04 belongs to the model formats): reads entry 0 of the
 * level's model table the way level_loadModels gets gLevelModels[0] (src/game/Level/LevelModels/levelmodels.c,
 * rom_loadPathTable(.., 2, 4, levelId)). The merge replaces it with the model module's accessor.
 */
export const TEMP_LEVEL_GEOMETRY: LevelGeometrySource = {
  map0Model(ex, level) {
    const a = ex.retailAsset([0x04, level]);
    if (!a) return null;
    const b = ex.unpacked(a);
    const e = fileTable(b)[0];
    if (!e) return null;
    return e.compressed ? unrzip(b, e.offset, e.size) : b.subarray(e.offset, e.offset + e.size);
  },
};

// ---- triangles -----------------------------------------------------------------------------------------------

const G_VTX = 0x01;
const G_TRI1 = 0x05;
const G_TRI2 = 0x06;
const G_ENDDL = 0xdf;

/**
 * The triangles of a level model's display list, in the order collision_addDlTris records them. Vertex addresses
 * are 0x01000000-based offsets into the model's vertices (level_relocateDl adds gLevelVertices + 0xFF000000).
 */
// src: src/game/Collision/QuadTree/quadtree.c:collision_addDlTris, src/game/Level/LevelObjects/levelobjects.c:level_relocateDl
export function collectDlTris(model: Uint8Array): MapTri[] {
  const dl = u32(model, 0);
  const vtxBase = 0x28;
  const verts: number[] = new Array(32).fill(-1); // byte offsets of the loaded vertices
  const out: MapTri[] = [];
  const pos = (off: number): [number, number, number] =>
    off >= 0 && off + 6 <= model.length ? [s16(model, off), s16(model, off + 2), s16(model, off + 4)] : [0, 0, 0];
  for (let o = dl; o + 8 <= model.length && model[o] !== G_ENDDL; o += 8) {
    const op = model[o];
    const w0 = u32(model, o);
    const w1 = u32(model, o + 4);
    let tris: number[][] = [];
    if (op >> 4 === 1) {
      // Conker's G_TRI4 (opcodes 0x10-0x1F): four triangles, 5-bit vertex indices
      tris = [
        [(w1 >>> 25) & 31, (w1 >>> 20) & 31, (w1 >>> 15) & 31],
        [(w1 >>> 10) & 31, (w1 >>> 5) & 31, w1 & 31],
        [(w0 >>> 10) & 31, (w0 >>> 5) & 31, w0 & 31],
        [(w0 >>> 23) & 31, (w0 >>> 18) & 31, ((w1 >>> 30) & 3) | ((w0 >>> 13) & 0x1c)],
      ];
    } else if (op === G_TRI2) {
      tris = [
        [(w0 >>> 17) & 31, (w0 >>> 9) & 31, (w0 >>> 1) & 31],
        [(w1 >>> 17) & 31, (w1 >>> 9) & 31, (w1 >>> 1) & 31],
      ];
    } else if (op === G_VTX) {
      let addr = (w1 + 0xff000000) >>> 0; // relocated: vertices + (addr - 0x01000000)
      const n = (w0 >> 12) & 0xff;
      const first = ((w0 >> 1) & 0x7f) - n;
      // (sic) the bound is the vertex count, not first + count
      for (let m = first; m < n; m++) {
        verts[m] = vtxBase + addr;
        addr += 16;
      }
    } else if (op === G_TRI1) {
      tris = [[model[o + 1] >> 1, model[o + 2] >> 1, model[o + 3] >> 1]];
    }
    for (const t of tris) {
      const v = t.map((i) => pos(verts[i]));
      out.push({ v, minY: Math.min(v[0][1], v[1][1], v[2][1]), maxY: Math.max(v[0][1], v[1][1], v[2][1]) });
    }
  }
  return out;
}

// ---- triangle-box overlap ---------------------------------------------------------------------------------------

/** True when triangle `t` (already relative to the box centre) overlaps the box of half extents hx, hy, hz. */
export function triBoxOverlap(t: [number, number, number][], hx: number, hy: number, hz: number): boolean {
  const h = [hx, hy, hz];
  const [a, b, c] = t;
  // box face axes
  for (let k = 0; k < 3; k++) {
    const lo = Math.min(a[k], b[k], c[k]);
    const hi = Math.max(a[k], b[k], c[k]);
    if (lo > h[k] || hi < -h[k]) return false;
  }
  const e = [
    [b[0] - a[0], b[1] - a[1], b[2] - a[2]],
    [c[0] - b[0], c[1] - b[1], c[2] - b[2]],
    [a[0] - c[0], a[1] - c[1], a[2] - c[2]],
  ];
  const axisTest = (ax: number[]) => {
    const pa = ax[0] * a[0] + ax[1] * a[1] + ax[2] * a[2];
    const pb = ax[0] * b[0] + ax[1] * b[1] + ax[2] * b[2];
    const pc = ax[0] * c[0] + ax[1] * c[1] + ax[2] * c[2];
    const r = Math.abs(ax[0]) * h[0] + Math.abs(ax[1]) * h[1] + Math.abs(ax[2]) * h[2];
    return !(Math.min(pa, pb, pc) > r || Math.max(pa, pb, pc) < -r);
  };
  // triangle normal
  const n = [e[0][1] * e[1][2] - e[0][2] * e[1][1], e[0][2] * e[1][0] - e[0][0] * e[1][2], e[0][0] * e[1][1] - e[0][1] * e[1][0]];
  if (!axisTest(n)) return false;
  // edge x box axis
  for (const ed of e) {
    if (!axisTest([0, -ed[2], ed[1]])) return false;
    if (!axisTest([ed[2], 0, -ed[0]])) return false;
    if (!axisTest([-ed[1], ed[0], 0])) return false;
  }
  return true;
}

// ---- the tree ----------------------------------------------------------------------------------------------------

// src: src/game/Collision/QuadTree/quadtree.c:collision_buildQuadTree (gQuadMinSplitTris 10, gQuadMinSplitSize 512)
const MIN_SPLIT_TRIS = 10;
const MIN_SPLIT_SIZE = 512;

/** gScreenLayout 0 (one view): collision_collectBoxTris widens y ranges to multiples of 2. */
const LOW_BITS = 1;
const HIGH_BITS = -2;

// src: src/game/Collision/QuadTree/quadtree.c:collision_buildQuadTree, collision_buildQuadNode, collision_collectBoxTris
export function buildQuadTree(tris: MapTri[]): QuadTree {
  const nodes: QuadNode[] = [];
  const cells: QuadCell[] = [];
  const build = (x: number, z: number, half: number, list: number[], depth: number) => {
    const minX = x - half, maxX = x + half, minZ = z - half, maxZ = z + half;
    const cx = (minX + maxX) >> 1, cz = (minZ + maxZ) >> 1;
    const sub: number[] = [];
    let minY = 0, maxY = 0;
    for (const i of list) {
      const t = tris[i];
      const rel = t.v.map(([vx, vy, vz]) => [vx - cx, vy, vz - cz] as [number, number, number]);
      if (!triBoxOverlap(rel, half, 16000, half)) continue;
      const lo = (t.minY - LOW_BITS) & HIGH_BITS;
      const hi = ((t.maxY + LOW_BITS) & HIGH_BITS) + LOW_BITS;
      if (!sub.length) {
        minY = lo;
        maxY = hi;
      } else {
        minY = Math.min(minY, lo);
        maxY = Math.max(maxY, hi);
      }
      sub.push(i);
    }
    const node: QuadNode = { node: nodes.length, leaf: -1, x, z, half, minY, maxY, depth };
    nodes.push(node);
    if (sub.length < MIN_SPLIT_TRIS || half < MIN_SPLIT_SIZE) {
      node.leaf = cells.length;
      cells.push({ leaf: cells.length, node: node.node, x, z, half, minY, maxY, tris: sub.length });
      return;
    }
    const q = half >> 1;
    build(x - q, z - q, q, sub, depth + 1);
    build(x - q, z + q, q, sub, depth + 1);
    build(x + q, z - q, q, sub, depth + 1);
    build(x + q, z + q, q, sub, depth + 1);
  };
  build(0, 0, 0x8000, tris.map((_, i) => i), 0);
  return { nodes, cells, triangles: tris.length };
}

const treeCache = new WeakMap<Explorer, Map<number, QuadTree | null>>();

/**
 * Rebuilds level `level`'s map-0 quadtree from its geometry, or null without geometry. Cached per Explorer and level
 * for the default geometry source (the bitmap, the level view and loadLevelData all ask for it).
 */
export function levelQuadTree(ex: Explorer, level: number, src: LevelGeometrySource = TEMP_LEVEL_GEOMETRY): QuadTree | null {
  const cacheable = src === TEMP_LEVEL_GEOMETRY;
  let perLevel = treeCache.get(ex);
  if (cacheable && perLevel?.has(level)) return perLevel.get(level)!;
  const model = src.map0Model(ex, level);
  const tree = !model || model.length < 0x28 ? null : buildQuadTree(collectDlTris(model));
  if (cacheable) {
    if (!perLevel) treeCache.set(ex, (perLevel = new Map()));
    perLevel.set(level, tree);
  }
  return tree;
}
