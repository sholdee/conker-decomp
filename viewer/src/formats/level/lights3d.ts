// The lights of the assembled level for one frame: the world pick (the level meshes and the world objects share it,
// light_reemitLights) and each character's own pick, from the level clock's light state and the host's camera.
//
// src: src/game/View/Projection/projection.c:view_buildWorldDisplayList (the world pick)
// src: src/game/Gfx/WorldObject/worldobject.c:gfx_drawObjectList (world objects: light_reemitLights of the world pick)
// src: src/game/Actor/ObjectUpdate/objectupdate.c:actor_emitModel (an actor's pick: mask 2, flags 2)
// src: src/game/Attach/Attachment/attachment.c:attach_draw (the parts: light_reemitLights of the owner's pick)

import type { SceneLights } from '../../render/scene.ts';
import type { ModelRuntime, RuntimeState } from '../../runtime/model.ts';
import { actorPick, pickedLights, worldPick, type PickCamera, type Vec3 } from '../../runtime/pointlights.ts';
import { GAME_LIGHT_DIR } from '../model/applyframe.ts';
import { floorMaterialAt } from './floor.ts';
import type { LevelScene } from './types.ts';

const unit = (c: number[]) => c.map((x) => x / 255) as Vec3;

export interface LevelLightFrame {
  /** The indices (in the level runtime's LevelLightSetup.points) of the lights the world pick took. */
  world: number[];
  /** The level meshes and the world objects: the level's ambient, no directional colour, the world pick. */
  object: SceneLights;
  /** A character's lights: the actor ambient and directional colour, and its own pick (cached per frame). */
  character(index: number): SceneLights;
  /** The lights of an actor at `pos` with Actor.maxLights `maxLights` (a cutscene's actors). */
  at(pos: Vec3, maxLights: number): SceneLights;
}

/**
 * The lights of one frame. `rt` and `s` are the level geometry's runtime and clock state (its lights); without them
 * (no geometry yet) the draws get the zone colours and no point lights. Without a camera the world pick takes every
 * world light that is on.
 */
export function levelLightFrame(v: LevelScene, rt: ModelRuntime | undefined, s: RuntimeState | undefined, camera: PickCamera | undefined): LevelLightFrame {
  // light_setDaylight: the night colours when the clock state says night (RuntimeState.daylight)
  const L = s && !s.daylight && v.lights.night ? { ...v.lights, ...v.lights.night } : v.lights;
  const ambient = unit(L.ambient);
  const actor = { ambient: unit(L.actorAmbient), color: unit(L.actorDirectional), direction: GAME_LIGHT_DIR };
  // light_getAmbientAt's floor dimming: the colours for a floor material (bits 5-6)
  const onFloor = (floorMaterial: number) => {
    const shade = L.actorByFloorShade?.[(floorMaterial >>> 5) & 3];
    return shade ? { ...actor, ambient: unit(shade.ambient), color: unit(shade.directional) } : actor;
  };
  const charBase = (i: number) => onFloor(v.characters[i]?.floorMaterial ?? 0);
  // A cutscene's actors: cutscene_applyObjectTrack probes the floor of every actor a track moves
  // (collision_findFloorInRange, src/game/Cutscene/Sequence/sequence.c), so their floor is the one under them.
  const atBase = (pos: Vec3) => (v.collision.map0 ? onFloor(floorMaterialAt(v.collision.map0, pos, L.floorReach ?? 50)) : actor);
  const st = s?.lights;
  if (!rt || !st || rt.draw !== 'level') {
    return { world: [], object: { ambient, color: [0, 0, 0], direction: GAME_LIGHT_DIR }, character: charBase, at: (pos) => atBase(pos) };
  }
  const setup = rt.lights;
  const world = camera
    ? worldPick(setup, st, camera)
    : setup.points.flatMap((p, i) => (p.mask & 1 && !st.lights[i].disabled && st.lights[i].radius > 0 ? [i] : []));
  const picked = new Set(world);
  const cache = new Map<number, SceneLights>();
  const points = (pos: Vec3, maxLights: number) => pickedLights(st, actorPick(setup, st, pos, maxLights, picked), pos);
  return {
    world,
    object: { ambient, color: [0, 0, 0], direction: GAME_LIGHT_DIR, points: pickedLights(st, world) },
    character(i) {
      let l = cache.get(i);
      if (!l) {
        const c = v.characters[i];
        l = c ? { ...charBase(i), points: points(c.pos, c.maxLights ?? 3) } : actor;
        cache.set(i, l);
      }
      return l;
    },
    at: (pos, maxLights) => ({ ...atBase(pos), points: points(pos, maxLights) }),
  };
}
