// The lights the game gives a model: the level's global ambient and directional light, from its
// light zones. docs/formats/runtime.md (it also holds the lighting evidence).
//
// src: src/game/Lighting/LevelLights/levellights.c:light_reset (the defaults), light_applyZone (zone types 10 and 16)
// src: src/game/Lighting/PointLight/pointlight.c:light_pickLights, light_getAmbientAt (the actor ambient and directional colour)
// src: src/game/Effects/Light/light.c:light_setDaylight, src/game/Game/LevelInit/levelinit.c:game_initLevelSubsystems
// src: src/game/Level/ZoneSpawn/zonespawn.c:level_spawnDiscoBallZone (zone type 22)
// A level's point lights (zone type 9) light the level meshes and the world objects; the microcode
// does that per vertex (n64/vertexlight.ts), so the viewer can too. The local ambient and directional
// zones (types 15, 24) depend on where the camera or the object is; the viewer leaves them out.

import { u32 } from '../core/bytes.ts';
import { LEVEL_ID } from '../gen/names.ts';
import { LIGHT_ATTACH } from '../gen/lighttables.ts';
import { objectMotion, type LightAttach, type LightObject, type Vec3 } from './lightattach.ts';
import { createCallbackFx, labLights, type LightFxInfo } from './pointlights.ts';
import { GameRandom } from './random.ts';

export type Rgb = [number, number, number];
export type { LightObject } from './lightattach.ts';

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
  /** The light follows a world object, a lamp or the disco ball (runtime/lightattach.ts). */
  attach?: LightAttach;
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
  /** The world objects the lights follow (LevelPointLight.attach.object indexes them). */
  objects?: LightObject[];
  /** Collision map 0 (9 numbers a triangle) for the lights that cast a ray (the swinging lamps, the disco ball). */
  rayTris?: Float32Array;
  /**
   * What light_setDaylight does in this level, when it does something to the lights (the ambient, light group 10).
   * The zone values above are before it: lightSetupAt applies it.
   */
  daylight?: DaylightSwitch;
}

/**
 * light_setDaylight in one level. game_initLevelSubsystems calls light_setDaylight(!(gTaskDoneBits[4] & 0x80)) at level
 * start: a task bit of the story, so day (a new game) or night. Scripts and cutscenes call it too (effectcmd.c,
 * seqevents.c). src: src/game/Effects/Light/light.c:light_setDaylight
 */
export interface DaylightSwitch {
  /** gAmbientColour by day (gDaylightOnAmbient) and by night (gDaylightOffAmbient); absent: the zone's stays. */
  dayAmbient?: Rgb;
  nightAmbient?: Rgb;
  /** light_setGroupDisabled(group, day): the lights of this group are off by day and on at night. */
  group?: number;
  /** What light_setDaylight does here that the viewer does not show (the sky, the background colour). */
  notPorted: string[];
}

/** What levelLightSetup needs besides the zones for the lights that follow something. */
export interface LightContext {
  /** The level id (`level` in the C). */
  level: number;
  /** db_Object_array as level_spawnObjects fills it (the objects with a unique_id are enough). */
  objects: LightObject[];
  /** Collision map 0, when the level has a light that casts a ray. */
  rayTris?: () => Float32Array | undefined;
}

/** light_reset: white ambient, no directional light. */
export function defaultLightSetup(): LevelLightSetup {
  return { ambient: [255, 255, 255], dirColour: [0, 0, 0], dirAmount: 0, ambientTint: [255, 255, 255], ambientAmount: 0, from: [], points: [] };
}

const ZONE_SIZE = 0x34;
const ZONE_TYPE_LIGHT_SETUP = 0x09;
const ZONE_TYPE_LIGHT_CONTROL = 0x0a;
const ZONE_TYPE_LIGHT_DIRECTIONAL = 0x10;
const ZONE_TYPE_DISCO_BALL = 0x16;

const levelByName = new Map(Object.entries(LEVEL_ID).map(([v, n]) => [n, Number(v)]));
const LEVEL_THE_WINDMILL = levelByName.get('LEVEL_THE_WINDMILL');
const LEVEL_W5_BANK_ENTRANCE = levelByName.get('LEVEL_W5_BANK_ENTRANCE');
const LEVEL_W5_END_ARENA = levelByName.get('LEVEL_W5_END_ARENA');
const LEVEL_W1_COG_LAND = levelByName.get('LEVEL_W1_COG_LAND');
const LEVEL_W1_DOG_FISH = levelByName.get('LEVEL_W1_DOG_FISH');
const LEVEL_W1_BARN_OUTSIDE = levelByName.get('LEVEL_W1_BARN_OUTSIDE');
const LEVEL_W1_TRAINING = levelByName.get('LEVEL_W1_TRAINING');

/** The callbacks that make a light follow something (LevelPointLight.attach). */
const ATTACH_CALLBACKS = new Set([7, 17, 18, 19, 51, 52, 53, 54, 73, 74, 75, 80, 81, 82, 83, 84, 85]);

/**
 * Applies a level's TriggerZone table (bank 0x0C, entry 5; 0x34-byte records) the way
 * light_applyZones does at level start: the last LIGHT_CONTROL zone sets the ambient, the last
 * LIGHT_DIRECTIONAL zone the directional light. Ambient actions (data3) are not run. Then the lights of
 * the level setup routine, light_setDaylight at level start and the disco ball zones (level_spawnZones),
 * in the order game_startLevel runs them. `ctx` gives the world objects and the collision map the lights that
 * follow something need; without it they stay at their zone (labelled).
 * src: include/structs.h:TriggerZone (kind >> 2 is the zone type; data1 at 0x18, data2 at 0x1C)
 * src: src/game/Game/LevelStart/levelstart.c (light_applyZones, game_initLevelSubsystems, level_spawnZones)
 */
export function levelLightSetup(zones: Uint8Array | undefined, setupRoutine?: string, ctx?: LightContext): LevelLightSetup {
  const s = defaultLightSetup();
  const objects: LightObject[] = [];
  const objectIndex = (o: LightObject) => {
    let i = objects.indexOf(o);
    if (i < 0) i = objects.push(o) - 1;
    return i;
  };
  const rgb = (w: number): Rgb => [w & 0xff, (w >>> 8) & 0xff, (w >>> 16) & 0xff];
  const discoZones: number[] = [];
  if (zones) {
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
        const p: LevelPointLight = {
          pos: [s16(o), s16(o + 2), s16(o + 4)],
          radius: (d2 >>> 8) & 0xff,
          colour: rgb(d1),
          mask: (d1 >>> 24) & 0x7f,
          disabled: d1 >>> 31 !== 0,
          callback,
          group: d3 >>> 16,
          source: `zone ${o / ZONE_SIZE}`,
        };
        if (ATTACH_CALLBACKS.has(callback)) attachCallback(p, ctx, objectIndex);
        else if (callback) p.driver = createCallbackFx(callback, new GameRandom()).info;
        s.points.push(p);
      } else if (type === ZONE_TYPE_LIGHT_CONTROL) {
        s.ambient = rgb(d1);
        s.from.push(`zone ${o / ZONE_SIZE}: LIGHT_CONTROL`);
      } else if (type === ZONE_TYPE_LIGHT_DIRECTIONAL) {
        s.dirColour = rgb(d1);
        s.ambientTint = rgb(d2);
        s.dirAmount = d2 >>> 24;
        s.ambientAmount = d1 >>> 24;
        s.from.push(`zone ${o / ZONE_SIZE}: LIGHT_DIRECTIONAL`);
      } else if (type === ZONE_TYPE_DISCO_BALL) discoZones.push(o);
    }
  }
  withSetupLights(s, setupRoutine);
  if (ctx) s.daylight = daylightSwitch(ctx.level);
  if (zones) for (const o of discoZones) discoLights(s, zones, o, ctx);
  if (objects.length) s.objects = objects;
  if (ctx?.rayTris && s.points.some((p) => p.attach?.kind === 'swingLamp' || p.attach?.kind === 'disco')) s.rayTris = ctx.rayTris();
  return s;
}

/**
 * The callbacks that hang the light under something: what each attaches, from the C, or why the viewer cannot.
 * src: levellights.c:light_cbMounted (7), light_cbLampParticle0/1 (17, 18), light_cbSwingingLamps (19),
 *      light_cbLampParticleById (51-54), light_cbSwingOnObjectByLevel (73-75), light_cbSwingOnObject (80-85)
 */
function attachCallback(p: LevelPointLight, ctx: LightContext | undefined, objectIndex: (o: LightObject) => number) {
  const id = p.callback;
  const A = LIGHT_ATTACH;
  const lamp = id === 17 ? 0 : id === 18 ? 1 : id >= 51 && id <= 54 ? A.lampKinds51[id - 51] : -1;
  if (lamp >= 0) {
    // src: lampparticle.c:light_spawnLampParticle: a model particle (model 0x22) at gLampPositions[kind] that rolls on a
    // sine; the light effect (update 7) moves the light 150 * size under it
    p.attach = { kind: 'lamp', lamp };
    p.driver = { fn: `${id <= 18 ? `light_cbLampParticle${id - 17}` : 'light_cbLampParticleById'} (light_spawnLampParticle)`, status: 'ported', note: `hangs ${150 * A.lampSizes[lamp]} units under swinging lamp ${lamp} at ${A.lampPositions[lamp].join(', ')} (light_updateLampParticleLight)` };
    return;
  }
  if (id === 19) {
    // src: swinginglamp.c:light_spawnSwingingLamps, light_updateLampLight
    p.attach = { kind: 'swingLamp' };
    p.driver = { fn: 'light_cbSwingingLamps (light_spawnSwingingLamps)', status: 'ported', note: 'where a ray down the swinging lamp model meets collision map 0 (light_updateLampLight; map 2, the objects, is not tested)' };
    return;
  }
  const fn = id === 7 ? 'light_cbMounted (light_createMounted)' : id <= 75 ? 'light_cbSwingOnObjectByLevel (particle_initLightSwingOnObject)' : 'light_cbSwingOnObject';
  const objectId = id === 7 ? 249 : id <= 75 ? A.swingObjects73[ctx?.level === LEVEL_THE_WINDMILL ? 1 : 0][id - 73] : A.swingObjects80[id - 80];
  if (!ctx) {
    p.driver = { fn, status: 'not ported', note: `follows world object ${objectId}: the level's objects were not given` };
    return;
  }
  // src: worldobject.c:gfx_findObjectById: the first object with that unique_id
  const obj = ctx.objects.find((o) => o.id === objectId);
  if (!obj) {
    // light_createMounted makes the effect anyway (its update would read a NULL object); the swing callbacks make none
    p.driver = { fn, status: 'static', note: `no world object ${objectId}: ${id === 7 ? 'the game would read a NULL object' : 'no effect is made'}` };
    return;
  }
  const motion = objectMotion(obj);
  const object = objectIndex(obj);
  if (id === 7) {
    // src: light.c:light_createMounted (update 3, light_updateMounted)
    p.attach = { kind: 'mount', object, offset: [A.mountOffset[0], A.mountOffset[1], A.mountOffset[2]] };
    p.driver = { fn, status: motion.ported ? 'ported' : 'not ported', note: `hangs ${-A.mountOffset[1]} units under world object ${objectId} in its rotated frame; ${motion.note}` };
    return;
  }
  // src: smokeemitter.c:particle_initLightSwingOnObject (offset -150, scale 4.5), levellights.c:light_cbSwingOnObject
  // (offset -400, scale 4): the pivot is the object's position (update 23, light_updateSwing)
  const w = id <= 75 ? A.swing73 : A.swing80;
  p.attach = { kind: 'swing', object, offset: w.offset, scale: w.scale, pivot: [...obj.pos] as Vec3 };
  p.driver = { fn, status: motion.ported ? 'ported' : 'not ported', note: `hangs ${-w.offset} units under world object ${objectId}, swung by ${w.scale} times its rotation; ${motion.note}` };
}

/**
 * The lights the level setup routine (LevelHeader.setupCallback, gLevelSetupFuncs) makes after the zones: only
 * level_setupLab makes any. (level_setupThroneRoom makes four flare glows, flare_spawnGlow; level_setupHarbour sets a
 * world object's work and clears gMaterialGlowLevels: neither makes a point light.)
 * src: src/game/Game/LevelInit/levelinit.c:game_initLevelSubsystems
 */
function withSetupLights(s: LevelLightSetup, setupRoutine: string | undefined): LevelLightSetup {
  if (setupRoutine === 'level_setupLab') s.points.push(...labLights());
  return s;
}

/**
 * What light_setDaylight(day) does in `level`, or undefined where it does nothing to the lights or the sky.
 * Day: LEVEL_THE_WINDMILL light_setGroupDisabled(10, 1) and env_setSky(4); LEVEL_W1_COG_LAND env_setSky(4); the windmill
 * and LEVEL_W5_BANK_ENTRANCE gAmbientColour = gDaylightOnAmbient and the header's background = gDaylightOnBackground.
 * Night: the windmill light_setGroupDisabled(10, 0); the windmill, LEVEL_W1_DOG_FISH, LEVEL_W1_BARN_OUTSIDE and
 * LEVEL_W5_BANK_ENTRANCE env_setSky(6), gAmbientColour = gDaylightOffAmbient and the background white;
 * LEVEL_W1_COG_LAND env_setSky(6); LEVEL_W1_TRAINING env_setSky(1).
 * src: src/game/Effects/Light/light.c:light_setDaylight, src/game/Env/Sky/sky.c:env_setSky
 */
function daylightSwitch(level: number): DaylightSwitch | undefined {
  const A = LIGHT_ATTACH;
  const sky = (day: number | undefined, night: number | undefined) => {
    const out: string[] = [];
    if (day !== undefined) out.push(`by day env_setSky(${day}) (a skybox level, skyMode 4, loads sky texture set ${day})`);
    if (night !== undefined) out.push(night === 1 ? 'at night env_setSky(1) (skyMode 1: the stars)' : `at night env_setSky(${night}) (a skybox level loads sky texture set ${night})`);
    return out;
  };
  const bg = (day: boolean) => `${day ? 'by day' : 'at night'} the header's background colour becomes ${(day ? A.daylightOnBackground : [255, 255, 255]).join(', ')}`;
  switch (level) {
    case LEVEL_THE_WINDMILL:
      return { dayAmbient: [...A.daylightOnAmbient], nightAmbient: [...A.daylightOffAmbient], group: 10, notPorted: [...sky(4, 6), bg(true), bg(false)] };
    case LEVEL_W5_BANK_ENTRANCE:
      return { dayAmbient: [...A.daylightOnAmbient], nightAmbient: [...A.daylightOffAmbient], notPorted: [...sky(undefined, 6), bg(true), bg(false)] };
    case LEVEL_W1_DOG_FISH:
    case LEVEL_W1_BARN_OUTSIDE:
      return { nightAmbient: [...A.daylightOffAmbient], notPorted: [...sky(undefined, 6), bg(false)] };
    case LEVEL_W1_COG_LAND:
      return { notPorted: sky(4, 6) };
    case LEVEL_W1_TRAINING:
      return { notPorted: sky(undefined, 1) };
  }
  return undefined;
}

/**
 * The setup with light_setDaylight(day) applied: the ambient and the lights of the switched group (off by day, on at
 * night: light_setGroupDisabled sets them whatever the zone said). `day` true is the default: a new game.
 */
export function lightSetupAt(s: LevelLightSetup, day: boolean): LevelLightSetup {
  const d = s.daylight;
  if (!d) return s;
  const ambient = day ? d.dayAmbient : d.nightAmbient;
  const points = d.group === undefined ? s.points : s.points.map((p) => (p.group === d.group ? { ...p, disabled: day } : p));
  return { ...s, ambient: ambient ? [...ambient] : s.ambient, points, from: ambient ? [...s.from, `light_setDaylight(${day ? 1 : 0})`] : s.from };
}

/**
 * gFloorQueryReach, how far above an actor the floor probe takes a floor: 150 in levels 50 and 51, 85 in a
 * multiplayer game, else 50. src: src/game/Collision/QuadTree/quadtree.c:collision_setFloorReach,
 * src/game/Collision/Floor/floor.c:collision_findFloorCore (an actor's probe: gFloorQueryReach)
 */
export const floorReach = (level: number, multiplayer: boolean): number => (level === 50 || level === 51 ? 150 : multiplayer ? 85 : 50);

/**
 * level_spawnDiscoBallZone: six white-masked lights of radius 5 at the zone, coloured gRaySpinnerChildColors[i] (all
 * red in LEVEL_W5_END_ARENA), moved by a ray spinner (timed effect tick 0x2E, effect_updateRaySpinner): the angular
 * velocity is data1 & 0xFFFF, data1 >> 16 and data2 & 0xFFFF times 0.152587890625 / 1000 degrees, the radius
 * (data2 >> 16) * 0.457763671875e-6 times the length of the ray.
 * src: src/game/Level/ZoneSpawn/zonespawn.c:level_spawnDiscoBallZone, src/game/Effects/RaySpinner/rayspinner.c
 */
function discoLights(s: LevelLightSetup, zones: Uint8Array, o: number, ctx: LightContext | undefined) {
  const f = Math.fround;
  const s16 = (at: number) => ((zones[at] << 24) >> 16) | zones[at + 1];
  const d1 = u32(zones, o + 0x18);
  const d2 = u32(zones, o + 0x1c);
  const deg = (v: number) => f(f(v * 0.152587890625) * f(0.001000000047));
  const position: Vec3 = [s16(o), s16(o + 2), s16(o + 4)];
  const angularVelocity: Vec3 = [deg(d1 & 0xffff), deg((d1 >>> 16) & 0xffff), deg(d2 & 0xffff)];
  const intensity = f(f(((d2 >>> 16) & 0xffff) * 0.457763671875) * f(9.999999975e-7));
  const zone = o / ZONE_SIZE;
  for (let i = 0; i < 6; i++) {
    const colour: Rgb = ctx?.level === LEVEL_W5_END_ARENA ? [255, 0, 0] : [...LIGHT_ATTACH.rayColours[i]];
    s.points.push({
      // src: light_createWithEffect(&header, &pos, 5, r, g, b, 0xFF, 0, 0, 0xFF, 0)
      pos: [...position], radius: 5, colour, mask: 0xff, disabled: false, callback: 0, source: `zone ${zone}: disco ball, ray ${i}`,
      attach: { kind: 'disco', zone, child: i, position, angularVelocity, intensity },
      driver: ctx?.rayTris
        ? { fn: 'level_spawnDiscoBallZone (effect_updateRaySpinner)', status: 'ported', note: `where ray ${i} of the spinning ball meets collision map 0 (map 2, the objects, is not tested), radius ${intensity.toPrecision(3)} times its length; the start rotation is random` }
        : { fn: 'level_spawnDiscoBallZone (effect_updateRaySpinner)', status: 'not ported', note: 'no collision map: the light stays at the ball' },
    });
  }
}

/** The ambient and directional colours light_pickLights gives an actor (flags & 2), 0-255. */
export interface ActorLights {
  ambient: Rgb;
  directional: Rgb;
}

/**
 * light_pickLights for an actor outside any local zone: light_getAmbientAt dims the ambient by bits 5-6 of the floor
 * material (Actor.floorMaterial, from the floor probe): c = gAmbientColour * (256 - 64 * ((floorMaterial >> 5) & 3)) / 256.
 * Then the directional colour is gDirLightColour * (c + (255 - c) * amount / 256) / 256 and the ambient
 * gDirLightAmbientTint * (c + (255 - c) * ambientAmount / 256) / 256.
 * World objects and level meshes (no flags & 2, arg5 0) get the ambient and no directional colour.
 */
export function actorLights(s: LevelLightSetup, actor: boolean, floorMaterial = 0): ActorLights {
  if (!actor) return { ambient: [...s.ambient], directional: [0, 0, 0] };
  const ambient: Rgb = [0, 0, 0];
  const directional: Rgb = [0, 0, 0];
  const scale = 0x100 - ((floorMaterial >>> 5) & 3) * 0x40;
  for (let i = 0; i < 3; i++) {
    const c = ((s.ambient[i] * scale) >> 8) & 0xff;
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
