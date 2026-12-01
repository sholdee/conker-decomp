// The parts of a character: what collision_createPartSet makes of the part sets an actor gets, and the matrices the
// game draws each part with. Pure: the inputs are the decoded part set table (runtime/partsets.ts), the owner's model
// and animation state, and the owner's bone matrices; the output is plain data. docs/formats/models.md, "Part sets
// and attachments".
//
// Two kinds of part (PartDef.type):
//  - 0, a child object: a second actor with a bank 01 model, whose root matrix is a bone matrix of its parent
//    (collision_createChildObject; actor_buildRootMatrix with attach_char set). It plays its own anim (PartDef.unk6).
//  - 1 or 2, an attachment: a bank 09 model drawn with a bone matrix of its owner (attach_add, attach_updateAll,
//    attach_getMatrices, attach_draw). Type 2 also gets an AnimInstance: the bank 0A animation set PartDef.unk6,
//    whose bones are built on the owner's bone matrix (anim_createInstance, anim_updateInstance).
//
// src: src/game/Collision/Spawn/spawn.c:collision_createPartSet, collision_createChildObject, collision_spawnObject
// src: src/game/Attach/Attachment/attachment.c:attach_add, attach_updateAll, attach_getMatrices, attach_draw,
//      attach_applyOwnerEffects, gAttachHooks and the hooks
// src: src/game/Anim/AnimInstance/animinstance.c:anim_createInstance, anim_updateInstance
// src: src/game/Actor/ObjectUpdate/objectupdate.c:actor_buildRootMatrix (the attach_char branch)
// src: src/game/Bone/BoneCommands/bonecommands.c:bone_collapseMaskedBones (Actor.hiddenBones)

import type { VersionId } from '../core/versions.ts';
import { heldPropChoice, type HeldPropAtt } from '../gen/heldprop.ts';
import { ATTACH_HOOKS } from '../gen/procs.ts';
import { mul, rotateRPY, rotScale } from '../formats/level/transforms.ts';
import type { PartDef, PartSetTable } from './partsets.ts';

/** What the part code reads of the owning actor. Unknown gameplay values take the defaults named in `notes`. */
export interface PartOwner {
  /** Actor.character_type (enum CharacterType). */
  type: number;
  /** Actor.drawtype: ModelDef.drawType at spawn (collision_applyModelDefaults). */
  drawtype: number;
  /** Actor.animseq.uh: the anim id the owner plays. Undefined: no animation (the bind pose). */
  anim?: number;
  /** The owner's AnimInstance.frame[0] (attach_hookSpawnProjectile). Default 0. */
  frame?: number;
  /** Actor.speed (attach_hookHeldProp, model 0x85). Default 0: standing. */
  speed?: number;
  /** Actor.ygrav (model 0x91 thrown). Default 6, collision_spawnObject's. */
  ygrav?: number;
  /** Actor.taskint[0..2]: script state. Default 0. */
  taskint?: [number, number, number];
  /** gCutsceneStates[0] == 1: several hooks keep their attachment unchanged during a cutscene. */
  cutscene?: boolean;
}

/** The animation a part plays. */
export interface PartAnim {
  /** 0x0A: an AnimInstance clip ([0x0A][set][id * 2] and + 1); 0x02: a child object's clip of its own anim table. */
  bank: 0x0a | 0x02;
  /** Bank 0A: the animation set (PartDef.unk6). Bank 02: the child's CharacterType (its anim table and clips). */
  set: number;
  /** The anim id: the clip number of a bank 0A set, or the index in the child's anim table. */
  id: number;
  /**
   * How its frame runs: `owner` copies the owner's frame each update (attach_hookHeldProp, attach_hookFollowAnim; held
   * at the clip's last frame), `free` loops at the part's own speed from its creation, `once` plays once and the hook
   * then removes the part (attach_hookPlayOnce).
   */
  clock: 'owner' | 'free' | 'once';
  /** Frames per game frame for `free` (anim_play speed: 1 for an AnimInstance, collision_createPartSet's speed for a child). */
  speed: number;
  /** flag8000: the clip holds its last frame instead of looping. */
  hold: boolean;
}

/**
 * How the part's matrix comes from the owner's (attach_updateAll, attach_getMatrices; objectupdate.c for a child):
 *  - `bone`: segment 3 points into the owner's own matrices: display list matrix k is owner slot `bone + k`;
 *  - `own`: its own copy of the bone matrix (flags 4), column 3 cleared, turned by rotZ;
 *  - `unscaled`: its own copy with each row rescaled to length `scale` (ModelAttachment.unk16 == 4);
 *  - `follow`: a matrix of the first attachment of `parentSet` (the parent's display list matrix `parentMtx` and on);
 *  - child objects: `scaled` (the bone's rows times the child's scale), `normalized` (rows rescaled to the scale,
 *    unk101 & 4) or `translation` (its own rotation, unk101 & 0x10, at the bone's position).
 */
export type PartMatrixMode = 'bone' | 'own' | 'unscaled' | 'follow' | 'scaled' | 'normalized' | 'translation';

export interface ResolvedPart {
  /** The part set (1-based) and the part's index in it. */
  set: number;
  index: number;
  kind: 'attachment' | 'child';
  /** This ROM's model id: bank 09 for an attachment, bank 01 (CharacterType) for a child object. */
  model: number;
  /** The US bank 09 id of an attachment (the hooks and runtime/attach.ts know the models by it). */
  usModel?: number;
  /** The owner matrix slot the part follows (after the hook: some hooks move it). */
  bone: number;
  mode: PartMatrixMode;
  /** parentSet, parentMtx of a `follow` part, and whether the owner has that set. */
  follows?: { set: number; mtx: number; found: boolean };
  /** ModelAttachment.scale (1 from attach_add) or the child's scale_xz / scale_y. */
  scale: [number, number];
  /** ModelAttachment.rotZ (u16 angle) of an `own` / `unscaled` part. */
  rotZ: number;
  /** The constant part of the transform from the bone: math_mtxRotateRPYF(0, 0, rotZ), row-major, v' = v * M. */
  local: number[];
  anim?: PartAnim;
  /** Display lists the hook hides (ModelAttachment.hiddenDLists). */
  hiddenDLists: number;
  /** seg6Id the hook sets: a .data word name (PartSetsValue.words holds its texture id), or undefined for none. */
  seg6?: string;
  /** seg7Id: only cutscene events set it (seqevents.c, gCutsceneAttachTexIds[i]). */
  seg7?: string;
  /** False when the hook or ownerStates removes the part in this state (the game frees it on its first update). */
  shown: boolean;
  /** Why it is shown or not, and the gameplay defaults it rests on. */
  notes: string[];
  /** Actor.hiddenBones bits that attach_applyOwnerEffects sets on the owner. */
  hidesOwnerBones: number;
  /** ModelAttachment.flags / handler and its hook name; the child's Actor.type. */
  flags: number;
  handler: number;
  handlerName: string;
  /** flags & 2: drawn in the translucent pass (attach_drawView pass 1). */
  translucent: boolean;
  /** The PartDef it came from. */
  def: PartDef;
}

export interface ResolveOptions {
  /** This ROM's bank 09 id -> the US id (formats/anim/instance.ts:usBank09Id). Identity when absent. */
  usModel?: (model: number) => number | undefined;
  /**
   * The ROM's version, for the hooks whose C differs by version (attach_hookHeldProp, in US bank 09 ids: `usModel`). US
   * when absent. ECTS gets the branches that its VERSION selects (unproven: no ECTS code is matched).
   */
  version?: VersionId;
}

export interface ResolvedParts {
  parts: ResolvedPart[];
  /** Actor.hiddenBones after attach_applyOwnerEffects of the shown attachments. */
  ownerHiddenBones: number;
  /** Set ids that are not in the table. */
  missing: number[];
}

const HANDLER_NOTES: Record<number, string> = {
  3: 'attach_hookFrameTile sets the tile size of its 4th G_SETTILESIZE from the owner\'s frame (not ported)',
  7: 'attach_hookRemoveWhenDry removes it 30 ticks after the owner leaves the water (gameplay; shown)',
  8: 'attach_hookFlashingLight: dark until a script starts the flash (display lists 2 and 3 hidden)',
  10: 'attach_hookSpawnProjectile fires it (and removes it) in owner anim 0x14 past frame 10 or 0x23',
  12: 'func_150DFDD0 fades it while the owner\'s taskint[2] is set (default 0)',
  13: 'attach_scrollTile scrolls a tile (not ported)',
  16: 'attach_hookStateEffect starts a beam effect in the set\'s trigger anim (particles, not drawn)',
  17: 'attach_hookScrollTileSound scrolls a tile and plays a sound (not ported)',
  18: 'attach_hookDelayedSound plays a sound (not drawn)',
  21: 'beam_hookSlideTexture slides its texture (not ported)',
  22: 'attach_hookRemoveInWater hides it near the water and removes it in the water (gameplay; shown)',
  23: 'func_15033F0C removes it once the owner puts the item away (gameplay; shown, as while it is out)',
  24: 'func_15033F70 removes it once the owner puts the item away (gameplay; shown, as while it is out)',
};

/** attach_applyOwnerEffects: the hiddenBones bits a model sets on its owner. */
function ownerBones(usModel: number): number {
  switch (usModel) {
    case 0x90:
      return 0x70;
    case 0x8f:
      return 0xe00;
    case 0x5e:
    case 0x85:
      return 0x6000;
  }
  return 0;
}

const ident = (): number[] => [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1];

/**
 * The parts of an actor with part sets `sets` (1-based ids, in the order collision_createPartSet ran them), in owner
 * state `owner`. A part set id that is not in the table is reported in `missing`.
 */
export function resolveParts(table: PartSetTable, sets: readonly number[], owner: PartOwner, opts: ResolveOptions = {}): ResolvedParts {
  const toUs = opts.usModel ?? ((m: number) => m);
  const parts: ResolvedPart[] = [];
  const missing: number[] = [];
  const seen = new Set<number>();
  const state = owner.anim;
  const taskint = owner.taskint ?? [0, 0, 0];
  for (const id of sets) {
    if (seen.has(id)) continue;
    seen.add(id);
    const set = table.sets[id - 1];
    if (!set) {
      missing.push(id);
      continue;
    }
    set.parts.forEach((d, index) => {
      if (d.type === 0) parts.push(childPart(id, index, d, owner));
      else parts.push(attachPart(id, index, d, owner, toUs(d.model), state, taskint, opts.version ?? 'us'));
    });
  }
  // attach_updateAll: an attachment with a parentSet follows attach_find(owner, parentSet, 0), and is freed when the
  // owner has no such attachment. attach_find walks gAttachments from its head, where attach_add puts each new one.
  for (const p of parts) {
    if (!p.follows) continue;
    const parent = [...parts].reverse().find((q) => q.kind === 'attachment' && q.set === p.follows!.set && q.shown);
    p.follows.found = !!parent;
    if (!parent) {
      p.shown = false;
      p.notes.push(`follows matrix ${p.follows.mtx} of part set 0x${p.follows.set.toString(16)}, which the owner does not have: attach_updateAll frees it`);
    }
  }
  let ownerHiddenBones = 0;
  for (const p of parts) if (p.shown) ownerHiddenBones |= p.hidesOwnerBones;
  return { parts, ownerHiddenBones, missing };
}

function childPart(set: number, index: number, d: PartDef, owner: PartOwner): ResolvedPart {
  // collision_createChildObject(parent, bone, model, 0, handler, modelLoadFlags, unk5, unk6, speed): Actor.type = handler,
  // Actor.modelLoadFlags = modelLoadFlags, unk101 = inheritScale = unk5, anim = unk6 (flag8000 when modelLoadFlags & 2).
  const inherit = d.unk5;
  const notes: string[] = [];
  let mode: PartMatrixMode = 'scaled';
  if (inherit & 0x10) {
    mode = 'translation';
    notes.push('unk101 & 0x10: its own rotation (vtilt, theta, lean_angle: 0 at creation; its behaviour turns it) at the bone\'s position');
  } else if (inherit & 4) mode = 'normalized';
  if (inherit === 0) notes.push('scale 1 (inheritScale 0): the bone matrix as it is');
  else notes.push('scale_xz and scale_y of the parent (inheritScale != 0)');
  if (!(inherit & 0x20) && inherit & 0x10) notes.push('actor_updateAttachedPosition copies the parent\'s theta each frame unless unk101 & 0x20');
  return {
    set, index, kind: 'child', model: d.model, bone: d.bone, mode, scale: [1, 1], rotZ: 0, local: ident(),
    anim: { bank: 0x02, set: d.model, id: d.unk6, clock: 'free', speed: 1, hold: (d.modelLoadFlags & 2) !== 0 },
    hiddenDLists: 0, shown: owner.type !== 0xff, notes, hidesOwnerBones: 0, flags: d.modelLoadFlags, handler: d.handler,
    handlerName: `Actor.type ${d.handler}`, translucent: false, def: d,
  };
}

function attachPart(set: number, index: number, d: PartDef, owner: PartOwner, us: number | undefined, state: number | undefined, taskint: [number, number, number], version: VersionId): ResolvedPart {
  const notes: string[] = [];
  const usModel = us ?? -1;
  // attach_add: a private matrix for unk16 == 4 or flags & 4.
  const own = d.unk5 === 4 || (d.flags & 4) !== 0;
  const att: HeldPropAtt = { model: usModel, bone: d.bone, parentSet: d.parentSet, parentMtx: d.parentMtx };
  let shown = true;
  let rotZ = 0;
  let hiddenDLists = 0;
  let anim: PartAnim | undefined;
  if (d.type === 2) {
    // anim_createInstance plays anim 0 at speed 1 (anim_play(model, 1, 0, 1.0f, 0.0f, 0)); anim_updateInstance
    // advances it by gFrameDelta every update.
    anim = { bank: 0x0a, set: d.unk6, id: 0, clock: 'free', speed: 1, hold: false };
  }
  const hook = d.handler;
  switch (hook) {
    case 5: {
      // attach_hookHeldProp: the prop's anim from the owner's model and anim id, its frame copied from the owner's.
      // It starts with `if (att->anim == NULL) return 0;`: a prop without an AnimInstance (type 1) keeps its bone,
      // its texture and its place.
      if (!anim) break;
      const r = heldPropChoice(version, { character_type: owner.type, drawtype: owner.drawtype, speed: owner.speed ?? 0, ygrav: owner.ygrav ?? 6, taskint1: taskint[1] }, att, state ?? 0xffff);
      if (r.remove) {
        shown = false;
        notes.push(`attach_hookHeldProp removes it: owner ${owner.type} in anim ${state === undefined ? '(none)' : `0x${state.toString(16)}`} has no prop anim for model 0x${usModel.toString(16)}`);
      }
      if (anim) {
        if (r.animId !== -1) anim.id = r.animId;
        anim.clock = 'owner';
        anim.speed = 0;
        anim.hold = true;
      }
      if (att.seg6Id) notes.push(`attach_hookHeldProp: seg6Id = ${att.seg6Id} (taskint[1] ${taskint[1] ? '!=' : '=='} 0)`);
      break;
    }
    case 6:
      // attach_hookPlayOnce: anim 0 once (flag 1), removed at its last frame.
      if (anim) {
        anim.clock = 'once';
        anim.hold = true;
      }
      notes.push('attach_hookPlayOnce: plays anim 0 once, then removes it');
      break;
    case 9:
      // attach_hookFollowAnim: anim taskint[0] & 0xFF (unless 0xFF) at the owner's frame.
      if (anim) {
        if ((taskint[0] & 0xff) !== 0xff) anim.id = taskint[0] & 0xff;
        anim.clock = 'owner';
        anim.speed = 1;
        anim.hold = true;
      }
      notes.push(`attach_hookFollowAnim: plays the owner's taskint[0] (${taskint[0] & 0xff}, a script value) at the owner's frame`);
      break;
    case 8:
      hiddenDLists = 12;
      break;
    case 10:
      // attach_hookSpawnProjectile: it fires (event_spawnAnimProjectile) and returns 1.
      if ((state === 0x14 && (owner.frame ?? 0) > 10) || state === 0x23) shown = false;
      break;
    case 11:
      // func_15033440: on a drawtype 5 owner, models 0x27 and 0x35 move to bone 0 and spin; 0x29 moves to bone 0.
      if (owner.drawtype === 5 && (usModel === 0x27 || usModel === 0x35 || usModel === 0x29)) {
        att.bone = 0;
        if (usModel !== 0x29) {
          rotZ = 0xaaa * 2;
          notes.push('func_15033440: spins by 0xAAA per tick (shown after one frame)');
        }
      }
      break;
    case 14: {
      // func_1503378C: kept only for model 0x11 in a few owner anims.
      const keep = usModel === 0x11 && state !== undefined && [0x3e, 0x3d, 0x41, 0xd9, 0x138, 0x139].includes(state);
      if (!keep) {
        shown = false;
        notes.push('func_1503378C removes it outside owner anims 0x3D, 0x3E, 0x41, 0xD9, 0x138 and 0x139');
      }
      break;
    }
    case 20:
      if (owner.drawtype === 3) {
        shown = false;
        notes.push('attach_hookRemoveWhenHidden: the owner has drawtype 3');
      }
      break;
    case 7:
    case 22:
    case 23:
    case 24:
      if (owner.cutscene) {
        notes.push(`${ATTACH_HOOKS[hook]} keeps it in a cutscene`);
        break;
      }
      notes.push(HANDLER_NOTES[hook]);
      break;
    default:
      if (HANDLER_NOTES[hook]) notes.push(HANDLER_NOTES[hook]);
  }
  if (hook === 10) notes.push(HANDLER_NOTES[10]);
  // attach_updateAll: ownerStates[0] != 0 keeps it only while the owner plays one of them.
  if (d.ownerStates[0] && shown) {
    const ok = state !== undefined && d.ownerStates.some((s) => s !== 0 && s === state);
    if (!ok) {
      shown = false;
      notes.push(`kept only while the owner plays anim ${d.ownerStates.filter(Boolean).map((s) => `0x${s.toString(16)}`).join(', ')} (ownerStates)`);
    } else notes.push(`kept while the owner plays anim ${d.ownerStates.filter(Boolean).map((s) => `0x${s.toString(16)}`).join(', ')} (ownerStates)`);
  }
  if (us === undefined) notes.push('no US id known for this bank 09 model: its hooks are not applied');
  const mode: PartMatrixMode = att.parentSet ? 'follow' : d.unk5 === 4 ? 'unscaled' : own ? 'own' : 'bone';
  return {
    set, index, kind: 'attachment', model: d.model, usModel: us, bone: att.bone, mode,
    follows: att.parentSet ? { set: att.parentSet, mtx: att.parentMtx, found: false } : undefined,
    scale: [1, 1], rotZ: own ? rotZ : 0, local: own && rotZ ? rotateRPY(0, 0, rotZ * (360 / 65536)) : ident(),
    anim, hiddenDLists, seg6: att.seg6Id, shown, notes, hidesOwnerBones: ownerBones(usModel),
    flags: d.flags, handler: hook, handlerName: ATTACH_HOOKS[hook] || (hook ? `handler ${hook}` : 'none'),
    translucent: (d.flags & 2) !== 0, def: d,
  };
}

// ---- matrices -------------------------------------------------------------------------------------------------------

/** Row `i` of a 4x4 at `o`. */
const rowLen = (m: ArrayLike<number>, o: number, i: number) => Math.hypot(m[o + i * 4], m[o + i * 4 + 1], m[o + i * 4 + 2]);

/** Slot `s` of a matrix array as a 16-element array (identity past the end). */
export function slotOf(m: ArrayLike<number>, s: number): number[] {
  const o = s * 16;
  if (s < 0 || o + 16 > m.length) return ident();
  return Array.from({ length: 16 }, (_, i) => m[o + i]);
}

/**
 * The owner's matrices as drawn: bone_collapseMaskedBones zeroes the 3x3 part of every slot in Actor.hiddenBones
 * after the update pass (game_mainLoop runs it before the frame's task is sent), so the owner's mesh collapses there
 * while the attachments, built in attach_updateAll, still see the full matrices.
 */
export function collapseHiddenBones(m: Float32Array, hidden: number): Float32Array {
  if (!hidden) return m;
  const out = new Float32Array(m);
  const slots = Math.min(32, m.length >> 4);
  for (let b = 0; b < slots; b++) {
    if (!(hidden & (1 << b))) continue;
    for (let r = 0; r < 3; r++) for (let c = 0; c < 3; c++) out[b * 16 + r * 4 + c] = 0;
  }
  return out;
}

/** Inputs of partMatrices besides the part itself. */
export interface PartPoseInput {
  /** The owner's bone matrices in world space (ob_matrix_ptr: anim_buildBoneMatrices with the root), 16 per slot. */
  owner: Float32Array;
  /** The owner's matrices as drawn (collapseHiddenBones), for `bone` parts that point into them. Default `owner`. */
  ownerDrawn?: Float32Array;
  /** The matrices of the parent attachment of a `follow` part (its partMatrices output). */
  parent?: Float32Array;
  /** The parent has an AnimInstance: its matrices are part matrices, and parentMtx picks one. */
  parentAnimated?: boolean;
  /** Evaluates the part's own animation with `root` as the model transform: 16 floats per part matrix. */
  animate?: (root: number[]) => Float32Array | null;
  /** A child object's own rotation for `translation` (math_mtxRotScaleF(vtilt, theta, lean_angle)); default 0. */
  childAngles?: [number, number, number];
  /** The parent's scale_xz and scale_y, for a child with inheritScale. */
  ownerScale?: [number, number];
  /** Matrix slots the part's display lists use (DlResult.matrixIds): how many owner slots a `bone` part reads. */
  slots?: number;
}

/**
 * The matrices the game draws part `p` with this frame, in world space (16 floats per display list matrix slot), or
 * null when there is nothing to follow.
 */
export function partMatrices(p: ResolvedPart, in_: PartPoseInput): Float32Array | null {
  const slots = Math.max(1, in_.slots ?? 1);
  if (p.kind === 'child') {
    const bone = slotOf(in_.owner, p.bone);
    const scale = p.def.unk5 ? (in_.ownerScale ?? [1, 1]) : [1, 1];
    const root = childRoot(bone, p.def.unk5, scale as [number, number], in_.childAngles ?? [0, 0, 0]);
    return in_.animate?.(root) ?? Float32Array.from(root);
  }
  // attach_updateAll: the bone matrix it follows. A follower takes matrix parentMtx of a parent with an AnimInstance
  // (partMtx + parentMtx), else the parent's one matrix (attach_getMatrices' *mtx, parentMtx unused).
  let base: number[];
  if (p.mode === 'follow') {
    if (!in_.parent) return null;
    base = slotOf(in_.parent, in_.parentAnimated === false ? 0 : p.follows!.mtx);
  } else base = slotOf(in_.owner, p.bone);
  // attach_add gives it a matrix of its own for unk16 == 4 or flags & 4, a follower too (attach_getMatrices returns
  // att->mtx before it looks at parentSet).
  const followOwn = p.mode === 'follow' && p.kind === 'attachment' && (p.def.unk5 === 4 || (p.def.flags & 4) !== 0);
  const unscaled = p.mode === 'unscaled' || (followOwn && p.def.unk5 === 4);
  if (p.mode === 'own' || p.mode === 'unscaled' || followOwn || p.anim) {
    let m = base.slice();
    if (unscaled) {
      // Each row rescaled to att->scale (1), the translation kept.
      for (let i = 0; i < 3; i++) {
        const k = p.scale[0] / (rowLen(base, 0, i) || 1);
        for (let j = 0; j < 3; j++) m[i * 4 + j] = base[i * 4 + j] * k;
      }
    }
    m[3] = m[7] = m[11] = 0;
    m[15] = 1;
    if (p.rotZ && (p.mode === 'own' || p.mode === 'unscaled' || followOwn)) m = mul(p.local, m);
    if (p.anim) {
      // anim_updateInstance: the part matrices are built on the attachment's matrix (or the bone's).
      return in_.animate?.(m) ?? Float32Array.from(m);
    }
    return Float32Array.from(m);
  }
  // No matrix of its own: segment 3 points into the owner's matrices (or the parent's) from the bone on.
  const out = new Float32Array(slots * 16);
  for (let k = 0; k < slots; k++) {
    const src = p.mode === 'follow' ? in_.parent! : (in_.ownerDrawn ?? in_.owner);
    out.set(slotOf(src, (p.mode === 'follow' ? p.follows!.mtx : p.bone) + k), k * 16);
  }
  return out;
}

/** actor_buildRootMatrix for an actor with attach_char (objectupdate.c): from the parent's bone matrix. */
export function childRoot(bone: number[], unk101: number, scale: [number, number], angles: [number, number, number]): number[] {
  const m = ident();
  if (!(unk101 & 0x10)) {
    for (let i = 0; i < 3; i++) {
      const s = i === 1 ? scale[1] : scale[0];
      const k = unk101 & 4 ? s / (rowLen(bone, 0, i) || 1) : s;
      for (let j = 0; j < 3; j++) m[i * 4 + j] = bone[i * 4 + j] * k;
    }
  } else {
    const r = rotScale(angles[0], angles[1], angles[2], scale[0], scale[1], scale[0]);
    for (let i = 0; i < 12; i++) m[i] = r[i];
  }
  m[12] = bone[12];
  m[13] = bone[13];
  m[14] = bone[14];
  m[15] = 1;
  return m;
}

/** Inverse of an affine row-major matrix (v' = v * M). */
export function invertAffine(m: ArrayLike<number>): number[] {
  const [a, b, c, , d, e, f, , g, h, i] = [m[0], m[1], m[2], m[3], m[4], m[5], m[6], m[7], m[8], m[9], m[10]];
  const det = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
  const k = det ? 1 / det : 0;
  const r = [
    (e * i - f * h) * k, (c * h - b * i) * k, (b * f - c * e) * k, 0,
    (f * g - d * i) * k, (a * i - c * g) * k, (c * d - a * f) * k, 0,
    (d * h - e * g) * k, (b * g - a * h) * k, (a * e - b * d) * k, 0,
    0, 0, 0, 1,
  ];
  const tx = m[12], ty = m[13], tz = m[14];
  r[12] = -(tx * r[0] + ty * r[4] + tz * r[8]);
  r[13] = -(tx * r[1] + ty * r[5] + tz * r[9]);
  r[14] = -(tx * r[2] + ty * r[6] + tz * r[10]);
  return r;
}

/** Every slot of `m` times `post` (v * M * post): from world space to another. */
export function mulSlots(m: Float32Array, post: ArrayLike<number>): Float32Array {
  const out = new Float32Array(m.length);
  const P = Array.from(post);
  for (let s = 0; s + 16 <= m.length; s += 16) out.set(mul(Array.from(m.subarray(s, s + 16)), P), s);
  return out;
}

/** The frame a part's animation is at, given the owner's frame and the time since the part was made (game frames). */
export function partFrame(a: PartAnim, numFrames: number, ownerFrame: number, age: number): { frame: number; ended: boolean } {
  const n = Math.max(1, numFrames);
  if (a.clock === 'owner') return { frame: Math.min(Math.max(0, ownerFrame), n - 1), ended: false };
  const f = age * a.speed;
  if (a.clock === 'once' || a.hold) return { frame: Math.min(f, n - 1), ended: a.clock === 'once' && f >= n - 1 };
  return { frame: n > 0 ? f % n : 0, ended: false };
}
