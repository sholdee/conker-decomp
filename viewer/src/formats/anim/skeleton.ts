// The bone table of a model as the animation code poses it: read with the model formats' parsers (the section table
// and the 16-byte bone records of src/formats/model/), in the layout of the bone evaluator (eval.ts).
//
// src: src/game/Model/ModelLoad/modelload.c:model_load (ModelHeader: bones = section 2, gModelBoneCounts = bonesSize / 16)
// src: src/game/Attach/Attachment/attachment.c:attach_loadModel (AttachModelHeader: dlists, bones (section 1), unk10;
//      numParts = bonesSize >> 4)
// src: src/game/Anim/BoneMtxEval/bonemtxeval.s:.L150A9074 (the 16-byte record: +0 parent, +1 matrix, +2 channel,
//      +4 f32 x, y, z)

import type { Explorer } from '../../core/explorer.ts';
import { readBones, type Bone as ModelBone, type Section } from '../model/common.ts';
import { characterModelSections } from '../model/index.ts';
import { ATTACH_HEADER, attachModelSections } from '../modelasset/index.ts';
import type { Bone } from './eval.ts';

export interface Skeleton {
  /** The asset the bones come from (t/1/<type> or t/9/<model>). */
  source: string;
  bones: Bone[];
  /** Byte range of the bone table inside the unpacked model file (the model format covers it). */
  range: { start: number; end: number };
}

/** The model formats' bone records in the evaluator's layout (the offset from the parent is `pos`). */
export const animBones = (bones: ModelBone[]): Bone[] => bones.map((b) => ({ parent: b.parent, matrix: b.matrix, channel: b.channel, pos: b.offset }));

/** The bones of section `t` of a model file, or undefined when the section is not a whole bone table. */
function skeletonOf(source: string, buf: Uint8Array, t: Section, minOffset: number): Skeleton | undefined {
  if (!t.size || t.size % 16 || t.offset < minOffset || t.offset + t.size > buf.length) return undefined;
  const bones = animBones(readBones(buf, t.offset, t.size).bones);
  if (!plausible(bones)) return undefined;
  return { source, bones, range: { start: t.offset, end: t.offset + t.size } };
}

/** The bone table of character model `type` (bank 01), or undefined when the model or its bones are missing. */
export function characterSkeleton(ex: Explorer, type: number): Skeleton | undefined {
  const a = ex.retailAsset([0x01, type]);
  if (!a) return undefined;
  const buf = ex.unpacked(a);
  return skeletonOf(a.id, buf, characterModelSections(buf).bones, 0);
}

/** The bone table of attachment model `model` (bank 09). */
export function attachSkeleton(ex: Explorer, model: number): Skeleton | undefined {
  const a = ex.retailAsset([0x09, model]);
  if (!a) return undefined;
  const buf = ex.unpacked(a);
  // Bank 09 also holds models of other kinds: accept only a relocatable header whose second section is a bone table.
  if (buf.length < ATTACH_HEADER) return undefined;
  return skeletonOf(a.id, buf, attachModelSections(buf).bones, ATTACH_HEADER);
}

/** Every record writes a matrix of the table and (after the first) names one as its parent. */
function plausible(bones: Bone[]): boolean {
  const n = bones.length;
  return bones.every((b, i) => b.matrix < n && b.channel < n && (i === 0 || b.parent < n) && b.pos.every(Number.isFinite));
}
