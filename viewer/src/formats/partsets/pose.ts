// Poses the resolved parts of one owner for one frame: the world matrices of every part, with the part's own
// animation (an AnimInstance clip of bank 0A, or a child object's clip) evaluated on the matrix the game builds it on.
// Pure: the model view, the level scene, the cutscene playback, the exports and the tests share it.
//
// src: src/game/Attach/Attachment/attachment.c:attach_updateAll (followers after the parts they follow),
//      attach_hookHeldProp (the prop's frame is the owner's, held at its last frame)
// src: src/game/Anim/AnimInstance/animinstance.c:anim_updateInstance (anim_buildBoneMatrices with the part's matrix)

import type { AnimHeader } from '../anim/header.ts';
import { buildBoneMatrices, type Bone } from '../anim/eval.ts';
import { partFrame, partMatrices, collapseHiddenBones, type ResolvedPart } from '../../runtime/attachments.ts';
import type { PartClipRef, PartSetsValue } from './index.ts';

/** A decoded clip (formats/anim AnimClipValue has these). */
export interface PartClip {
  header: AnimHeader;
  frames: Uint8Array;
  numFrames: number;
  sine?: ArrayLike<number> | null;
}

/** What posing needs of a part's model. */
export interface PartModel {
  /** Its bone records (eval order), for an animated part; [] for a one-piece model. */
  bones: Bone[];
  /** Matrix slots its display lists use: 1 + the largest DlResult.matrixIds entry. */
  slots: number;
}

export interface PosePartsInput {
  /** The owner's bone matrices in world space before bone_collapseMaskedBones (16 floats per slot). */
  owner: Float32Array;
  /** Actor.hiddenBones (ResolvedParts.ownerHiddenBones). */
  hiddenBones: number;
  /** The owner's anim frame (AnimInstance.frame[0]). */
  ownerFrame: number;
  /** The owner's scale_xz and scale_y (for child objects that inherit it). */
  ownerScale: [number, number];
  /** Game frames since the part's set was created (the clock of `free` and `once` animations). */
  age: (p: ResolvedPart) => number;
  model: (p: ResolvedPart) => PartModel | undefined;
  clip: (p: ResolvedPart) => PartClip | undefined;
}

export interface PosedPart {
  part: ResolvedPart;
  /** World matrices per display list matrix slot, or null when it is not drawn this frame. */
  matrices: Float32Array | null;
  /** The frame of its own animation, if it has one and its clip is known. */
  frame?: number;
}

/** The clip a part's animation plays, as asset ids (null when the ROM has none). */
export function partClipRef(v: Pick<PartSetsValue, 'animSets' | 'childClips'>, p: ResolvedPart): PartClipRef | null {
  if (!p.anim) return null;
  if (p.anim.bank === 0x0a) return v.animSets[p.anim.set]?.[p.anim.id] ?? null;
  return v.childClips[p.anim.set]?.[p.anim.id] ?? null;
}

/** Poses every part of `parts` (one owner) for one frame, in the order of `parts`. */
export function poseParts(parts: ResolvedPart[], in_: PosePartsInput): PosedPart[] {
  const drawn = collapseHiddenBones(in_.owner, in_.hiddenBones);
  const out = new Map<ResolvedPart, PosedPart>();
  const one = (p: ResolvedPart, parent?: Float32Array, parentAnimated?: boolean): PosedPart => {
    if (!p.shown) return { part: p, matrices: null };
    const m = in_.model(p);
    const clip = p.anim ? in_.clip(p) : undefined;
    let frame: number | undefined;
    let ended = false;
    if (p.anim && clip) {
      const f = partFrame(p.anim, clip.numFrames, in_.ownerFrame, in_.age(p));
      frame = f.frame;
      ended = f.ended;
    }
    if (ended) return { part: p, matrices: null, frame };
    const animate =
      p.anim && clip && m && m.bones.length && clip.header.numBones === m.bones.length
        ? (root: number[]) =>
            buildBoneMatrices({ h: clip.header, frames: clip.frames, numFrames: clip.numFrames, frame: frame ?? 0 }, m.bones, { root, sine: clip.sine ?? undefined }).matrices
        : undefined;
    // Without its clip (or with a clip of another bone count) an animated part stands in its bind pose on the matrix.
    const matrices = partMatrices(p, {
      owner: in_.owner,
      ownerDrawn: drawn,
      parent,
      parentAnimated,
      animate: animate ?? (p.anim && m?.bones.length ? (root) => bindOn(m.bones, root) : undefined),
      ownerScale: in_.ownerScale,
      slots: m?.slots,
    });
    return { part: p, matrices, frame };
  };
  // attach_updateAll: pass 0 updates the parts that follow no other set, pass 1 the followers.
  for (const p of parts) if (!p.follows) out.set(p, one(p));
  for (const p of parts) {
    if (!p.follows) continue;
    const parent = [...parts].reverse().find((q) => q.kind === 'attachment' && q.set === p.follows!.set && q.shown);
    const pm = parent ? out.get(parent)?.matrices : undefined;
    out.set(p, pm ? one(p, pm, !!parent!.anim) : { part: p, matrices: null });
  }
  return parts.map((p) => out.get(p)!);
}

/** A model's bind pose on a root: slot m = translation by its summed offsets, then the root (row vectors). */
export function bindOn(bones: Bone[], root: number[]): Float32Array {
  const world = new Map<number, [number, number, number]>();
  const bySlot = new Map(bones.map((b) => [b.matrix, b]));
  const at = (b: Bone, depth = 0): [number, number, number] => {
    const w = world.get(b.matrix);
    if (w) return w;
    const p = b === bones[0] || depth > 64 ? undefined : bySlot.get(b.parent);
    const pw = p && p !== b ? at(p, depth + 1) : [0, 0, 0];
    const r: [number, number, number] = [pw[0] + b.pos[0], pw[1] + b.pos[1], pw[2] + b.pos[2]];
    world.set(b.matrix, r);
    return r;
  };
  const n = bones.reduce((m, b) => Math.max(m, b.matrix + 1), 0);
  const out = new Float32Array(n * 16);
  for (const b of bones) {
    const [x, y, z] = at(b);
    const o = b.matrix * 16;
    for (let i = 0; i < 12; i++) out[o + i] = root[i];
    out[o + 12] = x * root[0] + y * root[4] + z * root[8] + root[12];
    out[o + 13] = x * root[1] + y * root[5] + z * root[9] + root[13];
    out[o + 14] = x * root[2] + y * root[6] + z * root[10] + root[14];
    out[o + 15] = 1;
  }
  return out;
}

/** 1 + the largest matrix slot a mesh's vertices use (at least 1). */
export function slotCount(matrixIds: ArrayLike<number>): number {
  let n = 0;
  for (let i = 0; i < matrixIds.length; i++) if (matrixIds[i] + 1 > n) n = matrixIds[i] + 1;
  return Math.max(1, n);
}
