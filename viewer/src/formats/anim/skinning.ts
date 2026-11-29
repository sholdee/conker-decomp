// TEMPORARY (merge: the models renderer registers itself here): the hook through which the skeleton player can show
// the skinned model instead of bare bones. The player calls load() once per clip and setPose() on every frame with the
// matrices of buildBoneMatrices (row-major MtxF per Bone.matrix, the layout the game's display lists use as part
// matrices after math_mtxFToL). Until a renderer registers, the player draws the skeleton only.

import type { Object3D } from 'three';
import type { Client } from '../../ui/client.ts';

export interface SkinnedModelHandle {
  object: Object3D;
  /** numParts matrices, 16 floats each, row-major with v' = v * M (three.js: Matrix4.fromArray reads them as is). */
  setPose(matrices: Float32Array): void;
  dispose(): void;
}

export interface SkinningHook {
  /** The skinned model for a skeleton source (t/1/<type> or t/9/<model>), or null when it cannot render it. */
  load(client: Client, modelAssetId: string): Promise<SkinnedModelHandle | null>;
}

let hook: SkinningHook | null = null;

export function setSkinningHook(h: SkinningHook | null) {
  hook = h;
}

export function getSkinningHook(): SkinningHook | null {
  return hook;
}
