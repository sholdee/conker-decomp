// Fills the skinning hook of the clip view (formats/anim/skinning.ts): the skeleton player then draws the textured,
// lit model on the clip's matrices, posed on the CPU (render/pose.ts) like the model view's player.

import { setSkinningHook } from '../formats/anim/skinning.ts';
import type { DecodedModel } from '../formats/model/common.ts';
import { buildScene } from './scene.ts';

setSkinningHook({
  async load(client, modelAssetId) {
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
  },
});
