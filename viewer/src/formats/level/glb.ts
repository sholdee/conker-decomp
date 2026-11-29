// The assembled level as one glTF binary: the level meshes that the game draws (display lists 0-2), every placed
// object and character as a node with the game's transform (a clone of its model's node tree, so each model's meshes
// and textures are written once), and the markers as empty nodes whose extras hold their records. Runs in the UI
// (src/ui/exporters.ts): three's GLTFExporter needs a canvas for the textures.

import * as THREE from 'three';
import { GLTFExporter } from 'three/examples/jsm/exporters/GLTFExporter.js';
import type { ExportFile } from '../../core/asset.ts';
import { gltfModelRoot } from '../../render/gltfthree.ts';
import type { Client } from '../../ui/client.ts';
import type { DecodedModel } from '../model/common.ts';
import { sceneJson } from './index.ts';
import { poseMesh } from './pose.ts';
import type { LevelScene, Mtx } from './types.ts';

/** A node placed with one of the game's matrices (row-major MtxF, v' = v * M: three reads it as is). */
function placed(proto: THREE.Object3D, name: string, m: Mtx, extras: Record<string, unknown>): THREE.Object3D {
  const node = proto.clone();
  node.name = name;
  node.matrixAutoUpdate = false;
  node.matrix.fromArray(m);
  node.userData = extras;
  return node;
}

function marker(name: string, pos: readonly number[], extras: Record<string, unknown>): THREE.Object3D {
  const o = new THREE.Object3D();
  o.name = name;
  o.position.set(pos[0], pos[1], pos[2]);
  o.userData = extras;
  return o;
}

export async function levelGlb(v: LevelScene, client: Client, name: string, opts: { hidden: boolean; scripted: boolean; markers: boolean } = { hidden: false, scripted: false, markers: true }): Promise<ExportFile[]> {
  const disposers: (() => void)[] = [];
  const root = new THREE.Group();
  root.name = name;
  const summary = sceneJson(v) as Record<string, unknown>;
  root.userData = { level: v.level, levelName: v.levelName, header: v.header, fog: v.fog, lights: v.lights, summary: v.summary, sky: (summary.sky as Record<string, unknown>) ?? null };
  const decode = async (id: string) => (await client.decode(id)).value as DecodedModel;
  try {
    // Level meshes 0-2 and the level's own object models.
    if (v.geometry) {
      const geo = await decode(v.geometry);
      const level = gltfModelRoot(geo, 'level meshes 0-2', (p) => p <= 2 && !!v.meshes[p]?.drawn);
      disposers.push(level.dispose);
      root.add(level.root);
      const parts = new Map<number, THREE.Object3D>();
      for (const o of v.objects) {
        if (o.model.kind !== 'level' || o.skipped || (!o.drawn && !opts.hidden)) continue;
        const part = o.model.part;
        let proto = parts.get(part);
        if (!proto) {
          const r = gltfModelRoot(geo, `level model ${part}`, (p) => p === part);
          disposers.push(r.dispose);
          parts.set(part, (proto = r.root));
        }
        root.add(placed(proto, `object ${o.index} (level model ${part})`, o.matrix, { object: { ...o, matrix: undefined } }));
      }
    }
    // Bank 0x03 object models.
    const assets = new Map<string, THREE.Object3D>();
    for (const o of v.objects) {
      if (o.model.kind !== 'object' || !o.model.asset || o.skipped || (!o.drawn && !opts.hidden)) continue;
      let proto = assets.get(o.model.asset);
      if (!proto) {
        const r = gltfModelRoot(await decode(o.model.asset), o.model.asset);
        disposers.push(r.dispose);
        assets.set(o.model.asset, (proto = r.root));
      }
      root.add(placed(proto, `object ${o.index} (${o.model.asset})`, o.matrix, { object: { ...o, matrix: undefined } }));
    }
    // Characters in their spawn pose (no skin: the pose is baked into the vertices).
    const chars = new Map<number, THREE.Object3D>();
    for (const [i, c] of v.characters.entries()) {
      if (!c.asset || c.skipped || (!c.atLoad && !opts.scripted)) continue;
      let proto = chars.get(c.type);
      if (!proto) {
        const m = await decode(c.asset);
        let model: DecodedModel = { ...m, bones: [] };
        if (c.pose.matrices && m.bones.length) {
          const p = poseMesh(m.mesh, m.bones, c.pose.matrices);
          model = { ...model, mesh: { ...m.mesh, positions: p.positions, normals: p.normals } };
        }
        const hidden = new Set(m.parts.filter((p) => p.hidden).map((p) => p.index));
        const r = gltfModelRoot(model, c.typeName, (p) => !hidden.has(p));
        disposers.push(r.dispose);
        chars.set(c.type, (proto = r.root));
      }
      root.add(placed(proto, `character ${i} ${c.typeName}`, c.matrix, { character: { ...c, matrix: undefined, pose: { ...c.pose, matrices: undefined } } }));
    }
    if (opts.markers) {
      const g = new THREE.Group();
      g.name = 'markers';
      for (const s of v.spawnPoints) g.add(marker(`spawn point ${s.index}`, s.pos, { spawnPoint: s }));
      for (const c of v.camPoses) g.add(marker(`camera pose ${c.index}`, c.pos, { camPose: c }));
      for (const z of v.zones) g.add(marker(`zone ${z.index} ${z.typeName}`, z.pos, { zone: z }));
      for (const a of v.aimPoints) g.add(marker(`aim point ${a.index}`, a.pos, { aimPoint: a }));
      for (const n of v.pathGraph?.nodes ?? []) g.add(marker(`path node ${n.index}`, n.pos, { pathNode: n }));
      root.add(g);
    }
    const scene = new THREE.Scene();
    scene.add(root);
    const out = (await new GLTFExporter().parseAsync(scene, { binary: true })) as ArrayBuffer;
    return [{ name: `${name}.glb`, mime: 'model/gltf-binary', data: new Uint8Array(out) }];
  } finally {
    for (const d of disposers) d();
  }
}
