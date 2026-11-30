// Poses a decoded character model with bone matrices, the way the microcode applies them: every vertex is loaded under
// one matrix slot (G_MTX of segment 3), so its stored position is relative to that bone. The model decoder ran the
// display lists with the bind pose (each slot a translation by the summed bone offsets: model/common.ts readBones),
// so a vertex's bone-relative position is its decoded position minus its slot's bind translation. Pure: no three.js.
//
// src: src/game/Anim/BoneMatrices/bonematrices.s:anim_buildBoneMatrices (the matrices, row-major MtxF per slot)
// src: src/game/Actor/ObjectUpdate/objectupdate.c:actor_emitModel (segment 3 = the actor's bone matrices)

import type { Bone } from '../model/common.ts';
import type { DlResult } from '../../n64/dl.ts';
import type { CharacterPose, CharacterPoseMode, PlacedCharacter } from './types.ts';

/** Positions and normals of `mesh` posed with `matrices` (16 floats per slot, v' = v * M). */
export function poseMesh(mesh: DlResult, bones: Bone[], matrices: Float32Array): { positions: Float32Array; normals: Float32Array; posed: number } {
  const bind = new Map<number, [number, number, number]>();
  for (const b of bones) bind.set(b.matrix, b.world);
  const slots = matrices.length >> 4;
  const positions = new Float32Array(mesh.positions);
  const normals = new Float32Array(mesh.normals);
  let posed = 0;
  for (let i = 0; i < mesh.vertexCount; i++) {
    const m = mesh.matrixIds[i];
    const w = bind.get(m);
    if (m < 0 || m >= slots || !w) continue;
    const o = m * 16;
    const x = mesh.positions[i * 3] - w[0];
    const y = mesh.positions[i * 3 + 1] - w[1];
    const z = mesh.positions[i * 3 + 2] - w[2];
    positions[i * 3] = x * matrices[o] + y * matrices[o + 4] + z * matrices[o + 8] + matrices[o + 12];
    positions[i * 3 + 1] = x * matrices[o + 1] + y * matrices[o + 5] + z * matrices[o + 9] + matrices[o + 13];
    positions[i * 3 + 2] = x * matrices[o + 2] + y * matrices[o + 6] + z * matrices[o + 10] + matrices[o + 14];
    const nx = mesh.normals[i * 3], ny = mesh.normals[i * 3 + 1], nz = mesh.normals[i * 3 + 2];
    if (nx || ny || nz) {
      const a = nx * matrices[o] + ny * matrices[o + 4] + nz * matrices[o + 8];
      const b = nx * matrices[o + 1] + ny * matrices[o + 5] + nz * matrices[o + 9];
      const c = nx * matrices[o + 2] + ny * matrices[o + 6] + nz * matrices[o + 10];
      const l = Math.hypot(a, b, c) || 1;
      normals[i * 3] = a / l;
      normals[i * 3 + 1] = b / l;
      normals[i * 3 + 2] = c / l;
    }
    posed++;
  }
  return { positions, normals, posed };
}

/**
 * The pose a character is drawn in for a pose mode (types.ts:CharacterPoseMode): 'game' its gamePose (after the spawn
 * anim), 'spawn' anim 0 at frame 0 (collision_allocAnimState), 'bind' none. A missing pose falls back to the spawn
 * pose, then to the bind pose (null).
 */
export function characterPose(c: Pick<PlacedCharacter, 'pose' | 'gamePose'>, mode: CharacterPoseMode): CharacterPose | null {
  if (mode === 'bind') return null;
  if (mode === 'game' && c.gamePose?.matrices) return c.gamePose;
  return c.pose.matrices ? c.pose : null;
}
