// Where each piece of a level's data lives in the ROM tables, and loadLevelData(), which decodes all of them for
// one level. The level scene assembly consumes LevelData; the "level data" view builds the same thing UI side
// from the per-asset decodes (see View.tsx).
//
// The bank numbers below are retail (US/EU) bank numbers, what the C passes to rom_findPath. The debug and ECTS
// ROMs number their banks differently (versions.ts `banks`): asset ids are built through a BankMap.

import type { Explorer } from '../../core/explorer.ts';
import { LEVEL_ID } from '../../gen/names.ts';
import type { PvsBitmap, PvsCodes } from './pvs.ts';
import type { QuadTree } from './quadtree.ts';
import type { SkyData } from './sky.ts';
import type {
  AimPointDef,
  BoundCylinderSet,
  CamPose,
  EctsPlacement0,
  LevelHeader,
  ObjectSpawn,
  ObjGroup,
  ParticleResource,
  SpawnPoint,
  TriggerZone,
} from './structs.ts';

export const LEVEL_COUNT = 69;

/** Banks (root table indices) of the level data. */
export const BANK = {
  quadPvs: 0x05,
  objects: 0x0b,
  placement: 0x0c,
  sky: 0x0d,
  settings: 0x15,
} as const;

/**
 * The indices of a level's placement table (bank 0x0C), with the C that reads each one.
 * 0, 1 and 11 are empty in every retail and debug ROM and read by nothing; 7 is present in a few levels but no
 * code reads it (see docs/formats/leveldata.md). The ECTS prototype has index 0 in three levels (structs.ts
 * readEctsPlacement0).
 */
export const PLACEMENT = {
  ectsIndex0: 0, // ECTS only; no reader in the decomp
  groupedObjects: 2, // src/game/Level/LevelObjects/levelobjects.c:level_spawnObjects
  aimPoints: 3, // src/game/Aim/AimPoints/aimpoints.c:aim_loadPoints
  linkGroups: 4, // src/game/Player/LinkGroups/linkgroups.c:player_loadLinkGroups
  zones: 5, // src/game/Zone/ZoneBounds/zonebounds.c:zone_loadObjects
  spawnPoints: 6, // src/game/Player/SpawnLoad/spawnload.c:player_loadSpawnPoints
  unread7: 7, // no reader
  camPoses: 8, // src/game/Camera/CameraViews/cameraviews.c:camera_initViews
  cylinderSets: 9, // src/game/Collision/CylinderSets/cylindersets.c:collision_loadCylinderSets
  particleSlots: 10, // src/game/Sprite/LevelSpriteSetup/levelspritesetup.c:sprite_initParticleSlots
} as const;

export type PlacementKey = keyof typeof PLACEMENT;

/** Retail bank number -> this ROM's root-table index (the identity for US and EU). */
export type BankMap = (retail: number) => number;
const RETAIL: BankMap = (k) => k;

/** The bank map of a loaded ROM (versions.ts `banks`). */
export const bankMapOf = (ex: Explorer): BankMap => (k) => ex.bank(k) ?? k;

/**
 * The bank map of the ROM an asset comes from, for the UI side, which has no Explorer: the asset's own bank shift.
 * Right for the banks below 0x18 (every level data bank), which all move by the same amount in every version.
 */
export const bankMapFromAsset = (a: { path?: number[]; bank?: unknown }): BankMap => {
  const d = a.path && typeof a.bank === 'number' ? a.path[0] - a.bank : 0;
  return (k) => k + d;
};

/** Asset ids of every level data piece of level `level`. */
export function levelAssetIds(level: number, bank: BankMap = RETAIL) {
  const placement = Object.fromEntries(
    Object.entries(PLACEMENT).map(([k, i]) => [k, `t/${bank(BANK.placement)}/${level}/${i}`]),
  ) as Record<PlacementKey, string>;
  return {
    header: `t/${bank(BANK.settings)}/${level}/0`,
    tasks: `t/${bank(BANK.settings)}/${level}/1`,
    objects: `t/${bank(BANK.objects)}/${level}`,
    ...placement,
    pvs: `t/${bank(BANK.quadPvs)}/${level * 2}`,
    pvsCodes: `t/${bank(BANK.quadPvs)}/${level * 2 + 1}`,
    geometry: `t/${bank(0x04)}/${level}`,
  };
}

export const skyAssetId = (set: number, bank: BankMap = RETAIL): string => `t/${bank(BANK.sky)}/${set}`;

export const levelName = (level: number): string => LEVEL_ID[level] ?? `level ${level}`;

/** Everything the level scene assembly needs from the level data banks. Missing pieces are null or []. */
export interface LevelData {
  level: number;
  levelName: string;
  header: LevelHeader | null;
  taskIds: number[];
  /** Bank 0x0B (the "ungrouped" list) then bank 0x0C/2 (the grouped list), as level_spawnObjects concatenates them. */
  objects: ObjectSpawn[];
  groupedObjects: ObjectSpawn[];
  aimPoints: AimPointDef[];
  linkGroups: ObjGroup[];
  zones: TriggerZone[];
  spawnPoints: SpawnPoint[];
  unread7: AimPointDef[];
  /** ECTS only: placement index 0 (no reader in the decomp). */
  ectsIndex0: EctsPlacement0[];
  camPoses: CamPose[];
  cylinderSets: BoundCylinderSet[];
  particleSlots: ParticleResource[];
  sky: SkyData | null;
  /** The quadtree node bitmap and, when the level geometry is available, the rebuilt map-0 quadtree it indexes. */
  pvs: (PvsBitmap & { tree: QuadTree | null; treeError?: string }) | null;
  pvsCodes: PvsCodes | null;
  warnings: string[];
}

/** Decoded value of a level data asset (all the per-asset formats share this envelope). */
export interface LevelPart<K extends string = string, T = unknown> {
  part: K;
  level: number | null;
  levelName: string | null;
  items: T;
}

/** Decodes every level data piece of `level` (worker side). */
export async function loadLevelData(ex: Explorer, level: number): Promise<LevelData> {
  const ids = levelAssetIds(level, bankMapOf(ex));
  const warnings: string[] = [];
  const get = async <T>(id: string): Promise<T | null> => {
    if (!ex.asset(id)) return null;
    try {
      const d = await ex.decode(id);
      for (const w of d.warnings ?? []) warnings.push(`${id}: ${w}`);
      return (d.value as LevelPart<string, T>).items;
    } catch (e) {
      warnings.push(`${id}: ${(e as Error).message}`);
      return null;
    }
  };
  const header = await get<LevelHeader>(ids.header);
  const sky = header && header.skyMode === 4 ? await get<SkyData>(skyAssetId(header.skyTextureSet, bankMapOf(ex))) : null;
  return {
    level,
    levelName: levelName(level),
    header,
    taskIds: (await get<number[]>(ids.tasks)) ?? [],
    objects: (await get<ObjectSpawn[]>(ids.objects)) ?? [],
    groupedObjects: (await get<ObjectSpawn[]>(ids.groupedObjects)) ?? [],
    aimPoints: (await get<AimPointDef[]>(ids.aimPoints)) ?? [],
    linkGroups: (await get<ObjGroup[]>(ids.linkGroups)) ?? [],
    zones: (await get<TriggerZone[]>(ids.zones)) ?? [],
    spawnPoints: (await get<SpawnPoint[]>(ids.spawnPoints)) ?? [],
    unread7: (await get<AimPointDef[]>(ids.unread7)) ?? [],
    ectsIndex0: (await get<EctsPlacement0[]>(ids.ectsIndex0)) ?? [],
    camPoses: (await get<CamPose[]>(ids.camPoses)) ?? [],
    cylinderSets: (await get<BoundCylinderSet[]>(ids.cylinderSets)) ?? [],
    particleSlots: (await get<ParticleResource[]>(ids.particleSlots)) ?? [],
    sky,
    pvs: await get<PvsBitmap & { tree: QuadTree | null; treeError?: string }>(ids.pvs),
    pvsCodes: await get<PvsCodes>(ids.pvsCodes),
    warnings,
  };
}
