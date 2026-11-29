// The level scene's debug overlays as three.js objects: collision (the map 0, 1 and 2 triangles and the quadtree
// cells), trigger zones by type, aim points, link groups, spawn points, camera poses, cylinder sets, the path graph and
// the spawn paths. Every pickable piece carries userData.pick = { kind, index } (scene3d.ts turns a hit into a label).
// The shapes follow the C that reads each record; see docs/formats/levels.md for what is drawn exactly.

import * as THREE from 'three';
import type { LevelScene, ZoneShape } from './types.ts';

export type OverlayId = 'collision' | 'map1' | 'map2' | 'cells' | 'zones' | 'aim' | 'links' | 'spawns' | 'cameras' | 'cylinders' | 'paths' | 'spawnPaths';

export const OVERLAYS: { id: OverlayId; label: string; colour: number; title: string }[] = [
  { id: 'collision', label: 'Collision', colour: 0x22c55e, title: 'Collision map 0: level display list 0\'s triangles, coloured by surface type (material word & 0x1F)' },
  { id: 'map1', label: 'Collision map 1', colour: 0x94a3b8, title: 'Collision map 1: level display list 3, which the game never draws' },
  { id: 'map2', label: 'Collision map 2', colour: 0xf97316, title: 'Collision map 2: the objects\' triangles (object_status & 0x60 != 0x20), moved by each object\'s matrix' },
  { id: 'cells', label: 'Quadtree', colour: 0x0ea5e9, title: 'The leaves of the map 0 collision quadtree (collision_buildQuadNode)' },
  { id: 'zones', label: 'Zones', colour: 0xf59e0b, title: 'Trigger zones (bank 0x0C entry 5), coloured by ZoneType' },
  { id: 'aim', label: 'Aim points', colour: 0xef4444, title: 'Aim points (bank 0x0C entry 3): position and radius' },
  { id: 'links', label: 'Link groups', colour: 0xd946ef, title: 'Link groups (bank 0x0C entry 4): lines from the leader to the members' },
  { id: 'spawns', label: 'Spawn points', colour: 0x16a34a, title: 'Spawn points (bank 0x0C entry 6): position, facing and the camera eye' },
  { id: 'cameras', label: 'Camera poses', colour: 0x6366f1, title: 'Camera poses (bank 0x0C entry 8)' },
  { id: 'cylinders', label: 'Cylinders', colour: 0x14b8a6, title: 'Bound cylinder sets (bank 0x0C entry 9); red: keep-out' },
  { id: 'paths', label: 'Path graph', colour: 0xeab308, title: 'The path graph (bank 0x19): nodes and links' },
  { id: 'spawnPaths', label: 'Spawn paths', colour: 0xfb7185, title: 'Spawn paths (bank 0x10): each record\'s route' },
];

const deg = THREE.MathUtils.degToRad;

/** A stable colour per small integer (zone types, surface types). */
export function paletteColour(i: number, s = 0.65, l = 0.52): THREE.Color {
  return new THREE.Color().setHSL(((i * 0.618034) % 1 + 1) % 1, s, l);
}

const lineMat = (colour: number | THREE.Color, opacity = 0.95) => new THREE.LineBasicMaterial({ color: colour, transparent: true, opacity, depthWrite: false });
const fillMat = (colour: number | THREE.Color, opacity = 0.14) =>
  new THREE.MeshBasicMaterial({ color: colour, transparent: true, opacity, depthWrite: false, side: THREE.DoubleSide });

function tag(o: THREE.Object3D, kind: string, index: number) {
  o.userData.pick = { kind, index };
  return o;
}

/** Facing of an actor angle byte (theta = (angle << 8 + 0x4000) * 360 / 65536, models face +Z): a unit vector in x/z. */
export function facingDir(angleByte: number): THREE.Vector3 {
  const theta = deg(((((angleByte << 8) & 0xffff) + 0x4000) * 360) / 65536);
  return new THREE.Vector3(Math.sin(theta), 0, Math.cos(theta));
}

// src: src/game/Zone/ZoneState/zonestate.c:zone_isOutside (cylinder: radius xSize, height ySize above y; sphere: radius
// xSize; box: half extents xSize and zSize, height ySize; gate: half width xSize, height ySize at local z = 0; the local
// frame is the offset rotated by yaw)
function zoneObject(z: ZoneShape, colour: THREE.Color): THREE.Object3D {
  const g = new THREE.Group();
  g.position.set(...z.pos);
  g.rotation.order = 'YXZ';
  g.rotation.y = deg(z.yaw);
  g.rotation.x = deg(z.pitch);
  const [sx, sy, sz] = z.size.map((v) => Math.abs(v) || 1);
  let geo: THREE.BufferGeometry;
  if (z.area === 0) {
    geo = new THREE.CylinderGeometry(sx, sx, sy, 24, 1, true);
    geo.translate(0, sy / 2, 0);
  } else if (z.area === 1) geo = new THREE.SphereGeometry(sx, 16, 10);
  else if (z.area === 2) {
    geo = new THREE.BoxGeometry(sx * 2, sy, sz * 2);
    geo.translate(0, sy / 2, 0);
  } else {
    geo = new THREE.PlaneGeometry(sx * 2, sy);
    geo.translate(0, sy / 2, 0);
  }
  const fill = new THREE.Mesh(geo, fillMat(colour, z.inactive ? 0.06 : 0.14));
  fill.renderOrder = 2e6;
  tag(fill, 'zone', z.index);
  const edges = new THREE.LineSegments(new THREE.EdgesGeometry(geo, 20), lineMat(colour, z.inactive ? 0.4 : 0.9));
  edges.renderOrder = 2e6 + 1;
  g.add(fill, edges);
  if (z.area === 3) {
    // The gate is crossed from local z < 0 to z >= 0: an arrow along +z.
    g.add(new THREE.ArrowHelper(new THREE.Vector3(0, 0, 1), new THREE.Vector3(0, sy / 2, 0), Math.max(40, sx * 0.4), colour.getHex()));
  }
  return g;
}

/** Builds one group per overlay. */
export function buildOverlays(v: LevelScene): Record<OverlayId, THREE.Group> {
  const out = Object.fromEntries(OVERLAYS.map((o) => [o.id, new THREE.Group()])) as Record<OverlayId, THREE.Group>;
  const colourOf = (id: OverlayId) => OVERLAYS.find((o) => o.id === id)!.colour;

  // Collision map 0, coloured by surface type (src: src/game/Collision/Floor/floor.c:collision_getSurfaceType = flags & 0x1F).
  const tris = (map: NonNullable<LevelScene['collision']['map0']>, grey: boolean, target: THREE.Group, kind: string) => {
    const n = map.triangles.length / 9;
    const geo = new THREE.BufferGeometry();
    geo.setAttribute('position', new THREE.BufferAttribute(map.triangles, 3));
    const col = new Float32Array(n * 9);
    for (let i = 0; i < n; i++) {
      const c = grey || !map.materials ? new THREE.Color(colourOf(kind === 'map1' ? 'map1' : 'collision')) : paletteColour(map.materials[i] & 0x1f);
      for (let k = 0; k < 3; k++) col.set([c.r, c.g, c.b], i * 9 + k * 3);
    }
    geo.setAttribute('color', new THREE.BufferAttribute(col, 3));
    geo.computeVertexNormals();
    const mesh = new THREE.Mesh(
      geo,
      new THREE.MeshBasicMaterial({ vertexColors: true, transparent: true, opacity: 0.45, depthWrite: false, side: THREE.DoubleSide, polygonOffset: true, polygonOffsetFactor: -4, polygonOffsetUnits: -4 }),
    );
    mesh.renderOrder = 1.9e6;
    tag(mesh, kind, 0);
    const wire = new THREE.LineSegments(new THREE.WireframeGeometry(geo), lineMat(grey ? 0x475569 : 0x14532d, 0.5));
    wire.renderOrder = 1.9e6 + 1;
    target.add(mesh, wire);
  };
  if (v.collision.map0) tris(v.collision.map0, false, out.collision, 'collision');
  if (v.collision.map1) tris(v.collision.map1, true, out.map1, 'map1');
  // Collision map 2, one colour per object (src: levelmodels.c:level_buildCollisionTris); a face pick names its object.
  if (v.collision.map2) {
    const m2 = v.collision.map2;
    const geo = new THREE.BufferGeometry();
    geo.setAttribute('position', new THREE.BufferAttribute(m2.triangles, 3));
    const col = new Float32Array(m2.triangles.length);
    for (let i = 0; i < m2.objects.length; i++) {
      const o = v.objects[m2.objects[i]];
      const c = o?.drawn ? paletteColour(m2.objects[i], 0.85, 0.55) : new THREE.Color(0x9ca3af);
      for (let k = 0; k < 3; k++) col.set([c.r, c.g, c.b], i * 9 + k * 3);
    }
    geo.setAttribute('color', new THREE.BufferAttribute(col, 3));
    const mesh = new THREE.Mesh(
      geo,
      new THREE.MeshBasicMaterial({ vertexColors: true, transparent: true, opacity: 0.5, depthWrite: false, side: THREE.DoubleSide, polygonOffset: true, polygonOffsetFactor: -6, polygonOffsetUnits: -6 }),
    );
    tag(mesh, 'map2', 0);
    const wire = new THREE.LineSegments(new THREE.WireframeGeometry(geo), lineMat(0x9a3412, 0.6));
    out.map2.add(mesh, wire);
  }

  // Quadtree leaves: a box per leaf over the y range of its triangles (src: quadtree.c:collision_buildQuadNode).
  if (v.collision.cells.length) {
    const pts: number[] = [];
    for (const c of v.collision.cells) {
      const x0 = c.x - c.half, x1 = c.x + c.half, z0 = c.z - c.half, z1 = c.z + c.half;
      const y0 = c.tris ? c.minY : 0, y1 = c.tris ? c.maxY : 0;
      const sq = (y: number) => pts.push(x0, y, z0, x1, y, z0, x1, y, z0, x1, y, z1, x1, y, z1, x0, y, z1, x0, y, z1, x0, y, z0);
      sq(y0);
      if (y1 !== y0) sq(y1);
    }
    const geo = new THREE.BufferGeometry();
    geo.setAttribute('position', new THREE.Float32BufferAttribute(pts, 3));
    out.cells.add(new THREE.LineSegments(geo, lineMat(colourOf('cells'), 0.55)));
  }

  for (const z of v.zones) out.zones.add(zoneObject(z, paletteColour(z.type, 0.75, 0.55)));

  for (const a of v.aimPoints) {
    const r = Math.max(4, a.radius);
    const s = new THREE.Mesh(new THREE.SphereGeometry(r, 14, 8), fillMat(colourOf('aim'), 0.12));
    s.position.set(...a.pos);
    tag(s, 'aim', a.index);
    const w = new THREE.LineSegments(new THREE.WireframeGeometry(new THREE.SphereGeometry(r, 10, 6)), lineMat(colourOf('aim'), 0.7));
    w.position.copy(s.position);
    out.aim.add(s, w);
  }

  for (const g of v.linkGroups) {
    const pts = g.members.map((m) => m.pos).filter((p): p is [number, number, number] => !!p);
    if (pts.length < 2) continue;
    const seg: number[] = [];
    for (let i = 1; i < pts.length; i++) seg.push(...pts[0], ...pts[i]);
    const l = new THREE.LineSegments(new THREE.BufferGeometry().setAttribute('position', new THREE.Float32BufferAttribute(seg, 3)), lineMat(colourOf('links')));
    tag(l, 'link', g.index);
    out.links.add(l);
  }

  for (const s of v.spawnPoints) {
    const p = new THREE.Vector3(...s.pos);
    const m = new THREE.Mesh(new THREE.ConeGeometry(14, 40, 12), new THREE.MeshBasicMaterial({ color: colourOf('spawns') }));
    m.position.copy(p).add(new THREE.Vector3(0, 20, 0));
    tag(m, 'spawn', s.index);
    const dir = facingDir(s.facing);
    const arrow = new THREE.ArrowHelper(dir, p.clone().add(new THREE.Vector3(0, 4, 0)), 70, colourOf('spawns'), 18, 12);
    const eye = new THREE.Vector3(...s.eye);
    const line = new THREE.Line(new THREE.BufferGeometry().setFromPoints([p, eye]), new THREE.LineDashedMaterial({ color: colourOf('spawns'), dashSize: 12, gapSize: 8, transparent: true, opacity: 0.7 }));
    line.computeLineDistances();
    const dot = new THREE.Mesh(new THREE.SphereGeometry(6, 8, 6), new THREE.MeshBasicMaterial({ color: colourOf('spawns') }));
    dot.position.copy(eye);
    tag(dot, 'spawn', s.index);
    out.spawns.add(m, arrow, line, dot);
  }

  for (const c of v.camPoses) {
    const g = new THREE.Group();
    g.position.set(...c.pos);
    // The pose's angles in degrees; drawn as yaw about +Y from +Z and pitch about the local x axis (not checked
    // against the camera code: see docs/formats/open-questions.md, L1).
    g.rotation.order = 'YXZ';
    g.rotation.y = deg(c.yaw);
    g.rotation.x = -deg(c.pitch);
    g.rotation.z = deg(c.roll);
    const body = new THREE.Mesh(new THREE.BoxGeometry(16, 12, 20), new THREE.MeshBasicMaterial({ color: colourOf('cameras') }));
    tag(body, 'camera', c.index);
    const lens = new THREE.Mesh(new THREE.ConeGeometry(9, 18, 4, 1, true), new THREE.MeshBasicMaterial({ color: colourOf('cameras'), wireframe: true }));
    lens.rotation.x = -Math.PI / 2;
    lens.position.z = 18;
    g.add(body, lens);
    out.cameras.add(g);
  }

  for (const [i, c] of v.cylinders.entries()) {
    const col = c.keepOut ? 0xdc2626 : colourOf('cylinders');
    const r = Math.max(2, c.radius);
    const h = Math.max(2, c.h);
    const geo = new THREE.CylinderGeometry(r, r, h, 20, 1, true);
    const m = new THREE.Mesh(geo, fillMat(col, 0.16));
    m.position.set(c.x, c.y + h / 2, c.z);
    tag(m, 'cylinder', i);
    const e = new THREE.LineSegments(new THREE.EdgesGeometry(geo, 30), lineMat(col, 0.8));
    e.position.copy(m.position);
    out.cylinders.add(m, e);
  }

  if (v.pathGraph) {
    const g = v.pathGraph;
    const seg: number[] = [];
    for (const [a, b] of g.edges) {
      const p = g.nodes[a]?.pos;
      const q = g.nodes[b]?.pos;
      if (p && q) seg.push(...p, ...q);
    }
    out.paths.add(new THREE.LineSegments(new THREE.BufferGeometry().setAttribute('position', new THREE.Float32BufferAttribute(seg, 3)), lineMat(colourOf('paths'))));
    const geo = new THREE.SphereGeometry(8, 8, 6);
    for (const n of g.nodes) {
      const m = new THREE.Mesh(geo, new THREE.MeshBasicMaterial({ color: paletteColour(n.layer, 0.8, 0.55) }));
      m.position.set(...n.pos);
      tag(m, 'pathNode', n.index);
      out.paths.add(m);
    }
  }

  for (const p of v.spawnPaths) {
    if (p.points.length < 2) continue;
    // Point 0 is the centre of the path's area; the waypoints follow.
    const l = new THREE.Line(new THREE.BufferGeometry().setFromPoints(p.points.slice(1).map((q) => new THREE.Vector3(...q))), lineMat(colourOf('spawnPaths')));
    tag(l, 'spawnPath', p.record);
    const c = new THREE.Mesh(new THREE.OctahedronGeometry(8), new THREE.MeshBasicMaterial({ color: colourOf('spawnPaths') }));
    c.position.set(...p.points[0]);
    tag(c, 'spawnPath', p.record);
    out.spawnPaths.add(l, c);
  }

  for (const g of Object.values(out)) {
    g.traverse((o) => {
      // Overlays draw over the level (after it) and never write depth, so they do not hide each other.
      if ((o as THREE.Mesh).isMesh || (o as THREE.Line).isLine) o.renderOrder = Math.max(o.renderOrder, 2e6);
    });
  }
  return out;
}

export function disposeGroup(g: THREE.Object3D) {
  g.traverse((o) => {
    const m = o as THREE.Mesh;
    m.geometry?.dispose();
    const mat = m.material as THREE.Material | THREE.Material[] | undefined;
    if (Array.isArray(mat)) mat.forEach((x) => x.dispose());
    else mat?.dispose();
  });
}
