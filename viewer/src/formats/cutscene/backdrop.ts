// The level a cutscene plays in, as the playback stage asks for it. The stage only knows this interface:
// the level scene assembly (another branch) registers the assembled level with setLevelBackdropProvider()
// at the merge. Until then TEMPORARY_BACKDROP draws the level's bank 04 geometry (level meshes 0-3) with
// the shared model renderer, and the level models that object spawns place on request.

import type * as THREE from 'three';
import type { DecodedModel } from '../model/common.ts';
import type { Client } from '../../ui/client.ts';

export interface BackdropRequest {
  /** enum LevelId. */
  level: number;
  /** The level's bank 04 asset id in the loaded ROM (CutsceneStage.backdrop), if any. */
  assetId: string | null;
}

export interface LevelBackdrop {
  /** What the stage adds to its scene. */
  root: THREE.Object3D;
  /** Bounds of the level, for the free camera's Fit and its clip planes. */
  bounds: THREE.Box3;
  /** Objects a double-click of the free camera can hit. */
  pickables(): THREE.Object3D[];
  /** A copy of level model table entry `part`, for a world object a cutscene track moves; null if none. */
  levelModel(part: number): THREE.Object3D | null;
  /** Called once per game frame with the frame number (texture scrolls, level hooks). */
  setFrame?(frame: number): void;
  /** Whether the backdrop is the TEMPORARY stand-in (shown in the view). */
  temporary: boolean;
  note: string;
  dispose(): void;
}

export interface LevelBackdropProvider {
  load(client: Client, req: BackdropRequest): Promise<LevelBackdrop | null>;
}

/** TEMPORARY: the level's bank 04 models through the model renderer (replaced by the assembled level). */
export const TEMPORARY_BACKDROP: LevelBackdropProvider = {
  async load(client, req) {
    if (!req.assetId) return null;
    const [{ buildScene }, three, rt] = await Promise.all([import('../../render/scene.ts'), import('three'), import('./stage3d.ts')]);
    const d = (await client.decode(req.assetId)).value as DecodedModel;
    const built = buildScene(d.mesh, d.images);
    for (const g of built.groups) g.mesh.visible = g.part < 4;
    rt.applyRuntime(built, d, 0);
    const bounds = new three.Box3();
    for (const g of built.groups) if (g.part < 4 && g.mesh.geometry.boundingBox && !g.mesh.geometry.boundingBox.isEmpty()) bounds.union(g.mesh.geometry.boundingBox);
    if (bounds.isEmpty()) bounds.copy(built.bounds);
    const copies: { dispose(): void }[] = [];
    return {
      root: built.root,
      bounds,
      pickables: () => built.groups.filter((g) => g.mesh.visible).map((g) => g.mesh),
      levelModel(part) {
        if (!built.groups.some((g) => g.part === part)) return null;
        const b = buildScene(d.mesh, d.images);
        for (const g of b.groups) g.mesh.visible = g.part === part;
        rt.applyRuntime(b, d, 0);
        copies.push(b);
        return b.root;
      },
      setFrame(frame) {
        rt.applyRuntime(built, d, frame);
      },
      temporary: true,
      note: `TEMPORARY backdrop: level meshes 0-3 of ${req.assetId} (no level objects, sky or fog yet)`,
      dispose() {
        built.dispose();
        for (const c of copies) c.dispose();
      },
    };
  },
};

let provider: LevelBackdropProvider = TEMPORARY_BACKDROP;

/** The merge with the level scene assembly registers the assembled level here. */
export function setLevelBackdropProvider(p: LevelBackdropProvider) {
  provider = p;
}

export function levelBackdropProvider(): LevelBackdropProvider {
  return provider;
}
