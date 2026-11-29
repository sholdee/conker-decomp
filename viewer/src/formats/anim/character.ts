// A character model's animations and vertex morphs, as the game finds them, for the animated glTF export and the
// model view's player.
//
// src: src/game/Model/ModelLoad/modelload.c:model_getAnimGroupLeader, model_loadAnimTable (the table is bank 0F
//      [group leader])
// src: src/game/Collision/Spawn/spawn.c:collision_setObjectModel (Actor.animBankTable = rom_findPath(0, 2, 2,
//      baseCharacterType), with baseCharacterType from player_getBaseCharacterType)
// src: src/game/Player/SpawnPoint/spawnpoint.c:player_getBaseCharacterType (gCharacterTypeGroups: NOT the rows of
//      gModelAnimGroups, so a model can take its table from one index and its clips from another)
// src: src/game/Actor/ActorMotion/actormotion.c:actor_playAnim, actor_startAnimState (anim -> table entry -> the clip's
//      header entry entry[0] and frames entry entry[0] + 1 of bank 02 [actor->baseCharacterType]; >= 30000 stops)
// src: src/game/Anim/VertexMorph/vertexmorph.c:anim_morphVertices (the morphed vertices: gModelVtxIndices[id][part] on)

import type { Explorer } from '../../core/explorer.ts';
import { CHARACTER_TYPE } from '../../gen/names.ts';
import { ANIM_STATE_PROCS, TIMED_EVENT_PROCS } from '../../gen/procs.ts';
import type { DlResult } from '../../n64/dl.ts';
import type { GltfClip, GltfMorph } from '../../render/gltf.ts';
import type { Bone as ModelBone } from '../model/common.ts';
import type { Bone } from './eval.ts';
import { ANIM_FPS, sampleClipTRS, type ClipSource } from './export.ts';
import { frameCountFor, parseAnimHeader } from './header.ts';
import { baseCharacterType, MODEL_ANIM_GROUPS } from './index.ts';
import { decodeMorph, modelVertices, VTX_MORPH_GROUPS } from './morph.ts';
import { sineTable } from './sine.ts';
import { decodeAnimTable } from './table.ts';

/** model_getAnimGroupLeader: the first model of the gModelAnimGroups row that holds `id`, else `id`. */
export function animGroupLeader(id: number): number {
  return MODEL_ANIM_GROUPS.find((g) => g.includes(id))?.[0] ?? id;
}

/** One animation a character can play: an anim table entry, or a clip of its bank 02 set that no entry plays. */
export interface CharacterAnim {
  /** Stable key for links: the anim id in decimal, or 'c' + clip for a clip no entry plays. */
  key: string;
  /** The anim id (index in the model's anim table, what actor_playAnim takes), or null. */
  anim: number | null;
  /** Clip number: the header entry / 2. */
  clip: number;
  /** Asset ids of the clip's header and frames entries. */
  header: string;
  frames: string;
  name: string;
  /** AnimInstance.numFrames for this anim (frameCountFor). */
  numFrames: number;
  flags: number;
  /** The gAnimStateProcs handler run at the last frame. */
  state?: number;
  stateProc?: string;
  /** Timed events (time in frames) before the 900 end marker. */
  events: { time: number; id: number; proc: string; parameter: number }[];
}

export interface CharacterAnims {
  model: number;
  /** model_getAnimGroupLeader(model): the bank 0F index of the anim table. */
  leader: number;
  /** player_getBaseCharacterType(model): the bank 02 index the clips come from. */
  clipBank: number;
  /** The anim table asset, when there is one. */
  table?: string;
  anims: CharacterAnim[];
  /** Entries and clips that cannot play on this model, with the reason. */
  skipped: { name: string; reason: string }[];
}

const hex3 = (n: number) => `0x${n.toString(16).toUpperCase().padStart(3, '0')}`;
export const animName = (anim: number) => `anim ${hex3(anim)}`;

/** The animations of character model `model` whose clips fit its `numBones` bones. */
export function characterAnims(ex: Explorer, model: number, numBones: number): CharacterAnims {
  return ex.memo(`anim:character:${model}:${animGroupLeader(model)}:${baseCharacterType(model)}:${numBones}`, () => listAnims(ex, model, numBones));
}

function listAnims(ex: Explorer, model: number, numBones: number): CharacterAnims {
  const leader = animGroupLeader(model);
  const bank = baseCharacterType(model);
  const out: CharacterAnims = { model, leader, clipBank: bank, anims: [], skipped: [] };
  const tableAsset = ex.retailAsset([0x0f, leader]);
  const entries = (() => {
    if (!tableAsset) return [];
    try {
      return decodeAnimTable(ex.unpacked(tableAsset)).table.entries;
    } catch (e) {
      out.skipped.push({ name: 'anim table', reason: (e as Error).message });
      return [];
    }
  })();
  if (tableAsset) out.table = tableAsset.id;
  const headers = new Map<number, ReturnType<typeof parseAnimHeader> | string>();
  const header = (k: number) => {
    if (!headers.has(k)) {
      const ha = ex.retailAsset([0x02, bank, k]);
      const fa = ex.retailAsset([0x02, bank, k + 1]);
      let r: ReturnType<typeof parseAnimHeader> | string;
      if (!ha) r = 'no clip header entry';
      else {
        try {
          r = parseAnimHeader(ex.unpacked(ha));
          if (r.numBones !== numBones) r = `the clip animates ${r.numBones} bones, the model has ${numBones}`;
          else if (r.frameSize && !(fa && ex.unpacked(fa).length)) r = 'the frames entry is empty';
        } catch (e) {
          r = (e as Error).message;
        }
      }
      headers.set(k, r);
    }
    return headers.get(k)!;
  };
  const used = new Set<number>();
  entries.forEach((e, anim) => {
    if (e.asset >= 30000) return; // stops the animation (actor_startAnimState)
    const h = header(e.asset);
    used.add(e.asset);
    if (typeof h === 'string') return out.skipped.push({ name: animName(anim), reason: h });
    out.anims.push({
      key: String(anim),
      anim,
      clip: e.asset >> 1,
      header: ex.retailAsset([0x02, bank, e.asset])!.id,
      frames: ex.retailAsset([0x02, bank, e.asset + 1])?.id ?? '',
      name: animName(anim),
      numFrames: Math.max(1, frameCountFor(h, model, anim)),
      flags: h.flags,
      state: e.state,
      stateProc: ANIM_STATE_PROCS[e.state] || undefined,
      events: e.events.filter((v) => v.time < 900).map((v) => ({ ...v, proc: TIMED_EVENT_PROCS[v.id] ?? '' })),
    });
  });
  // Clips of the bank 02 set that no entry plays.
  const n = ex.retailNode([0x02, bank])?.children?.length ?? 0;
  for (let k = 0; k + 1 < n; k += 2) {
    if (used.has(k)) continue;
    const h = header(k);
    const name = `clip ${k >> 1}`;
    if (typeof h === 'string') {
      out.skipped.push({ name, reason: h });
      continue;
    }
    out.anims.push({ key: `c${k >> 1}`, anim: null, clip: k >> 1, header: ex.retailAsset([0x02, bank, k])!.id, frames: ex.retailAsset([0x02, bank, k + 1])?.id ?? '', name: `${name} (no anim plays it)`, numFrames: Math.max(1, frameCountFor(h, model)), flags: h.flags, events: [] });
  }
  return out;
}

/** The clip data the evaluator reads, for one anim. */
export function clipSource(ex: Explorer, a: CharacterAnim): ClipSource {
  const ha = ex.asset(a.header)!;
  const fa = ex.asset(a.frames);
  return { header: parseAnimHeader(ex.unpacked(ha)), frames: fa ? ex.unpacked(fa) : new Uint8Array(0), numFrames: a.numFrames, sine: sineTable(ex) };
}

/** The model's bone records as the evaluator takes them. */
export const evalBones = (bones: ModelBone[]): Bone[] => bones.map((b) => ({ parent: b.parent, matrix: b.matrix, channel: b.channel, pos: b.offset }));

/**
 * Every animation of the model as glTF clips: 30 Hz samples of frames 0 .. numFrames - 1 and one more at
 * numFrames / 30 s with the pose the game blends to after the last frame (frame 0). Root motion (clip flag 0x40)
 * becomes a +Z translation of the model root (docs/formats/anim.md, "Root motion in the glTF export").
 */
export function characterGltfClips(ex: Explorer, model: number, bones: ModelBone[]): { clips: GltfClip[]; list: CharacterAnims } {
  const list = characterAnims(ex, model, bones.length);
  const eb = evalBones(bones);
  const clips = list.anims.map((a): GltfClip => {
    const trs = sampleClipTRS(clipSource(ex, a), eb, { closeLoop: true });
    let root: Float32Array | undefined;
    if (trs.rootMotion) {
      root = new Float32Array(trs.rootMotion.length * 3);
      trs.rootMotion.forEach((z, i) => (root![i * 3 + 2] = z));
    }
    return {
      name: a.name,
      times: trs.times,
      bones: trs.bones,
      root,
      extras: {
        anim: a.anim,
        clip: a.clip,
        source: a.header,
        numFrames: a.numFrames,
        fps: ANIM_FPS,
        // The high nibble of header[7] (the low nibble is the root Z width).
        flags: a.flags & 0xf0,
        rootMotion: !!root,
        stateProc: a.stateProc ?? null,
        events: a.events.map((e) => ({ frame: Number(e.time.toFixed(4)), proc: e.proc || `#${e.id}`, parameter: e.parameter })),
      },
    };
  });
  return { clips, list };
}

/** The vertex morph group of a model (gVtxMorphGroups), or -1. LOD models morph the base model, not themselves. */
export const morphGroupOf = (model: number) => VTX_MORPH_GROUPS.findIndex((g) => g.kind === model);

/**
 * One morph target per keyframe of the model's morph group: the offset of each mesh vertex from the model's own
 * vertex to the keyframe's (0 for the vertices no part covers). Mesh vertices map to model vertices by the offset
 * their Vtx was read from (segments 0 and 1 are the model file; vertex i is at 0x38 + 16 i).
 */
export function characterMorphs(ex: Explorer, model: number, mesh: DlResult): GltfMorph[] {
  const g = morphGroupOf(model);
  if (g < 0 || !mesh.vtxOffsets) return [];
  const grp = VTX_MORPH_GROUPS[g];
  const mv = modelVertices(ex, model);
  if (!mv) return [];
  const parts = grp.partVtxCounts.map((count, p) => ({ start: mv.partStarts[p], count, p })).filter((x) => x.start !== undefined);
  const out: GltfMorph[] = [];
  for (let k = 0; k < grp.frameCount; k++) {
    const keys = parts.map(({ p, start, count }) => {
      const a = ex.retailAsset([0x13, g, p, k]);
      return { start, count, positions: a ? decodeMorph(ex.unpacked(a), g, p).positions : null };
    });
    out.push({ name: `morph ${k}`, deltas: morphDeltas(mesh, mv.positions, keys) });
  }
  return out;
}

/**
 * The offset of each mesh vertex from the model's own vertex (`file`: x, y, z per model vertex) to its keyframe
 * position, for parts that start at model vertex `start`. 0 where no part covers the vertex.
 * src: vertexmorph.c:anim_morphVertices (vtx = &vtxBase[gModelVtxIndices[id][part]]; vtx[i].v.ob = to[i] at blend 1)
 */
export function morphDeltas(mesh: DlResult, file: Int16Array, parts: { start: number; count: number; positions: Int16Array | null }[]): Float32Array {
  const deltas = new Float32Array(mesh.vertexCount * 3);
  if (!mesh.vtxOffsets || !mesh.vtxSegments || !mesh.vtxSegmentLabels) return deltas;
  const fileLabel = mesh.vtxSegmentLabels.indexOf('file');
  for (let vi = 0; vi < mesh.vertexCount; vi++) {
    if (mesh.vtxSegments[vi] !== fileLabel) continue;
    const fi = (mesh.vtxOffsets[vi] - 0x38) / 16;
    if (!Number.isInteger(fi) || fi < 0) continue;
    for (const { start, count, positions: K } of parts) {
      if (!K || fi < start || fi >= start + count) continue;
      const j = fi - start;
      for (let c = 0; c < 3; c++) deltas[vi * 3 + c] = K[j * 3 + c] - file[fi * 3 + c];
    }
  }
  return deltas;
}

export const characterName = (model: number) => CHARACTER_TYPE[model] ?? `model 0x${model.toString(16).toUpperCase()}`;
