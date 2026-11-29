// The textured, lit model of a skeleton for the clip players (formats/anim/SkeletonPlayer.tsx): the model format's
// decode drawn by the shared renderer (scene.ts), posed on the CPU by the clip's matrices (BuiltScene.pose) like the
// model view's player.

import type { Object3D } from 'three';
import type { DecodedModel } from '../formats/model/common.ts';
import type { Client } from '../ui/client.ts';
import { buildScene } from './scene.ts';

export interface SkinnedModelHandle {
  object: Object3D;
  /** numParts matrices, 16 floats each, row-major with v' = v * M (the layout of buildBoneMatrices). */
  setPose(matrices: Float32Array): void;
  dispose(): void;
}

/** The skinned model of a skeleton source (t/1/<type> or t/9/<model>), or null when it has no mesh or bones. */
export async function loadSkinnedModel(client: Client, modelAssetId: string): Promise<SkinnedModelHandle | null> {
  const v = (await client.decode(modelAssetId)).value as DecodedModel;
  if (!v?.mesh || !v.bones?.length) return null;
  const built = buildScene(v.mesh, v.images);
  built.setOptions({ filter: 'n64', lighting: true, wireframe: false });
  const hidden = new Set(v.parts.filter((p) => p.hidden).map((p) => p.index));
  for (const g of built.groups) if (hidden.has(g.part)) g.mesh.visible = false;
  return {
    object: built.root,
    setPose: (m) => built.pose(v.bones, m),
    dispose: () => built.dispose(),
  };
}
