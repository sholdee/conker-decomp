// Pushes a run-time frame into a built scene: slot textures, tile offsets, colours and lights. The
// model view calls it on every state change; scripts/fidelity/harness.ts calls it to render the same
// state the view shows.

import * as THREE from 'three';
import { DEFAULT_LIGHTS, type BuiltScene, type SceneLights } from '../../render/scene.ts';
import type { PickCamera } from '../../runtime/pointlights.ts';
import { variantFor, type RuntimeFrame } from '../../runtime/model.ts';
import type { DecodedModel } from './common.ts';

/** 'game': the level's lights (src/runtime/lights.ts); 'viewer': the viewer's own preview light. */
export type LightMode = 'game' | 'viewer';

/**
 * The game's directional light comes from the camera: light_easePlayerLight eases gPlayerLightDirs (3 % a frame) towards
 * the camera's pitch and yaw, and light_pickLights puts it in every light table. At rest it points from the camera's
 * target to its eye: the captures of tools/fidelity have that direction to two decimals in all eight levels. In view
 * space that is +z. src: src/game/Lighting/PlayerLight/playerlight.c:light_easePlayerLight
 */
export const GAME_LIGHT_DIR: [number, number, number] = [0, 0, 1];

/** `setLights`: where the lights go (default the built scene; the model view's viewer also lights the model's parts). */
export function applyRuntimeFrame(built: BuiltScene, v: DecodedModel, f: RuntimeFrame, lightMode: LightMode, setLights: (l: SceneLights) => void = (l) => built.setLights(l)) {
  const rt = v.runtime!;
  for (const [i, variant] of variantFor(rt, v.mesh, f)) built.setImage(i, variant ? variant.decoded : null);
  built.setTileOffsets(f.tileOffsets);
  built.setColours(f.colours);
  setLights(
    lightMode === 'game'
      ? { ambient: f.lights.ambient, color: f.lights.directional, direction: GAME_LIGHT_DIR, points: f.lights.points }
      : rt.draw === 'level'
        ? // The level meshes' microcode has no directional term (n64/vertexlight.ts), so the preview light
          // would only dim them. A white ambient shows their vertex colours, as before they were lit.
          { ambient: [1, 1, 1], color: [0, 0, 0], direction: DEFAULT_LIGHTS.direction }
        : { ambient: DEFAULT_LIGHTS.ambient, color: DEFAULT_LIGHTS.color, direction: DEFAULT_LIGHTS.direction },
  );
}

/**
 * A three.js camera as light_pickLights reads Camera.eye and Camera.target (world units; the level meshes are in
 * world units). Only the direction from the eye to the target counts, so the target is 1000 units ahead.
 */
export function pickCamera(cam: THREE.Camera): PickCamera {
  const d = new THREE.Vector3(0, 0, -1).applyQuaternion(cam.quaternion);
  const e = cam.position;
  return { eye: [e.x, e.y, e.z], target: [e.x + d.x * 1000, e.y + d.y * 1000, e.z + d.z * 1000] };
}
