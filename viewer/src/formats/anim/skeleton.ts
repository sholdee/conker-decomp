// TEMPORARY (merge: de-duplicate with the model formats): the minimal read of a model's bone table that the animation
// views need. The models worker parses ModelHeader (bank 01) and AttachModelHeader (bank 09) in full; at the merge this
// file should call their parsers instead.
//
// src: src/game/Model/ModelLoad/modelload.c:model_load (ModelHeader: 7 relocated (offset, size) pairs; bones = pair 2,
//      gModelBoneCounts = bonesSize / 16)
// src: src/game/Attach/Attachment/attachment.c:attach_loadModel (AttachModelHeader: dlists, bones (pair 1), unk10;
//      numParts = bonesSize >> 4)
// src: src/game/Anim/BoneMtxEval/bonemtxeval.s:.L150A9074 (the 16-byte record: +0 parent, +1 matrix, +2 channel,
//      +4 f32 x, y, z)

import { f32 } from '../../core/bytes.ts';
import type { Explorer } from '../../core/explorer.ts';
import { fileTable } from '../../core/romtable.ts';
import type { Bone } from './eval.ts';

export interface Skeleton {
  /** The asset the bones come from (t/1/<type> or t/9/<model>). */
  source: string;
  bones: Bone[];
  /** Byte range of the bone table inside the unpacked model file (for the merge, not counted as coverage here). */
  range: { start: number; end: number };
}

export function readBones(buf: Uint8Array, offset: number, size: number): Bone[] {
  const bones: Bone[] = [];
  for (let i = 0; i + 16 <= size; i += 16) {
    const o = offset + i;
    bones.push({ parent: buf[o], matrix: buf[o + 1], channel: buf[o + 2], pos: [f32(buf, o + 4), f32(buf, o + 8), f32(buf, o + 12)] });
  }
  return bones;
}

/** The bone table of character model `type` (bank 01), or undefined when the model or its bones are missing. */
export function characterSkeleton(ex: Explorer, type: number): Skeleton | undefined {
  const a = ex.retailAsset([0x01, type]);
  if (!a) return undefined;
  const buf = ex.unpacked(a);
  const t = fileTable(buf, 7)[2];
  if (!t || t.size % 16 || t.offset + t.size > buf.length) return undefined;
  const bones = readBones(buf, t.offset, t.size);
  if (!plausible(bones)) return undefined;
  return { source: a.id, bones, range: { start: t.offset, end: t.offset + t.size } };
}

/** The bone table of attachment model `model` (bank 09). */
export function attachSkeleton(ex: Explorer, model: number): Skeleton | undefined {
  const a = ex.retailAsset([0x09, model]);
  if (!a) return undefined;
  const buf = ex.unpacked(a);
  // Bank 09 also holds models of other kinds: accept only a relocatable header whose second section is a bone table.
  if (buf.length < 0x18) return undefined;
  const ents = fileTable(buf, 3);
  const t = ents[1];
  if (!t || t.size === 0 || t.size % 16 || t.offset < 0x18 || t.offset + t.size > buf.length) return undefined;
  const bones = readBones(buf, t.offset, t.size);
  if (!plausible(bones)) return undefined;
  return { source: a.id, bones, range: { start: t.offset, end: t.offset + t.size } };
}

/** Every record writes a matrix of the table and (after the first) names one as its parent. */
function plausible(bones: Bone[]): boolean {
  const n = bones.length;
  return bones.every((b, i) => b.matrix < n && b.channel < n && (i === 0 || b.parent < n) && b.pos.every(Number.isFinite));
}
