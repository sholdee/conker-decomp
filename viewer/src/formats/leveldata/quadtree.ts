// The map-0 collision quadtree of a level, rebuilt the way the game builds it at load
// (src/game/Collision/QuadTree/quadtree.c:collision_buildQuadTree). The ROM does not store it; the quadtree node
// bitmap (bank 0x05, pvs.ts) is indexed by its nodes and leaves.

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
