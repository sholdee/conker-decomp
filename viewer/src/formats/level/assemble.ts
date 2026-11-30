// Level scene assembly: what the game puts in the world when a level loads, from the level data banks, the spawn
// banks and the model banks. Runs in the worker (and in Node for the tests). docs/formats/levels.md is the spec.
//
// src: src/game/Level/LevelModels/levelmodels.c:level_loadModels (gLevelModels, gLevelDisplayLists 0-3)
// src: src/game/Level/LevelModels/levelmodels.c:level_buildCollisionTris (map 0 = list 0, map 1 = list 3, map 2 = objects)
// src: src/game/View/Projection/projection.c:view_buildWorldDisplayList (draws lists 0, 1 and 2; list 3 is never drawn)
// src: src/game/Level/LevelObjects/levelobjects.c:level_spawnObjects, level_prepareObjects
// src: src/game/Gfx/WorldObject/worldobject.c:gfx_buildDrawLists, gfx_drawObject, gfx_getObjectModelMtx
// src: src/game/Level/SpawnTable/spawntable.c:level_loadSpawnTable; src/game/Collision/Spawn/spawn.c:collision_trySpawnRecord,
//      collision_spawnObject, collision_setObjectModel, collision_allocAnimState
// src: src/game/Player/SpawnPoint/spawnpoint.c:player_moveToSpawn, player_getBaseCharacterType
// src: src/game/Actor/ObjectUpdate/objectupdate.c:actor_buildRootMatrix

import type { Explorer } from '../../core/explorer.ts';
import { fileTable } from '../../core/romtable.ts';
import { OBJECT_BEHAVIORS, SUB_MODEL_LISTS } from '../../gen/levelscene.ts';
import { ACTOR_TYPE, CHARACTER_TYPE, LEVEL_ID, ZONE_AREA_TYPE } from '../../gen/names.ts';
import { resolveParts } from '../../runtime/attachments.ts';
import { actorLights, levelLightSetup } from '../../runtime/lights.ts';
import { levelLightContext } from '../model/lightcontext.ts';
import { setupRoutine } from '../../runtime/level.ts';
import { readGameTables } from '../../runtime/tables.ts';
import { buildBoneMatrices } from '../anim/eval.ts';
import { frameCountFor, parseAnimHeader } from '../anim/header.ts';
import { baseCharacterType } from '../anim/index.ts';
import { animGroupLeader } from '../anim/character.ts';
import { sineTable } from '../anim/sine.ts';
import { characterSkeleton } from '../anim/skeleton.ts';
import { decodeAnimTable } from '../anim/table.ts';
import { bankAssetId } from '../datakit/bank.ts';
import { loadLevelData } from '../leveldata/level.ts';
import { collectDlTris, levelQuadTree } from '../leveldata/quadtree.ts';
import type { ObjectSpawn } from '../leveldata/structs.ts';
import { readSections } from '../model/common.ts';
import { rootOffsetYOf } from '../modeldef/index.ts';
import { levelModelBytes } from '../modelasset/index.ts';
import { decodePartSets } from '../partsets/index.ts';
import type { PathGraph } from '../pathgraph/index.ts';
import { readSpawnRecord, SPAWN_RECORD_SIZE, type SpawnRecord } from '../spawn/decode.ts';
import type { SpawnRecordsValue } from '../spawn/index.ts';
import { levelFog, levelSky } from './env.ts';
import { buildZoneTree } from './visibility.ts';
import { actorRootMtx, finiteMtx, objectModelMtx, transformPoint } from './transforms.ts';
import type { CharacterPose, CollisionMap, LevelScene, Mtx, ObjectCollisionMap, PlacedCharacter, PlacedObject, SceneSummary } from './types.ts';

const typeByName = new Map(Object.entries(CHARACTER_TYPE).map(([v, n]) => [n, Number(v)]));
const levelByName = new Map(Object.entries(LEVEL_ID).map(([v, n]) => [n, Number(v)]));
const MODEL_CONKER = typeByName.get('MODEL_CONKER')!;
const MODEL_CONKER_MATRIX_OUTFIT = typeByName.get('MODEL_CONKER_MATRIX_OUTFIT')!;
/** level_loadSpawnTable: player type 0 is Conker, in his Matrix outfit in these levels. */
const MATRIX_LEVELS = ['LEVEL_W5_BANK', 'LEVEL_W5_BANK_END', 'LEVEL_W5_END_ARENA'].map((n) => levelByName.get(n));
/**
 * Actor.maxLights: SpawnRecord.maxLights, or with 0 five for player 0 and three for the others.
 * src: src/game/Collision/Spawn/spawn.c:collision_allocActorLights
 */
const actorMaxLights = (n: number, player0: boolean) => n || (player0 ? 5 : 3);

/** level_loadSpawnTable: the levels that start gSpawnRecords with the 16 multiplayer base records. */
const MP_BASE_LEVELS = [
  'LEVEL_WMP_HEIST', 'LEVEL_WMP_TANK', 'LEVEL_WMP_BEACH', 'LEVEL_WMP_MAIN_WAR', 'LEVEL_WMP_BEACH_WAR', 'LEVEL_WMP_VOLCANO_RACE', 'LEVEL_WMP_TUNNELS',
  'LEVEL_WMP_RAPTOR',
].map((n) => levelByName.get(n));
const LEVEL_INTRO_CUTSCENE = levelByName.get('LEVEL_INTRO_CUTSCENE')!;
const LEVEL_FRONTEND = levelByName.get('LEVEL_FRONTEND')!;
const ACTOR_TYPE_PLAYER = Number(Object.entries(ACTOR_TYPE).find(([, n]) => n === 'ACTOR_TYPE_PLAYER')![0]);
/** The two base tables: 5 single-player records (D_1A33F0) and 16 multiplayer records (D_1A34E0). */
const BASE_SP = 5;
const BASE_MP = 16;

/**
 * The base spawn records that level_loadSpawnTable reads from the ROM into the start of gSpawnRecords, before the
 * level's own records (bank 0x0E). They are the last bytes before compressed_ROM_START (the texture pool) on every
 * version: D_1A33F0 .. D_1A34E0 for most levels, D_1A34E0 .. compressed_ROM_START for the 8 WMP levels.
 */
// src: src/game/Level/SpawnTable/spawntable.c:level_loadSpawnTable; src/debugger/Level/BaseSpawns/basespawns.c (gBaseSpawnRecords, D_16004A58)
export function baseSpawnRecords(ex: Explorer, level: number): { records: SpawnRecord[]; table: 'single' | 'multi'; rom: number } {
  const end = ex.version.texturePool.start; // compressed_ROM_START
  const multi = MP_BASE_LEVELS.includes(level);
  const rom = multi ? end - BASE_MP * SPAWN_RECORD_SIZE : end - (BASE_MP + BASE_SP) * SPAWN_RECORD_SIZE;
  const n = multi ? BASE_MP : BASE_SP;
  const records: SpawnRecord[] = [];
  for (let i = 0; i < n && rom + (i + 1) * SPAWN_RECORD_SIZE <= ex.rom.length; i++) records.push(readSpawnRecord(ex.rom, rom + i * SPAWN_RECORD_SIZE, i));
  return { records, table: multi ? 'multi' : 'single', rom };
}

const typeName = (t: number) => CHARACTER_TYPE[t] ?? (t === 0xff ? 'none (0xFF)' : `model 0x${t.toString(16).toUpperCase()}`);

/** The CharacterType of player 1 in a one-player game (player_getStat(0, 1) == 0): level_loadSpawnTable gives
 *  player type 0 Conker's model, in his Matrix outfit in the bank levels. src: spawntable.c:level_loadSpawnTable */
export const playerCharacterType = (level: number): number => (MATRIX_LEVELS.includes(level) ? MODEL_CONKER_MATRIX_OUTFIT : MODEL_CONKER);

// player_getBaseCharacterType (the clips' owner) and model_getAnimGroupLeader (the anim table's owner): the anim formats'.
export { baseCharacterType } from '../anim/index.ts';
export { animGroupLeader } from '../anim/character.ts';

/** A level mesh's triangles (collision_addDlTris) and, for map 0, its material words (level_setMeshTriMaterials skips two). */
function collisionMap(model: Uint8Array | null, withMaterials: boolean, warnings: string[], tag: string): CollisionMap | null {
  if (!model || model.length < 0x28) return null;
  const tris = collectDlTris(model);
  const triangles = new Float32Array(tris.length * 9);
  tris.forEach((t, i) => t.v.forEach((v, k) => triangles.set(v, i * 9 + k * 3)));
  let materials: Uint32Array | null = null;
  if (withMaterials) {
    const sec = readSections(model, 0, 5)[2];
    if (sec.size) {
      const words = sec.size >> 2;
      const skip = words === tris.length + 2 ? 2 : 0;
      if (words - skip !== tris.length) warnings.push(`${tag}: ${words} material words for ${tris.length} triangles`);
      materials = new Uint32Array(tris.length);
      const dv = new DataView(model.buffer, model.byteOffset, model.byteLength);
      for (let i = 0; i < tris.length && sec.offset + (i + skip) * 4 + 4 <= model.length; i++) materials[i] = dv.getUint32(sec.offset + (i + skip) * 4);
    }
  }
  return { triangles, materials };
}

/**
 * The material word of the collision map 0 triangle under `pos`: of the triangles whose ground plan holds (x, z), the
 * highest at most 50 units above the position (an actor stands on its floor). Actor.floorMaterial comes from the
 * floor probe (collision_findFloorEx, src/game/Collision/Floor/floor.c), which also tests the objects of map 2 and
 * steps with the actor; this takes map 0 at the placement. 0 when no triangle is under it.
 */
export function floorMaterialAt(map: CollisionMap, pos: readonly number[]): number {
  const t = map.triangles;
  const [x, y, z] = pos;
  let best = -Infinity;
  let material = 0;
  for (let i = 0, k = 0; i + 9 <= t.length; i += 9, k++) {
    const ax = t[i], az = t[i + 2], bx = t[i + 3], bz = t[i + 5], cx = t[i + 6], cz = t[i + 8];
    const d = (bz - cz) * (ax - cx) + (cx - bx) * (az - cz);
    if (!d) continue;
    const u = ((bz - cz) * (x - cx) + (cx - bx) * (z - cz)) / d;
    const v = ((cz - az) * (x - cx) + (ax - cx) * (z - cz)) / d;
    if (u < 0 || v < 0 || u + v > 1) continue;
    const fy = u * t[i + 1] + v * t[i + 4] + (1 - u - v) * t[i + 7];
    if (fy <= y + 50 && fy > best) {
      best = fy;
      material = map.materials?.[k] ?? 0;
    }
  }
  return material;
}

/** The bones of a character type and its anim table (bank 0x0F at model_getAnimGroupLeader), or why there are none. */
type AnimSource =
  | { skel: NonNullable<ReturnType<typeof characterSkeleton>>; table: ReturnType<typeof decodeAnimTable>['table']; base: number }
  | { note: string };

function animSource(ex: Explorer, type: number): AnimSource {
  let skel: ReturnType<typeof characterSkeleton>;
  try {
    skel = characterSkeleton(ex, type);
  } catch {
    skel = undefined;
  }
  if (!skel || !skel.bones.length) return { note: 'no bone table: the model is drawn as stored' };
  const leader = animGroupLeader(type);
  const ta = ex.retailAsset([0x0f, leader]);
  if (!ta) return { note: `no anim table (bank 0x0F entry ${leader}): bind pose` };
  try {
    return { skel, table: decodeAnimTable(ex.unpacked(ta)).table, base: baseCharacterType(type) };
  } catch (err) {
    return { note: `the anim table could not be read (${(err as Error).message}): bind pose` };
  }
}

/** Anim `anim` of the table at `frame` ('last': its last frame), as buildBoneMatrices gives it with an identity root. */
function animPose(ex: Explorer, src: AnimSource, anim: number, frame: number | 'last', what: string): CharacterPose {
  if ('note' in src) return { kind: 'bind', note: src.note };
  const e = src.table.entries[anim];
  if (!e || e.asset >= 30000) return { kind: 'bind', note: `${what}anim ${anim} stops the animation: bind pose` };
  const ha = ex.retailAsset([0x02, src.base, e.asset]);
  const fa = ex.retailAsset([0x02, src.base, e.asset + 1]);
  if (!ha) return { kind: 'bind', note: `${what}anim ${anim} names clip entry ${e.asset} of bank 0x02 [${src.base}], which is missing: bind pose` };
  try {
    const h = parseAnimHeader(ex.unpacked(ha));
    const frames = fa ? ex.unpacked(fa) : new Uint8Array(0);
    const numFrames = frameCountFor(h, src.base, anim);
    const at = frame === 'last' ? Math.max(0, numFrames - 1) : frame;
    const r = buildBoneMatrices({ h, frames, numFrames, frame: at }, src.skel.bones, { sine: sineTable(ex) ?? undefined });
    if (!r.matrices.every(Number.isFinite)) return { kind: 'bind', note: `${what}the clip gives non-finite matrices: bind pose` };
    return {
      kind: 'anim',
      anim,
      clip: ha.id,
      matrices: r.matrices,
      note: `${what}anim ${anim} (clip ${e.asset >> 1} of ${typeName(src.base)}), frame ${at}${h.numBones !== src.skel.bones.length ? `; the clip has ${h.numBones} bones, the model ${src.skel.bones.length}` : ''}`,
    };
  } catch (err) {
    return { kind: 'bind', note: `${what}anim ${anim} could not be evaluated (${(err as Error).message}): bind pose` };
  }
}

/** The anim 0 pose of a character at frame 0 (collision_allocAnimState plays anim 0 when the actor spawns). */
function spawnPose(ex: Explorer, type: number, cache: Map<number, CharacterPose>): CharacterPose {
  const hit = cache.get(type);
  if (hit) return hit;
  const p = animPose(ex, animSource(ex, type), 0, 0, '');
  cache.set(type, p);
  return p;
}

/**
 * The anim state handlers (gAnimStateProcs, timedevent.c) that start another anim of the table when an anim reaches its
 * last frame, and the anim they start ('+1': the next one). The others do nothing, or depend on run-time state.
 */
// src: src/game/Event/TimedEvent/timedevent.c:event_playNextAnim (8), event_playNextAnimHoldLastFrame (9),
//      event_playNextAnimDefaultSpeed (16), event_playDefaultIdleAnim (12: 0xF), event_playFallAnim (2: 0x38),
//      func_1506AFE0 (3: 0x48), func_1506B020 (4: 0x39), event_playSwimIdleAnim (6: 0xD1), event_continueDiveAnim
//      (10: 0x3C), func_1506B228 (11: 0x54), event_returnToContextHoldAnim (13: 0x3E)
const STATE_NEXT: Record<number, number | '+1'> = { 8: '+1', 9: '+1', 16: '+1', 12: 0xf, 2: 0x38, 3: 0x48, 4: 0x39, 6: 0xd1, 10: 0x3c, 11: 0x54, 13: 0x3e };

/** event_playDefaultIdleAnim: the default idle anim (anim_updateIdle falls back to it too). */
const DEFAULT_IDLE_ANIM = 0xf;

/**
 * The pose a character settles in after it spawned: anim 0 (collision_allocAnimState) runs to its last frame, where
 * anim_advance calls the entry's state handler; a handler of STATE_NEXT starts another anim, which runs the same way.
 * The pose is the last anim of that chain at its last frame. Player 1 stands in the default idle (anim 0xF, frame 0).
 */
// src: src/game/Anim/AnimPlayback/animplayback.c (the state callback at numFrames - 1), src/game/Actor/ActorMotion/actormotion.c:actor_startAnimState
// src: src/game/Anim/IdleAnim/idleanim.c:anim_updateIdle (the player's idle falls back to anim 0xF)
function settledPose(ex: Explorer, type: number, player: boolean, cache: Map<string, CharacterPose | null>): CharacterPose | undefined {
  const key = `${type}:${player ? 1 : 0}`;
  if (cache.has(key)) return cache.get(key) ?? undefined;
  const src = animSource(ex, type);
  let p: CharacterPose | null = null;
  if (!('note' in src)) {
    if (player && src.table.entries[DEFAULT_IDLE_ANIM]) {
      p = animPose(ex, src, DEFAULT_IDLE_ANIM, 0, 'idle (event_playDefaultIdleAnim): ');
    } else {
      const chain = [0];
      for (let k = 0; k < 8; k++) {
        const cur = chain[chain.length - 1];
        const nx = STATE_NEXT[src.table.entries[cur]?.state ?? -1];
        if (nx === undefined) break;
        const to = nx === '+1' ? cur + 1 : nx;
        const e = src.table.entries[to];
        if (chain.includes(to) || !e || e.asset >= 30000) break;
        chain.push(to);
      }
      const last = chain[chain.length - 1];
      p = animPose(ex, src, last, 'last', chain.length > 1 ? `after spawn (anims ${chain.join(' > ')}): ` : 'after spawn (anim 0 played through): ');
    }
    if (p.kind !== 'anim') p = null;
  }
  cache.set(key, p);
  return p ?? undefined;
}

/** What actor_updateCulling reads of a character at spawn. src: spawn.c:collision_applyModelDefaults, actormotion.c:actor_setScale */
function actorCull(ex: Explorer, type: number, level: number, spawnCull: number, objFlags: number, scaleXz: number): PlacedCharacter['cull'] {
  const a = ex.retailAsset([0x11, type]);
  if (!a) return undefined;
  try {
    const b = ex.unpacked(a);
    const sec = readSections(b, 0, 2)[0];
    if (sec.size < 0x40) return undefined;
    const o = sec.offset;
    const u16 = (k: number) => (b[o + k] << 8) | b[o + k + 1];
    const s16 = (k: number) => (u16(k) << 16) >> 16;
    let cullDistance = spawnCull === 0 ? u16(0x2a) : spawnCull === 1 ? 0 : spawnCull;
    if (level === LEVEL_FRONTEND) cullDistance = 1000;
    const near = u16(0x3e);
    // ModelDef.cullDistance: 0 = Actor.bodyRadius (ModelDef.unk1A * scale_xz, actor_setScale), 1 = 0, else * scale_xz
    const nearCull = near === 0 ? s16(0x1a) * scaleXz : near === 1 ? 0 : near * scaleXz;
    // ModelDef.subModelCount / subModelList: Actor.modelIds = gSubModelLists[subModelList], the first subModelCount are LODs
    const lodCount = b[o + 4];
    const lods = lodCount ? (SUB_MODEL_LISTS[b[o + 5]] ?? []).slice(0, lodCount) : [type];
    return { bodyRadius: u16(0x0e), bodyHeight: s16(0x10), cullDistance, nearCull, zoneCulled: (objFlags & 0x800000) !== 0, lods };
  } catch {
    return undefined;
  }
}

const count = (rec: Record<string, number>, key: string) => (rec[key] = (rec[key] ?? 0) + 1);

/**
 * Collision map 2: the triangles of every object with (object_status & 0x60) != 0x20, in db_Object_array order, each
 * moved by its object's matrix (collision_transformPropTris: once at load for the static ones, viewFlags 0x80; the
 * others follow their behaviour, so this is their spawn pose). Objects that share a model share its display list.
 */
// src: levelmodels.c:level_buildCollisionTris (map 2), levelobjects.c:level_prepareObjects (collision_transformPropTris)
function objectCollision(ex: Explorer, objects: PlacedObject[], geoFile: Uint8Array | null, warnings: string[]): ObjectCollisionMap | null {
  const byModel = new Map<string, ReturnType<typeof collectDlTris>>();
  const tris: number[] = [];
  const owner: number[] = [];
  for (const o of objects) {
    if (!o.collides || o.skipped) continue;
    const key = o.model.kind === 'object' ? `o${o.model.id}` : `l${o.model.part}`;
    let list = byModel.get(key);
    if (!list) {
      try {
        const bytes = o.model.kind === 'object' ? (o.model.asset ? ex.unpacked(o.model.asset) : null) : geoFile ? levelModelBytes(geoFile, o.model.part) : null;
        list = bytes && bytes.length >= 0x28 ? collectDlTris(bytes) : [];
      } catch (e) {
        warnings.push(`collision map 2, object ${o.index}: ${(e as Error).message}`);
        list = [];
      }
      byModel.set(key, list);
    }
    for (const t of list) {
      for (const v of t.v) tris.push(...transformPoint(o.matrix, v[0], v[1], v[2]));
      owner.push(o.index);
    }
  }
  if (!owner.length) return null;
  return { triangles: new Float32Array(tris), objects: Uint16Array.from(owner) };
}

/**
 * level_setObjectCullRadius: an object without a cull radius in its record gets the distance of its farthest vertex
 * (scaled by the object's scale) as cullRadiusXZ and cullRadiusY, which gfx_buildDrawLists' frustum test uses. The
 * vertices are the model's (ModelAsset: from +0x28 up to its display list; numVertices = (displayList - vertices) / 16).
 */
// src: src/game/Level/LevelObjects/levelobjects.c:level_setObjectCullRadius, level_spawnObjects (numVertices)
function objectCullRadii(ex: Explorer, objects: PlacedObject[], geoFile: Uint8Array | null, warnings: string[]) {
  const f = Math.fround;
  const verts = new Map<string, Int16Array | null>();
  for (const o of objects) {
    if (o.skipped || o.cullRadiusXZ !== 0) continue;
    const key = o.model.kind === 'object' ? `o${o.model.id}` : `l${o.model.part}`;
    let v = verts.get(key);
    if (v === undefined) {
      v = null;
      try {
        const b = o.model.kind === 'object' ? (o.model.asset ? ex.unpacked(o.model.asset) : null) : geoFile ? levelModelBytes(geoFile, o.model.part) : null;
        if (b && b.length >= 0x28) {
          const dl = ((b[0] << 24) | (b[1] << 16) | (b[2] << 8) | b[3]) >>> 0;
          const n = dl > 0x28 && dl <= b.length ? (dl - 0x28) >> 4 : 0;
          v = new Int16Array(n * 3);
          for (let k = 0; k < n; k++) for (let c = 0; c < 3; c++) v[k * 3 + c] = ((b[0x28 + k * 16 + c * 2] << 24) >> 16) | b[0x28 + k * 16 + c * 2 + 1];
        }
      } catch (e) {
        warnings.push(`object ${o.index}: cull radius: ${(e as Error).message}`);
      }
      verts.set(key, v);
    }
    if (!v) continue;
    let max = 0;
    const [sx, sy, sz] = o.scale.map(f);
    for (let k = 0; k < v.length; k += 3) {
      const z = f(v[k + 2] * sz);
      const x = f(v[k] * sx);
      const y = f(v[k + 1] * sy);
      // distSq = z * z + (x * x + y * y), into an s32
      const d = Math.trunc(f(f(z * z) + f(f(x * x) + f(y * y))));
      if (max < d) max = d;
    }
    // sqrtf(maxDistSq): the s32 converted to f32 first; radius (s32) into the u16 fields
    if (max !== 0) o.cullRadiusXZ = o.cullRadiusY = Math.trunc(f(Math.sqrt(f(max)))) & 0xffff;
  }
}

/** Assembles level `level` (every version: the level banks are found through the version bank maps). */
export async function assembleLevel(ex: Explorer, level: number): Promise<LevelScene> {
  const d = await loadLevelData(ex, level);
  const warnings = [...d.warnings];
  const h = d.header;
  const geoAsset = ex.retailAsset([0x04, level]);
  let geoFile: Uint8Array | null = null;
  if (geoAsset) {
    try {
      geoFile = ex.unpacked(geoAsset);
    } catch (e) {
      warnings.push(`level geometry: ${(e as Error).message}`);
    }
  }
  const modelPresent = (i: number) => !!geoFile && !!fileTable(geoFile)[i];
  const roles = [
    'drawn first (gfx_copyLevelDlCulled with the quadtree bitmap); its triangles are collision map 0',
    'drawn after list 0',
    'drawn last, after the lights are re-emitted',
    'never drawn: its triangles are collision map 1 (level_buildCollisionTris)',
  ];
  // src: projection.c:view_buildWorldDisplayList: lists 0 and 1 are inside `if (level != LEVEL_INTRO_CUTSCENE)`.
  const introSkips = (i: number) => level === LEVEL_INTRO_CUTSCENE && i < 2;
  const meshes = [0, 1, 2, 3].map((i) => ({
    index: i,
    present: modelPresent(i),
    drawn: i < 3 && !introSkips(i) && modelPresent(i),
    role: introSkips(i) ? 'never drawn in LEVEL_INTRO_CUTSCENE (view_buildWorldDisplayList skips lists 0 and 1 there)' + (i === 0 ? '; its triangles are collision map 0' : '') : roles[i],
  }));

  // ---- objects (db_Object_array) ----------------------------------------------------------------------------
  // src: levelobjects.c:level_spawnObjects: base[i] runs over the ungrouped list (bank 0x0B), then the grouped list.
  const fog = h ? levelFog(h) : null;
  const defaultFar = fog?.far ?? h?.farPlane ?? 10000;
  const objects: PlacedObject[] = [];
  const objReasons: Record<string, number> = {};
  const all: { s: ObjectSpawn; list: 'ungrouped' | 'grouped' }[] = [
    ...d.objects.map((s) => ({ s, list: 'ungrouped' as const })),
    ...d.groupedObjects.map((s) => ({ s, list: 'grouped' as const })),
  ];
  all.forEach(({ s, list }, index) => {
    const bank3 = s.displayList === 0;
    const model: PlacedObject['model'] = bank3
      ? { kind: 'object', id: s.modelId, asset: ex.retailAsset([0x03, s.modelId])?.id ?? null }
      : { kind: 'level', part: s.modelId, asset: geoAsset?.id ?? null };
    let skipped: string | undefined;
    if (bank3 && !model.asset) skipped = `bank 0x03 has no model ${s.modelId}`;
    else if (!bank3 && (s.displayList === 1 || s.displayList === 2)) {
      if (!geoAsset) skipped = 'the level has no model table (bank 0x04)';
      else if (s.modelId < 4) skipped = `level model ${s.modelId} is a level display list, not an object model`;
      else if (!modelPresent(s.modelId)) skipped = `the level's model table has no model ${s.modelId}`;
    } else if (!bank3) skipped = `displayList ${s.displayList} is a display list address (no ROM file has one)`;
    const behavior = s.behaviorIndex;
    const beh = behavior !== null ? OBJECT_BEHAVIORS[behavior] : undefined;
    const moveProc = beh?.moveProc ?? (s.behaviorFunc ? `0x${s.behaviorFunc.toString(16)}` : '');
    const isBehavior22 = behavior === 22;
    // src: level_spawnObjects: viewFlags 0x80 (static collision) for displayList NULL objects without a moveProc
    // (and not behaviour 22), for displayList 1; 0 for displayList 2.
    const view80 = bank3 ? !moveProc && !isBehavior22 : s.displayList === 1;
    const status = s.flags ?? 0;
    const state = s.state ?? 0;
    const inactive = s.inactive;
    // gfx_buildDrawLists also skips state bit 3, but level_spawnObjects clears it (readObjectSpawns applies the same
    // `& ~8`), so no object has it at load. alpha is 0xFF at spawn.
    const hidden =
      inactive === 1
        ? 'inactive = 1 (gfx_buildDrawLists skips it until a script activates it)'
        : !(status & 1)
          ? 'object_status bit 0 is clear (gfx_buildDrawLists skips it)'
          : undefined;
    const dd = s.drawDistance ?? 0;
    const matrix = objectModelMtx(s.x, s.y, s.z, s.rotX, s.rotY, s.rotZ, s.scaleX, s.scaleY, s.scaleZ);
    if (!finiteMtx(matrix)) warnings.push(`object ${index}: non-finite transform`);
    const o: PlacedObject = {
      index,
      list,
      spawn: s.index,
      model,
      matrix,
      pos: [s.x, s.y, s.z],
      rot: [s.rotX, s.rotY, s.rotZ],
      scale: [s.scaleX, s.scaleY, s.scaleZ],
      drawn: !hidden && !skipped,
      hidden,
      skipped,
      collides: (status & 0x60) !== 0x20,
      staticCollision: view80 && (status & 0x60) !== 0x20,
      behavior,
      behaviorName: moveProc || (behavior !== null ? 'no update (NULL)' : ''),
      id: s.id,
      objectStatus: status,
      state,
      effectFlags: s.effectFlags ?? 0,
      inactive,
      drawDistance: dd === 0 ? defaultFar : dd === 1 ? 40000 : dd,
      cullRadiusXZ: s.cullRadiusXZ ?? 0,
      cullRadiusY: s.cullRadiusY ?? 0,
      groupSize: state >> 4,
      // src: worldobject.c:gfx_buildDrawLists (outside a cutscene that binds it: !(effectFlags & 0x100) ||
      // !zone_isPointHiddenFromView(x, z, view))
      zoneCulled: ((s.effectFlags ?? 0) & 0x100) !== 0,
      // src: levelobjects.c:level_prepareObjects (state & 1: math_transformPoint into the s16 vertices, normals kept),
      // worldobject.c:gfx_updateObjectMatrices (an identity matrix for it)
      cpuTransformed: (state & 1) === 1,
      settingsFrom: s.settingsFrom,
    };
    objects.push(o);
    if (skipped) count(objReasons, skipped);
    else if (hidden) count(objReasons, hidden);
  });
  objectCullRadii(ex, objects, geoFile, warnings);

  // ---- characters (the spawn table) ---------------------------------------------------------------------------
  const characters: PlacedCharacter[] = [];
  const charReasons: Record<string, number> = {};
  const poses = new Map<number, CharacterPose>();
  const settled = new Map<string, CharacterPose | null>();
  const recId = bankAssetId(ex, 0x0e, level);
  let recs: SpawnRecordsValue | null = null;
  if (recId) {
    try {
      recs = (await ex.decode(recId)).value as SpawnRecordsValue;
    } catch (e) {
      warnings.push(`${recId}: ${(e as Error).message}`);
    }
  }
  const base = baseSpawnRecords(ex, level);
  // collision_spawnObject: collision_createPartSet(obj, spawn->partSet, 1.0f, 0) after collision_allocAnimState(obj, 0, ...),
  // so the parts see the owner in anim 0 (Actor.animseq.uh = 0).
  let partSets: ReturnType<typeof decodePartSets> | null | undefined;
  const partsOf = (type: number, set: number) => {
    if (!set || type === 0xff) return undefined;
    if (partSets === undefined) {
      try {
        partSets = ex.memo('partsets:value', (ex) => decodePartSets(ex));
      } catch (e) {
        warnings.push(`part sets: ${(e as Error).message}`);
        partSets = null;
      }
    }
    if (!partSets) return undefined;
    const ps = partSets;
    return resolveParts(ps.table, [set], { type, drawtype: ps.drawTypes[type] ?? 0, anim: 0 }, { usModel: (m) => ps.usIds[m] });
  };
  const place = (c: Omit<PlacedCharacter, 'asset' | 'pose' | 'matrix' | 'typeName'> & { vtilt: number; spawnCull: number; objFlags: number }): PlacedCharacter => {
    const asset = c.type === 0xff ? null : (ex.retailAsset([0x01, c.type])?.id ?? null);
    const pose = asset ? spawnPose(ex, c.type, poses) : { kind: 'bind' as const, note: 'no model' };
    const gamePose = asset ? settledPose(ex, c.type, c.player === 1, settled) : undefined;
    const cull = asset ? actorCull(ex, c.type, level, c.spawnCull, c.objFlags, c.scale[0]) : undefined;
    const matrix = actorRootMtx(c.pos[0], c.pos[1], c.pos[2], c.vtilt, c.theta, 0, c.scale[0], c.scale[1], asset ? rootOffsetYOf(ex, c.type) : 0);
    if (!finiteMtx(matrix)) warnings.push(`character ${c.record}: non-finite transform`);
    const { vtilt: _v, spawnCull: _c, objFlags: _f, ...rest } = c;
    const parts = asset ? partsOf(c.type, c.partSet) : undefined;
    if (parts?.missing.length) warnings.push(`character ${c.record}: part set ${parts.missing.join(', ')} is not in gPartSets`);
    // The LOD models other than the type itself (actor_selectLod: collision_setObjectModel(index, modelIds[lod], 0)
    // swaps the model, with its own bones and root offset; the anim keeps running).
    const lodModels =
      cull && new Set(cull.lods).size > 1
        ? cull.lods.map((t) => {
            const id = ex.retailAsset([0x01, t])?.id ?? null;
            if (t === c.type || !id) return null;
            return {
              type: t,
              asset: id,
              matrix: actorRootMtx(c.pos[0], c.pos[1], c.pos[2], c.vtilt, c.theta, 0, c.scale[0], c.scale[1], rootOffsetYOf(ex, t)),
              pose: spawnPose(ex, t, poses),
              gamePose: settledPose(ex, t, c.player === 1, settled),
            };
          })
        : undefined;
    return { ...rest, typeName: typeName(c.type), asset, pose, gamePose, cull, lodModels, matrix, parts, skipped: asset ? undefined : c.type === 0xff ? 'type 0xFF: no model (drawtype 3)' : `bank 0x01 has no model ${c.type}` };
  };
  // Player 1 at spawn point 0: base record 0 (level_loadSpawnTable gives player type 0 Conker's model and clears
  // `removed`; collision_spawnObject copies its scales), moved by player_moveToSpawn.
  const sp0 = d.spawnPoints[0];
  const b0 = base.records[0];
  const baseWhere = `${base.table === 'multi' ? 'multiplayer' : 'single-player'} base table (basespawns.c), ROM 0x${base.rom.toString(16).toUpperCase()}`;
  if (sp0 && b0) {
    let vtilt = (sp0.tilt * 360) >> 8;
    while (vtilt > 180) vtilt -= 360;
    const langle = (sp0.facing << 8) & 0xffff;
    const theta = (((langle + 0x4000) << 16) >> 16) * (360 / 65536);
    const type = playerCharacterType(level);
    characters.push(
      place({
        record: -1, base: 0, player: 1, type, pos: [...sp0.pos], theta, vtilt, scale: [b0.xz_scale, b0.y_scale], atLoad: true,
        why: `player 1 at spawn point 0 (the spawn point depends on how the level is entered); record 0 of the ${baseWhere}`,
        interaction: b0.interactionName ?? `${b0.interaction_state}`, partSet: b0.partSet, partSetName: b0.partSetName ?? '', uniqueId: b0.unique_id, flags: b0.flags,
        spawnCull: b0.cullDistance, objFlags: b0.objFlags,
        maxLights: actorMaxLights(b0.maxLights, true),
      }),
    );
  }
  // The other base records: player slots (interaction_state ACTOR_TYPE_PLAYER) are filled only for the players of a
  // match (gPlayerCount); the rest keep removed = 1 and spawn when a task asks.
  for (const b of base.records.slice(1)) {
    if (b.interaction_state === ACTOR_TYPE_PLAYER) continue;
    const c = place({
      record: -1, base: b.index, type: b.type, pos: [b.x, b.y, b.z], theta: ((((b.angle << 8) & 0xffff) + 0x4000) * 360) / 65536, vtilt: 0,
      scale: [b.xz_scale, b.y_scale], atLoad: b.removed !== 1 && b.x !== 0x7fff,
      why: `record ${b.index} of the ${baseWhere}; ${b.removed === 1 ? 'removed = 1: spawned when a task asks (script_spawnActor)' : 'spawned at load'}`,
      interaction: b.interactionName ?? `${b.interaction_state}`, partSet: b.partSet, partSetName: b.partSetName ?? '', uniqueId: b.unique_id, flags: b.flags,
      spawnCull: b.cullDistance, objFlags: b.objFlags,
      maxLights: actorMaxLights(b.maxLights, false),
    });
    characters.push(c);
    count(charReasons, c.skipped ?? (c.atLoad ? 'spawned at load (collision_trySpawnRecords)' : 'removed = 1: spawned when a task asks (script_spawnActor)'));
  }
  for (const r of recs?.records ?? []) {
    const theta = ((((r.angle << 8) & 0xffff) + 0x4000) * 360) / 65536;
    const conds: string[] = [];
    if (r.flags & 6) {
      const range = r.flags & 6;
      // src: spawn.c:collision_trySpawnRecord (radii 650, 1300, 2750: their squares 422500, 1690000, 7562500)
      conds.push(`only with a player within ${range === 2 ? 650 : range === 4 ? 1300 : 2750} units in x/z`);
    }
    if (r.flags & 8) conds.push('only while off-screen');
    let why: string;
    let atLoad = false;
    if (r.removed === 1) why = 'removed = 1: spawned when a task asks (script_spawnActor)';
    else if (r.x === 0x7fff) why = 'x = 0x7FFF: disabled';
    else {
      atLoad = true;
      why = conds.length ? `spawned at load, ${conds.join(' and ')}` : 'spawned at load (collision_trySpawnRecords)';
    }
    const c = place({
      record: r.index, type: r.type, pos: [r.x, r.y, r.z], theta, vtilt: 0, scale: [r.xz_scale, r.y_scale], atLoad, why,
      interaction: r.interactionName ?? ACTOR_TYPE[r.interaction_state] ?? `${r.interaction_state}`, partSet: r.partSet, partSetName: r.partSetName ?? '',
      uniqueId: r.unique_id, flags: r.flags, spawnCull: r.cullDistance, objFlags: r.objFlags,
      maxLights: actorMaxLights(r.maxLights, false),
    });
    characters.push(c);
    count(charReasons, c.skipped ?? why);
  }

  // ---- markers ------------------------------------------------------------------------------------------------
  const zones = d.zones.map((z) => ({
    index: z.index, type: z.type, typeName: z.typeName, area: z.areaType, areaName: ZONE_AREA_TYPE[z.areaType] ?? `${z.areaType}`,
    pos: [z.x, z.y, z.z] as [number, number, number], size: [z.xSize, z.ySize, z.zSize] as [number, number, number],
    pitch: z.pitch, yaw: z.yaw, inactive: z.inactive, data: [z.data1, z.data2, z.data3] as [number, number, number],
  }));
  const aimPoints = d.aimPoints.map((a) => ({ index: a.index, pos: [a.x, a.y, a.z] as [number, number, number], radius: a.radius }));
  const ungrouped = d.objects.length;
  const linkGroups = d.linkGroups.map((g) => ({
    index: g.index,
    members: g.members.map((m) => {
      // src: linkgroups.c:player_offsetLinkGroupObjects (kind 2 + gUngroupedObjectCount), mpgame.c:mp_fireLinkGroup (kind 3)
      const pos =
        m.kind === 2 ? (objects[ungrouped + m.index]?.pos ?? null) : m.kind === 3 ? (aimPoints[m.index]?.pos ?? null) : null;
      return { kind: m.kind, kindName: m.kindName ?? `kind ${m.kind}`, index: m.kind === 2 ? ungrouped + m.index : m.index, pos };
    }),
  }));
  const spawnPoints = d.spawnPoints.map((s) => ({ index: s.index, pos: [...s.pos] as [number, number, number], facing: s.facing, tilt: s.tilt, eye: [s.cameraEye.x, s.cameraEye.y, s.cameraEye.z] as [number, number, number] }));
  const camPoses = d.camPoses.map((c) => ({ index: c.index, pos: [c.x, c.y, c.z] as [number, number, number], pitch: c.pitch, yaw: c.yaw, roll: c.roll }));
  const cylinders = d.cylinderSets.flatMap((s) => s.cylinders.map((c, i) => ({ set: s.index, id: s.id, index: i, x: c.x, y: c.y, z: c.z, h: c.h, radius: c.radius, keepOut: c.keepOut })));
  let pathGraph: LevelScene['pathGraph'] = null;
  const pgId = bankAssetId(ex, 0x19, level);
  if (pgId) {
    try {
      const g = (await ex.decode(pgId)).value as PathGraph;
      pathGraph = { asset: pgId, nodes: g.nodes.map((n) => ({ index: n.index, pos: [n.x, n.y, n.z], layer: n.layer, id: n.id, type: n.type })), edges: g.edges };
    } catch (e) {
      warnings.push(`${pgId}: ${(e as Error).message}`);
    }
  }
  const spawnPaths = (recs?.paths?.paths ?? []).map((p) => ({ record: p.record, points: p.points.map((q) => [q.x, q.y, q.z] as [number, number, number]) }));

  // ---- collision ----------------------------------------------------------------------------------------------
  let map0: CollisionMap | null = null;
  let map1: CollisionMap | null = null;
  if (geoFile) {
    try {
      map0 = collisionMap(levelModelBytes(geoFile, 0), true, warnings, 'collision map 0');
      map1 = collisionMap(levelModelBytes(geoFile, 3), false, warnings, 'collision map 1');
    } catch (e) {
      warnings.push(`collision: ${(e as Error).message}`);
    }
  }
  const map2 = objectCollision(ex, objects, geoFile, warnings);
  const tree = d.pvs?.tree ?? (geoFile ? levelQuadTree(ex, level) : null);
  const cells = (tree?.cells ?? []).map((c) => ({ x: c.x, z: c.z, half: c.half, minY: c.minY, maxY: c.maxY, tris: c.tris }));
  // src: floor.c, zonetree.c, cullleveldl.s (visibility.ts): the zone tree is this quadtree, with the bitmap's rows
  const zoneTree = tree ? buildZoneTree(tree, level, d.pvs?.tree ? d.pvs : null) : null;

  // ---- lights, sky --------------------------------------------------------------------------------------------
  const zoneBytes = (() => {
    const id = bankAssetId(ex, 0x0c, level, 5);
    try {
      return id ? ex.unpacked(id) : undefined;
    } catch {
      return undefined;
    }
  })();
  const setup = levelLightSetup(zoneBytes, setupRoutine(h?.setupCallback), levelLightContext(ex, level));
  const world = actorLights(setup, false);
  const actor = actorLights(setup, true);
  const tables = (() => {
    try {
      return readGameTables(ex.game, ex.version);
    } catch {
      return undefined;
    }
  })();
  const sky = h
    ? levelSky(level, h, d.sky, tables?.seed ?? 1n, (id) => {
        const a = ex.asset(`tex/${id}`);
        try {
          return a ? ex.unpacked(a) : undefined;
        } catch {
          return undefined;
        }
      }, warnings)
    : null;

  // The floor material under each character (Actor.floorMaterial), for its ambient (runtime/lights.ts:actorLights).
  if (map0?.materials) for (const c of characters) c.floorMaterial = floorMaterialAt(map0, c.pos);

  // ---- bounds and the start camera -------------------------------------------------------------------------------
  const min: [number, number, number] = [Infinity, Infinity, Infinity];
  const max: [number, number, number] = [-Infinity, -Infinity, -Infinity];
  const grow = (p: ArrayLike<number>) => {
    for (let k = 0; k < 3; k++) {
      if (!Number.isFinite(p[k])) continue;
      min[k] = Math.min(min[k], p[k]);
      max[k] = Math.max(max[k], p[k]);
    }
  };
  if (map0) for (let i = 0; i < map0.triangles.length; i += 3) grow(map0.triangles.subarray(i, i + 3));
  for (const o of objects) grow(o.pos);
  for (const c of characters) grow(c.pos);
  for (const s of spawnPoints) grow(s.pos);
  const bounds = Number.isFinite(min[0]) ? { min, max } : null;
  const startCamera = sp0 ? { eye: spawnPoints[0].eye, target: [sp0.pos[0], sp0.pos[1] + 60, sp0.pos[2]] as [number, number, number] } : null;

  const summary: SceneSummary = {
    objects: {
      total: objects.length,
      drawn: objects.filter((o) => o.drawn).length,
      hidden: objects.filter((o) => !o.drawn && !o.skipped).length,
      skipped: objects.filter((o) => o.skipped).length,
      reasons: objReasons,
    },
    characters: {
      records: recs?.records.length ?? 0,
      base: characters.filter((c) => c.base !== undefined && !c.player).length,
      atLoad: characters.filter((c) => c.record >= 0 && c.atLoad && !c.skipped).length,
      scripted: characters.filter((c) => c.record >= 0 && !c.atLoad).length,
      skipped: characters.filter((c) => c.record >= 0 && c.skipped).length,
      reasons: charReasons,
    },
    parts: {
      characters: characters.filter((c) => c.parts).length,
      shown: characters.reduce((n, c) => n + (c.parts?.parts.filter((p) => p.shown).length ?? 0), 0),
      attachments: characters.reduce((n, c) => n + (c.parts?.parts.filter((p) => p.shown && p.kind === 'attachment').length ?? 0), 0),
      children: characters.reduce((n, c) => n + (c.parts?.parts.filter((p) => p.shown && p.kind === 'child').length ?? 0), 0),
      removed: characters.reduce((n, c) => n + (c.parts?.parts.filter((p) => !p.shown).length ?? 0), 0),
    },
  };

  return {
    level,
    levelName: d.levelName,
    geometry: geoAsset?.id ?? null,
    meshes,
    header: h
      ? {
          nearPlane: h.nearPlane, farPlane: h.farPlane, background: [h.backgroundRed, h.backgroundGreen, h.backgroundBlue], skyMode: h.skyMode,
          skyTextureSet: h.skyTextureSet, tintPreset: h.tintPreset, setupCallback: h.setupCallback, updateCallback: h.updateCallback,
        }
      : null,
    fog,
    lights: {
      ambient: world.ambient, actorAmbient: actor.ambient, actorDirectional: actor.directional, from: setup.from,
      // light_getAmbientAt dims the ambient by bits 5-6 of the actor's floor material: the colours for each of the four
      actorByFloorShade: [0, 1, 2, 3].map((k) => actorLights(setup, true, k << 5)),
    },
    sky,
    objects,
    characters,
    zones,
    aimPoints,
    linkGroups,
    spawnPoints,
    camPoses,
    cylinders,
    pathGraph,
    spawnPaths,
    collision: { map0, map1, map2, cells },
    zoneTree,
    bounds,
    startCamera,
    summary,
    warnings,
  };
}

/** The world-space corners of an object's placement: its position moved by its matrix (for tests and bounds). */
export const objectOrigin = (m: Mtx): [number, number, number] => transformPoint(m, 0, 0, 0);
