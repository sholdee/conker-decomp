// Level data formats: the inputs of the level scene assembly.
//   bank 0x15  level settings: LevelHeader (entry L/0) and the level's task ids (entry L/1)
//   bank 0x0B  object spawns (ObjectSpawn), one file per level
//   bank 0x0C  per-level placement table: grouped object spawns, aim points, link groups, trigger zones, spawn
//              points, camera poses, cylinder sets, particle slot resources (and the unread index 7)
//   bank 0x0D  textured sky data, per sky texture set
//   bank 0x05  the quadtree node bitmap of each level and its Huffman code table
// The layouts are in structs.ts / pvs.ts / sky.ts; docs/formats/leveldata.md describes them.

import type { Asset, Decoded, ExportFile } from '../../core/asset.ts';
import type { Explorer } from '../../core/explorer.ts';
import type { Exporter, FormatModule } from '../../core/format.ts';
import { prettyEnum } from '../../core/banks.ts';
import { u16 } from '../../core/bytes.ts';
import { levelDataTables } from './datatables.ts';
import { BANK, bankMapOf, LEVEL_COUNT, levelAssetIds, levelName, loadLevelData, PLACEMENT, skyAssetId, type LevelPart } from './level.ts';
import { decodePvs, readPvsCodes } from './pvs.ts';
import { levelQuadTree, type QuadTree } from './quadtree.ts';
import { readSkyData } from './sky.ts';
import {
  newParts,
  readAimPointDefs,
  readCamPoses,
  readCylinderSets,
  readEctsPlacement0,
  readLevelHeader,
  readObjectSpawns,
  readObjGroups,
  readParticleResources,
  readSpawnPoints,
  readTriggerZones,
  spawnsSetStateBit2,
  taskCountOffset,
  type LevelHeaderLayout,
  type Parts,
} from './structs.ts';

/**
 * A link and whether its target may be absent by design (`optional`: the level pieces a level does not have, such as
 * a header's link to a placement table the level lacks). A missing required target is a warning, not a dropped link.
 */
export type Links = { id: string; rel: string; optional?: boolean }[];

/** Each piece's link builder, by format id (for unfilteredLinks). */
const LINK_SPECS = new Map<string, PieceSpec<never>>();

/** The links of a decoded level data asset before missing targets are dropped (tests check them). */
export async function unfilteredLinks(ex: Explorer, id: string): Promise<Links> {
  const a = ex.asset(id);
  const spec = a && LINK_SPECS.get(a.format);
  if (!a || !spec?.links) return [];
  const v = (await ex.decode(a)).value as LevelPart<string, never>;
  return spec.links(v.items, v.level, ex);
}

/** An asset's table path with the retail bank number in front (what the C passes to rom_findPath). */
function retailPath(a: Asset): number[] | undefined {
  return a.path && typeof a.bank === 'number' ? [a.bank, ...a.path.slice(1)] : undefined;
}

/** The LevelHeader layout of each version (structs.ts LevelHeaderLayout; the prototypes' from ROM evidence). */
export const headerLayout = (ex: Explorer): LevelHeaderLayout => (ex.version.id === 'debug' ? 'debug' : ex.version.id === 'ects' ? 'ects' : 'retail');

/** A level data piece: which asset path it claims, how to read it, and what it links to. */
interface PieceSpec<T> {
  id: string;
  label: string;
  /** Short name for the asset label ('Trigger zones'). */
  title: string;
  src: string;
  /** Claims the asset by its retail table path. */
  claims(path: number[]): boolean;
  read(b: Uint8Array, p: Parts, asset: Asset, ex: Explorer): T;
  links?(value: T, level: number | null, ex: Explorer): Links;
}

/** The level a piece belongs to (null for sky sets). */
function levelOf(path: number[]): number | null {
  if (path[0] === BANK.quadPvs) return path[1] >> 1;
  if (path[0] === BANK.sky) return null;
  return path[1];
}

const has = (ex: Explorer, id: string) => ex.asset(id) !== undefined;

function piece<T>(spec: PieceSpec<T>): FormatModule<LevelPart<string, T>> {
  LINK_SPECS.set(spec.id, spec as unknown as PieceSpec<never>);
  const all: Exporter<LevelPart<string, T>>[] = [
    {
      id: 'json',
      label: 'This table (JSON)',
      run: (v, a) => [json(`${a.id.replace(/\//g, '_')}_${spec.id}.json`, v)],
    },
    {
      id: 'level-json',
      label: 'Whole level data (JSON)',
      run: async (v, a, ex) => {
        if (v.level === null) return [json(`${a.id.replace(/\//g, '_')}_${spec.id}.json`, v)];
        return [json(`level_${v.level}_${levelName(v.level)}.json`, await loadLevelData(ex, v.level))];
      },
    },
  ];
  // Sky sets belong to no level.
  const exporters = spec.claims([BANK.sky, 0]) ? all.slice(0, 1) : all;
  return {
    id: spec.id,
    label: spec.label,
    category: 'levels',
    match: (a) => {
      const p = retailPath(a);
      return !!p && spec.claims(p);
    },
    describe: (a) => {
      const lvl = levelOf(retailPath(a)!);
      const where = lvl === null ? `set ${a.path![1]}` : prettyEnum(levelName(lvl));
      return { label: `${spec.title} · ${where}` };
    },
    decode(bytes, asset, ex): Decoded<LevelPart<string, T>> {
      const p = newParts();
      const level = levelOf(retailPath(asset)!);
      const items = spec.read(bytes, p, asset, ex);
      const links = resolveLinks(spec.links?.(items, level, ex), ex, p);
      return {
        value: { part: spec.id, level, levelName: level === null ? null : levelName(level), items },
        covered: p.covered,
        padding: p.padding,
        warnings: p.warnings.length ? p.warnings : undefined,
        links,
      };
    },
    exporters,
  };
}

/**
 * Deduplicates links and drops the ones whose target is absent: silently when the link is optional, with a warning
 * otherwise (test/leveldata.test.ts lists the known cases).
 */
function resolveLinks(links: Links | undefined, ex: Explorer, p: Parts): { id: string; rel: string }[] | undefined {
  if (!links) return undefined;
  // A target is required when any of its links is (the level geometry is optional as context, required by a spawn).
  const required = new Set(links.filter((l) => !l.optional).map((l) => l.id));
  const out: { id: string; rel: string }[] = [];
  const seen = new Set<string>();
  for (const l of links) {
    if (seen.has(l.id)) continue;
    seen.add(l.id);
    if (has(ex, l.id)) out.push({ id: l.id, rel: l.rel });
    else if (required.has(l.id)) {
      const rel = links.find((m) => m.id === l.id && !m.optional)!.rel;
      p.warnings.push(`links to ${l.id} (${rel}), which this ROM does not have`);
    }
  }
  return out;
}

const json = (name: string, v: unknown): ExportFile => ({
  name,
  mime: 'application/json',
  data: JSON.stringify(v, (_, x) => (x instanceof Uint8Array ? Array.from(x) : x), 1),
});

/** Links every level piece shares: the level's header and geometry (for navigation: optional). */
const levelLinks = (level: number | null, ex: Explorer): Links =>
  level === null
    ? []
    : [
        { id: levelAssetIds(level, bankMapOf(ex)).header, rel: 'level header', optional: true },
        { id: levelAssetIds(level, bankMapOf(ex)).geometry, rel: 'level geometry', optional: true },
      ];

const isPlacement = (i: number) => (path: number[]) => path.length === 3 && path[0] === BANK.placement && path[1] < LEVEL_COUNT && path[2] === i;

const spawnLinks = (list: ReturnType<typeof readObjectSpawns>, level: number | null, ex: Explorer): Links => {
  const out: Links = [];
  const seen = new Set<string>();
  for (const s of list) {
    // src: src/game/Level/LevelObjects/levelobjects.c:level_spawnObjects (rom_loadPathTable(.., 2, 3, modelId)
    // for displayList NULL; gLevelModels[modelId] of the level otherwise)
    const id = s.modelSource === 'object' ? `t/${ex.bank(0x03)}/${s.modelId}` : level !== null ? `t/${ex.bank(0x04)}/${level}` : '';
    if (id && !seen.has(id)) {
      seen.add(id);
      out.push({ id, rel: s.modelSource === 'object' ? `object model ${s.modelId}` : 'level models' });
    }
  }
  return [...levelLinks(level, ex), ...out];
};

export const levelHeader = piece({
  id: 'levelheader',
  label: 'Level header',
  title: 'Level header',
  src: 'src/game/Collision/QuadTree/quadtree.c:collision_loadMapSettings',
  claims: (path) => path.length === 3 && path[0] === BANK.settings && path[2] === 0,
  read: (b, p, _a, ex) => readLevelHeader(b, p, headerLayout(ex)),
  links: (h, level, ex) => {
    const out: Links = [];
    if (level !== null) {
      const ids = levelAssetIds(level, bankMapOf(ex));
      // A level has the pieces it uses: none of these is required by the header itself.
      out.push(
        { id: ids.geometry, rel: 'level geometry', optional: true },
        { id: ids.tasks, rel: 'task list', optional: true },
        { id: ids.objects, rel: 'object spawns', optional: true },
      );
      for (const [k, id] of Object.entries(ids)) if (k in PLACEMENT) out.push({ id, rel: k, optional: true });
      out.push({ id: ids.pvs, rel: 'quadtree node bitmap', optional: true });
    }
    // src: src/game/Collision/MapBackground/mapbackground.c:collision_initMapBackground (skyMode 4 loads 0xD/skyTextureSet)
    if (h.skyMode === 4) out.push({ id: skyAssetId(h.skyTextureSet, bankMapOf(ex)), rel: 'sky data' });
    // src: src/game/Level/LevelModels/levelmodels.c:level_loadModels (gLevelAssetLists[assetList] texture ids)
    const list = h.assetList ? levelDataTables(ex).levelAssetLists?.[h.assetList] : undefined;
    for (const t of list ?? []) out.push({ id: `tex/${t}`, rel: 'preloaded texture (gLevelAssetLists)' });
    return out;
  },
});

export const levelTasks = piece({
  id: 'leveltasks',
  label: 'Level task list',
  title: 'Level tasks',
  src: 'src/game/Script/TaskSet/taskset.c:script_loadLevelTasks',
  claims: (path) => path.length === 3 && path[0] === BANK.settings && path[2] === 1,
  // src: include/structs.h:LevelSettingsAsset.idList (gLevelTaskIds, LevelHeader.taskCount u16 entries)
  read: (b, p, a, ex) => {
    const ids: number[] = [];
    for (let o = 0; o + 2 <= b.length; o += 2) ids.push(u16(b, o));
    p.covered.push({ start: 0, end: ids.length * 2 });
    if (b.length & 1) p.warnings.push('odd length');
    const hdr = ex.retailAsset([BANK.settings, a.path![1], 0]);
    if (hdr) {
      const count = ex.unpacked(hdr)[taskCountOffset(headerLayout(ex))];
      if (count !== ids.length) p.warnings.push(`LevelHeader.taskCount is ${count}, the list holds ${ids.length}`);
    }
    return ids;
  },
  // src: src/game/Script/TaskSet/taskset.c:script_loadTask (rom_loadPath(.., 2, 20, id))
  links: (ids, level, ex) => [...levelLinks(level, ex), ...ids.map((id) => ({ id: `t/${ex.bank(0x14)}/${id}`, rel: `task ${id}` }))],
});

export const objectSpawns = piece({
  id: 'objectspawns',
  label: 'Object spawns',
  title: 'Object spawns',
  src: 'src/game/Level/LevelObjects/levelobjects.c:level_spawnObjects',
  claims: (path) => (path.length === 2 && path[0] === BANK.objects && path[1] < LEVEL_COUNT) || isPlacement(PLACEMENT.groupedObjects)(path),
  read: (b, p, a, ex) => {
    if (a.bank === BANK.objects) return readObjectSpawns(b, p, 'ObjectSpawn');
    // src: src/game/Level/LevelObjects/levelobjects.c:level_spawnObjects (the grouped list follows the level's bank
    // 0x0B list: gGroupedObjectDefaults, and setStateBit2 carried over from it)
    const ungrouped = ex.retailAsset([BANK.objects, a.path![1]]);
    return readObjectSpawns(b, p, 'grouped ObjectSpawn', {
      defaults: levelDataTables(ex).groupedObjectDefaults,
      stateBit2: ungrouped ? spawnsSetStateBit2(ex.unpacked(ungrouped)) : false,
    });
  },
  links: spawnLinks,
});

export const aimPoints = piece({
  id: 'aimpoints',
  label: 'Aim points',
  title: 'Aim points',
  src: 'src/game/Aim/AimPoints/aimpoints.c:aim_loadPoints',
  claims: isPlacement(PLACEMENT.aimPoints),
  read: (b, p) => readAimPointDefs(b, p),
  links: (_, level, ex) => levelLinks(level, ex),
});

export const unread7 = piece({
  id: 'placement7',
  label: 'Unread placement record (index 7)',
  title: 'Unread record 7',
  src: 'src/game/Aim/AimPoints/aimpoints.c:aim_loadPoints',
  claims: isPlacement(PLACEMENT.unread7),
  // No code reads index 7 (no rom_load* call passes it): never read, padding. Its records have the AimPointDef shape (four
  // floats, a fifth, a zero word), so they are shown as such, and counted as padding.
  read: (b, p) => {
    const q = newParts();
    const v = readAimPointDefs(b, q, 'index 7 record');
    p.padding.push(...q.covered);
    p.warnings.push(...q.warnings);
    return v;
  },
  links: (_, level, ex) => levelLinks(level, ex),
});

export const ectsPlacement0 = piece({
  id: 'placement0',
  label: 'Placement record (index 0, ECTS prototype)',
  title: 'Placement 0 (ECTS)',
  src: 'prototype only: no C reads bank 0x0C index 0 (structs.ts readEctsPlacement0)',
  claims: isPlacement(PLACEMENT.ectsIndex0),
  read: (b, p) => readEctsPlacement0(b, p),
  links: (_, level, ex) => levelLinks(level, ex),
});

export const linkGroups = piece({
  id: 'linkgroups',
  label: 'Link groups',
  title: 'Link groups',
  src: 'src/game/Player/LinkGroups/linkgroups.c:player_loadLinkGroups',
  claims: isPlacement(PLACEMENT.linkGroups),
  read: (b, p) => readObjGroups(b, p),
  // Required only when a member of that kind refers to the table.
  links: (groups, level, ex) => {
    if (level === null) return [];
    const kinds = new Set(groups.flatMap((g) => g.members.map((m) => m.kind)));
    return [
      ...levelLinks(level, ex),
      { id: levelAssetIds(level, bankMapOf(ex)).groupedObjects, rel: 'grouped objects', optional: !kinds.has(2) },
      { id: levelAssetIds(level, bankMapOf(ex)).aimPoints, rel: 'aim points', optional: !kinds.has(3) },
    ];
  },
});

export const zones = piece({
  id: 'zones',
  label: 'Trigger zones',
  title: 'Trigger zones',
  src: 'src/game/Zone/ZoneBounds/zonebounds.c:zone_loadObjects',
  claims: isPlacement(PLACEMENT.zones),
  read: (b, p) => readTriggerZones(b, p),
  links: (_, level, ex) => levelLinks(level, ex),
});

export const spawnPoints = piece({
  id: 'spawnpoints',
  label: 'Spawn points',
  title: 'Spawn points',
  src: 'src/game/Player/SpawnLoad/spawnload.c:player_loadSpawnPoints',
  claims: isPlacement(PLACEMENT.spawnPoints),
  read: (b, p, _a, ex) => readSpawnPoints(b, p, ex.version.id === 'ects' ? 'ects' : 'retail'),
  links: (_, level, ex) => levelLinks(level, ex),
});

export const camPoses = piece({
  id: 'camposes',
  label: 'Camera poses',
  title: 'Camera poses',
  src: 'src/game/Camera/CameraViews/cameraviews.c:camera_initViews',
  claims: isPlacement(PLACEMENT.camPoses),
  read: (b, p) => readCamPoses(b, p),
  links: (_, level, ex) => levelLinks(level, ex),
});

export const cylinderSets = piece({
  id: 'cylindersets',
  label: 'Cylinder sets',
  title: 'Cylinder sets',
  src: 'src/game/Collision/CylinderSets/cylindersets.c:collision_loadCylinderSets',
  claims: isPlacement(PLACEMENT.cylinderSets),
  read: (b, p) => readCylinderSets(b, p),
  links: (_, level, ex) => levelLinks(level, ex),
});

export const particleSlots = piece({
  id: 'particleslots',
  label: 'Particle slot resources',
  title: 'Particle slots',
  src: 'src/game/Sprite/LevelSpriteSetup/levelspritesetup.c:sprite_initParticleSlots',
  claims: isPlacement(PLACEMENT.particleSlots),
  read: (b, p) => readParticleResources(b, p),
  // src: src/game/Sprite/LevelSpriteSetup/levelspritesetup.c:sprite_loadParticleTextures (rom_findPath(.., 2, 0, id))
  links: (slots, level, ex) => [
    ...levelLinks(level, ex),
    ...[...new Set(slots.filter((s) => s.id !== 0xff).map((s) => s.id))].map((id) => ({ id: `t/${ex.bank(0x00)}/${id}`, rel: `particle texture ${id}` })),
  ],
});

export const skyData = piece({
  id: 'skydata',
  label: 'Sky data',
  title: 'Sky tiles',
  src: 'src/game/Env/Sky/sky.c:env_drawSkybox',
  claims: (path) => path.length === 2 && path[0] === BANK.sky,
  read: (b, p, a, ex) => {
    const t = levelDataTables(ex);
    for (const w of t.warnings) if (w.startsWith('gSky')) p.warnings.push(w);
    return readSkyData(b, a.path![1], t, p);
  },
  links: (sky) => sky.faces.flat(2).filter((t) => t.texture !== null).map((t) => ({ id: `tex/${t.texture}`, rel: `face ${t.face} col ${t.col} row ${t.row} (${t.formatName})` })),
});

export const quadPvs = piece({
  id: 'quadpvs',
  label: 'Quadtree node bitmap',
  title: 'Quadtree node bitmap',
  src: 'src/game/Collision/QuadTree/quadtree.c:collision_loadQuadNodeBitmap',
  claims: (path) => path.length === 2 && path[0] === BANK.quadPvs && (path[1] & 1) === 0,
  read: (b, p, a, ex) => {
    const codes = ex.retailAsset([BANK.quadPvs, a.path![1] + 1]);
    if (!codes) throw new Error('the code table (next entry) is missing');
    // The leaf and node counts come from the stream (authoritative). The quadtree rebuilt from the level geometry is
    // an optional extra (it reads another format's bank): when it fails or disagrees it is left out, with the reason
    // in treeError, so the bank 0x05 decode never depends on it. On every local ROM it matches (test/leveldata.test.ts).
    const m = decodePvs(b, ex.unpacked(codes), p);
    let tree: QuadTree | null = null;
    let treeError: string | undefined;
    try {
      tree = levelQuadTree(ex, a.path![1] >> 1);
    } catch (e) {
      treeError = `quadtree rebuild failed: ${(e as Error).message}`;
    }
    if (tree && (tree.cells.length !== m.leafCount || tree.nodes.length !== m.nodeCount)) {
      treeError = `rebuilt quadtree has ${tree.cells.length} leaves and ${tree.nodes.length} nodes, the bitmap ${m.leafCount} rows of ${m.nodeCount}`;
      tree = null;
    }
    return treeError ? { ...m, tree, treeError } : { ...m, tree };
  },
  links: (_, level, ex) => (level === null ? [] : [...levelLinks(level, ex), { id: levelAssetIds(level, bankMapOf(ex)).pvsCodes, rel: 'code table' }]),
});

export const quadPvsCodes = piece({
  id: 'quadpvscodes',
  label: 'Quadtree bitmap code table',
  title: 'Quadtree bitmap codes',
  src: 'src/game/Zone/CodeTree/codetree.s:zone_buildCodeTree',
  claims: (path) => path.length === 2 && path[0] === BANK.quadPvs && (path[1] & 1) === 1,
  read: (b, p) => readPvsCodes(b, p),
  links: (_, level, ex) => (level === null ? [] : [...levelLinks(level, ex), { id: levelAssetIds(level, bankMapOf(ex)).pvs, rel: 'bitmap' }]),
});

export const LEVELDATA_FORMATS: FormatModule[] = [
  levelHeader,
  levelTasks,
  objectSpawns,
  aimPoints,
  unread7,
  ectsPlacement0,
  linkGroups,
  zones,
  spawnPoints,
  camPoses,
  cylinderSets,
  particleSlots,
  skyData,
  quadPvs,
  quadPvsCodes,
] as FormatModule[];

export { bankMapFromAsset, bankMapOf, loadLevelData, levelAssetIds, skyAssetId } from './level.ts';
export type { LevelData } from './level.ts';
