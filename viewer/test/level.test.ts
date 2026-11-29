// Level scenes (format levelscene, assets lvl/<level>): every level assembles on every local ROM, the placements match
// the spawn data one for one, and every transform, pose and collision triangle is finite.

import { describe, expect, it } from 'vitest';
import type { Explorer } from '../src/core/explorer.ts';
import { FOG_PRESETS } from '../src/gen/levelscene.ts';
import { assembleLevel, animGroupLeader, baseCharacterType } from '../src/formats/level/assemble.ts';
import { levelFog, skyExtent, skyGradient, skyRows } from '../src/formats/level/env.ts';
import { pickDetail, pickLabel } from '../src/formats/level/describe.ts';
import { poseMesh } from '../src/formats/level/pose.ts';
import { mul, objectModelMtx, rotateRPY, rotScale, transformPoint } from '../src/formats/level/transforms.ts';
import type { LevelScene } from '../src/formats/level/types.ts';
import { loadLevelData } from '../src/formats/leveldata/level.ts';
import type { LevelHeader } from '../src/formats/leveldata/structs.ts';
import type { DecodedModel } from '../src/formats/model/common.ts';
import { ALL, explorer, hasRom } from './roms.ts';

const close = (a: number[], b: number[], eps = 1e-5) => a.every((x, i) => Math.abs(x - b[i]) < eps);

describe('transforms', () => {
  it('math_mtxRotateRPYF: one angle at a time is a plain rotation (yaw turns +Z towards +X)', () => {
    expect(close(transformPoint(rotateRPY(0, 90, 0), 0, 0, 1), [1, 0, 0])).toBe(true);
    expect(close(transformPoint(rotateRPY(90, 0, 0), 0, 1, 0), [0, 0, 1])).toBe(true);
    expect(close(transformPoint(rotateRPY(0, 0, 90), 1, 0, 0), [0, 1, 0])).toBe(true);
  });

  it('gfx_getObjectModelMtx: scale, then rotate, then translate', () => {
    const m = objectModelMtx(100, 200, 300, 0, 90, 0, 2, 3, 4);
    // (1, 0, 0) scaled to (2, 0, 0), turned 90 degrees about y to (0, 0, -2), moved.
    expect(close(transformPoint(m, 1, 0, 0), [100, 200, 298])).toBe(true);
    expect(close(transformPoint(m, 0, 1, 0), [100, 203, 300])).toBe(true);
  });

  it('math_mtxRotScaleF equals math_mtxRotateRPYF for one angle, and scales its rows', () => {
    for (const [a, b, c] of [[30, 0, 0], [0, 45, 0], [0, 0, 60]]) expect(close(rotScale(a, b, c, 1, 1, 1), rotateRPY(a, b, c))).toBe(true);
    const r = rotScale(0, 0, 0, 2, 3, 4);
    expect([r[0], r[5], r[10]]).toEqual([2, 3, 4]);
  });

  it('math_mtxMulF multiplies rows: apply a, then b', () => {
    const t = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 5, 0, 0, 1];
    expect(close(transformPoint(mul(rotateRPY(0, 90, 0), t), 0, 0, 1), [6, 0, 0])).toBe(true);
  });
});

describe('environment', () => {
  it('skyRows rounds env_drawSkyFace\'s row limit up', () => {
    expect(skyRows(320)).toBe(12);
    expect(skyRows(0)).toBe(0);
    expect(skyRows(1)).toBe(1);
    expect(skyRows(150)).toBe(6);
  });

  it('env_getSkyExtent follows the camera height in the barn outside', () => {
    expect(skyExtent(12, 0, 0, 0, 0)).toBe(150);
    expect(skyExtent(12, 0, 1800, 0, 0)).toBe(240);
    expect(skyExtent(99, 0, 0, 0, 0)).toBe(320);
  });

  it('the sky gradient bands of collision_initMapBackground', () => {
    const g = skyGradient(0); // LEVEL_W1_BULL_PADDOCK
    expect([...g.subarray(0, 3)]).toEqual([0, 0, 0xbf]);
    expect([...g.subarray(0xa7 * 3, 0xa7 * 3 + 3)]).toEqual([0xd0, 0xd5, 0xff]);
    expect([...g.subarray(255 * 3)]).toEqual([0, 0xc7, 0]);
  });

  it('env_blendFog: a preset replaces the header fog, -1 keeps it', () => {
    const h = { fogColour: [1, 2, 3, 4], fogStart: 10, fogEnd: 20, nearPlane: 50, farPlane: 9000, fogPreset: -1 } as unknown as LevelHeader;
    expect(levelFog(h)).toMatchObject({ colour: [1, 2, 3, 4], start: 10, end: 20, near: 50, far: 9000, onActors: true });
    const p = levelFog({ ...h, fogPreset: 7 });
    expect(p).toMatchObject({ colour: [...FOG_PRESETS[7].colour], start: FOG_PRESETS[7].fogStart, near: FOG_PRESETS[7].nearPlane, far: FOG_PRESETS[7].farPlane });
  });

  it('player_getBaseCharacterType and model_getAnimGroupLeader map group members to the row leader', () => {
    expect(baseCharacterType(0)).toBe(0);
    expect(animGroupLeader(0)).toBe(0);
    expect(baseCharacterType(0x3d)).not.toBe(0x3d);
  });
});

const finite = (a: ArrayLike<number>) => Array.prototype.every.call(a, Number.isFinite);

async function checkLevel(ex: Explorer, id: string): Promise<LevelScene> {
  const d = await ex.decode(id);
  const v = d.value as LevelScene;
  expect(d.covered).toEqual([]);
  // One placement per spawn record, in db_Object_array order.
  const data = await loadLevelData(ex, v.level);
  expect(v.objects.length).toBe(data.objects.length + data.groupedObjects.length);
  v.objects.forEach((o, i) => {
    expect(o.index).toBe(i);
    expect(o.list).toBe(i < data.objects.length ? 'ungrouped' : 'grouped');
    expect(finite(o.matrix)).toBe(true);
    if (o.model.asset) expect(ex.asset(o.model.asset)).toBeDefined();
    if (!o.skipped && o.model.kind === 'object') expect(o.model.asset).not.toBeNull();
  });
  const records = v.summary.characters.records;
  expect(v.characters.filter((c) => c.record >= 0).length).toBe(records);
  expect(v.characters.length).toBe(records + (data.spawnPoints.length ? 1 : 0));
  for (const c of v.characters) {
    expect(finite(c.matrix)).toBe(true);
    if (c.pose.matrices) expect(finite(c.pose.matrices)).toBe(true);
    if (c.asset) expect(ex.asset(c.asset)).toBeDefined();
  }
  for (const m of [v.collision.map0, v.collision.map1]) if (m) expect(finite(m.triangles)).toBe(true);
  if (v.collision.map0?.materials) expect(v.collision.map0.materials.length * 9).toBe(v.collision.map0.triangles.length);
  expect(v.zones.length).toBe(data.zones.length);
  expect(v.spawnPoints.length).toBe(data.spawnPoints.length);
  expect(v.camPoses.length).toBe(data.camPoses.length);
  expect(v.aimPoints.length).toBe(data.aimPoints.length);
  if (v.bounds) expect(finite([...v.bounds.min, ...v.bounds.max])).toBe(true);
  // Every pick has a label and details.
  for (const [kind, n] of [['object', v.objects.length], ['character', v.characters.length], ['zone', v.zones.length]] as const)
    for (let i = 0; i < n; i++) {
      expect(pickLabel(v, kind, i)).toBeTruthy();
      expect(pickDetail(v, kind, i).rows.length).toBeGreaterThan(0);
    }
  return v;
}

for (const ver of ALL) {
  describe.skipIf(!hasRom(ver))(`level scenes ${ver}`, () => {
    it('one scene per level header, decoding with no errors and placements that match the spawn data', async () => {
      const ex = await explorer(ver);
      const ids = [...ex.assets.keys()].filter((k) => k.startsWith('lvl/'));
      expect(ex.issues.filter((i) => i.includes('lvl/'))).toEqual([]);
      if (ver === 'ects') {
        // The ECTS level banks are not mapped (docs/formats/leveldata.md): no scenes, and nothing throws.
        expect(ids).toEqual([]);
        await expect(assembleLevel(ex, 12)).rejects.toThrow(/not mapped/);
        return;
      }
      const headers = [...ex.assets.values()].filter((a) => a.format === 'levelheader');
      expect(ids.length).toBe(headers.length);
      const rows: string[] = [];
      for (const id of ids) {
        const v = await checkLevel(ex, id);
        const o = v.summary.objects;
        const c = v.summary.characters;
        rows.push(`${id.padEnd(7)} ${v.levelName.padEnd(32)} objects ${o.drawn}/${o.total} (hidden ${o.hidden}, skipped ${o.skipped}) · characters at load ${c.atLoad}, scripted ${c.scripted}, no model ${c.skipped} · sky ${v.sky?.mode ?? '-'}`);
      }
      console.log(`${ver}: ${ids.length} level scenes\n${rows.join('\n')}`);
      if (ver === 'us' || ver === 'eu') expect(ids.length).toBe(67);
    });

    it.skipIf(ver === 'ects')('the barn levels, the sky modes and the character poses', async () => {
      const ex = await explorer(ver);
      const out = (await ex.decode('lvl/12')).value as LevelScene; // LEVEL_W1_BARN_OUTSIDE
      expect(out.sky?.mode).toBe(4);
      if (out.sky?.mode === 4) {
        expect(out.sky.faces.length).toBe(6); // the bottom face is drawn only here
        expect(out.sky.faces[0].rgba.length).toBe(384 * 384 * 4);
      }
      expect(out.meshes.map((m) => m.drawn)).toEqual([true, true, false, false]);
      const inside = (await ex.decode('lvl/1')).value as LevelScene; // LEVEL_W1_BARN_INSIDE
      expect(inside.sky?.mode).toBe(3);
      expect(((await ex.decode('lvl/0')).value as LevelScene).sky?.mode).toBe(2);
      // Every character type of the barn outside poses with finite positions.
      const types = new Map(out.characters.filter((c) => c.asset).map((c) => [c.type, c]));
      for (const c of types.values()) {
        const m = (await ex.decode(c.asset!)).value as DecodedModel;
        if (!c.pose.matrices) continue;
        const p = poseMesh(m.mesh, m.bones, c.pose.matrices);
        expect(finite(p.positions)).toBe(true);
        expect(finite(p.normals)).toBe(true);
        expect(p.posed).toBeGreaterThan(0);
      }
      // Collision map 0 has the triangles the quadtree is built from.
      expect(out.collision.map0!.triangles.length).toBeGreaterThan(0);
      expect(out.collision.cells.length).toBeGreaterThan(0);
    });
  });
}
