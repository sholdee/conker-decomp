// Poses a decoded model on bone matrices, on the CPU. Every vertex of a Rare model follows one matrix (the one
// in effect when G_VTX loaded it), so skinning is one row-vector multiply per vertex: v' = (v - bind) * M, with
// `bind` the bone's bind-pose translation (the display lists ran on translation-only bind matrices) and M the
// game's matrix for that bone (anim_buildBoneMatrices, row-major, v' = v * M). Normals turn with M's rows.
// The combiner's shaders stay as they are: only the shared position and normal attributes change.

import type * as THREE from 'three';
import type { Bone } from '../formats/model/common.ts';
import type { DlResult } from '../n64/dl.ts';

export class MeshPoser {
  private bind: Float32Array;
  private local: Float32Array;
  private normals: Float32Array;
  private slot: Int16Array;
  readonly posable: boolean;
  private position: THREE.BufferAttribute;
  private normal: THREE.BufferAttribute;

  constructor(mesh: DlResult, bones: Bone[], position: THREE.BufferAttribute, normal: THREE.BufferAttribute) {
    this.position = position;
    this.normal = normal;
    const world = new Map(bones.map((b) => [b.matrix, b.world]));
    const n = mesh.vertexCount;
    this.bind = new Float32Array(mesh.positions);
    this.local = new Float32Array(mesh.positions);
    this.normals = new Float32Array(mesh.normals);
    this.slot = new Int16Array(n).fill(-1);
    let any = false;
    for (let i = 0; i < n; i++) {
      const w = world.get(mesh.matrixIds[i]);
      if (!w) continue;
      any = true;
      this.slot[i] = mesh.matrixIds[i];
      for (let k = 0; k < 3; k++) this.local[i * 3 + k] -= w[k];
    }
    this.posable = any;
  }

  /**
   * Writes the posed vertices. `matrices`: 16 floats per matrix slot (null: the bind pose); `morph`: xyz offsets per
   * vertex added before the bone transform (vertex morphs write the model's own vertices).
   */
  pose(matrices: Float32Array | null, morph?: Float32Array | null) {
    const P = this.position.array as Float32Array;
    const N = this.normal.array as Float32Array;
    const n = this.slot.length;
    for (let i = 0; i < n; i++) {
      const s = this.slot[i];
      const o = i * 3;
      const m = s >= 0 && matrices && s * 16 + 16 <= matrices.length ? s * 16 : -1;
      if (m < 0) {
        // The bind pose (or a vertex no bone moves), plus the morph.
        for (let k = 0; k < 3; k++) {
          P[o + k] = this.bind[o + k] + (morph ? morph[o + k] : 0);
          N[o + k] = this.normals[o + k];
        }
        continue;
      }
      const M = matrices!;
      const x = this.local[o] + (morph ? morph[o] : 0);
      const y = this.local[o + 1] + (morph ? morph[o + 1] : 0);
      const z = this.local[o + 2] + (morph ? morph[o + 2] : 0);
      P[o] = x * M[m] + y * M[m + 4] + z * M[m + 8] + M[m + 12];
      P[o + 1] = x * M[m + 1] + y * M[m + 5] + z * M[m + 9] + M[m + 13];
      P[o + 2] = x * M[m + 2] + y * M[m + 6] + z * M[m + 10] + M[m + 14];
      const nx = this.normals[o];
      const ny = this.normals[o + 1];
      const nz = this.normals[o + 2];
      if (nx || ny || nz) {
        const a = nx * M[m] + ny * M[m + 4] + nz * M[m + 8];
        const b = nx * M[m + 1] + ny * M[m + 5] + nz * M[m + 9];
        const c = nx * M[m + 2] + ny * M[m + 6] + nz * M[m + 10];
        const l = Math.hypot(a, b, c) || 1;
        N[o] = a / l;
        N[o + 1] = b / l;
        N[o + 2] = c / l;
      }
    }
    this.position.needsUpdate = true;
    this.normal.needsUpdate = true;
  }
}
