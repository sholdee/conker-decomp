// Facts about character models (bank 01) for the model review sheet (scripts/model-sheet.ts). Pure: it reads the
// Explorer's decoded assets and this repo's C sources, and returns plain values. Nothing here is written to the repo.
//
// The facts, and where each one comes from:
// - geometry: the model's decode (src/formats/model/index.ts): triangles of the drawn parts, bones, textures.
// - the head: ModelDef.headBone (bank 11), the matrix slot that actor_updateHeadTurn turns
//   (src: src/game/Actor/ActorMotion/actormotion.c: `bone = actor->ob_matrix_ptr[info->headBone]`).
// - animation: bank 0F [model_getAnimGroupLeader(id)] (src: src/game/Model/ModelLoad/modelload.c:model_loadAnimTable)
//   and the clips of bank 02 [player_getBaseCharacterType(id)] (src: src/game/Player/SpawnPoint/spawnpoint.c).
// - usage: SpawnRecord.type of bank 0E (src: src/game/Level/SpawnTable/spawntable.c:level_loadSpawnTable);
//   cutscene tracks of type 2, whose targetId is an Actor.unique_id (src: src/game/Cutscene/Sequence/sequence.c,
//   collision_findObjectById in src/game/Collision/Spawn/spawn.c), matched to the level's SpawnRecord.unique_id;
//   and the C lines that test the id.

import { readdirSync, readFileSync, statSync } from 'node:fs';
import { join, relative } from 'node:path';
import type { Explorer } from '../../src/core/explorer.ts';
import { CHARACTER_TYPE, LEVEL_ID } from '../../src/gen/names.ts';
import type { DlResult } from '../../src/n64/dl.ts';
import type { DecodedModel } from '../../src/formats/model/common.ts';
import type { ModelDefValue, DefField } from '../../src/formats/modeldef/index.ts';
import type { SpawnRecordsValue } from '../../src/formats/spawn/index.ts';
import { MODEL_ANIM_GROUPS } from '../../src/formats/anim/index.ts';
import { looksLikeSeqFile, parseSeqFile } from '../../src/formats/cutscene/seqfile.ts';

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
  /** The head, for the close-up: the vertices of the head bone, else those of the face materials. */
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
  cutscenes: { level: number; level_name: string; cutscene: number; asset: string; tracks: number[] }[];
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

export interface Usage {
  /** model id -> level -> spawn records */
  spawns: Map<number, Map<number, { asset: string; count: number; uniqueIds: number[] }>>;
  /** model id -> cutscene asset -> tracks */
  cutscenes: Map<number, Map<string, { level: number; cutscene: number; tracks: number[] }>>;
  /** Type-2 tracks whose targetId matched no spawn record of the level. */
  unresolvedTracks: number;
  /** Type-2 tracks with targetId 1, which no level record has (the player's record comes from the base table). */
  playerTracks: number;
}

/** Spawn records by model id, and the type-2 cutscene tracks resolved through them. */
export async function collectUsage(ex: Explorer): Promise<Usage> {
  const spawns: Usage['spawns'] = new Map();
  const cutscenes: Usage['cutscenes'] = new Map();
  /** level -> unique_id -> model ids */
  const byUid = new Map<number, Map<number, Set<number>>>();
  const bank0e = ex.retailNode([0x0e]);
  for (const n of bank0e?.children ?? []) {
    const level = n.path[1];
    const a = ex.retailAsset([0x0e, level]);
    if (!a || a.format !== 'spawnrecords') continue;
    const v = (await ex.decode(a)).value as SpawnRecordsValue;
    for (const r of v.records) {
      if (r.type === 0xff) continue;
      const lv = spawns.get(r.type) ?? spawns.set(r.type, new Map()).get(r.type)!;
      const e = lv.get(level) ?? lv.set(level, { asset: a.id, count: 0, uniqueIds: [] }).get(level)!;
      e.count++;
      if (r.unique_id) {
        e.uniqueIds.push(r.unique_id);
        const u = byUid.get(level) ?? byUid.set(level, new Map()).get(level)!;
        (u.get(r.unique_id) ?? u.set(r.unique_id, new Set()).get(r.unique_id)!).add(r.type);
      }
    }
  }
  let unresolvedTracks = 0;
  let playerTracks = 0;
  const bank06 = ex.retailNode([0x06]);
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
      infos.forEach((t, track) => {
        // src: sequence.c: a type-2 track drives collision_findObjectById(targetId), an Actor.unique_id
        if (t.type !== 2 || !t.targetId) return;
        const types = byUid.get(level)?.get(t.targetId);
        if (!types?.size) {
          // targetId 1 matches no level record: the first records (the players) come from the base table.
          if (t.targetId === 1) playerTracks++;
          else unresolvedTracks++;
          return;
        }
        for (const ty of types) {
          const m = cutscenes.get(ty) ?? cutscenes.set(ty, new Map()).get(ty)!;
          const e = m.get(a.id) ?? m.set(a.id, { level, cutscene: c.path[2], tracks: [] }).get(a.id)!;
          e.tracks.push(track);
        }
      });
    }
  }
  return { spawns, cutscenes, unresolvedTracks, playerTracks };
}

// ---- the C ------------------------------------------------------------------------------------------------------

const walk = (dir: string): string[] =>
  readdirSync(dir).flatMap((n) => {
    const p = join(dir, n);
    return statSync(p).isDirectory() ? walk(p) : /\.[ch]$/.test(n) ? [p] : [];
  });

/**
 * The C lines that name a model id by its number: comparisons with a character type (`character_type == 0x1B`),
 * `case` labels of a switch on one, and rows of tables that also list named models (MODEL_ ...). A heuristic: it
 * reads the text, not the code.
 */
export function scanC(root: string, ids: number[]): Map<number, CRef[]> {
  const out = new Map<number, CRef[]>(ids.map((i) => [i, []]));
  const want = new Set(ids);
  const lit = (s: string) => (s.startsWith('0x') || s.startsWith('0X') ? parseInt(s, 16) : Number(s));
  const typeExpr = /(character_type|baseCharacterType|[cC]haracterType|charType|modelId|modelType)/;
  const cmp = /(character_type|baseCharacterType|[cC]haracterType|charType|modelIds?\[[^\]]*\]|modelId)\s*(?:==|!=)\s*(0[xX][0-9a-fA-F]+|\d+)\b/g;
  for (const file of walk(root)) {
    const lines = readFileSync(file, 'utf8').split('\n');
    const rel = relative(join(root, '..'), file);
    let func: string | undefined;
    let depth = 0;
    /** Brace depths of the open switch bodies, and whether each one switches on a character type. */
    const switches: { depth: number; onType: boolean }[] = [];
    let pendingSwitch: boolean | undefined;
    let inComment = false;
    lines.forEach((line, i) => {
      let code = line;
      if (inComment) {
        const e = code.indexOf('*/');
        if (e < 0) return;
        code = code.slice(e + 2);
        inComment = false;
      }
      code = code.replace(/\/\*.*?\*\//g, '').replace(/\/\/.*$/, '').replace(/"(?:[^"\\]|\\.)*"/g, '""');
      const open = code.indexOf('/*');
      if (open >= 0) {
        code = code.slice(0, open);
        inComment = true;
      }
      if (depth === 0) {
        const f = /^[A-Za-z_][\w\s*]*?\b(\w+)\s*\([^;=]*$/.exec(code);
        if (f && !/^(static\s+)?(const\s+)?(typedef|struct|enum|extern)\b/.test(code)) func = f[1];
      }
      const add = (id: number, kind: CRef['kind']) => {
        if (!want.has(id)) return;
        const list = out.get(id)!;
        if (!list.some((r) => r.file === rel && r.line === i + 1)) list.push({ file: rel, line: i + 1, func: depth > 0 ? func : undefined, kind, text: line.trim().slice(0, 240) });
      };
      let compared = false;
      for (const m of code.matchAll(cmp)) {
        compared = true;
        add(lit(m[2]), 'test');
      }
      if (switches[switches.length - 1]?.onType) for (const m of code.matchAll(/\bcase\s+(0[xX][0-9a-fA-F]+|\d+)\s*:/g)) add(lit(m[1]), 'case');
      // A row of a model-id table: a top-level initializer that also names models.
      if (!compared && depth <= 1 && !func && /MODEL_[A-Z]/.test(code)) {
        for (const m of code.matchAll(/(?<![\w.])(0[xX][0-9a-fA-F]{1,2})\b/g)) add(lit(m[1]), 'table');
      }
      const sw = /\bswitch\s*\((.*)\)/.exec(code);
      if (sw) pendingSwitch = typeExpr.test(sw[1]);
      for (const ch of code) {
        if (ch === '{') {
          depth++;
          if (pendingSwitch !== undefined) {
            switches.push({ depth, onType: pendingSwitch });
            pendingSwitch = undefined;
          }
        } else if (ch === '}') {
          if (switches[switches.length - 1]?.depth === depth) switches.pop();
          depth = Math.max(0, depth - 1);
          if (depth === 0) func = undefined;
        }
      }
    });
  }
  return out;
}

// ---- everything for one model -----------------------------------------------------------------------------------

// src: src/game/Player/SpawnPoint/spawnpoint.c:gCharacterTypeGroups (rows D_8009D920 .. D_8009D950)
const CHARACTER_TYPE_GROUP_NAMES: (string | number)[][] = [
  ['MODEL_CONKER', 'MODEL_CONKER_LOD1', 'MODEL_CONKER_LOD2', 'MODEL_CONKER_LOD3', 'MODEL_CONKER_LOD4',
    'MODEL_WEASEL_PATTERNED_SHIRT', 'MODEL_TEDIZ_VARIANT_2', 'MODEL_SHC_SOLDIER_VARIANT', 'MODEL_CONKER_MECH_SUIT',
    'MODEL_UGA_BUGA_RED_TUNIC', 'MODEL_UGA_BUGA_SUNGLASSES', 'MODEL_CONKER_MATRIX_OUTFIT',
    'MODEL_WEASEL_BLACK_HELMET_AND_UNIFORM', 'MODEL_VILLAGER_BROWN_HAT', 'MODEL_VILLAGER_STRIPED_BONNET',
    'MODEL_ZOMBIE_DARK_SUIT', 'MODEL_ZOMBIE_PURPLE_DRESS', 'MODEL_SHC_SOLDIER_DECORATED_UNIFORM_VARIANT',
    'MODEL_TEDIZ_BROAD_SHOULDERED_VARIANT', 'MODEL_GREGG_THE_GRIM_REAPER_HOODED', 'MODEL_GREGG_THE_GRIM_REAPER_WITHOUT_ROBE'],
  ['MODEL_TEDIZ', 'MODEL_TEDIZ_AMMUNITION_BELT', 'MODEL_TEDIZ_VARIANT_1', 'MODEL_TEDIZ_VARIANT_3', 'MODEL_TEDIZ_WHITE_COAT'],
  ['MODEL_FIRE_IMP', 0x3d],
  ['MODEL_BAT_BROWN', 'MODEL_UNKNOWN_154', 'MODEL_BAT_BLACK'],
  ['MODEL_ROCKMAN', 'MODEL_ROCKMAN_BOW_TIE'],
  ['MODEL_RAPTOR', 'MODEL_RAPTOR_RED'],
  ['MODEL_WASP', 0xad, 0xae, 0xaf],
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
  const cutscenes = [...(ctx.usage.cutscenes.get(id) ?? new Map()).entries()].map(([asset, e]) => ({ asset, level_name: levelName(e.level), ...e }));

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
    cutscenes,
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
  onProgress?.(`usage: ${usage.spawns.size} model ids in spawn records, ${usage.unresolvedTracks} type-2 cutscene tracks unresolved (and ${usage.playerTracks} with targetId 1)`);
  const cRefs = scanC(cRoot, ids);
  const facts: ModelFacts[] = [];
  for (const id of ids) {
    const f = await modelFacts(ex, id, { summaries, usage, cRefs });
    if (f) facts.push(f);
  }
  return { facts, usage };
}

// ---- order ------------------------------------------------------------------------------------------------------

export const usageScore = (f: ModelFacts) =>
  f.spawns.reduce((s, x) => s + x.count, 0) + f.cutscenes.reduce((s, x) => s + x.tracks.length, 0) + f.cRefs.length;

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
