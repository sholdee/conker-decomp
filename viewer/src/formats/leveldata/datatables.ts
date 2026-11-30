// Tables of the game's .data that the level data refers to:
//   gSkyTextureSets   (src/game/Env/Sky/sky.c)              LevelHeader.skyTextureSet -> five first texture ids
//   gLevelAssetLists  (src/game/Level/LevelModels/levelmodels.c) LevelHeader.assetList -> zero-terminated texture ids
//   gGroupedObjectDefaults (src/game/Level/ObjectTables/objecttables.c) per model id: the settings of grouped spawns
// US addresses come from the linker map (src/gen/symbols.us.ts); the other versions' addresses are recorded in
// core/versions.ts `symbols` (found with core/signature.ts and the shape searches below; test/versions.test.ts
// repeats the searches). Without a recorded address the tables are found by their shape.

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
  /** Where each table was read (VRAM), for the dev panel and test/versions.test.ts. */
  at: { gSkyTextureSets?: number; gLevelAssetLists?: number; gGroupedObjectDefaults?: number };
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

/**
 * Records in gGroupedObjectDefaults: 114 (one per model id below 0x72, include/conker/level.h) in US and EU. The
 * prototypes have fewer (ROM evidence, at the addresses in versions.ts, which findTable gives from the US table):
 *  - debug: 113. Records 0-112 equal the US records but one (95); the word after them starts f32 data (10000.0 =
 *    0x461C4000 at +4). (A shape search alone picks the address one record lower, because the zero word before the
 *    table passes as a record: every index would then be off by one.)
 *  - ECTS (prototype only): 104. Records 0-103 equal the US records but two (1, 95); record 104 on is the same f32
 *    data.
 */
export const groupedDefaultsCount = (ex: Explorer): number =>
  ex.version.id === 'ects' ? 104 : ex.version.id === 'debug' ? 113 : GROUPED_DEFAULTS_COUNT;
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
  const out: LevelDataTables = { source: '', at: {}, warnings: [] };
  const d = ex.game.data;
  if (!d) {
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
    out.source = ex.version.id === 'us' ? 'linker map' : 'versions.ts symbols';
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
    // ECTS has nine sets: its table goes on with two more pointers to arrays that lie before it, like the seven
    // (docs/formats/textures.md, "Load census of the prototypes"). Read the pointers that follow while they do.
    for (let s = SKY_SETS; skyAt + s * 4 + 4 <= d.length; s++) {
      const p = u32(d, skyAt + s * 4) - base;
      if (p < 0 || p + SKY_FACES * 4 > skyAt || (skyAt - p) % (SKY_FACES * 4)) break;
      const set = Array.from({ length: SKY_FACES }, (_, i) => u32(d, p + i * 4));
      if (!set.every(isTex)) break;
      sets.push(set);
    }
    if (sets.flat().every(isTex)) {
      out.skyTextureSets = sets;
      out.at.gSkyTextureSets = base + skyAt;
    } else out.warnings.push('gSkyTextureSets holds ids outside the texture pool');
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
  const listsAt = knownLists !== undefined && base !== undefined ? knownLists - base : 0;
  // US links levelmodels.c's .data first, so the table opens .data; without an address .data+0 is checked.
  if (base !== undefined) out.levelAssetLists = readLists(listsAt);
  if (out.levelAssetLists) out.at.gLevelAssetLists = base! + listsAt;
  // The ECTS LevelHeader has no assetList (structs.ts, layout 'ects'), and its .data does not open with the lists.
  if (!out.levelAssetLists && ex.version.id !== 'ects') out.warnings.push('gLevelAssetLists not found');

  const knownDefaults = ex.version.symbols.gGroupedObjectDefaults;
  const nDefaults = groupedDefaultsCount(ex);
  if (knownDefaults !== undefined && base !== undefined) {
    const at = knownDefaults - base;
    if (at >= 0 && at + nDefaults * GROUPED_DEFAULTS_SIZE <= d.length && groupedDefaultsShape(d, at, nDefaults))
    {
      out.groupedObjectDefaults = readGroupedDefaults(d, at, nDefaults);
      out.at.gGroupedObjectDefaults = knownDefaults;
    }
  } else {
    // No address: the table is the only run of records of its shape in .data/.rodata (word-aligned: the debug build
    // does not align it to 16 as US does).
    const hits: number[] = [];
    for (let at = 0; at + nDefaults * GROUPED_DEFAULTS_SIZE <= d.length; at += 4) if (groupedDefaultsShape(d, at, nDefaults)) hits.push(at);
    if (hits.length === 1) {
      out.groupedObjectDefaults = readGroupedDefaults(d, hits[0], nDefaults);
      if (base !== undefined) out.at.gGroupedObjectDefaults = base + hits[0];
    }
    else if (hits.length > 1) out.warnings.push(`gGroupedObjectDefaults: ${hits.length} candidates`);
  }
  if (!out.groupedObjectDefaults) out.warnings.push('gGroupedObjectDefaults not found');
  return out;
}

// src: include/conker/level.h:GroupedObjectDefaults; read by src/game/Level/LevelObjects/levelobjects.c:level_spawnObjects
function readGroupedDefaults(d: Uint8Array, at: number, count: number): GroupedObjectDefaults[] {
  const dv = new DataView(d.buffer, d.byteOffset, d.byteLength);
  return Array.from({ length: count }, (_, i) => {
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
 * Whether `count` GroupedObjectDefaults could start at `at`: hasShadow 0/1/2/0xFF, radii >= 0, object_status flags
 * below 0x40, state below 8, effectFlags below 0x200 (the values the US table holds), and most records with flags set.
 */
function groupedDefaultsShape(d: Uint8Array, at: number, count: number): boolean {
  let withFlags = 0;
  for (let i = 0; i < count; i++) {
    const o = at + i * GROUPED_DEFAULTS_SIZE;
    const hs = d[o];
    if (hs > 2 && hs !== 0xff) return false;
    if (d[o + 2] & 0x80 || d[o + 4] & 0x80) return false;
    if (d[o + 8] >= 0x40 || d[o + 9] >= 8 || d[o + 10] >= 2) return false;
    if (d[o + 8]) withFlags++;
  }
  return withFlags >= count / 2;
}

/** Texture ids of sky set `set`: face f covers tiles texList[f] + col * 12 + row (6 columns, 12 rows). */
export function skyFaceTextures(tables: LevelDataTables, set: number): number[][] | undefined {
  const first = tables.skyTextureSets?.[set];
  if (!first) return undefined;
  return first.map((t) => Array.from({ length: 72 }, (_, i) => t + i));
}
