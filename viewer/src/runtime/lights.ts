// The lights the game gives a model: the level's global ambient and directional light, from its
// light zones. docs/formats/runtime.md (it also holds the lighting evidence).
//
// src: src/game/Lighting/LevelLights/levellights.c:light_reset (the defaults), light_applyZone (zone types 10 and 16)
// src: src/game/Lighting/PointLight/pointlight.c:light_pickLights (the actor ambient and directional colour)
// A level's point lights (zone type 9) light the level meshes and the world objects; the microcode
// does that per vertex (n64/vertexlight.ts), so the viewer can too. The local ambient and directional
// zones (types 15, 24) depend on where the camera or the object is; the viewer leaves them out.

import { u32 } from '../core/bytes.ts';
import { createCallbackFx, labLights, type LightFxInfo } from './pointlights.ts';
import { GameRandom } from './random.ts';

export type Rgb = [number, number, number];

/**
 * A point light a level creates at its start, from a LIGHT_SETUP zone (type 9).
 * src: src/game/Lighting/LevelLights/levellights.c:light_applyZone (case ZONE_TYPE_LIGHT_SETUP),
 *      src/game/Lighting/PointLight/pointlight.c:light_createPointLight
 */
export interface LevelPointLight {
  pos: [number, number, number];
  /** PointLight.radius, a byte: full strength within sqrt(radius * 2048) units. */
  radius: number;
  colour: Rgb;
  /**
   * PointLight.lightMask. Bit 0: the world pick takes it (level meshes, world objects:
   * view_buildWorldDisplayList calls light_pickLights with mask 1). Bit 1: actors (mask 2).
   */
  mask: number;
  /** PointLight.disabled: the level starts with the light off (a script or callback turns it on). */
  disabled: boolean;
  /** Not 0: light_runCallback gives the light a behaviour (flicker, pulse, ...): runtime/pointlights.ts. */
  callback: number;
  /** PointLight.group (the zone's data3 >> 16): light_setGroupDisabled switches the lights of a group. */
  group?: number;
  /** What makes the light: `zone <n>` or the setup routine. */
  source: string;
  /** level_setupLab: the light hangs under the model at `pivot` and sways with it (runtime/pointlights.ts). */
  sway?: { pivot: [number, number, number] };
  /** What the callback or the setup routine does to the light, and whether the viewer runs it. */
  driver?: LightFxInfo;
}

/** The global light state the level zones set at level start. */
export interface LevelLightSetup {
  /** gAmbientColour (LIGHT_CONTROL zone, type 10). */
  ambient: Rgb;
  /** gDirLightColour, gDirLightAmount (LIGHT_DIRECTIONAL zone, type 16). */
  dirColour: Rgb;
  dirAmount: number;
  /** gDirLightAmbientTint, gDirLightAmbientAmount. */
  ambientTint: Rgb;
  ambientAmount: number;
  /** Which zone set them, if any. */
  from: string[];
  /** The level's point lights, in zone order. */
  points: LevelPointLight[];
}

/** light_reset: white ambient, no directional light. */
export function defaultLightSetup(): LevelLightSetup {
  return { ambient: [255, 255, 255], dirColour: [0, 0, 0], dirAmount: 0, ambientTint: [255, 255, 255], ambientAmount: 0, from: [], points: [] };
}

const ZONE_SIZE = 0x34;
const ZONE_TYPE_LIGHT_SETUP = 0x09;
const ZONE_TYPE_LIGHT_CONTROL = 0x0a;
const ZONE_TYPE_LIGHT_DIRECTIONAL = 0x10;

/**
 * Applies a level's TriggerZone table (bank 0x0C, entry 5; 0x34-byte records) the way
 * light_applyZones does at level start: the last LIGHT_CONTROL zone sets the ambient, the last
 * LIGHT_DIRECTIONAL zone the directional light. Ambient actions (data3) are not run.
 * src: include/structs.h:TriggerZone (kind >> 2 is the zone type; data1 at 0x18, data2 at 0x1C)
 */
export function levelLightSetup(zones: Uint8Array | undefined, setupRoutine?: string): LevelLightSetup {
  const s = defaultLightSetup();
  if (!zones) return withSetupLights(s, setupRoutine);
  const rgb = (w: number): Rgb => [w & 0xff, (w >>> 8) & 0xff, (w >>> 16) & 0xff];
  for (let o = 0; o + ZONE_SIZE <= zones.length; o += ZONE_SIZE) {
    const type = zones[o + 0x15] >> 2;
    const d1 = u32(zones, o + 0x18);
    const d2 = u32(zones, o + 0x1c);
    if (type === ZONE_TYPE_LIGHT_SETUP) {
      // src: light_applyZone: light_createZonePointLight(x, y, z, (data2 >> 8) & 0xFF, red, green, blue,
      //      (data1 >> 24) & 0x7F, (data1 >> 31) & 1, (data3 >> 16) & 0xFFFF); callback = data3 & 0xFFFF
      const s16 = (at: number) => ((zones[at] << 24) >> 16) | zones[at + 1];
      const d3 = u32(zones, o + 0x20);
      const callback = d3 & 0xffff;
      s.points.push({
        pos: [s16(o), s16(o + 2), s16(o + 4)],
        radius: (d2 >>> 8) & 0xff,
        colour: rgb(d1),
        mask: (d1 >>> 24) & 0x7f,
        disabled: d1 >>> 31 !== 0,
        callback,
        group: d3 >>> 16,
        source: `zone ${o / ZONE_SIZE}`,
        driver: callback ? createCallbackFx(callback, new GameRandom()).info : undefined,
      });
    } else if (type === ZONE_TYPE_LIGHT_CONTROL) {
      s.ambient = rgb(d1);
      s.from.push(`zone ${o / ZONE_SIZE}: LIGHT_CONTROL`);
    } else if (type === ZONE_TYPE_LIGHT_DIRECTIONAL) {
      s.dirColour = rgb(d1);
      s.ambientTint = rgb(d2);
      s.dirAmount = d2 >>> 24;
      s.ambientAmount = d1 >>> 24;
      s.from.push(`zone ${o / ZONE_SIZE}: LIGHT_DIRECTIONAL`);
    }
  }
  return withSetupLights(s, setupRoutine);
}

/**
 * The lights the level setup routine (LevelHeader.setupCallback, gLevelSetupFuncs) makes after the zones: only
 * level_setupLab makes any. src: src/game/Game/LevelInit/levelinit.c:game_initLevelSubsystems
 */
function withSetupLights(s: LevelLightSetup, setupRoutine: string | undefined): LevelLightSetup {
  if (setupRoutine === 'level_setupLab') s.points.push(...labLights());
  return s;
}

/** The ambient and directional colours light_pickLights gives an actor (flags & 2), 0-255. */
export interface ActorLights {
  ambient: Rgb;
  directional: Rgb;
}

/**
 * light_pickLights for an actor outside any local zone, standing on a floor that does not dim the
 * ambient: the directional colour is gDirLightColour * (amb + (255 - amb) * amount / 256) / 256 and
 * the ambient gDirLightAmbientTint * (amb + (255 - amb) * ambientAmount / 256) / 256.
 * World objects and level meshes (no flags & 2) get the ambient and no directional colour.
 */
export function actorLights(s: LevelLightSetup, actor: boolean): ActorLights {
  if (!actor) return { ambient: [...s.ambient], directional: [0, 0, 0] };
  const ambient: Rgb = [0, 0, 0];
  const directional: Rgb = [0, 0, 0];
  for (let i = 0; i < 3; i++) {
    const c = s.ambient[i];
    const a = ((((0xff - c) * s.dirAmount) >> 8) + c) & 0xff;
    directional[i] = (s.dirColour[i] * a) >> 8;
    const b = ((((0xff - c) * s.ambientAmount) >> 8) + c) & 0xff;
    ambient[i] = (s.ambientTint[i] * b) >> 8;
  }
  return { ambient, directional };
}

/**
 * The point lights the world pick can take: the ones for level meshes and world objects that are on
 * at level start. The game takes the 10 nearest to the point 1000 units in front of the camera
 * (gViewGfxLightMax is 11: ten point lights and the directional one): runtime/pointlights.ts:worldPick,
 * where a camera is known. Without one the viewer gives every vertex all of them.
 * src: src/game/View/Projection/projection.c:view_buildWorldDisplayList (light_pickLights with mask 1
 *      and flags 0x25), src/game/Audio/LevelMusic/levelmusic.c (gViewGfxLightMax = 0xB)
 */
export function worldPointLights(s: LevelLightSetup): LevelPointLight[] {
  return s.points.filter((p) => (p.mask & 1) !== 0 && !p.disabled && p.radius > 0);
}
