// Top-down geometry of the level data, for the level data view's plot (pure; no DOM). World x goes right and world z
// goes down; y (up) is dropped. Zone footprints follow zone_isOutside (src/game/Zone/ZoneState/zonestate.c): the
// local frame is the world offset rotated by yaw, lx = dx cos - dz sin, lz = dx sin + dz cos. Pitch tilts cylinders,
// boxes and gates out of the ground plane; the plot ignores it (the hover details give it).

import type { LevelData } from './level.ts';
import type { QuadCell } from './quadtree.ts';
import type { TriggerZone } from './structs.ts';

export type LayerId = 'zones' | 'objects' | 'grouped' | 'spawns' | 'aim' | 'cameras' | 'cylinders' | 'cells';

export const LAYERS: { id: LayerId; label: string; color: string }[] = [
  { id: 'cells', label: 'Quadtree cells', color: '--cov-padding' },
  { id: 'zones', label: 'Trigger zones', color: '--cov-undecoded' },
  { id: 'cylinders', label: 'Cylinders', color: '--cov-meta' },
  { id: 'objects', label: 'Objects', color: '--cov-code' },
  { id: 'grouped', label: 'Grouped objects', color: '--accent' },
  { id: 'aim', label: 'Aim points', color: '--bad' },
  { id: 'spawns', label: 'Spawn points', color: '--ok' },
  { id: 'cameras', label: 'Camera poses', color: '--text' },
];

export type Shape =
  | { kind: 'circle'; x: number; z: number; r: number }
  | { kind: 'poly'; pts: [number, number][] }
  | { kind: 'line'; pts: [number, number][]; normal?: [number, number] }
  | { kind: 'point'; x: number; z: number; to?: [number, number] };

/** One drawable item of a layer; `ref` says which record it is (for hover and tables). */
export interface PlotItem {
  layer: LayerId;
  index: number;
  shape: Shape;
  dashed?: boolean;
  label: string;
}

const rad = (deg: number) => (deg * Math.PI) / 180;

/** Local (lx, lz) of a zone back to world (x, z). */
function zoneToWorld(z: TriggerZone, lx: number, lz: number): [number, number] {
  const c = Math.cos(rad(z.yaw));
  const s = Math.sin(rad(z.yaw));
  return [z.x + c * lx + s * lz, z.z - s * lx + c * lz];
}

// src: src/game/Zone/ZoneState/zonestate.c:zone_isOutside (shapes and their frame)
export function zoneShape(z: TriggerZone): Shape {
  switch (z.areaType) {
    case 0: // ZONE_AREA_CYLINDER: radius xSize
    case 1: // ZONE_AREA_SPHERE: radius xSize
      return { kind: 'circle', x: z.x, z: z.z, r: Math.abs(z.xSize) };
    case 2: // ZONE_AREA_BOX: half extents xSize, zSize
      return {
        kind: 'poly',
        pts: [
          zoneToWorld(z, -z.xSize, -z.zSize),
          zoneToWorld(z, z.xSize, -z.zSize),
          zoneToWorld(z, z.xSize, z.zSize),
          zoneToWorld(z, -z.xSize, z.zSize),
        ],
      };
    default: {
      // ZONE_AREA_GATE: the segment |lx| < xSize at lz = 0, crossed from lz < 0 to lz >= 0
      const a = zoneToWorld(z, -z.xSize, 0);
      const b = zoneToWorld(z, z.xSize, 0);
      const n = zoneToWorld(z, 0, Math.max(40, z.xSize * 0.25));
      return { kind: 'line', pts: [a, b], normal: [n[0] - z.x, n[1] - z.z] };
    }
  }
}

export function plotItems(d: LevelData, cells: QuadCell[] | null): PlotItem[] {
  const out: PlotItem[] = [];
  for (const c of cells ?? [])
    out.push({
      layer: 'cells',
      index: c.leaf,
      shape: { kind: 'poly', pts: [[c.x - c.half, c.z - c.half], [c.x + c.half, c.z - c.half], [c.x + c.half, c.z + c.half], [c.x - c.half, c.z + c.half]] },
      label: `leaf ${c.leaf} (node ${c.node})`,
    });
  for (const z of d.zones) out.push({ layer: 'zones', index: z.index, shape: zoneShape(z), dashed: z.inactive === 1, label: `zone ${z.index} ${z.typeName.replace('ZONE_TYPE_', '')}` });
  for (const s of d.cylinderSets)
    s.cylinders.forEach((c, j) =>
      out.push({ layer: 'cylinders', index: s.index, shape: { kind: 'circle', x: c.x, z: c.z, r: c.radius }, dashed: c.keepOut, label: `cylinder set ${s.index} (id ${s.id}) #${j}${c.keepOut ? ' keep-out' : ''}` }),
    );
  for (const o of d.objects) out.push({ layer: 'objects', index: o.index, shape: { kind: 'point', x: o.x, z: o.z }, label: `object ${o.index} model ${o.modelId}` });
  for (const o of d.groupedObjects) out.push({ layer: 'grouped', index: o.index, shape: { kind: 'point', x: o.x, z: o.z }, label: `grouped object ${o.index} model ${o.modelId}` });
  for (const a of d.aimPoints) out.push({ layer: 'aim', index: a.index, shape: { kind: 'circle', x: a.x, z: a.z, r: a.radius }, label: `aim point ${a.index}` });
  for (const s of d.spawnPoints) out.push({ layer: 'spawns', index: s.index, shape: { kind: 'point', x: s.pos[0], z: s.pos[2], to: [s.cameraEye.x, s.cameraEye.z] }, label: `spawn point ${s.index}` });
  for (const c of d.camPoses) out.push({ layer: 'cameras', index: c.index, shape: { kind: 'point', x: c.x, z: c.z }, label: `camera pose ${c.index}` });
  return out;
}

/** World bounds of the items (x0, z0, x1, z1), skipping quadtree cells (they span the whole map). */
export function itemBounds(items: PlotItem[]): [number, number, number, number] {
  let x0 = Infinity, z0 = Infinity, x1 = -Infinity, z1 = -Infinity;
  const add = (x: number, z: number) => {
    x0 = Math.min(x0, x); x1 = Math.max(x1, x); z0 = Math.min(z0, z); z1 = Math.max(z1, z);
  };
  for (const it of items) {
    if (it.layer === 'cells') continue;
    const s = it.shape;
    if (s.kind === 'circle') { add(s.x - s.r, s.z - s.r); add(s.x + s.r, s.z + s.r); }
    else if (s.kind === 'point') add(s.x, s.z);
    else for (const [x, z] of s.pts) add(x, z);
  }
  if (!Number.isFinite(x0)) return [-1000, -1000, 1000, 1000];
  if (x1 - x0 < 200) { x0 -= 100; x1 += 100; }
  if (z1 - z0 < 200) { z0 -= 100; z1 += 100; }
  return [x0, z0, x1, z1];
}

/** Distance (world units) from (x, z) to the item, 0 inside a filled shape. */
export function distanceTo(it: PlotItem, x: number, z: number): number {
  const s = it.shape;
  if (s.kind === 'point') return Math.hypot(x - s.x, z - s.z);
  if (s.kind === 'circle') return Math.max(0, Math.hypot(x - s.x, z - s.z) - s.r);
  if (s.kind === 'line') return segDist(x, z, s.pts[0], s.pts[1]);
  return insidePoly(s.pts, x, z) ? 0 : Math.min(...s.pts.map((p, i) => segDist(x, z, p, s.pts[(i + 1) % s.pts.length])));
}

function segDist(x: number, z: number, a: [number, number], b: [number, number]): number {
  const dx = b[0] - a[0], dz = b[1] - a[1];
  const l = dx * dx + dz * dz;
  const t = l ? Math.max(0, Math.min(1, ((x - a[0]) * dx + (z - a[1]) * dz) / l)) : 0;
  return Math.hypot(x - (a[0] + t * dx), z - (a[1] + t * dz));
}

function insidePoly(pts: [number, number][], x: number, z: number): boolean {
  let inside = false;
  for (let i = 0, j = pts.length - 1; i < pts.length; j = i++) {
    const [xi, zi] = pts[i], [xj, zj] = pts[j];
    if (zi > z !== zj > z && x < ((xj - xi) * (z - zi)) / (zj - zi) + xi) inside = !inside;
  }
  return inside;
}

/** Area of an item's footprint, to prefer the smallest of overlapping hits. */
export function itemArea(it: PlotItem): number {
  const s = it.shape;
  if (s.kind === 'circle') return Math.PI * s.r * s.r;
  if (s.kind === 'poly') {
    let a = 0;
    for (let i = 0; i < s.pts.length; i++) {
      const [x0, z0] = s.pts[i], [x1, z1] = s.pts[(i + 1) % s.pts.length];
      a += x0 * z1 - x1 * z0;
    }
    return Math.abs(a / 2);
  }
  return 0;
}
