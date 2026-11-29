// Bank 13: vertex morph keyframes, [group][part][keyframe]. Each file is the s16 x, y, z of one part's vertices,
// which anim_morphVertices blends into the model's vertex buffer (from keyframe prev to cur by morph->blend).
//
// src: src/game/Anim/VertexMorph/vertexmorph.c:gVtxMorphGroups, anim_morphVertices (rom_loadPath(&size, 4, 0x13,
//      group, part, keyframe); vtx[i].v.ob = from[i] + (to[i] - from[i]) * blend, vtx = model vertex
//      gModelVtxIndices[id][part] onwards)
// src: src/game/Model/ModelLoad/modelload.c:model_load (TEMPORARY minimal read of the model's vertices and
//      vtxIndices for the morph view; the model formats parse these in full)

import { isFill, s16, s32, type Range } from '../../core/bytes.ts';
import type { Explorer } from '../../core/explorer.ts';
import { fileTable } from '../../core/romtable.ts';

/** gVtxMorphGroups: the model kind, keyframe count and each part's vertex count. src: vertexmorph.c */
export const VTX_MORPH_GROUPS = [
  { kind: 0x00, name: 'MODEL_CONKER', frameCount: 16, partVtxCounts: [337, 12, 12] },
  { kind: 0x3a, name: 'MODEL_FIRE_IMP', frameCount: 7, partVtxCounts: [109, 25, 24] },
];

export interface MorphTarget {
  group: number;
  part: number;
  keyframe: number;
  model: number;
  /** x, y, z per vertex. */
  positions: Int16Array;
}

export function decodeMorph(b: Uint8Array, group: number, part: number): { positions: Int16Array; covered: Range[]; padding: Range[]; warnings: string[] } {
  const g = VTX_MORPH_GROUPS[group];
  const warnings: string[] = [];
  let n = g?.partVtxCounts[part];
  if (n === undefined) {
    warnings.push(`no gVtxMorphGroups entry for group ${group} part ${part}; reading the whole file`);
    n = Math.floor(b.length / 6);
  }
  if (n * 6 > b.length) throw new Error(`morph file of ${b.length} bytes is short of ${n} vertices`);
  const positions = new Int16Array(n * 3);
  for (let i = 0; i < n * 3; i++) positions[i] = s16(b, i * 2);
  const covered = [{ start: 0, end: n * 6 }];
  const padding: Range[] = [];
  if (n * 6 < b.length) {
    if (isFill(b, n * 6, b.length, 0) && b.length - n * 6 < 16) padding.push({ start: n * 6, end: b.length });
    else warnings.push(`${b.length - n * 6} bytes after the ${n} vertices are not read`);
  }
  return { positions, covered, padding, warnings };
}

/** TEMPORARY (merge: use the model format's parser): a model's vertex positions and its part start vertices. */
export function modelVertices(ex: Explorer, model: number): { positions: Int16Array; partStarts: number[] } | undefined {
  const a = ex.retailAsset([0x01, model]);
  if (!a) return undefined;
  const buf = ex.unpacked(a);
  const t = fileTable(buf, 7);
  const end = t[0]?.offset ?? t[1]?.offset;
  if (end === undefined) return undefined;
  const n = Math.floor((end - 0x38) / 16);
  const positions = new Int16Array(n * 3);
  for (let i = 0; i < n; i++) for (let k = 0; k < 3; k++) positions[i * 3 + k] = s16(buf, 0x38 + i * 16 + k * 2);
  const partStarts: number[] = [];
  if (t[0]) for (let i = 0; i + 4 <= t[0].size; i += 4) partStarts.push(s32(buf, t[0].offset + i));
  return { positions, partStarts };
}
