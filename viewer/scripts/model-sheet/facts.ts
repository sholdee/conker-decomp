// Facts about character models (bank 01) for the model review sheet (scripts/model-sheet.ts). Pure: it reads the
// Explorer's decoded assets and this repo's C sources, and returns plain values. Nothing here is written to the repo.
//
// The facts, and where each one comes from:
// - geometry: the model's decode (src/formats/model/index.ts): triangles of the drawn parts, bones, textures.
// - the head close-up: the bone matrix that most of the face-slot vertices (eye segments 6, 7, swap segments 10,
//   11) are loaded under, else the bounds of the face-slot materials. Not ModelDef.headBone (bank 11), the matrix
//   that actor_updateHeadTurn turns (src: src/game/Actor/ActorMotion/actormotion.c): it is 0 in most models, and
//   where it is set (0x29, 0x3D, 0x40, 0x44) its matrix holds the torso, not the face.
// - animation: bank 0F [model_getAnimGroupLeader(id)] (src: src/game/Model/ModelLoad/modelload.c:model_loadAnimTable)
//   and the clips of bank 02 [player_getBaseCharacterType(id)] (src: src/game/Player/SpawnPoint/spawnpoint.c).
// - usage: SpawnRecord.type of the base spawn tables (src: src/debugger/Level/BaseSpawns/basespawns.c) and of bank
//   0E, which level_loadSpawnTable puts after them (src: src/game/Level/SpawnTable/spawntable.c); cutscene tracks of
//   type 2, whose targetId is an Actor.unique_id (src: src/game/Cutscene/Sequence/sequence.c, collision_findObjectById
//   in src/game/Collision/Spawn/spawn.c), matched to those records' SpawnRecord.unique_id (LEVEL_GENERIC_CUTSCENES
//   only to the base table: it plays in any level); and the C lines that test the id, directly or through a local
//   copy of the type.

import { readdirSync, readFileSync, statSync } from 'node:fs';
import { join, relative } from 'node:path';
import type { Explorer } from '../../src/core/explorer.ts';
import { CHARACTER_TYPE, LEVEL_ID } from '../../src/gen/names.ts';
import type { DlResult } from '../../src/n64/dl.ts';
import type { DecodedModel } from '../../src/formats/model/common.ts';
import type { ModelDefValue, DefField } from '../../src/formats/modeldef/index.ts';
import type { SpawnRecordsValue } from '../../src/formats/spawn/index.ts';
import { readSpawnRecord, SPAWN_RECORD_SIZE, type SpawnRecord } from '../../src/formats/spawn/decode.ts';
import { MODEL_ANIM_GROUPS } from '../../src/formats/anim/index.ts';
import { looksLikeSeqFile, parseSeqFile } from '../../src/formats/cutscene/seqfile.ts';
import { parseVersionMacros, perVersionOpaque, VERSION_IDS } from '../versioncond.ts';

export type Vec3 = [number, number, number];
export interface Sphere {
  center: Vec3;
  radius: number;
}

/** Number of model ids (gModelDefs; include/structs.h: "187 models"). */
export const MODEL_COUNT = 187;

export const hex2 = (n: number) => '0x' + n.toString(16).toUpperCase().padStart(2, '0');
/** The enum name, or the number as the C writes an unnamed id. */
export const modelName = (id: number) => CHARACTER_TYPE[id] ?? `model ${hex2(id)}`;
export const levelName = (id: number) => LEVEL_ID[id] ?? `level ${id}`;

/** The model ids that have no CharacterType name and a model file in bank 01. */
export function unnamedModelIds(ex: Explorer): number[] {
  const out: number[] = [];
  for (let id = 0; id < MODEL_COUNT; id++) if (!CHARACTER_TYPE[id] && ex.retailAsset([0x01, id])) out.push(id);
  return out;
}

// ---- geometry ---------------------------------------------------------------------------------------------------

/** Bounds of the vertices that `keep` accepts, as three.js Box3.getBoundingSphere gives them (box centre, half diagonal). */
function boundsOf(mesh: DlResult, keepGroup: (part: number, material: number) => boolean, keepVertex: (v: number) => boolean = () => true): Sphere | undefined {
  const min: Vec3 = [Infinity, Infinity, Infinity];
  const max: Vec3 = [-Infinity, -Infinity, -Infinity];
  let any = false;
  for (const g of mesh.groups) {
    if (!keepGroup(g.part, g.material)) continue;
    for (const v of g.indices) {
      if (!keepVertex(v)) continue;
      any = true;
      for (let k = 0; k < 3; k++) {
        const x = mesh.positions[v * 3 + k];
        if (x < min[k]) min[k] = x;
        if (x > max[k]) max[k] = x;
      }
    }
  }
  if (!any) return undefined;
  const center: Vec3 = [(min[0] + max[0]) / 2, (min[1] + max[1]) / 2, (min[2] + max[2]) / 2];
  const radius = Math.hypot(max[0] - min[0], max[1] - min[1], max[2] - min[2]) / 2;
  return { center, radius };
}

/** Materials that sample one of the face slots: eye textures (segments 6, 7) or swap textures (10, 11). */
function faceMaterials(mesh: DlResult): { eye: Set<number>; swap: Set<number> } {
  const eye = new Set<number>();
  const swap = new Set<number>();
  mesh.materials.forEach((m, i) => {
    for (const t of m.tiles) {
      const img = t.image >= 0 ? mesh.images[t.image] : undefined;
      if (img?.ref.kind !== 'slot') continue;
      // src: src/game/Actor/ObjectUpdate/objectupdate.c:actor_bindSwapTextures (segments 6, 7, 10, 11)
      if (img.ref.id === 6 || img.ref.id === 7) eye.add(i);
      if (img.ref.id === 10 || img.ref.id === 11) swap.add(i);
    }
  });
  return { eye, swap };
}

// ---- per-model summary (all ids, for the comparisons) -----------------------------------------------------------

export interface ModelSummary {
  id: number;
  asset: string;
  /** Pool texture ids the model can draw: its texture table, its display lists and its runtime slots. */
  textures: number[];
  vertices: number;
  triangles: number;
  bones: number;
  /** The bone records without their float noise: equal keys mean the same skeleton. */
  skeletonKey: string;
}

export interface ModelFacts extends ModelSummary {
  hex: string;
  name?: string;
  shadowTriangles: number;
  parts: number;
  tableTextures: number;
  /** Uses of the face slots by the display lists. */
  eyeSlots: boolean;
  swapSlots: boolean;
  /** What the default view shows (the parts that are not hidden: the shadow parts are). */
  bounds: Sphere;
  /**
   * The head, for the close-up: the vertices of the bone matrix that most face-slot vertices are loaded under (when
   * that matrix is a part of the model, not most of it), else the face-slot materials. Not ModelDef.headBone.
   */
  head?: Sphere & { source: string };
  def?: { asset: string; headBone: number; fields: DefField[]; expressions: number };
  anim: {
    leader: number;
    table?: string;
    entries?: number;
    base: number;
    clipBank?: string;
    clips: number;
  };
  sounds?: { asset: string; entries: number };
  shares: { id: number; name: string; shared: number; otherTextures: number }[];
  /** The pool textures that the first model of `shares` also uses. */
  sharedWithBest: number[];
  sameSkeleton: number[];
  sameTextures: number[];
  spawns: { level: number; level_name: string; asset: string; count: number; uniqueIds: number[] }[];
  /** Records of the base spawn tables (basespawns.c) with this type, and the levels that load that table. */
  base: { table: 'common' | 'wmp'; uniqueIds: number[]; levels: number[] }[];
  cutscenes: ({ level_name: string; asset: string } & CutsceneUse)[];
  /** LEVEL_GENERIC_CUTSCENES tracks that match only a record of that level: host-level dependent, not usage. */
  generic: ({ level_name: string; asset: string } & CutsceneUse)[];
  cRefs: CRef[];
  groups: string[];
  warnings: string[];
}

export interface CRef {
  file: string;
  line: number;
  func?: string;
  kind: 'test' | 'case' | 'table';
  text: string;
}

const texIds = (links: { id: string }[] | undefined): number[] => {
  const s = new Set<number>();
  for (const l of links ?? []) if (/^tex\/\d+$/.test(l.id)) s.add(Number(l.id.slice(4)));
  return [...s].sort((a, b) => a - b);
};

async function decodeModel(ex: Explorer, id: number) {
  const a = ex.retailAsset([0x01, id]);
  if (!a || a.format !== 'model') return undefined;
  const d = await ex.decode(a);
  return { asset: a.id, d, v: d.value as DecodedModel };
}

export async function summarize(ex: Explorer, id: number): Promise<ModelSummary | undefined> {
  const m = await decodeModel(ex, id);
  if (!m) return undefined;
  const { v } = m;
  const tableIds = v.textures.map((t) => t.id).filter((t) => ex.asset(`tex/${t}`));
  const textures = [...new Set([...texIds(m.d.links), ...tableIds])].sort((a, b) => a - b);
  const shown = new Set(v.parts.filter((p) => !p.hidden).map((p) => p.index));
  let triangles = 0;
  for (const g of v.mesh.groups) if (shown.has(g.part)) triangles += g.indices.length / 3;
  const r = (x: number) => Math.round(x * 10) / 10;
  const skeletonKey = v.bones.map((b) => `${b.parent},${b.matrix},${b.channel},${b.offset.map(r).join(',')}`).join(';');
  return { id, asset: m.asset, textures, vertices: v.mesh.vertexCount, triangles, bones: v.bones.length, skeletonKey };
}

// ---- usage ------------------------------------------------------------------------------------------------------

/** src: spawntable.c:level_loadSpawnTable: the levels that take the WMP base table (D_1A34E0 .. compressed_ROM_START). */
const WMP_BASE_LEVEL_NAMES = [
  'LEVEL_WMP_HEIST', 'LEVEL_WMP_TANK', 'LEVEL_WMP_BEACH', 'LEVEL_WMP_MAIN_WAR', 'LEVEL_WMP_BEACH_WAR',
  'LEVEL_WMP_VOLCANO_RACE', 'LEVEL_WMP_TUNNELS', 'LEVEL_WMP_RAPTOR',
];
export const WMP_BASE_LEVELS = new Set(
  WMP_BASE_LEVEL_NAMES.map((n) => {
    const e = Object.entries(LEVEL_ID).find(([, v]) => v === n);
    if (!e) throw new Error(`enum LevelId has no ${n}`);
    return Number(e[0]);
  }),
);
/** src: killrespawn.c:actor_startSpawnCutscene, cutscenecmd.c: cutscene_start(LEVEL_GENERIC_CUTSCENES, ...) in any level. */
export const GENERIC_CUTSCENE_LEVEL = Number(Object.entries(LEVEL_ID).find(([, v]) => v === 'LEVEL_GENERIC_CUTSCENES')?.[0] ?? -1);

export interface BaseSpawnTables {
  /** ROM offset of the common table (D_1A33F0 in US); the WMP table follows it. */
  rom: number;
  /** The base records of most levels (5). */
  common: SpawnRecord[];
  /** The base records of the 8 WMP levels (16). */
  wmp: SpawnRecord[];
}

const BASE_COMMON = 5;
const BASE_WMP = 16;
/** The unique_ids of the two tables in ROM order: 1..5, then 1..16 (basespawns.c). */
const baseUidsAt = (b: Uint8Array, o: number) => {
  if (o < 0 || o + (BASE_COMMON + BASE_WMP) * SPAWN_RECORD_SIZE > b.length) return false;
  for (let i = 0; i < BASE_COMMON + BASE_WMP; i++) {
    const want = i < BASE_COMMON ? i + 1 : i - BASE_COMMON + 1;
    if (b[o + i * SPAWN_RECORD_SIZE + 0x28] !== want) return false;
  }
  return true;
};

/**
 * The two base spawn tables, read from the ROM. src: src/debugger/Level/BaseSpawns/basespawns.c (gBaseSpawnRecords,
 * D_16004A58), read by spawntable.c:level_loadSpawnTable with rom_read(D_1A33F0 or D_1A34E0). In all four local ROMs
 * they are the last 0x3F0 bytes before the compressed assets (the end of the debugger range); else the debugger
 * range is searched for their unique_id run.
 */
export function baseSpawnTables(ex: Explorer): BaseSpawnTables | undefined {
  const b = ex.rom;
  const d = ex.version.debugger;
  let o = d.end - (BASE_COMMON + BASE_WMP) * SPAWN_RECORD_SIZE;
  if (!baseUidsAt(b, o)) {
    o = -1;
    for (let p = d.start; p < d.end; p += 4) if (baseUidsAt(b, p)) {
      o = p;
      break;
    }
  }
  if (o < 0) return undefined;
  const read = (first: number, n: number) => Array.from({ length: n }, (_, i) => readSpawnRecord(b, o + (first + i) * SPAWN_RECORD_SIZE, i));
  return { rom: o, common: read(0, BASE_COMMON), wmp: read(BASE_COMMON, BASE_WMP) };
}

export interface Usage {
  /** model id -> level -> the level's own spawn records (bank 0E) */
  spawns: Map<number, Map<number, { asset: string; count: number; uniqueIds: number[] }>>;
  /** model id -> the base-table records of that type (type 0, the player placeholders, left out) */
  base: Map<number, { table: 'common' | 'wmp'; uniqueIds: number[]; levels: number[] }[]>;
  /** model id -> cutscene asset -> tracks resolved through the base table or the level's records */
  cutscenes: Map<number, Map<string, CutsceneUse>>;
  /**
   * model id -> cutscene asset -> tracks of LEVEL_GENERIC_CUTSCENES that match only a record of that level. These
   * cutscenes play in whatever level is loaded, so the match is host-level dependent; not counted as usage.
   */
  generic: Map<number, Map<string, CutsceneUse>>;
  /** Type-2 tracks whose targetId matched no record. */
  unresolvedTracks: number;
  /** Type-2 tracks that match a type-0 base record (a player placeholder: the type is the player's at run time). */
  playerTracks: number;
  /** Where the base tables were found (undefined: not found, only the level records are used). */
  baseRom?: number;
}

export interface CutsceneUse {
  level: number;
  cutscene: number;
  tracks: number[];
  /** The targetId (unique_id) of each track, and whether it matched a base record. */
  targetIds: number[];
  viaBase: boolean[];
}

/** unique_id -> the model ids of the base records and of the level's own records with that id */
type UidMap = Map<number, { base: Set<number>; own: Set<number> }>;
const addUid = (u: UidMap, uid: number, type: number, base: boolean) => {
  const e = u.get(uid) ?? u.set(uid, { base: new Set(), own: new Set() }).get(uid)!;
  (base ? e.base : e.own).add(type);
};

/** Spawn records by model id (the base tables and each level's own), and the type-2 cutscene tracks resolved through them. */
export async function collectUsage(ex: Explorer): Promise<Usage> {
  const spawns: Usage['spawns'] = new Map();
  const base: Usage['base'] = new Map();
  const cutscenes: Usage['cutscenes'] = new Map();
  const generic: Usage['generic'] = new Map();
  const tables = baseSpawnTables(ex);
  // src: spawntable.c:level_loadSpawnTable: gSpawnRecords = the base table, then the level's records.
  const baseUids = (table: SpawnRecord[]) => {
    const u: UidMap = new Map();
    for (const r of table) if (r.type !== 0xff && r.unique_id) addUid(u, r.unique_id, r.type, true);
    return u;
  };
  const commonUids: UidMap = tables ? baseUids(tables.common) : new Map();
  const wmpUids: UidMap = tables ? baseUids(tables.wmp) : new Map();
  /** level -> unique_id -> model ids (base records first) */
  const byUid = new Map<number, UidMap>();
  /** level -> unique_id -> model ids of the level's own records */
  const ownUid = new Map<number, UidMap>();
  const baseUse = new Map<string, { type: number; table: 'common' | 'wmp'; uniqueIds: number[]; levels: number[] }>();
  const bank0e = ex.retailNode([0x0e]);
  for (const n of bank0e?.children ?? []) {
    const level = n.path[1];
    const a = ex.retailAsset([0x0e, level]);
    if (!a || a.format !== 'spawnrecords') continue;
    const v = (await ex.decode(a)).value as SpawnRecordsValue;
    const wmp = WMP_BASE_LEVELS.has(level);
    const u: UidMap = new Map([...(wmp ? wmpUids : commonUids)].map(([k, e]) => [k, { base: e.base, own: new Set<number>() }]));
    byUid.set(level, u);
    const own: UidMap = new Map();
    ownUid.set(level, own);
    if (tables) {
      // Base records count as usage, but not type 0: those are the player slots, which level_loadSpawnTable fills
      // from player_getStat (the type is the player's).
      const t = wmp ? 'wmp' : 'common';
      for (const r of wmp ? tables.wmp : tables.common) {
        if (r.type === 0 || r.type === 0xff) continue;
        const k = `${t}:${r.type}`;
        const e = baseUse.get(k) ?? baseUse.set(k, { type: r.type, table: t, uniqueIds: [], levels: [] }).get(k)!;
        if (!e.uniqueIds.includes(r.unique_id)) e.uniqueIds.push(r.unique_id);
        e.levels.push(level);
      }
    }
    for (const r of v.records) {
      if (r.type === 0xff) continue;
      const lv = spawns.get(r.type) ?? spawns.set(r.type, new Map()).get(r.type)!;
      const e = lv.get(level) ?? lv.set(level, { asset: a.id, count: 0, uniqueIds: [] }).get(level)!;
      e.count++;
      if (r.unique_id) {
        e.uniqueIds.push(r.unique_id);
        addUid(u, r.unique_id, r.type, false);
        addUid(own, r.unique_id, r.type, false);
      }
    }
  }
  for (const e of baseUse.values()) (base.get(e.type) ?? base.set(e.type, []).get(e.type)!).push({ table: e.table, uniqueIds: e.uniqueIds, levels: e.levels });

  let unresolvedTracks = 0;
  let playerTracks = 0;
  const bank06 = ex.retailNode([0x06]);
  const put = (into: Usage['cutscenes'], ty: number, asset: string, level: number, cutscene: number, track: number, uid: number, viaBase: boolean) => {
    const m = into.get(ty) ?? into.set(ty, new Map()).get(ty)!;
    const e = m.get(asset) ?? m.set(asset, { level, cutscene, tracks: [], targetIds: [], viaBase: [] }).get(asset)!;
    e.tracks.push(track);
    e.targetIds.push(uid);
    e.viaBase.push(viaBase);
  };
  for (const lv of bank06?.children ?? []) {
    for (const c of lv.children ?? []) {
      const a = ex.retailAsset([0x06, c.path[1], c.path[2]]);
      if (!a || a.format !== 'cutscene') continue;
      let infos;
      try {
        const b = ex.unpacked(a);
        if (!looksLikeSeqFile(b)) continue;
        infos = parseSeqFile(b).file.infos;
      } catch {
        continue;
      }
      const level = c.path[1];
      const isGeneric = level === GENERIC_CUTSCENE_LEVEL;
      infos.forEach((t, track) => {
        // src: sequence.c: a type-2 track drives collision_findObjectById(targetId), an Actor.unique_id
        if (t.type !== 2 || !t.targetId) return;
        // A generic cutscene plays inside the loaded level (killrespawn.c:actor_startSpawnCutscene): only the base
        // records are certain; level 37's own records are one possible host.
        const hit = isGeneric ? commonUids.get(t.targetId) : byUid.get(level)?.get(t.targetId);
        if (hit && (hit.base.size || hit.own.size)) {
          // A type-0 base record is a player slot: its type is the player's at run time.
          const fromBase = [...hit.base].filter((ty) => ty !== 0);
          if (!fromBase.length && !hit.own.size) {
            playerTracks++;
            return;
          }
          for (const ty of fromBase) put(cutscenes, ty, a.id, level, c.path[2], track, t.targetId, true);
          for (const ty of hit.own) put(cutscenes, ty, a.id, level, c.path[2], track, t.targetId, false);
          return;
        }
        const maybe = isGeneric ? ownUid.get(level)?.get(t.targetId) : undefined;
        if (maybe?.own.size) {
          for (const ty of maybe.own) put(generic, ty, a.id, level, c.path[2], track, t.targetId, false);
          return;
        }
        unresolvedTracks++;
      });
    }
  }
  return { spawns, base, cutscenes, generic, unresolvedTracks, playerTracks, baseRom: tables?.rom };
}

// ---- the C ------------------------------------------------------------------------------------------------------

const walk = (dir: string): string[] =>
  readdirSync(dir).flatMap((n) => {
    const p = join(dir, n);
    return statSync(p).isDirectory() ? walk(p) : /\.[ch]$/.test(n) ? [p] : [];
  });

/** The code of each line: comments and string contents removed. */
function codeLines(lines: string[]): string[] {
  let inComment = false;
  return lines.map((line) => {
    let code = line;
    if (inComment) {
      const e = code.indexOf('*/');
      if (e < 0) return '';
      code = code.slice(e + 2);
      inComment = false;
    }
    code = code.replace(/\/\*.*?\*\//g, '').replace(/\/\/.*$/, '').replace(/"(?:[^"\\]|\\.)*"/g, '""');
    const open = code.indexOf('/*');
    if (open >= 0) {
      code = code.slice(0, open);
      inComment = true;
    }
    return code;
  });
}

/** Walks the lines with the brace depth and the function each line is in (`func` is set from its header line). */
function eachLine(code: string[], fn: (i: number, line: string, ctx: { depth: number; func?: string; fi: number }) => void, onBrace?: (open: boolean, depth: number) => void) {
  let depth = 0;
  let func: string | undefined;
  let fi = -1;
  code.forEach((line, i) => {
    if (depth === 0) {
      const f = /^[A-Za-z_][\w\s*]*?\b(\w+)\s*\([^;=]*$/.exec(line);
      if (f && !/^(static\s+)?(const\s+)?(typedef|struct|enum|extern)\b/.test(line)) {
        func = f[1];
        fi = i;
      }
    }
    fn(i, line, { depth, func, fi: func ? fi : -1 });
    for (const ch of line) {
      if (ch === '{') {
        depth++;
        onBrace?.(true, depth);
      } else if (ch === '}') {
        onBrace?.(false, depth);
        depth = Math.max(0, depth - 1);
        if (depth === 0) func = undefined;
      }
    }
  });
}

const TYPE_FIELDS = 'character_type|baseCharacterType|[cC]haracterType|charType|modelIds?\\[[^\\]]*\\]|modelId';
const escRe = (s: string) => s.replace(/[.*+?^${}()|[\]\\]/g, '\\$&');

/**
 * The names that hold a character type inside each function (by the line of its header):
 * - locals assigned from a type field: `id = obj->character_type;`, `u8 id = movement_obj[i].character_type;`;
 * - names compared with a named model (`id == MODEL_BEEHIVE`): the same variable then holds a type;
 * - the `id` parameter of the model_* functions of modelload.c (model_load(s32 id, ...), model_saveTexCoords(s32 id):
 *   all of them take a model id, src: src/game/Model/ModelLoad/modelload.c).
 * Flow-insensitive: a name counts in the whole function.
 */
function typeAliases(code: string[]): Map<number, Set<string>> {
  const out = new Map<number, Set<string>>();
  const assign = /(?<![\w.>])(\w+)\s*=\s*[\w>.[\]-]*\b(?:character_type|baseCharacterType)\s*;/g;
  const cmpNamed = /(?<![\w.>])(\w+)\s*(?:==|!=)\s*MODEL_[A-Z]/g;
  const cmpNamedR = /\bMODEL_\w+\s*(?:==|!=)\s*(\w+)\b(?!\s*(?:[(.[]|->))/g;
  eachLine(code, (i, line, { depth, func, fi }) => {
    if (fi < 0) return;
    const set = out.get(fi) ?? out.set(fi, new Set()).get(fi)!;
    if (depth === 0 && i === fi && func?.startsWith('model_') && /\(\s*(?:s32|u32|s16|u16|u8|s8|int)\s+id\b/.test(line)) set.add('id');
    for (const re of [assign, cmpNamed, cmpNamedR]) for (const m of line.matchAll(re)) if (!/^(MODEL_|0[xX]|\d)/.test(m[1])) set.add(m[1]);
  });
  return out;
}

/**
 * The C lines that name a model id by its number: comparisons with a character type (`character_type == 0x1B`, or a
 * local that holds one: `id = obj->character_type; if (id == 0x48)`), `case` labels of a switch on one (a switch on
 * such a name, or one with a `case MODEL_...` label), and rows of tables that also list named models (MODEL_ ...).
 * A heuristic: it reads the text, not the code. Each file is read once per version, as that version's compiler sees
 * it (scripts/versioncond.ts): an `#if VERSION` whose branches each open a block closed by one shared `}` would
 * otherwise count two opening braces, and every later function would seem to be inside the first one. A
 * conditional that is not a version test is left out (its lines read as empty). `root` is conker/src.
 */
export function scanC(root: string, ids: number[]): Map<number, CRef[]> {
  const out = new Map<number, CRef[]>(ids.map((i) => [i, []]));
  const want = new Set(ids);
  const macros = parseVersionMacros(readFileSync(join(root, '../include/version.h'), 'utf8'));
  for (const file of walk(root)) {
    const src = readFileSync(file, 'utf8');
    const lines = src.split('\n');
    const rel = relative(join(root, '..'), file);
    const { texts } = perVersionOpaque(src, macros, rel);
    for (const v of VERSION_IDS) scanText(codeLines(texts[v].split('\n')), lines, rel, want, out);
  }
  for (const list of out.values()) list.sort((a, b) => a.file.localeCompare(b.file) || a.line - b.line);
  return out;
}

/** scanC for one version's text of one file: `code` is its code lines, `lines` the file's own lines (for the quotes). */
function scanText(code: string[], lines: string[], rel: string, want: Set<number>, out: Map<number, CRef[]>) {
  const lit = (s: string) => (s.startsWith('0x') || s.startsWith('0X') ? parseInt(s, 16) : Number(s));
  const NUM = '(0[xX][0-9a-fA-F]+|\\d+)';
  const aliases = typeAliases(code);
  const reCache = new Map<number, { cmp: RegExp; cmpR: RegExp; expr: RegExp }>();
  const res = (fi: number) => {
    let r = reCache.get(fi);
    if (!r) {
      const names = [...(aliases.get(fi) ?? [])].map(escRe);
      const local = names.length ? `|(?<![\\w.>])(?:${names.join('|')})(?![\\w(\\[])` : '';
      const lhs = `(?:${TYPE_FIELDS}${local})`;
      r = {
        cmp: new RegExp(`${lhs}\\s*(?:==|!=)\\s*${NUM}\\b`, 'g'),
        cmpR: new RegExp(`(?<![\\w.])${NUM}\\s*(?:==|!=)\\s*${lhs}`, 'g'),
        // A switch on a type field anywhere in the expression, or on a name that holds a type (optionally cast).
        expr: new RegExp(`(?:character_type|baseCharacterType|[cC]haracterType|charType|modelId|modelType)${names.length ? `|^\\s*(?:\\(\\s*\\w+\\s*\\)\\s*)?(?:${names.join('|')})\\s*$` : ''}`),
      };
      reCache.set(fi, r);
    }
    return r;
  };
  /** The open switch bodies: their depth, whether the switch is on a type, and their numeric case labels. */
  const switches: { depth: number; onType: boolean; named: boolean; cases: { id: number; i: number; func?: string }[] }[] = [];
  let pendingSwitch: boolean | undefined;
  const add = (id: number, kind: CRef['kind'], i: number, func: string | undefined) => {
    if (!want.has(id)) return;
    const list = out.get(id)!;
    if (!list.some((r) => r.file === rel && r.line === i + 1)) list.push({ file: rel, line: i + 1, func, kind, text: lines[i].trim().slice(0, 240) });
  };
  eachLine(
    code,
    (i, line, { depth, func, fi }) => {
      const r = res(fi);
      const inFunc = depth > 0 ? func : undefined;
      let compared = false;
      for (const re of [r.cmp, r.cmpR])
        for (const m of line.matchAll(re)) {
          compared = true;
          add(lit(m[1]), 'test', i, inFunc);
        }
      const sw = switches[switches.length - 1];
      if (sw) {
        if (/\bcase\s+MODEL_\w+\s*:/.test(line)) sw.named = true;
        for (const m of line.matchAll(/\bcase\s+(0[xX][0-9a-fA-F]+|\d+)\s*:/g)) sw.cases.push({ id: lit(m[1]), i, func: inFunc });
      }
      // A row of a model-id table: a top-level initializer that also names models.
      if (!compared && depth <= 1 && !func && /MODEL_[A-Z]/.test(line)) {
        for (const m of line.matchAll(/(?<![\w.])(0[xX][0-9a-fA-F]{1,2})\b/g)) add(lit(m[1]), 'table', i, undefined);
      }
      const s = /\bswitch\s*\((.*)\)/.exec(line);
      if (s) pendingSwitch = r.expr.test(s[1]);
    },
    (open, depth) => {
      if (open) {
        if (pendingSwitch !== undefined) {
          switches.push({ depth, onType: pendingSwitch, named: false, cases: [] });
          pendingSwitch = undefined;
        }
      } else if (switches[switches.length - 1]?.depth === depth) {
        const sw = switches.pop()!;
        if (sw.onType || sw.named) for (const c of sw.cases) add(c.id, 'case', c.i, c.func);
      }
    },
  );
}

// ---- everything for one model -----------------------------------------------------------------------------------

// src: src/game/Player/SpawnPoint/spawnpoint.c:gCharacterTypeGroups (rows gCharacterTypeGroupConker .. gCharacterTypeGroupWasp)
const CHARACTER_TYPE_GROUP_NAMES: (string | number)[][] = [
  ['MODEL_CONKER', 'MODEL_CONKER_LOD1', 'MODEL_CONKER_LOD2', 'MODEL_CONKER_LOD3', 'MODEL_CONKER_LOD4',
    'MODEL_WEASEL_PATTERNED_SHIRT', 'MODEL_TEDIZ_VARIANT_2', 'MODEL_SHC_SOLDIER_VARIANT', 'MODEL_CONKER_MECH_SUIT',
    'MODEL_UGA_BUGA_RED_TUNIC', 'MODEL_UGA_BUGA_SUNGLASSES', 'MODEL_CONKER_MATRIX_OUTFIT',
    'MODEL_WEASEL_BLACK_HELMET_AND_UNIFORM', 'MODEL_VILLAGER_BROWN_HAT', 'MODEL_VILLAGER_STRIPED_BONNET',
    'MODEL_ZOMBIE_DARK_SUIT', 'MODEL_ZOMBIE_PURPLE_DRESS', 'MODEL_SHC_SERGEANT_VARIANT',
    'MODEL_TEDIZ_BROAD_SHOULDERED_VARIANT', 'MODEL_GREGG_THE_GRIM_REAPER_HOODED', 'MODEL_GREGG_THE_GRIM_REAPER_WITHOUT_ROBE'],
  ['MODEL_TEDIZ', 'MODEL_TEDIZ_AMMUNITION_BELT', 'MODEL_TEDIZ_VARIANT_1', 'MODEL_TEDIZ_VARIANT_3', 'MODEL_TEDIZ_DOCTOR'],
  ['MODEL_FIRE_IMP', 'MODEL_EXTINGUISHED_FIRE_IMP'],
  ['MODEL_BAT_BROWN', 'MODEL_CONKER_BAT', 'MODEL_ENEMY_BAT'],
  ['MODEL_ROCKMAN', 'MODEL_ROCKMAN_BOW_TIE'],
  ['MODEL_RAPTOR', 'MODEL_RAPTOR_RED'],
  ['MODEL_WASP', 'MODEL_WASP_WAYNE', 'MODEL_LARGE_WASP', 'MODEL_THIN_WASP'],
];
const BY_NAME = new Map(Object.entries(CHARACTER_TYPE).map(([v, n]) => [n, Number(v)]));
/** The rows of gCharacterTypeGroups as ids (an enum name the header lost would throw: the C would not build). */
export const CHARACTER_TYPE_GROUPS: number[][] = CHARACTER_TYPE_GROUP_NAMES.map((g) =>
  g.map((n) => {
    if (typeof n === 'number') return n;
    const v = BY_NAME.get(n);
    if (v === undefined) throw new Error(`enum CharacterType has no ${n}`);
    return v;
  }),
);

/** src: spawnpoint.c:player_getBaseCharacterType: the first id of the gCharacterTypeGroups row that holds `id`. */
export const baseCharacterType = (id: number) => CHARACTER_TYPE_GROUPS.find((g) => g.includes(id))?.[0] ?? id;

/** Anim and character-type group rows of the C that hold the id. */
function groupRows(id: number): string[] {
  const out: string[] = [];
  MODEL_ANIM_GROUPS.forEach((g, i) => {
    if (g.includes(id)) out.push(`gModelAnimGroups[${i}] (modelload.c), leader ${modelName(g[0])}`);
  });
  CHARACTER_TYPE_GROUPS.forEach((g, i) => {
    if (g.includes(id)) out.push(`gCharacterTypeGroups[${i}] (spawnpoint.c), base ${modelName(g[0])}`);
  });
  return out;
}

export async function modelFacts(
  ex: Explorer,
  id: number,
  ctx: { summaries: Map<number, ModelSummary>; usage: Usage; cRefs: Map<number, CRef[]> },
): Promise<ModelFacts | undefined> {
  const m = await decodeModel(ex, id);
  const sum = ctx.summaries.get(id);
  if (!m || !sum) return undefined;
  const { v } = m;
  const warnings = [...(m.d.warnings ?? [])];
  const shown = new Set(v.parts.filter((p) => !p.hidden).map((p) => p.index));
  const shadowTriangles = v.parts.filter((p) => p.hidden).reduce((s, p) => s + p.triangles, 0);
  const bounds = boundsOf(v.mesh, (p) => shown.has(p)) ?? { center: [0, 0, 0], radius: 1 };
  const face = faceMaterials(v.mesh);

  // The model definition (bank 11).
  let def: ModelFacts['def'];
  const da = ex.retailAsset([0x11, id]);
  if (da?.format === 'modeldef') {
    const dv = (await ex.decode(da)).value as ModelDefValue;
    const hb = dv.fields.find((f) => f.name === 'headBone');
    def = { asset: da.id, headBone: Number(hb?.value ?? 0), fields: dv.fields, expressions: dv.expressions.length };
  }

  // The head: the vertices loaded under the head bone's matrix, when the face slots are used.
  let head: ModelFacts['head'];
  if (face.eye.size || face.swap.size) {
    const faceMats = new Set([...face.eye, ...face.swap]);
    const faceB = boundsOf(v.mesh, (p, mat) => shown.has(p) && faceMats.has(mat));
    // The matrix most of the face-slot vertices are loaded under. Not ModelDef.headBone: it is 0 in most models,
    // and where it is set (0x29, 0x3D, 0x40, 0x44: 1) its matrix holds the torso, not the face.
    const count = new Map<number, number>();
    for (const g of v.mesh.groups) {
      if (!shown.has(g.part) || !faceMats.has(g.material)) continue;
      for (const x of g.indices) count.set(v.mesh.matrixIds[x], (count.get(v.mesh.matrixIds[x]) ?? 0) + 1);
    }
    const hb = [...count].filter(([m]) => m >= 0).sort((a, b) => b[1] - a[1])[0]?.[0] ?? -1;
    const source = `the bone matrix of the face-slot vertices (matrix ${hb})`;
    const headB = hb >= 0 ? boundsOf(v.mesh, (p) => shown.has(p), (x) => v.mesh.matrixIds[x] === hb) : undefined;
    // A head matrix that is a part of the model (not most of it, not a speck) wins; else frame the face materials.
    if (headB && headB.radius < bounds.radius * 0.8 && headB.radius > bounds.radius * 0.05) head = { ...headB, radius: headB.radius * 1.15, source };
    else if (faceB) head = { center: faceB.center, radius: Math.min(Math.max(faceB.radius * 1.6, bounds.radius * 0.12), bounds.radius * 0.6), source: 'the face-slot materials' };
  }

  // Animation (banks 0F and 02).
  const leader = MODEL_ANIM_GROUPS.find((g) => g.includes(id))?.[0] ?? id;
  const anim: ModelFacts['anim'] = { leader, base: id, clips: 0 };
  const ta = ex.retailAsset([0x0f, leader]);
  if (ta?.format === 'anim-table') {
    anim.table = ta.id;
    try {
      const tv = (await ex.decode(ta)).value as { table: { entries: unknown[] } };
      anim.entries = tv.table.entries.length;
    } catch (e) {
      warnings.push(`anim table: ${(e as Error).message}`);
    }
  }
  // Actors read their clips from bank 02 [baseCharacterType] (docs/formats/anim.md).
  anim.base = baseCharacterType(id);
  const cb = ex.retailNode([0x02, anim.base]);
  if (cb?.isTable) {
    anim.clipBank = `t/${cb.path.join('/')}`;
    anim.clips = Math.floor((cb.children ?? []).filter((c) => !c.empty).length / 2);
  }

  const sa = ex.retailAsset([0x12, id]);
  let sounds: ModelFacts['sounds'];
  if (sa) sounds = { asset: sa.id, entries: Math.floor(ex.unpacked(sa).length / 4) };

  // Texture sharing and equal skeletons.
  const mine = new Set(sum.textures);
  const shares: ModelFacts['shares'] = [];
  const sameSkeleton: number[] = [];
  const sameTextures: number[] = [];
  for (const o of ctx.summaries.values()) {
    if (o.id === id) continue;
    const shared = o.textures.filter((t) => mine.has(t)).length;
    if (shared) shares.push({ id: o.id, name: modelName(o.id), shared, otherTextures: o.textures.length });
    if (sum.bones > 1 && o.skeletonKey === sum.skeletonKey) sameSkeleton.push(o.id);
    if (sum.textures.length && shared === sum.textures.length && o.textures.length === sum.textures.length) sameTextures.push(o.id);
  }
  // Most shared first; among equals the model with fewer textures of its own (the closer match).
  shares.sort((a, b) => b.shared - a.shared || a.otherTextures - b.otherTextures || a.id - b.id);

  const spawns = [...(ctx.usage.spawns.get(id) ?? new Map()).entries()].map(([level, e]) => ({ level, level_name: levelName(level), ...e }));
  const uses = (m: Map<string, CutsceneUse> | undefined) => [...(m ?? new Map<string, CutsceneUse>()).entries()].map(([asset, e]) => ({ asset, level_name: levelName(e.level), ...e }));
  const cutscenes = uses(ctx.usage.cutscenes.get(id));
  const generic = uses(ctx.usage.generic.get(id));
  const base = ctx.usage.base.get(id) ?? [];

  return {
    ...sum,
    hex: hex2(id),
    name: CHARACTER_TYPE[id],
    shadowTriangles,
    parts: v.parts.filter((p) => !p.hidden).length,
    tableTextures: v.textures.length,
    eyeSlots: face.eye.size > 0,
    swapSlots: face.swap.size > 0,
    bounds,
    head,
    def,
    anim,
    sounds,
    shares: shares.slice(0, 6),
    sharedWithBest: shares[0] ? ctx.summaries.get(shares[0].id)!.textures.filter((t) => mine.has(t)) : [],
    sameSkeleton,
    sameTextures,
    spawns,
    base,
    cutscenes,
    generic,
    cRefs: ctx.cRefs.get(id) ?? [],
    groups: groupRows(id),
    warnings,
  };
}

/** Facts for `ids`, with the comparisons made against every model id of bank 01. */
export async function collectFacts(ex: Explorer, ids: number[], cRoot: string, onProgress?: (msg: string) => void): Promise<{ facts: ModelFacts[]; usage: Usage }> {
  const summaries = new Map<number, ModelSummary>();
  for (let id = 0; id < MODEL_COUNT; id++) {
    const s = await summarize(ex, id).catch((e) => {
      onProgress?.(`model ${hex2(id)}: ${(e as Error).message}`);
      return undefined;
    });
    if (s) summaries.set(id, s);
  }
  onProgress?.(`${summaries.size} models summarized`);
  const usage = await collectUsage(ex);
  onProgress?.(
    `usage: base spawn tables ${usage.baseRom === undefined ? 'not found' : `at ROM 0x${usage.baseRom.toString(16)}`}, ${usage.spawns.size} model ids in level records, ` +
      `${usage.unresolvedTracks} type-2 cutscene tracks unresolved (and ${usage.playerTracks} on a player slot)`,
  );
  const cRefs = scanC(cRoot, ids);
  const facts: ModelFacts[] = [];
  for (const id of ids) {
    const f = await modelFacts(ex, id, { summaries, usage, cRefs });
    if (f) facts.push(f);
  }
  return { facts, usage };
}

// ---- order ------------------------------------------------------------------------------------------------------

/** Spawn records (a base record counts once in each level that loads it), cutscene tracks and C lines. */
export const usageScore = (f: ModelFacts) =>
  f.spawns.reduce((s, x) => s + x.count, 0) +
  f.base.reduce((s, x) => s + x.levels.length * x.uniqueIds.length, 0) +
  f.cutscenes.reduce((s, x) => s + x.tracks.length, 0) +
  f.cRefs.length;

/**
 * The review order: clusters of models that share most of their textures (or their skeleton) with each other,
 * the most-used cluster first; inside a cluster, the most-used model first.
 */
export function reviewOrder(facts: ModelFacts[]): { order: ModelFacts[]; cluster: Map<number, number> } {
  const ids = facts.map((f) => f.id);
  const parent = new Map(ids.map((i) => [i, i]));
  const find = (x: number): number => (parent.get(x) === x ? x : (parent.set(x, find(parent.get(x)!)), parent.get(x)!));
  const by = new Map(facts.map((f) => [f.id, f]));
  for (const f of facts) {
    for (const s of f.shares) {
      const o = by.get(s.id);
      if (!o) continue;
      const smaller = Math.min(f.textures.length, s.otherTextures);
      if (smaller && s.shared / smaller >= 0.5) parent.set(find(f.id), find(o.id));
    }
    for (const o of f.sameSkeleton) if (by.has(o)) parent.set(find(f.id), find(o));
  }
  const groups = new Map<number, ModelFacts[]>();
  for (const f of facts) (groups.get(find(f.id)) ?? groups.set(find(f.id), []).get(find(f.id))!).push(f);
  const list = [...groups.values()].map((g) => g.sort((a, b) => usageScore(b) - usageScore(a) || a.id - b.id));
  list.sort((a, b) => usageScore(b[0]) - usageScore(a[0]) || b.length - a.length || a[0].id - b[0].id);
  const cluster = new Map<number, number>();
  list.forEach((g, i) => g.forEach((f) => cluster.set(f.id, i + 1)));
  return { order: list.flat(), cluster };
}
