// Per-object presence: checks the level view's culling (src/formats/level/visibility.ts) against the game's own
// draw lists in the RDRAM copies of tools/fidelity. For each capture of a level camera it reads, from RAM:
//
//   gCurMapQuadTree   the zone tree: the node boxes and the view bits gfx_copyLevelDlCulled wrote this frame
//   gViewCameraZones  the bitmap row of view 0 (collision_updateCameraZone)
//   gViewMatrices[0], gFrustumSlopeX, gCullFarZ, gViews[0].frustumPlanes, gDefaultNear, gDefaultFar
//   db_Object_array   each object's placement and flags, and viewFlags bit 0 (in view 0's draw list this frame)
//   gViewDrawLists[0] the draw list's DrawEntry.distance (view_testCylinderInView's depth) of each listed object
//
// and compares (1) the tree rebuilt from the ROM with the tree in RAM, (2) the view bits of zoneViews with the RAM's,
// (3) the draw list of objectVisibility with the RAM's, object by object, and (4) the objects of the assembled scene
// (lvl/<level>) with the RAM's at load. Numbers only: nothing of the captures is written.
//
//   scripts/heavy.sh node scripts/fidelity/objects.ts --captures DIR [--runs L6,L12] [--verbose 1]
//
// The addresses come from DIR/symbols.txt (the test ROM's symbol table). Struct offsets: include/structs.h
// (WorldObject, ZoneNode, DrawEntry, Camera.eye at 0x2F8, RenderView.frustumPlanes at 0x88).

import { readFileSync, readdirSync, existsSync } from 'node:fs';
import { join, resolve } from 'node:path';
import { Explorer } from '../../src/core/explorer.ts';
import { loadRom } from '../../src/core/rom.ts';
import { FORMATS } from '../../src/formats/index.ts';
import { assembleLevel } from '../../src/formats/level/assemble.ts';
import type { LevelScene } from '../../src/formats/level/types.ts';
import { readSections } from '../../src/formats/model/common.ts';
import {
  actorLod,
  actorVisibility,
  cameraZoneRow,
  objectVisibility,
  zoneViews,
  type ObjectCullInput,
  type ViewCamera,
  type ZoneTree,
} from '../../src/formats/level/visibility.ts';

const here = import.meta.dirname;
const viewer = resolve(here, '../..');
const args = new Map<string, string>();
for (let i = 2; i < process.argv.length; i += 2) args.set(process.argv[i].replace(/^--/, ''), process.argv[i + 1]);
const captures = resolve(args.get('captures') ?? resolve(viewer, '../build/fidelity'));
const onlyRuns = args.get('runs')?.split(',');
const verbose = args.get('verbose') === '1';
const romFile = resolve(process.env.CONKER_ROM_DIR ?? resolve(viewer, '..'), `baserom.${args.get('rom') ?? 'us'}.z64`);

const sym = new Map<string, number>();
for (const line of readFileSync(join(captures, 'symbols.txt'), 'utf8').split('\n')) {
  const m = /^([0-9a-f]{8}) \S (\S+)$/.exec(line.trim());
  if (m) sym.set(m[2], parseInt(m[1], 16));
}
const S = (name: string) => {
  const a = sym.get(name);
  if (a === undefined) throw new Error(`no symbol ${name} in symbols.txt`);
  return a;
};

class Ram {
  readonly b: Uint8Array;
  constructor(b: Uint8Array) {
    this.b = b;
  }
  o = (a: number) => a & 0x7fffff;
  u8 = (a: number) => this.b[this.o(a)];
  u16 = (a: number) => (this.b[this.o(a)] << 8) | this.b[this.o(a) + 1];
  s16 = (a: number) => (this.u16(a) << 16) >> 16;
  u32 = (a: number) => ((this.b[this.o(a)] << 24) | (this.b[this.o(a) + 1] << 16) | (this.b[this.o(a) + 2] << 8) | this.b[this.o(a) + 3]) >>> 0;
  s32 = (a: number) => this.u32(a) | 0;
  f32 = (a: number) => new DataView(this.b.buffer, this.b.byteOffset + this.o(a), 4).getFloat32(0);
}

interface RamNode {
  unk0: number;
  views: number;
  half: number;
  x: number;
  z: number;
}

/** The zone tree in RAM, in pre-order (child first, then the threaded next), as collision_applyCameraZoneVisibility walks it. */
function ramTree(r: Ram): RamNode[] {
  const out: RamNode[] = [];
  // gMapQuadTrees[0]: gCurMapQuadTree is the current map's, which collision_selectMap changes during a frame
  let a = r.u32(S('gMapQuadTrees'));
  while (a && out.length < 100000) {
    out.push({ unk0: r.s16(a), views: r.s16(a + 2), half: r.u16(a + 6), x: r.s16(a + 8), z: r.s16(a + 10) });
    const child = r.s16(a + 0xc);
    const next = r.s16(a + 4);
    if (child) a += child;
    else if (next) a += next;
    else a = 0;
  }
  return out;
}

function ramCamera(r: Ram): ViewCamera {
  const vm = S('gViewMatrices');
  const view = Array.from({ length: 16 }, (_, k) => r.f32(vm + k * 4));
  const pl = r.u32(S('gViews')) + 0x88; // RenderView *gViews
  const p = (k: number) => r.f32(pl + k * 4);
  return {
    view,
    slopeX: r.f32(S('gFrustumSlopeX')),
    slopeY: r.f32(S('gFrustumSlopeX') + 4),
    cullFarZ: r.f32(S('gCullFarZ')),
    planes: { x: [[p(0), p(2)], [p(3), p(5)]], y: [[p(7), p(8)], [p(10), p(11)]] },
    near: r.f32(S('gDefaultNear')),
  };
}

interface RamObject extends ObjectCullInput {
  viewFlags: number;
  fade: number;
  inactive: number;
  state: number;
  status: number;
}

function ramObjects(r: Ram, defaultFar: number): RamObject[] {
  const n = r.s32(S('gWorldObjectCount'));
  const base = r.u32(S('db_Object_array'));
  const out: RamObject[] = [];
  for (let i = 0; i < n && i < 512; i++) {
    const a = base + i * 0xa0;
    const inactive = r.u8(a + 0x6e);
    const state = r.u8(a + 0x70);
    const status = r.u8(a + 0x4f);
    const alpha = r.u8(a + 0x8a);
    const dd = r.u16(a + 0x90);
    out.push({
      pos: [r.s16(a + 0x10), r.s16(a + 0x12) + r.f32(a + 0x18), r.s16(a + 0x14)],
      drawn: inactive !== 1 && !(state & 8) && (status & 1) === 1 && alpha !== 0,
      effectFlags: r.u16(a + 0x6c),
      drawDistance: dd === 0 ? defaultFar : dd === 1 ? 40000 : dd,
      cullRadiusXZ: r.u16(a + 0x50),
      cullRadiusY: r.u16(a + 0x52),
      groupSize: state >> 4,
      viewFlags: r.u8(a + 0x6f),
      fade: r.u8(a + 0x8b),
      inactive,
      state,
      status,
    });
  }
  return out;
}

const ex = new Explorer(await loadRom(new Uint8Array(readFileSync(romFile))), FORMATS);
const scenes = new Map<number, LevelScene>();
const runsDir = join(captures, 'runs');
const rows: string[][] = [['capture', 'nodes', 'treeDiff', 'row', 'rowFromEye', 'viewsDiff', 'objects', 'listedGame', 'listedPort', 'listDiff', 'zoneFlag', 'zoneHiddenGame', 'zoneHiddenPort', 'sceneDiff', 'viewListDiff', 'runtime']];
const totals = { depths: 0, depthDiff: 0, captures: 0, listDiff: 0, viewsDiff: 0, objects: 0, zoneGame: 0, zonePort: 0, viewListDiff: 0, runtime: 0, actors: 0, actorDiff: 0, lods: 0, lodDiff: 0 };
const actorRows: string[][] = [['capture', 'actors', 'culledGame', 'cullDiff', 'withLods', 'lodDiff']];
for (const run of readdirSync(runsDir).sort()) {
  if (onlyRuns && !onlyRuns.includes(run)) continue;
  const file = join(runsDir, run, 'captures.json');
  if (!existsSync(file)) continue;
  const caps = JSON.parse(readFileSync(file, 'utf8')) as { name: string; level: number; focus: unknown; error?: string }[];
  for (const c of caps) {
    if (c.error || c.focus || !existsSync(join(runsDir, run, `${c.name}.ram.bin`))) continue;
    const r = new Ram(new Uint8Array(readFileSync(join(runsDir, run, `${c.name}.ram.bin`))));
    let scene = scenes.get(c.level);
    if (!scene) scenes.set(c.level, (scene = await assembleLevel(ex, c.level)));
    const zt = scene.zoneTree as ZoneTree | null;
    if (!zt) continue;
    const id = `${run}-${c.name}`;
    // (1) the tree
    const rt = ramTree(r);
    let treeDiff = Math.abs(rt.length - zt.x.length);
    for (let i = 0; i < Math.min(rt.length, zt.x.length); i++) {
      const n = rt[i];
      if (n.x !== zt.x[i] || n.z !== zt.z[i] || n.half !== zt.half[i] || (n.unk0 & ~1) !== zt.minY[i] || (n.views | 1) !== (zt.maxY[i] | 1)) treeDiff++;
    }
    // (2) the view bits
    const cam = ramCamera(r);
    const row = r.s16(S('gViewCameraZones'));
    // collision_updateCameraZone(0): Camera *camera_global_Cameras, eye at 0x2F8
    const eye = r.u32(S('camera_global_Cameras')) + 0x2f8;
    const rowFromEye = cameraZoneRow(zt, r.f32(eye), r.f32(eye + 8));
    const views = zoneViews(zt, cam, row);
    let viewsDiff = 0;
    for (let i = 0; i < Math.min(rt.length, views.length); i++) if ((rt[i].views & 1) !== views[i]) viewsDiff++;
    // (3) the draw list, from the RAM's objects (the culling logic alone)
    const defaultFar = r.f32(S('gDefaultFar'));
    const objs = ramObjects(r, defaultFar);
    // The game builds the draw lists before it draws the level (gfx_buildDrawLists runs in the frame's update), so
    // the view bits it reads are the RAM's at the end of the previous frame: with a still camera the same.
    const ramViews = Uint8Array.from(rt.map((n) => n.views & 1));
    const vis = objectVisibility(objs, cam, zt, ramViews, { zone: true, distance: true }, objs.map((o) => o.fade));
    let listDiff = 0;
    // DrawEntry.distance (u16) of view 0's draw list against the port's depth (view_testCylinderInView's cvt.w.s)
    const dl = r.u32(S('gViewDrawLists'));
    const dn = r.u16(S('gViewDrawCounts'));
    for (let k = 0; k < dn && k < 1024; k++) {
      const idx = r.u16(dl + k * 4);
      const dist = r.u16(dl + k * 4 + 2);
      // (a member listed with its group without a test of its own keeps a stale stack slot)
      if (!vis[idx] || vis[idx].depth === 0) continue;
      totals.depths++;
      if ((vis[idx].depth & 0xffff) !== dist) {
        totals.depthDiff++;
        if (verbose) console.log(`  ${id} object ${idx}: draw-list distance ${dist}, port ${vis[idx].depth}`);
      }
    }
    let zoneGame = 0;
    let zonePort = 0;
    const noZone = objectVisibility(objs, cam, zt, ramViews, { zone: false, distance: true }, objs.map((o) => o.fade));
    objs.forEach((o, i) => {
      const game = (o.viewFlags & 1) === 1;
      if (game !== vis[i].listed) {
        listDiff++;
        if (verbose) console.log(`  ${id} object ${i}: game ${game ? 'listed' : 'not listed'}, port ${vis[i].listed ? 'listed' : vis[i].reason} (flags ${o.effectFlags.toString(16)}, depth ${vis[i].depth}, dd ${o.drawDistance})`);
      }
      // zone-hidden: would be listed without the zone test
      if (noZone[i].listed && !game) zoneGame++;
      if (noZone[i].listed && !vis[i].listed) zonePort++;
    });
    // (4) the assembled scene against the RAM (placement and the load-time flags)
    let sceneDiff = Math.abs(scene.objects.length - objs.length);
    scene.objects.forEach((p, i) => {
      const o = objs[i];
      if (!o) return;
      if (p.pos[0] !== o.pos[0] || p.pos[2] !== o.pos[2] || p.effectFlags !== o.effectFlags || p.groupSize !== o.groupSize || p.cullRadiusXZ !== o.cullRadiusXZ || p.cullRadiusY !== o.cullRadiusY) {
        sceneDiff++;
        if (verbose) console.log(`  ${id} scene object ${i}: rom pos ${p.pos} fx ${p.effectFlags} g ${p.groupSize} r ${p.cullRadiusXZ}; ram pos ${o.pos} fx ${o.effectFlags} g ${o.groupSize} r ${o.cullRadiusXZ} state ${o.state}`);
      }
    });
    // (5) what the level view computes: the assembled scene's objects, its own view bits from the eye's row
    const viewVis = objectVisibility(scene.objects, cam, zt, zoneViews(zt, cam, rowFromEye), { zone: true, distance: true });
    let viewListDiff = 0;
    let runtime = 0;
    objs.forEach((o, i) => {
      const game = (o.viewFlags & 1) === 1;
      if (!scene.objects[i] || game === viewVis[i].listed) return;
      // an object a script activated, hid or moved since the level loaded
      const p = scene.objects[i];
      if (p.drawn !== o.drawn || p.pos[0] !== o.pos[0] || p.pos[2] !== o.pos[2]) runtime++;
      else {
        viewListDiff++;
        if (verbose) console.log(`  ${id} view object ${i}: game ${game ? 'listed' : 'not listed'}, view ${viewVis[i].listed ? 'listed' : viewVis[i].reason}`);
      }
    });
    const listedGame = objs.filter((o) => o.viewFlags & 1).length;
    const listedPort = vis.filter((v) => v.listed).length;
    const zoneFlag = objs.filter((o) => o.drawn && o.effectFlags & 0x100).length;
    rows.push([id, String(rt.length), String(treeDiff), String(row), String(rowFromEye), String(viewsDiff), String(objs.length), String(listedGame), String(listedPort), String(listDiff), String(zoneFlag), String(zoneGame), String(zonePort), String(sceneDiff), String(viewListDiff), String(runtime)]);
    totals.viewListDiff += viewListDiff;
    totals.runtime += runtime;
    totals.captures++;
    totals.listDiff += listDiff;
    totals.viewsDiff += viewsDiff;
    totals.objects += objs.length;
    totals.zoneGame += zoneGame;
    totals.zonePort += zonePort;
    // (6) the actors: actor_updateCulling's cullMask bit 0 and actor_selectLod's current_lod, from the RAM's actors
    actorRows.push([id, ...checkActors(r, cam, zt, ramViews, id)]);
  }
}

/** movement_obj (25 Actors of 0x32C bytes): the port's culling and LOD against cullMask bit 0 and current_lod. */
function checkActors(r: Ram, cam: ViewCamera, zt: ZoneTree, views: Uint8Array, id: string): string[] {
  const base = S('movement_obj');
  const eye = r.u32(S('camera_global_Cameras')) + 0x2f8;
  const ex0 = r.f32(eye), ey0 = r.f32(eye + 4), ez0 = r.f32(eye + 8);
  let n = 0, cullDiff = 0, lodN = 0, lodDiff = 0, culled = 0;
  for (let i = 0; i < 25; i++) {
    const a = base + i * 0x32c;
    const type = r.s32(a);
    const ct = r.u8(a + 4);
    if (type === 0 || ct === 0xff || r.u8(a + 5) === 7) continue;
    // actor_updateCulling returns early (cullMask |= 0xF) for these: not a test of the rules
    if (r.u8(a + 0x65) !== 0 || (r.u8(a + 0x101) & 1) || r.u8(a + 7) === 0 || (r.u8(a + 0x127) !== 0xff && i !== 0)) continue;
    const def = modelDef(ct);
    if (!def) continue;
    const scale: [number, number] = [r.f32(a + 0x14c), r.f32(a + 0x150)];
    const pos: [number, number, number] = [r.f32(a + 0x14), r.f32(a + 0x18), r.f32(a + 0x1c)];
    const near = def.cullDistance === 0 ? r.s16(a + 0xe4) : def.cullDistance === 1 ? 0 : def.cullDistance * scale[0];
    // the body cylinder's height offset: (bodyHeight + heightOffset) * scale_y
    const yOff = r.s16(a + 0xcc);
    const v = actorVisibility(
      { pos: [pos[0], pos[1] + yOff * scale[1], pos[2]], scale, bodyRadius: def.bodyRadius, bodyHeight: def.bodyHeight, cullDistance: r.u16(a + 0x10), nearCull: near, zoneCulled: (r.s32(a + 0xf8) & 0x800000) !== 0, player: i === 0 },
      cam, zt, views, { zone: true, distance: true },
    );
    const game = !(r.u8(a + 0x74) & 1);
    n++;
    if (!game) culled++;
    // a fade in progress (playerAlphas[0] between 0 and 255) is not the steady state the port gives
    const fading = r.u8(a + 0xb) !== 0 && r.u8(a + 0xb) !== 255;
    if (game !== v.drawn && !fading) {
      cullDiff++;
      if (verbose) console.log(`  ${id} actor ${i} type ${ct}: game ${game ? 'drawn' : 'culled'}, port ${v.drawn ? 'drawn' : v.reason} (depth ${v.depth}, cull ${r.u16(a + 0x10)}, alpha ${r.u8(a + 0xb)})`);
    }
    const lodCount = r.u8(a + 0x2c8);
    if (lodCount > 1 && r.u8(a + 0x1c9) === 0) {
      lodN++;
      const ids = r.u32(a + 0x2c4);
      const d = Math.hypot(ex0 - pos[0], ey0 - pos[1], ez0 - pos[2]);
      const lod = actorLod(d, lodCount, r.u8(ids) === 90, r.f32(a + 0x3c) >= 3);
      if (lod !== r.u8(a + 0x1c8)) {
        lodDiff++;
        if (verbose) console.log(`  ${id} actor ${i} type ${ct}: game lod ${r.u8(a + 0x1c8)}, port ${lod} (distance ${d.toFixed(0)}, speed ${r.f32(a + 0x3c).toFixed(2)})`);
      }
    }
  }
  totals.actors += n;
  totals.actorDiff += cullDiff;
  totals.lods += lodN;
  totals.lodDiff += lodDiff;
  return [String(n), String(culled), String(cullDiff), String(lodN), String(lodDiff)];
}

/** ModelDef (bank 0x11) fields actor_updateCulling reads. */
function modelDef(type: number): { bodyRadius: number; bodyHeight: number; cullDistance: number } | null {
  const a = ex.retailAsset([0x11, type]);
  if (!a) return null;
  const b = ex.unpacked(a);
  const o = readSections(b, 0, 2)[0].offset;
  const u16 = (k: number) => (b[o + k] << 8) | b[o + k + 1];
  return { bodyRadius: u16(0x0e), bodyHeight: (u16(0x10) << 16) >> 16, cullDistance: u16(0x3e) };
}
const aw = actorRows[0].map((_, k) => Math.max(...actorRows.map((r) => r[k].length)));
for (const r of actorRows) console.log(r.map((x, k) => x.padStart(aw[k])).join('  '));
console.log(`actors: ${totals.actors} tested, ${totals.actorDiff} culling differences; ${totals.lods} with LODs, ${totals.lodDiff} LOD differences\n`);
const w = rows[0].map((_, k) => Math.max(...rows.map((r) => r[k].length)));
for (const r of rows) console.log(r.map((x, k) => x.padStart(w[k])).join('  '));
console.log(`\n${totals.captures} captures, ${totals.objects} objects: ${totals.listDiff} draw-list differences, ${totals.depthDiff} of ${totals.depths} draw-list distances differ, ${totals.viewsDiff} view-bit differences; zone culling hides ${totals.zoneGame} (game) / ${totals.zonePort} (port); the view's own scene: ${totals.viewListDiff} differences (+${totals.runtime} objects changed by the game since load)`);
