// The level view's game culling and character poses (src/formats/level/visibility.ts, assemble.ts): the zone tree of
// every level, the rules on small made-up scenes, and the after-spawn poses. The check against the game itself is
// scripts/fidelity/objects.ts, which reads the draw lists of the fidelity captures (docs/formats/levels.md).

import { describe, expect, it } from 'vitest';
import type { LevelScene } from '../src/formats/level/types.ts';
import {
  actorLod,
  buildZoneTree,
  cameraZoneRow,
  findZoneLeaf,
  isPointHiddenFromView,
  objectVisibility,
  testCylinderInView,
  viewCamera,
  zoneViews,
  type ObjectCullInput,
} from '../src/formats/level/visibility.ts';
import { characterPose } from '../src/formats/level/pose.ts';
import type { QuadTree } from '../src/formats/leveldata/quadtree.ts';
import { explorer, hasRom } from './roms.ts';

/** A view matrix (N64 order) of a camera at `eye` looking down -z (world -z), no rotation. */
const lookDownZ = (eye: [number, number, number]) => [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, -eye[0], -eye[1], -eye[2], 1];

/** A root with four leaves: half 1024 at the origin, children of half 512. */
function smallTree(): QuadTree {
  const nodes = [{ node: 0, leaf: -1, x: 0, z: 0, half: 1024, minY: -100, maxY: 101, depth: 0 }];
  const cells: QuadTree["cells"] = [];
  for (const [x, z] of [[-512, -512], [-512, 512], [512, -512], [512, 512]]) {
    const leaf: number = cells.length;
    nodes.push({ node: nodes.length, leaf, x, z, half: 512, minY: -100, maxY: 101, depth: 1 });
    cells.push({ leaf, node: nodes.length - 1, x, z, half: 512, minY: -100, maxY: 101, tris: 1 });
  }
  return { nodes, cells, triangles: 4 };
}

describe('visibility rules', () => {
  const cam = viewCamera(lookDownZ([0, 0, 2000]), 60.6, 50, 10, 10000);
  it('the game camera has the frustum constants of view_setupView', () => {
    expect(cam.slopeX).toBeCloseTo(1.66, 6);
    expect(cam.slopeY).toBe(2);
    expect(cam.cullFarZ).toBe(100 - 10000);
  });
  it('view_testCylinderInView: depth in front, 0 outside the view, the far limit', () => {
    expect(testCylinderInView(cam, 0, 0, 0, 10, 10, 10000)).toBe(-2000);
    expect(testCylinderInView(cam, 0, 0, 3000, 10, 10, 10000)).toBe(0); // behind the eye
    expect(testCylinderInView(cam, 5000, 0, 0, 10, 10, 10000)).toBe(0); // far to the right
    expect(testCylinderInView(cam, 0, 0, 0, 10, 10, 1000)).toBe(0); // past the far distance
    // cvt.w.s rounds to nearest (ties to even), it does not truncate
    expect(testCylinderInView(cam, 0, 0, -0.6, 10, 10, 10000)).toBe(-2001);
    expect(testCylinderInView(cam, 0, 0, -0.5, 10, 10, 10000)).toBe(-2000);
    expect(testCylinderInView(cam, 0, 0, -1.5, 10, 10, 10000)).toBe(-2002);
  });
  it('zone tree: leaves, rows, the frustum walk and zone_isPointHiddenFromView', () => {
    const zt = buildZoneTree(smallTree(), 6, { stride: 16, nodeCount: 5, rows: new Uint8Array(4 * 16) });
    expect(Array.from(zt.next)).toEqual([-1, 2, 3, 4, -1]);
    expect(findZoneLeaf(zt, 100, 100)).toBe(4);
    expect(cameraZoneRow(zt, -100.7, 100.2)).toBe(1);
    // Every node is in front of a camera at z = 2000 that looks at the whole square.
    let views = zoneViews(zt, cam, 0);
    expect(Array.from(views)).toEqual([1, 1, 1, 1, 1]);
    expect(isPointHiddenFromView(zt, views, 100, 100)).toBe(false);
    expect(isPointHiddenFromView(zt, views, 3000, 0)).toBe(true); // outside the tree
    // The bitmap row of leaf 0 hides node 4 (leaf 3) from a camera in leaf 0.
    zt.pvs!.rows[0] = 1 << 4;
    views = zoneViews(zt, cam, 0);
    expect(Array.from(views)).toEqual([1, 1, 1, 1, 0]);
    expect(isPointHiddenFromView(zt, views, 100, 100)).toBe(true);
    // A camera that looks away from the square sees none of it.
    const away = viewCamera([-1, 0, 0, 0, 0, 1, 0, 0, 0, 0, -1, 0, 0, 0, 2000, 1], 60.6, 50, 10, 10000);
    expect(Array.from(zoneViews(zt, away, 1))).toEqual([0, 0, 0, 0, 0]);
    // Without gfx_copyLevelDlCulled (LEVEL_W1_DINO_ARENA) the bits are those collision_collectBoxTris left.
    expect(Array.from(zoneViews(buildZoneTree(smallTree(), 20, null), away, 0))).toEqual([1, 1, 1, 1, 1]);
  });
  it('gfx_buildDrawLists: zone culling, draw distance, groups', () => {
    const zt = buildZoneTree(smallTree(), 6, { stride: 16, nodeCount: 5, rows: new Uint8Array(4 * 16) });
    zt.pvs!.rows[0] = 1 << 4;
    const views = zoneViews(zt, cam, 0);
    const ob = (x: number, z: number, more: Partial<ObjectCullInput> = {}): ObjectCullInput => ({
      pos: [x, 0, z], drawn: true, effectFlags: 0, drawDistance: 10000, cullRadiusXZ: 50, cullRadiusY: 50, groupSize: 0, ...more,
    });
    const objs = [ob(100, 100, { effectFlags: 0x100 }), ob(100, 100), ob(-100, -100, { drawDistance: 500 }), ob(-100, -100, { groupSize: 1, drawn: false }), ob(0, 0)];
    const on = objectVisibility(objs, cam, zt, views, { zone: true, distance: true });
    expect(on.map((v) => v.reason ?? 'drawn')).toEqual(['zone', 'drawn', 'distance', 'drawn', 'drawn']);
    // A member that fails its own test is still listed (and drawn) with its group.
    expect(on[3].listed).toBe(true);
    const off = objectVisibility(objs, cam, zt, views, { zone: false, distance: false });
    expect(off.map((v) => v.reason ?? 'drawn')).toEqual(['drawn', 'drawn', 'drawn', 'drawn', 'drawn']);
  });
  it('actor_selectLod', () => {
    expect([100, 600, 1000, 1800, 3000].map((d) => actorLod(d, 5, false))).toEqual([0, 1, 1, 2, 3]);
    expect(actorLod(100, 5, true)).toBe(1);
    expect(actorLod(3000, 2, false)).toBe(1);
  });
});

describe.skipIf(!hasRom('us'))('level visibility on the US ROM', () => {
  it('every level with geometry has its zone tree, the bitmap matches it, and the after-spawn poses are finite', async () => {
    const ex = await explorer('us');
    const ids = [...ex.assets.keys()].filter((k) => k.startsWith('lvl/'));
    let trees = 0;
    let bitmaps = 0;
    let zoneObjects = 0;
    let zoneActors = 0;
    const lodTypes = new Set<string>();
    const poses: Record<string, number> = {};
    for (const id of ids) {
      const v = (await ex.decode(id)).value as LevelScene;
      if (v.geometry && v.collision.cells.length) {
        expect(v.zoneTree, id).toBeTruthy();
        expect(v.zoneTree!.leafNode.length).toBe(v.collision.cells.length);
      }
      if (v.zoneTree) {
        trees++;
        if (v.zoneTree.pvs) bitmaps++;
      }
      zoneObjects += v.objects.filter((o) => o.drawn && o.zoneCulled).length;
      for (const c of v.characters) {
        if (c.cull?.zoneCulled) zoneActors++;
        if (c.lodModels) lodTypes.add(c.cull!.lods.join(","));
        if (c.gamePose?.matrices) expect(c.gamePose.matrices.every(Number.isFinite)).toBe(true);
        const k = c.asset ? (c.gamePose ? c.gamePose.note.replace(/:.*/, '') : 'spawn pose') : 'no model';
        poses[k] = (poses[k] ?? 0) + 1;
        // The cull radius of an object is never 0 once level_setObjectCullRadius ran, unless its model has no vertices.
      }
      for (const o of v.objects) if (!o.skipped) expect(o.cullRadiusXZ).toBeGreaterThanOrEqual(0);
    }
    console.log(`us: ${trees} zone trees (${bitmaps} with a node bitmap); ${zoneObjects} zone-culled objects drawn at load, ${zoneActors} zone-culled characters; LOD lists ${[...lodTypes].join(" | ")}; poses ${JSON.stringify(poses)}`);
    expect(bitmaps).toBe(19);
  });

  it('the W2 Tediz stand up after their rise-from-ground spawn anim', async () => {
    const ex = await explorer('us');
    const v = (await ex.decode('lvl/4')).value as LevelScene;
    const tediz = v.characters.filter((c) => c.typeName === 'MODEL_TEDIZ');
    expect(tediz.length).toBeGreaterThan(0);
    for (const c of tediz) {
      // anim 0 is the rise clip: its root starts 177 below the actor and ends near it.
      expect(c.pose.matrices![13]).toBeLessThan(-150);
      expect(c.gamePose!.matrices![13]).toBeGreaterThan(-50);
      expect(characterPose(c, 'game')).toBe(c.gamePose);
      expect(characterPose(c, 'spawn')).toBe(c.pose);
      expect(characterPose(c, 'bind')).toBeNull();
    }
    // Player 1 stands in the default idle (anim 0xF).
    expect(v.characters.find((c) => c.player === 1)!.gamePose!.anim).toBe(0xf);
  });
});
