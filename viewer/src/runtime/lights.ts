// The lights the game gives a model: the level's global ambient and directional light, from its
// light zones. docs/formats/runtime.md (it also holds the lighting evidence).
//
// src: src/game/Lighting/LevelLights/levellights.c:light_reset (the defaults), light_applyZone (zone types 10 and 16)
// src: src/game/Lighting/PointLight/pointlight.c:light_pickLights (the actor ambient and directional colour)
// The point lights (zone type 9) and the local ambient and directional zones (types 15, 24) depend on
// where the object stands; the viewer leaves them out.

import { u32 } from '../core/bytes.ts';

export type Rgb = [number, number, number];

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
}

/** light_reset: white ambient, no directional light. */
export function defaultLightSetup(): LevelLightSetup {
  return { ambient: [255, 255, 255], dirColour: [0, 0, 0], dirAmount: 0, ambientTint: [255, 255, 255], ambientAmount: 0, from: [] };
}

const ZONE_SIZE = 0x34;
const ZONE_TYPE_LIGHT_CONTROL = 0x0a;
const ZONE_TYPE_LIGHT_DIRECTIONAL = 0x10;

/**
 * Applies a level's TriggerZone table (bank 0x0C, entry 5; 0x34-byte records) the way
 * light_applyZones does at level start: the last LIGHT_CONTROL zone sets the ambient, the last
 * LIGHT_DIRECTIONAL zone the directional light. Ambient actions (data3) are not run.
 * src: include/structs.h:TriggerZone (kind >> 2 is the zone type; data1 at 0x18, data2 at 0x1C)
 */
export function levelLightSetup(zones: Uint8Array | undefined): LevelLightSetup {
  const s = defaultLightSetup();
  if (!zones) return s;
  const rgb = (w: number): Rgb => [w & 0xff, (w >>> 8) & 0xff, (w >>> 16) & 0xff];
  for (let o = 0; o + ZONE_SIZE <= zones.length; o += ZONE_SIZE) {
    const type = zones[o + 0x15] >> 2;
    const d1 = u32(zones, o + 0x18);
    const d2 = u32(zones, o + 0x1c);
    if (type === ZONE_TYPE_LIGHT_CONTROL) {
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
