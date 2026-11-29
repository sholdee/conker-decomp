// CPU skinning of a character mesh by bone matrices. Pure, so the stage view and the tests share it.
//
// The display-list interpreter loads every vertex under the matrix that segment 3 offset slot * 0x40 selects
// (G_MTX), and the character decoder binds the bind pose there: slot m is a translation by the bone's summed
// offsets (formats/model/common.ts:readBones). The game binds the matrices anim_buildBoneMatrices wrote
// instead (actor_emitModel: gSPSegment(3, actor->ob_matrix_ptr)), so a vertex is drawn at
// (its file position) * pose[m] = (position - bind[m]) * pose[m].
// src: src/game/Actor/ObjectUpdate/objectupdate.c:actor_emitModel, actor_computeBones

export interface SkinSource {
  /** Bind-pose positions and normals (the decoded mesh's). */
  positions: Float32Array;
  normals: Float32Array;
  /** DlResult.matrixIds: the matrix slot of each vertex, or -1. */
  matrixIds: Int16Array;
  /** Bind translation of each matrix slot (3 floats per slot). */
  bind: Float32Array;
}

/** The bind translations by matrix slot, from the model's bones (Bone.matrix, Bone.world). */
export function bindTranslations(bones: { matrix: number; world: [number, number, number] }[]): Float32Array {
  const n = bones.reduce((m, b) => Math.max(m, b.matrix + 1), 0);
  const out = new Float32Array(n * 3);
  for (const b of bones) out.set(b.world, b.matrix * 3);
  return out;
}

/**
 * Writes the posed positions and normals. `pose` holds row-major MtxF matrices by slot (v' = v * M);
 * `root` is used for vertices with no slot (or a slot past the pose). Normals are turned by the rotation
 * part and renormalized.
 */
export function skin(src: SkinSource, pose: Float32Array, root: ArrayLike<number>, outPos: Float32Array, outNrm: Float32Array): void {
  const slots = pose.length >> 4;
  const n = src.matrixIds.length;
  const P = src.positions, N = src.normals, B = src.bind;
  for (let i = 0; i < n; i++) {
    const m = src.matrixIds[i];
    const k = i * 3;
    let x = P[k], y = P[k + 1], z = P[k + 2];
    let M: ArrayLike<number> = root;
    let o = 0;
    if (m >= 0 && m < slots) {
      M = pose;
      o = m * 16;
      if (m * 3 + 2 < B.length) {
        x -= B[m * 3];
        y -= B[m * 3 + 1];
        z -= B[m * 3 + 2];
      }
    }
    outPos[k] = x * M[o] + y * M[o + 4] + z * M[o + 8] + M[o + 12];
    outPos[k + 1] = x * M[o + 1] + y * M[o + 5] + z * M[o + 9] + M[o + 13];
    outPos[k + 2] = x * M[o + 2] + y * M[o + 6] + z * M[o + 10] + M[o + 14];
    const nx = N[k], ny = N[k + 1], nz = N[k + 2];
    if (nx === 0 && ny === 0 && nz === 0) {
      outNrm[k] = outNrm[k + 1] = outNrm[k + 2] = 0;
      continue;
    }
    const tx = nx * M[o] + ny * M[o + 4] + nz * M[o + 8];
    const ty = nx * M[o + 1] + ny * M[o + 5] + nz * M[o + 9];
    const tz = nx * M[o + 2] + ny * M[o + 6] + nz * M[o + 10];
    const l = Math.hypot(tx, ty, tz) || 1;
    outNrm[k] = tx / l;
    outNrm[k + 1] = ty / l;
    outNrm[k + 2] = tz / l;
  }
}

/** The bind pose under a root transform: slot m = translation by bind[m], then the root. */
export function bindPose(bind: Float32Array, root: ArrayLike<number>): Float32Array {
  const slots = bind.length / 3;
  const out = new Float32Array(slots * 16);
  for (let m = 0; m < slots; m++) {
    const o = m * 16;
    for (let r = 0; r < 3; r++) for (let c = 0; c < 4; c++) out[o + r * 4 + c] = root[r * 4 + c];
    const [x, y, z] = [bind[m * 3], bind[m * 3 + 1], bind[m * 3 + 2]];
    for (let c = 0; c < 3; c++) out[o + 12 + c] = x * root[c] + y * root[4 + c] + z * root[8 + c] + root[12 + c];
    out[o + 15] = 1;
  }
  return out;
}
