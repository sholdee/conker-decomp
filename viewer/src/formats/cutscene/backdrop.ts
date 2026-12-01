// The level a cutscene plays in, as the playback stage asks for it. The stage only knows this interface; the level
// scene (level/backdrop.ts: the assembled level with its placed objects, sky, run-time materials and lights)
// registers itself as the provider with setLevelBackdropProvider.

import type * as THREE from 'three';
import type { SceneLights } from '../../render/scene.ts';
import type { Client } from '../../ui/client.ts';
import type { WorldState } from './playback.ts';
import type { CutsceneStage } from './stage.ts';

export interface BackdropRequest {
  /** enum LevelId. */
  level: number;
  /** The level scene asset (CutsceneStage.backdrop: lvl/<level>), if the ROM has one. */
  assetId: string | null;
  /** Who and what the scene moves itself (its actors and world objects), and its world commands. */
  stage: CutsceneStage;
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
  /** Called once per game frame shown: the frame number (texture scrolls, level hooks) and the world state then. */
  setFrame?(frame: number, world: WorldState): void;
  /** Before the stage draws its scene into the current target: clears it and draws what is behind the level (the
   *  sky) for `camera`, and culls the level for it (by the game's draw distances when `drawDistance` is set). */
  drawBackground?(renderer: THREE.WebGLRenderer, camera: THREE.Camera, background: THREE.Color, drawDistance: boolean): void;
  /** The level's lights for the actors and the world objects the stage draws (light_pickLights). */
  lights?: { actor: SceneLights; object: SceneLights };
  /**
   * The lights of an actor standing at `pos` (light_pickLights per actor: the point lights nearest to it, from the
   * world pick of the last drawBackground), with Actor.maxLights `maxLights`.
   */
  actorLights?(pos: [number, number, number], maxLights: number): SceneLights;
  /** The highest level collision (map 0) triangle under `pos` at or below pos.y, for the particles; null for none. */
  floorUnder?(pos: [number, number, number]): { height: number; tri: number[] } | null;
  /** Models of the level that did not load. */
  problems: string[];
  note: string;
  dispose(): void;
}

export interface LevelBackdropProvider {
  load(client: Client, req: BackdropRequest): Promise<LevelBackdrop | null>;
}

let provider: LevelBackdropProvider | null = null;

/** The level scene registers the assembled level here (level/backdrop.ts). */
export function setLevelBackdropProvider(p: LevelBackdropProvider | null) {
  provider = p;
}

export function levelBackdropProvider(): LevelBackdropProvider | null {
  return provider;
}
