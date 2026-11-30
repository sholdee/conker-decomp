// What the game draws of a level from one camera: the zone tree's view bits (the quadtree node bitmap and a frustum
// test of each node's box), the zone culling of objects and actors, and the frustum, draw distance and fade rules of
// the object and actor draw code. Pure: no three.js. The level view (scene3d.ts) and the fidelity check
// (scripts/fidelity/objects.ts) both call it. docs/formats/levels.md ("Visibility") is the spec.
//
// src: src/game/Collision/QuadTree/quadtree.c:collision_buildQuadNode, collision_collectBoxTris, collision_threadQuadTree
// src: src/game/Collision/Floor/floor.c:collision_updateCameraZone, collision_findZoneLeaf, collision_getZoneLeafIndex
// src: src/game/Collision/PropBoxQuery/propboxquery.s:collision_applyCameraZoneVisibility (0x150A6760: the bitmap row into each node's first halfword)
// src: src/game/Gfx/CullLevelDl/cullleveldl.s:gfx_copyLevelDlCulled (0x150A5378: the tree walk that sets ZoneNode.views),
//      gfx_clipCodePoint (0x150A5AB8)
// src: src/game/Zone/ZoneTree/zonetree.c:zone_isPointHiddenFromView, zone_isActorHiddenFromView
// src: src/game/Gfx/WorldObject/worldobject.c:gfx_buildDrawLists, gfx_drawObject
// src: src/game/View/CylinderInView/cylinderinview.s:view_testCylinderInView (0x150A6360)
// src: src/game/View/Views/views.c:view_buildFrustumPlanes, view_setupView; src/game/View/Projection/projection.c:view_setFrustumSlopes,
//      view_initDefaultProjection (gCullFarZ), view_buildWorldDisplayList (which levels cull list 0)
// src: src/game/Actor/ObjectUpdate/objectupdate.c:actor_updateCulling (the function at objectupdate.c:1100), actor_selectLod

import type { QuadTree } from '../leveldata/quadtree.ts';

const f = Math.fround;

/** f32 -> s32 with the FPU's default rounding (round to nearest, ties to even): cvt.w.s. */
function cvtW(x: number): number {
  const r = Math.round(x);
  return (Math.abs(x % 1) === 0.5 && r % 2 !== 0 ? r - 1 : r) | 0;
}

/** The zone tree (gCurMapQuadTree): the map-0 quadtree in node (pre-)order, with the links the game threads. */
export interface ZoneTree {
  x: Int16Array;
  z: Int16Array;
  /** ZoneNode.halfSize (u16: the root's is 0x8000). */
  half: Uint16Array;
  /** QuadNode.minY / maxY: the first and second halfwords, whose low bits are the per-view flags. */
  minY: Int16Array;
  maxY: Int16Array;
  /** First child, or -1 for a leaf. */
  child: Int32Array;
  /** ZoneNode.next after collision_threadQuadTree: the node after this one's subtree, or -1. */
  next: Int32Array;
  /** Leaf index (collision_getZoneLeafIndex) of each leaf node, -1 for inner nodes. */
  leaf: Int32Array;
  /** Node of each leaf index. */
  leafNode: Int32Array;
  /** The quadtree node bitmap (bank 0x05): one row of `stride` bytes per leaf, bit j of a row is node j. Null without one. */
  pvs: { stride: number; rows: Uint8Array } | null;
  /**
   * view_buildWorldDisplayList runs gfx_copyLevelDlCulled, which writes the view bits each frame. It does not in
   * LEVEL_W1_DINO_ARENA, LEVEL_WMP_VOLCANO_RACE, LEVEL_W1_VOLCANO_RACE and LEVEL_INTRO_CUTSCENE: there the bits keep
   * what collision_collectBoxTris left in the second halfword (set, except in empty nodes).
   */
  culled: boolean;
}

/** Levels whose list 0 is drawn without gfx_copyLevelDlCulled (projection.c:view_buildWorldDisplayList). */
const UNCULLED_LEVELS = [20, 50, 51, 5]; // LEVEL_W1_DINO_ARENA, LEVEL_WMP_VOLCANO_RACE, LEVEL_W1_VOLCANO_RACE, LEVEL_INTRO_CUTSCENE

/** The zone tree of a level, from the rebuilt quadtree and the decoded bitmap (leveldata/pvs.ts). */
export function buildZoneTree(tree: QuadTree, level: number, pvs: { stride: number; rows: Uint8Array; nodeCount: number } | null): ZoneTree {
  const n = tree.nodes.length;
  const zt: ZoneTree = {
    x: new Int16Array(n),
    z: new Int16Array(n),
    half: new Uint16Array(n),
    minY: new Int16Array(n),
    maxY: new Int16Array(n),
    child: new Int32Array(n).fill(-1),
    next: new Int32Array(n).fill(-1),
    leaf: new Int32Array(n).fill(-1),
    leafNode: new Int32Array(tree.cells.length),
    pvs: pvs && pvs.nodeCount === n ? { stride: pvs.stride, rows: pvs.rows } : null,
    culled: !UNCULLED_LEVELS.includes(level),
  };
  // Subtree ends from the depths: the nodes are in pre-order, so a subtree runs until the next node that is not deeper.
  const end = new Int32Array(n);
  const stack: number[] = [];
  tree.nodes.forEach((nd, i) => {
    while (stack.length && tree.nodes[stack[stack.length - 1]].depth >= nd.depth) end[stack.pop()!] = i;
    stack.push(i);
  });
  while (stack.length) end[stack.pop()!] = n;
  tree.nodes.forEach((nd, i) => {
    zt.x[i] = nd.x;
    zt.z[i] = nd.z;
    zt.half[i] = nd.half;
    zt.minY[i] = nd.minY;
    zt.maxY[i] = nd.maxY;
    if (nd.leaf < 0) zt.child[i] = i + 1;
    else {
      zt.leaf[i] = nd.leaf;
      zt.leafNode[nd.leaf] = i;
    }
    // collision_buildQuadNode chains the four children; collision_threadQuadTree points the last one at the node
    // after its parent. In pre-order both are the node after the subtree.
    zt.next[i] = end[i] < n ? end[i] : -1;
  });
  return zt;
}

/** collision_findZoneLeaf: the leaf whose square holds (x, z) (bounds included), or -1. */
export function findZoneLeaf(zt: ZoneTree, x: number, z: number): number {
  let i = zt.x.length ? 0 : -1;
  while (i >= 0) {
    const inside = Math.abs(x - zt.x[i]) <= zt.half[i] && Math.abs(z - zt.z[i]) <= zt.half[i];
    if (zt.child[i] >= 0) i = inside ? zt.child[i] : zt.next[i];
    else if (inside) return i;
    else i = zt.next[i];
  }
  return -1;
}

/**
 * collision_updateCameraZone: the bitmap row of a camera at (eyeX, eyeZ). The eye is truncated to s32 and the leaf is
 * numbered by collision_getZoneLeafIndex, which gives 0 when no leaf holds the point.
 */
export function cameraZoneRow(zt: ZoneTree, eyeX: number, eyeZ: number): number {
  const node = findZoneLeaf(zt, Math.trunc(eyeX), Math.trunc(eyeZ));
  return node >= 0 ? zt.leaf[node] : 0;
}

/** The camera of one view as the culling code sees it: the view matrix and the frustum constants. */
export interface ViewCamera {
  /** gViewMatrices[view]: world to view, N64 order (row vectors, m[row * 4 + col]); the camera looks down -z. */
  view: ArrayLike<number>;
  /** gFrustumSlopeX and gFrustumSlopeY, the word after it: view_setFrustumSlopes. */
  slopeX: number;
  slopeY: number;
  /** gCullFarZ = 100 - gDefaultFar (view_initDefaultProjection). */
  cullFarZ: number;
  /** RenderView.frustumPlanes (view_buildFrustumPlanes): x planes (nx, nz), y planes (ny, nz). */
  planes: { x: [number, number][]; y: [number, number][] };
  /** gDefaultNear. */
  near: number;
}

/** The single-player view's field of view and frustum constants (view_setupView: fovX 60.6, fovY 50; frustumSlopeX 1.66, frustumSlopeY 2). */
export const GAME_FOV = { x: 60.6, y: 50, slopeX: 1.66, slopeY: 2 };

/**
 * A ViewCamera for a camera of another field of view: view_setFrustumSlopes moves the slopes by 1 - frustumFov / fov, and
 * view_buildFrustumPlanes builds the planes from the frustum FOV (degrees). The game camera is frustumFov = fov.
 */
export function viewCamera(view: ArrayLike<number>, frustumFovX: number, frustumFovY: number, near: number, far: number): ViewCamera {
  const slopeX = f(f(f(frustumFovX / GAME_FOV.x) - 1) * -1 + GAME_FOV.slopeX);
  const slopeY = f(f(f(frustumFovY / GAME_FOV.y) - 1) * -1 + GAME_FOV.slopeY);
  const hx = (frustumFovX * 0.5 * Math.PI) / 180;
  const hy = (frustumFovY * 0.5 * Math.PI) / 180;
  // src: views.c:view_buildFrustumPlanes: planes 0 and 1 are (+-cos hx, 0, -sin hx), planes 2 and 3 (0, -+cos hy, -sin hy)
  const cx = Math.cos(hx), sx = Math.sin(hx), cy = Math.cos(hy), sy = Math.sin(hy);
  return {
    view,
    slopeX,
    slopeY,
    cullFarZ: f(100 - far),
    planes: { x: [[cx, -sx], [-cx, -sx]], y: [[-cy, -sy], [cy, -sy]] },
    near,
  };
}

/** gfx_clipCodePoint: 0x10 beyond the far z, 0x20 behind the eye, 2/8 outside the x slopes, 4/1 outside the y slopes. */
function clipCode(cam: ViewCamera, x: number, y: number, z: number): number {
  const m = cam.view;
  const vz = f(f(f(f(x * m[2]) + m[14]) + f(y * m[6])) + f(z * m[10]));
  const vx = f(f(f(f(x * m[0]) + m[12]) + f(y * m[4])) + f(z * m[8]));
  const vy = f(f(f(f(x * m[1]) + m[13]) + f(y * m[5])) + f(z * m[9]));
  let code = vz <= cam.cullFarZ ? 0x10 : 0 <= vz ? 0x20 : 0;
  if (!(vz <= f(Math.abs(vx) * -cam.slopeX))) code |= vx < 0 ? 8 : 2;
  if (!(vz <= f(Math.abs(vy) * -cam.slopeY))) code |= vy < 0 ? 1 : 4;
  return code;
}

/**
 * The view bits of every node for one view, as gfx_copyLevelDlCulled leaves them: a node is visible when its bitmap
 * bit (row `row`, collision_applyCameraZoneVisibility) is clear and its box [x +- half] x [minY, maxY] x [z +- half] is not outside one
 * plane with all 8 corners; a hidden node hides its subtree, and a box with all corners inside lets its subtree in
 * without a test. Returns 1 per visible node.
 */
export function zoneViews(zt: ZoneTree, cam: ViewCamera, row: number): Uint8Array {
  const n = zt.x.length;
  const views = new Uint8Array(n);
  if (!zt.culled) {
    // The bits collision_collectBoxTris left: the low bit of the second halfword (maxY), clear only in empty nodes.
    for (let i = 0; i < n; i++) views[i] = zt.maxY[i] & 1;
    return views;
  }
  const pvs = zt.pvs;
  const hiddenByRow = (i: number) => !!pvs && ((pvs.rows[row * pvs.stride + (i >> 3)] >> (i & 7)) & 1) === 1;
  let i = n ? 0 : -1;
  let insideEnd = -1;
  let inside = false;
  while (i >= 0) {
    if (!(i < insideEnd)) inside = false;
    if (hiddenByRow(i)) {
      i = zt.next[i];
      continue;
    }
    if (!inside) {
      const h = zt.half[i];
      const y0 = zt.minY[i];
      const y1 = zt.maxY[i] & ~1; // (views & ~mask): the bit is cleared before the test
      let all = 0x3f;
      let sum = 0;
      for (const [dx, dz] of [[h, h], [-h, h], [h, -h], [-h, -h]]) {
        for (const y of [y0, y1]) {
          const c = clipCode(cam, zt.x[i] + dx, y, zt.z[i] + dz);
          all &= c;
          sum += c;
        }
      }
      if (all) {
        i = zt.next[i];
        continue;
      }
      if (sum === 0) {
        inside = true;
        insideEnd = zt.next[i] >= 0 ? zt.next[i] : i;
      }
    }
    views[i] = 1;
    i = zt.child[i] >= 0 ? zt.child[i] : zt.next[i];
  }
  return views;
}

/** zone_isPointHiddenFromView: true unless (x, z) lies in a leaf and every node on the way down has the view bit. */
export function isPointHiddenFromView(zt: ZoneTree, views: Uint8Array, x: number, z: number): boolean {
  const sx = (x << 16) >> 16;
  const sz = (z << 16) >> 16;
  let i = zt.x.length ? 0 : -1;
  while (i >= 0) {
    const h = zt.half[i];
    if (zt.x[i] + h >= sx && sx >= zt.x[i] - h && zt.z[i] + h >= sz && sz >= zt.z[i] - h) {
      if (!views[i]) return true;
      if (zt.child[i] < 0) return false;
      i = zt.child[i];
    } else i = zt.next[i];
  }
  return true;
}

/**
 * view_testCylinderInView: 0 when the cylinder at (x, y, z) of `radius` (the x planes and the near and far planes) and
 * `height` (the y planes) is outside the view, else its view depth as an integer (a negative number, or 1 for 0). The
 * asm converts with cvt.w.s (0x150A6494), which uses the FCSR rounding mode: round to nearest, ties to even
 * (__osSetFpcCsr leaves the RM bits 0), not the C cast's truncation.
 */
export function testCylinderInView(cam: ViewCamera, x: number, y: number, z: number, radius: number, height: number, far: number): number {
  const m = cam.view;
  const vz = f(f(f(m[2] * x) + f(m[6] * y)) + f(f(m[10] * z) + m[14]));
  if (!(f(vz - radius) <= -cam.near)) return 0;
  if (f(vz + radius) < -far) return 0;
  const vx = f(f(f(m[0] * x) + f(m[4] * y)) + f(f(m[8] * z) + m[12]));
  for (const [nx, nz] of cam.planes.x) if (f(f(vx * nx) + f(vz * nz)) < -radius) return 0;
  const vy = f(f(f(m[1] * x) + f(m[5] * y)) + f(f(m[9] * z) + m[13]));
  for (const [ny, nz] of cam.planes.y) if (f(f(vy * ny) + f(vz * nz)) < -height) return 0;
  const d = cvtW(vz);
  return d !== 0 ? d : 1;
}

/** What gfx_buildDrawLists and gfx_drawObject decide for one object in one view. */
export interface ObjectVisibility {
  /** In the view's draw list (its group passed). */
  listed: boolean;
  /** Drawn: listed and an alpha above 0 (dst_fade_alpha * alpha / 255). */
  drawn: boolean;
  /** dst_fade_alpha after this frame: 255, a fade near the draw distance, or 0. */
  alpha: number;
  /** View depth (|view_testCylinderInView|), 0 outside the view. */
  depth: number;
  /** Why it is not drawn. */
  reason?: 'hidden' | 'zone' | 'frustum' | 'distance' | 'group';
}

/** The fields of a placed object the draw list code reads (PlacedObject has them all). */
export interface ObjectCullInput {
  pos: [number, number, number];
  drawn: boolean;
  effectFlags: number;
  drawDistance: number;
  cullRadiusXZ: number;
  cullRadiusY: number;
  groupSize: number;
}

export interface CullOptions {
  /** Apply zone_isPointHiddenFromView to the objects with effectFlags 0x100. */
  zone: boolean;
  /** Apply the draw distances (when off, only the frustum test, with no far limit). */
  distance: boolean;
}

/**
 * gfx_buildDrawLists and gfx_drawObject for one view of the level at load: yOffset 0, alpha 255, fadeDistance 0
 * (level_spawnObjects), no cutscene and no sniper scope. `prevAlpha` is dst_fade_alpha before the frame (255 at
 * load): a group member that fails its own test keeps it, and its group can still list it.
 */
export function objectVisibility(objects: ObjectCullInput[], cam: ViewCamera, zt: ZoneTree | null, views: Uint8Array | null, o: CullOptions, prevAlpha?: ArrayLike<number>): ObjectVisibility[] {
  const out: ObjectVisibility[] = objects.map(() => ({ listed: false, drawn: false, alpha: 0, depth: 0 }));
  for (let i = 0; i < objects.length; ) {
    const start = i;
    const end = Math.min(objects.length - 1, i + objects[i].groupSize);
    let mask = false;
    for (; i <= end; i++) {
      const ob = objects[i];
      const r = out[i];
      r.alpha = prevAlpha?.[i] ?? 255;
      if (!ob.drawn) {
        r.reason = 'hidden';
        continue;
      }
      if (o.zone && ob.effectFlags & 0x100 && zt && views && isPointHiddenFromView(zt, views, ob.pos[0], ob.pos[2])) {
        r.reason = 'zone';
        continue;
      }
      const dd = o.distance ? ob.drawDistance : 1e9;
      let d = testCylinderInView(cam, ob.pos[0], ob.pos[1], ob.pos[2], ob.cullRadiusXZ, ob.cullRadiusY, dd);
      if (d < 0) d = -d;
      r.depth = d;
      if (d === 0) {
        r.alpha = 0;
        // (outside the view, or past the far limit of the same test: the draw distance)
        r.reason = o.distance && testCylinderInView(cam, ob.pos[0], ob.pos[1], ob.pos[2], ob.cullRadiusXZ, ob.cullRadiusY, 1e9) !== 0 ? 'distance' : 'frustum';
      } else if (dd < d) {
        r.alpha = 0;
        r.reason = 'distance';
      } else {
        r.alpha = d < dd - 200 ? 255 : Math.min(255, Math.trunc(((dd - d) * 255) / 200));
        mask = true;
      }
    }
    if (mask) {
      for (let k = start; k <= end; k++) {
        out[k].listed = true;
        out[k].drawn = out[k].alpha > 0;
        if (out[k].drawn) out[k].reason = undefined;
        else out[k].reason ??= 'distance';
      }
    } else for (let k = start; k <= end; k++) out[k].reason ??= 'group';
  }
  return out;
}

/** The fields of a placed character actor_updateCulling reads. */
export interface ActorCullInput {
  pos: [number, number, number];
  scale: [number, number];
  /** ModelDef.bodyRadius and bodyHeight. */
  bodyRadius: number;
  bodyHeight: number;
  /** Actor.cullDistance: SpawnRecord.cullDistance (1: 0), else ModelDef.defaultCullDistance; 1000 in the frontend. 0: no limit. */
  cullDistance: number;
  /** The near cull: ModelDef.cullDistance (0: Actor.bodyRadius, 1: none, else times scale_xz). */
  nearCull: number;
  /** Actor.noshove (SpawnRecord.objFlags) bit 0x800000: zone_isActorHiddenFromView applies. */
  zoneCulled: boolean;
  /** The view's own player (actor index == view): never faded by distance. */
  player: boolean;
}

export interface ActorVisibility {
  drawn: boolean;
  depth: number;
  reason?: 'frustum' | 'near' | 'distance' | 'zone';
}

/**
 * actor_updateCulling for one view, in the steady state of the fades (actor_fadeCommand 8 fades an actor out past
 * its cull distance, 9 back in). The cylinder: radius bodyRadius * scale_xz, height bodyRadius * scale_y, at
 * y + bodyHeight * scale_y (heightOffset 0 at spawn), far 20000.
 */
export function actorVisibility(a: ActorCullInput, cam: ViewCamera, zt: ZoneTree | null, views: Uint8Array | null, o: CullOptions): ActorVisibility {
  const width = f(a.bodyRadius * a.scale[0]);
  const height = f(a.bodyRadius * a.scale[1]);
  const yOff = f(a.bodyHeight * a.scale[1]);
  let d = testCylinderInView(cam, a.pos[0], f(a.pos[1] + yOff), a.pos[2], width, height, 20000);
  if (d === 0) return { drawn: false, depth: 0, reason: 'frustum' };
  if (d < 0) d = -d;
  if (d <= a.nearCull) return { drawn: false, depth: d, reason: 'near' };
  if (o.distance && a.cullDistance !== 0 && !a.player && a.cullDistance < d) return { drawn: false, depth: d, reason: 'distance' };
  if (o.zone && a.zoneCulled && zt && views && isPointHiddenFromView(zt, views, a.pos[0], a.pos[2])) return { drawn: false, depth: d, reason: 'zone' };
  return { drawn: true, depth: d };
}

/**
 * actor_selectLod: the LOD (index into the model's gSubModelLists entry) for an eye at `distance` from the actor: 0
 * within 500, 1 within 730, 2 within 1500, 3 within 2000, else 4; one less from 2 up while the actor is slower than 3
 * (it stands at spawn); MODEL_TEDIZ never uses 0; capped at lodCount - 1.
 */
export function actorLod(distance: number, lodCount: number, tediz: boolean, moving = false): number {
  if (lodCount <= 0) return -1;
  const d2 = distance * distance;
  let lod = d2 < 500 * 500 ? 0 : d2 < 730 * 730 ? 1 : d2 < 1500 * 1500 ? 2 : d2 < 2000 * 2000 ? 3 : 4;
  if (lod >= 2 && !moving) lod--;
  if (tediz && lod === 0) lod = 1;
  return Math.max(0, Math.min(lod, lodCount - 1));
}
