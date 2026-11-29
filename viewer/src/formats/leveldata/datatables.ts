// Tables of the game's .data that the level data refers to:
//   gSkyTextureSets   (src/game/Env/Sky/sky.c)              LevelHeader.skyTextureSet -> five first texture ids
//   gLevelAssetLists  (src/game/Level/LevelModels/levelmodels.c) LevelHeader.assetList -> zero-terminated texture ids
//   gGroupedObjectDefaults (src/game/Level/ObjectTables/objecttables.c) per model id: the settings of grouped spawns
// US addresses come from the linker map (src/gen/symbols.us.ts). Other versions have no map: the tables are found
// by their shape, which also gives the .data VRAM base when the version has none (EU, debug).

import { u32 } from '../../core/bytes.ts';
import type { Explorer } from '../../core/explorer.ts';

export interface LevelDataTables {
  /** gSkyTextureSets[set][face]: the first texture id of each face's 6x12 tiles. */
  skyTextureSets?: number[][];
  /** gLevelAssetLists[list]: texture ids (list 0 is NULL). */
  levelAssetLists?: (number[] | null)[];
  /** gGroupedObjectDefaults[modelId] (include/conker/level.h:GroupedObjectDefaults). */
  groupedObjectDefaults?: GroupedObjectDefaults[];
  /** How the tables were found, for the dev panel. */
  source: string;
  warnings: string[];
}

/** struct GroupedObjectDefaults (include/conker/level.h, size 0xC). */
export interface GroupedObjectDefaults {
  hasShadow: number;
  shadowSize: number;
  cullRadiusY: number;
  cullRadiusXZ: number;
  drawDistance: number;
  flags: number;
  state: number;
  effectFlags: number;
}

export const GROUPED_DEFAULTS_COUNT = 114;
const GROUPED_DEFAULTS_SIZE = 0xc;

const SKY_SETS = 7;
const SKY_FACES = 5;

const cache = new WeakMap<Explorer, LevelDataTables>();

/** The .data tables for this ROM (cached per Explorer). Never throws: missing tables come back undefined. */
export function levelDataTables(ex: Explorer): LevelDataTables {
  const hit = cache.get(ex);
  if (hit) return hit;
  const t = locate(ex);
  cache.set(ex, t);
  return t;
}

function locate(ex: Explorer): LevelDataTables {
  const out: LevelDataTables = { source: '', warnings: [] };
  const d = ex.game.data;
  if (!d || ex.version.id === 'ects') {
    // ECTS stores code and data flat; its .data split is not mapped yet.
    out.source = 'no .data for this version';
    return out;
  }
  const nTex = ex.version.texturePool.count;
  const isTex = (v: number) => v > 0 && v < nTex;
  let base = ex.game.dataVram ?? ex.version.dataVram;
  const known = ex.version.symbols.gSkyTextureSets;
  let skyAt = -1;
  if (known !== undefined && base !== undefined) {
    skyAt = known - base;
    out.source = 'linker map';
  } else {
    // src: src/game/Env/Sky/sky.c:gSkyTextureSets - seven pointers to the seven s32[5] arrays defined right
    // before it. Find a word run whose pointers all land 20-byte-aligned in the 140 bytes before it.
    for (let at = SKY_SETS * SKY_FACES * 4; at + SKY_SETS * 4 <= d.length; at += 4) {
      const ptrs = Array.from({ length: SKY_SETS }, (_, i) => u32(d, at + i * 4));
      const lo = Math.min(...ptrs);
      const first = at - SKY_SETS * SKY_FACES * 4;
      const vb = lo - first;
      if ((vb & 0xff000000) >>> 0 !== 0x80000000) continue;
      const rel = ptrs.map((p) => p - vb - first);
      if (new Set(rel).size !== SKY_SETS || rel.some((r) => r < 0 || r >= SKY_SETS * SKY_FACES * 4 || r % 20)) continue;
      let good = true;
      for (let i = 0; i < SKY_SETS * SKY_FACES && good; i++) good = isTex(u32(d, first + i * 4));
      if (!good) continue;
      skyAt = at;
      base ??= vb;
      out.source = `signature search (.data VRAM 0x${(base >>> 0).toString(16)})`;
      break;
    }
  }
  if (skyAt >= 0 && base !== undefined) {
    const sets: number[][] = [];
    for (let s = 0; s < SKY_SETS; s++) {
      const p = u32(d, skyAt + s * 4) - base;
      sets.push(Array.from({ length: SKY_FACES }, (_, i) => u32(d, p + i * 4)));
    }
    if (sets.flat().every(isTex)) out.skyTextureSets = sets;
    else out.warnings.push('gSkyTextureSets holds ids outside the texture pool');
  } else out.warnings.push('gSkyTextureSets not found');

  // src: src/game/Level/LevelModels/levelmodels.c:gLevelAssetLists = { NULL, lists... }, read by level_loadModels
  const readLists = (at: number): (number[] | null)[] | undefined => {
    if (base === undefined || u32(d, at) !== 0) return undefined;
    const lists: (number[] | null)[] = [null];
    for (let i = 1; i < 5; i++) {
      const p = u32(d, at + i * 4) - base;
      if (p < 0 || p >= d.length || p % 4) return undefined;
      const ids: number[] = [];
      for (let q = p; q + 4 <= d.length; q += 4) {
        const v = u32(d, q);
        if (v === 0) break;
        if (!isTex(v) || ids.length > 64) return undefined;
        ids.push(v);
      }
      if (!ids.length) return undefined;
      lists.push(ids);
    }
    return lists;
  };
  const knownLists = ex.version.symbols.gLevelAssetLists;
  if (knownLists !== undefined && base !== undefined) out.levelAssetLists = readLists(knownLists - base);
  // US links levelmodels.c's .data first, so the table opens .data; other versions are checked at the same place.
  else if (base !== undefined) out.levelAssetLists = readLists(0);
  if (!out.levelAssetLists) out.warnings.push('gLevelAssetLists not found');

  const knownDefaults = ex.version.symbols.gGroupedObjectDefaults;
  if (knownDefaults !== undefined && base !== undefined) {
    const at = knownDefaults - base;
    if (at >= 0 && at + GROUPED_DEFAULTS_COUNT * GROUPED_DEFAULTS_SIZE <= d.length && groupedDefaultsShape(d, at))
      out.groupedObjectDefaults = readGroupedDefaults(d, at);
  } else {
    // No map: the table is the only run of 114 records of its shape in .data/.rodata (word-aligned: the debug build
    // does not align it to 16 as US does).
    const hits: number[] = [];
    for (let at = 0; at + GROUPED_DEFAULTS_COUNT * GROUPED_DEFAULTS_SIZE <= d.length; at += 4) if (groupedDefaultsShape(d, at)) hits.push(at);
    if (hits.length === 1) out.groupedObjectDefaults = readGroupedDefaults(d, hits[0]);
    else if (hits.length > 1) out.warnings.push(`gGroupedObjectDefaults: ${hits.length} candidates`);
  }
  if (!out.groupedObjectDefaults) out.warnings.push('gGroupedObjectDefaults not found');
  return out;
}

// src: include/conker/level.h:GroupedObjectDefaults; read by src/game/Level/LevelObjects/levelobjects.c:level_spawnObjects
function readGroupedDefaults(d: Uint8Array, at: number): GroupedObjectDefaults[] {
  const dv = new DataView(d.buffer, d.byteOffset, d.byteLength);
  return Array.from({ length: GROUPED_DEFAULTS_COUNT }, (_, i) => {
    const o = at + i * GROUPED_DEFAULTS_SIZE;
    return {
      hasShadow: d[o],
      shadowSize: d[o + 1],
      cullRadiusY: dv.getInt16(o + 2),
      cullRadiusXZ: dv.getInt16(o + 4),
      drawDistance: dv.getUint16(o + 6),
      flags: d[o + 8],
      state: d[o + 9],
      effectFlags: dv.getUint16(o + 10),
    };
  });
}

/**
 * Whether 114 GroupedObjectDefaults could start at `at`: hasShadow 0/1/2/0xFF, radii >= 0, object_status flags below
 * 0x40, state below 8, effectFlags below 0x200 (the values the US table holds), and most records with flags set.
 */
function groupedDefaultsShape(d: Uint8Array, at: number): boolean {
  let withFlags = 0;
  for (let i = 0; i < GROUPED_DEFAULTS_COUNT; i++) {
    const o = at + i * GROUPED_DEFAULTS_SIZE;
    const hs = d[o];
    if (hs > 2 && hs !== 0xff) return false;
    if (d[o + 2] & 0x80 || d[o + 4] & 0x80) return false;
    if (d[o + 8] >= 0x40 || d[o + 9] >= 8 || d[o + 10] >= 2) return false;
    if (d[o + 8]) withFlags++;
  }
  return withFlags >= GROUPED_DEFAULTS_COUNT / 2;
}

/** Texture ids of sky set `set`: face f covers tiles texList[f] + col * 12 + row (6 columns, 12 rows). */
export function skyFaceTextures(tables: LevelDataTables, set: number): number[][] | undefined {
  const first = tables.skyTextureSets?.[set];
  if (!first) return undefined;
  return first.map((t) => Array.from({ length: 72 }, (_, i) => t + i));
}
