// The decoded value of a level scene (format `levelscene`, assets lvl/<LevelId>): everything the game puts in the
// world when a level loads, as plain data. The worker assembles it (assemble.ts); the view (View.tsx) and the .glb
// export (glb.ts) draw it. Model geometry is not in here: the view fetches each model asset it names (t/4/<level>,
// t/3/<id>, t/1/<type>) with its own decode, so the scene stays small and the models load lazily.
// docs/formats/levels.md is the spec.

import type { ResolvedParts } from '../../runtime/attachments.ts';
import type { DaylightSwitch, Rgb } from '../../runtime/lights.ts';
import type { ZoneTree } from './visibility.ts';

/** A 4x4 matrix in the game's MtxF order: m[row * 4 + col], points are row vectors (v' = v * M). */
export type Mtx = number[];

/** Where an object's geometry comes from. */
export type ObjectModelRef =
  /** ObjectSpawn.displayList 0: model `id` of bank 0x03 (rom_loadPathTable(.., 2, 3, id)). */
  | { kind: 'object'; id: number; asset: string | null }
  /** displayList 1 or 2: model `part` of the level's own model table (gLevelModels, bank 0x04). */
  | { kind: 'level'; part: number; asset: string | null };

/** One WorldObject of db_Object_array, as level_spawnObjects and level_prepareObjects leave it. */
export interface PlacedObject {
  /** Index in db_Object_array (the ungrouped list first, then the grouped list). */
  index: number;
  list: 'ungrouped' | 'grouped';
  /** Index of the spawn record in its list (bank 0x0B, or bank 0x0C entry 2). */
  spawn: number;
  model: ObjectModelRef;
  /** gfx_getObjectModelMtx: scale, then the rotation, then the translation. */
  matrix: Mtx;
  pos: [number, number, number];
  /** WorldObject t, u, v: degrees (math_mtxRotateRPYF). */
  rot: [number, number, number];
  scale: [number, number, number];
  /**
   * True when gfx_buildDrawLists can put it in a draw list at load (inactive != 1 and object_status bit 0; state bit 3
   * is cleared at spawn). An object with `zoneCulled` can still be left out of a view (see there).
   */
  drawn: boolean;
  /** Why it is not drawn at load. */
  hidden?: string;
  /** Set when the model is missing: the object is listed but has nothing to draw. */
  skipped?: string;
  /** level_buildCollisionTris puts its triangles in collision map 2 ((object_status & 0x60) != 0x20). */
  collides: boolean;
  /** viewFlags 0x80: level_prepareObjects transforms its collision triangles once (a static prop). */
  staticCollision: boolean;
  behavior: number | null;
  behaviorName: string;
  /** WorldObject.unique_id (0: the game picks a free id at load). */
  id: number;
  objectStatus: number;
  state: number;
  effectFlags: number;
  inactive: number;
  /** gfx_buildDrawLists distance: gDefaultFar for 0, 40000 for 1, else the value. */
  drawDistance: number;
  cullRadiusXZ: number;
  cullRadiusY: number;
  /** state >> 4: the objects after this one that gfx_buildDrawLists culls with it. */
  groupSize: number;
  /**
   * effectFlags 0x100: hidden from views whose zone-tree leaf lacks the view bit (zone_isPointHiddenFromView, a
   * per-view visibility test like a PVS); the scene draws it from every point.
   */
  zoneCulled: boolean;
  /**
   * state bit 0: level_prepareObjects moves its vertex positions by the model matrix on the CPU (into s16, so they are
   * truncated) and keeps its normals in model space; gfx_updateObjectMatrices gives it an identity matrix. The scene
   * draws it with the model matrix: the same placement (to within the truncation). World objects are lit by the
   * ambient colour only, so the normals do not change how it looks here.
   */
  cpuTransformed: boolean;
  settingsFrom: 'record' | 'gGroupedObjectDefaults';
}

/** The pose a character is drawn in: anim 0 of its table at frame 0 (collision_allocAnimState), or the bind pose. */
export interface CharacterPose {
  kind: 'anim' | 'bind';
  /** Anim id (index in the model's anim table) and the clip it plays. */
  anim?: number;
  clip?: string;
  /** buildBoneMatrices with an identity root: one MtxF per matrix slot, 16 floats each (Bone.matrix order). */
  matrices?: Float32Array;
  note: string;
}

/** One actor that the spawn table can create: a level spawn record (bank 0x0E), or a base record (player 1 at a spawn point). */
export interface PlacedCharacter {
  /** Index in the level's bank 0x0E file, or -1 for a base record. */
  record: number;
  /** Index in the base table (basespawns.c) that level_loadSpawnTable puts before the level's records. */
  base?: number;
  /** The player number (1) of a player slot. */
  player?: number;
  type: number;
  typeName: string;
  /** t/1/<type>, or null when the type has no model (0xFF, or a missing entry). */
  asset: string | null;
  /** actor_buildRootMatrix: math_mtxRotScaleF(vtilt, theta, 0, scale_xz, scale_y, scale_xz), then the position. */
  matrix: Mtx;
  pos: [number, number, number];
  /** Actor.theta in degrees: (angle << 8 + 0x4000) * 360 / 65536. */
  theta: number;
  scale: [number, number];
  /** collision_trySpawnRecords spawns it at level load. */
  atLoad: boolean;
  /** Why it is not spawned at load, or the conditions it is spawned under. */
  why: string;
  interaction: string;
  partSet: number;
  partSetName: string;
  /**
   * collision_createPartSet(obj, spawn->partSet, 1.0f, 0) at spawn: the parts, resolved for the spawn state (anim 0)
   * by runtime/attachments.ts. Absent without a part set.
   */
  parts?: ResolvedParts;
  uniqueId: number;
  flags: number;
  /** Actor.maxLights: light_pickLights gives the actor maxLights - 1 point lights (runtime/pointlights.ts:actorPick). */
  maxLights?: number;
  /**
   * Actor.floorMaterial: the material word of the collision map 0 floor under it (floor.ts:floorMaterialAt) when the
   * game runs its floor probe (`floorProbe`), else 0. Bits 5-6 dim its ambient.
   */
  floorMaterial?: number;
  /** Whether the actor's update runs the floor probe that sets Actor.floorMaterial, and why (floor.ts:floorProbe). */
  floorProbe?: { runs: boolean; why: string };
  pose: CharacterPose;
  /**
   * The pose the actor settles in after its spawn animation (types.ts:CharacterPoseMode 'game'): anim 0 played to its
   * last frame; when its table entry's state handler starts another anim (gAnimStateProcs), the last anim of that chain
   * at its last frame. Player 1 stands in the default idle (anim 0xF, frame 0). Absent when there is no anim pose.
   */
  gamePose?: CharacterPose;
  /** What actor_updateCulling reads (ModelDef and Actor fields at spawn), for the view's culling (visibility.ts). */
  cull?: {
    /** ModelDef.bodyRadius, bodyHeight: the cylinder view_testCylinderInView tests. */
    bodyRadius: number;
    bodyHeight: number;
    /** Actor.cullDistance (collision_applyModelDefaults): past this view depth the actor fades out; 0 = no limit. */
    cullDistance: number;
    /** ModelDef.cullDistance resolved: the actor is culled while the view depth is at most this. */
    nearCull: number;
    /** SpawnRecord.objFlags (Actor.noshove) bit 0x800000: zone_isActorHiddenFromView applies. */
    zoneCulled: boolean;
    /** The LOD models (gSubModelLists[ModelDef.subModelList], the first ModelDef.subModelCount): actor_selectLod's choices. */
    lods: number[];
  };
  /**
   * Per LOD of `cull.lods` when they name more than one model: the model, its root matrix (its own rootOffsetY) and
   * its poses (the same anims on its own bones); null where the LOD is the type itself.
   */
  lodModels?: ({ type: number; asset: string; matrix: Mtx; pose: CharacterPose; gamePose?: CharacterPose } | null)[];
  skipped?: string;
}

/** Which pose the level view gives its characters. */
export type CharacterPoseMode = 'game' | 'spawn' | 'bind';

/** A TriggerZone with what the overlay needs. */
export interface ZoneShape {
  index: number;
  type: number;
  typeName: string;
  /** enum ZoneAreaType: 0 cylinder, 1 sphere, 2 box, 3 gate. */
  area: number;
  areaName: string;
  pos: [number, number, number];
  size: [number, number, number];
  pitch: number;
  yaw: number;
  inactive: number;
  data: [number, number, number];
}

/** Collision map 2: the objects' triangles in world space, with the db_Object_array index of each triangle's object. */
export interface ObjectCollisionMap {
  triangles: Float32Array;
  objects: Uint16Array;
}

export interface CollisionMap {
  /** 9 floats per triangle, in the order collision_addDlTris records them. */
  triangles: Float32Array;
  /** The collision material word of each triangle (gMeshTriMaterials; map 0 only). */
  materials: Uint32Array | null;
}

export interface SkyFaceImage {
  face: number;
  /** The tile grid as one image: 6 columns x 12 rows of 64 x 32 texels (column-major tiles as the game numbers them). */
  width: number;
  height: number;
  rgba: Uint8Array;
  /** Pool texture of tile (col, row): first + col * 12 + row. */
  firstTexture: number;
}

export type SkyInfo =
  | { mode: 0 | 3; modeName: string; colour: Rgb; note: string }
  | { mode: 1; modeName: string; stars: Float32Array; brightness: Uint8Array; note: string }
  /** env_drawSkyGradient: gSkyData is 256 rows of RGB, the screen quad's t window runs top .. bottom + 255. */
  | { mode: 2; modeName: string; gradient: Uint8Array; top: number; bottom: number; note: string }
  | { mode: 4; modeName: string; set: number; tint: Rgb | null; faces: SkyFaceImage[]; drawBottom: boolean; topOnly: boolean; yawOffset: number; note: string };

export interface FogState {
  /** LevelHeader.fogPreset (-1: preset 0, filled from the header). */
  preset: number;
  colour: [number, number, number, number];
  /** gFogNear / gFogFar: the near and far planes (gDefaultNear, gDefaultFar). */
  near: number;
  far: number;
  /** gFogStart and gFogEnd: where actor fog starts and ends, 0 (near plane) to 1000 (far plane) in inverse depth. */
  start: number;
  end: number;
  /** LevelHeader.fogEnd != 0: actors are fogged (actor_getFogAlpha). */
  onActors: boolean;
  note: string;
}

export interface LevelScene {
  level: number;
  levelName: string;
  /** t/4/<level>, or null when the level has no geometry. */
  geometry: string | null;
  /** The four level display lists (gLevelDisplayLists) and what the game does with each. */
  meshes: { index: number; present: boolean; drawn: boolean; role: string }[];
  /** Level object models (bank 0x04 entries 4 and up) that some object places. */
  header: {
    nearPlane: number;
    farPlane: number;
    background: Rgb;
    skyMode: number;
    skyTextureSet: number;
    tintPreset: number;
    setupCallback: number;
    updateCallback: number;
  } | null;
  fog: FogState | null;
  lights: {
    ambient: Rgb;
    actorAmbient: Rgb;
    actorDirectional: Rgb;
    from: string[];
    /** The actor colours on a floor whose material has (bits 5-6) = 0, 1, 2, 3 (light_getAmbientAt dims the ambient). */
    actorByFloorShade?: { ambient: Rgb; directional: Rgb }[];
    /** gFloorQueryReach of the level (runtime/lights.ts:floorReach), for floor.ts:floorMaterialAt. */
    floorReach?: number;
    /** The colours above with light_setDaylight(0) (RuntimeState.daylight false), where it changes them. */
    night?: { ambient: Rgb; actorAmbient: Rgb; actorDirectional: Rgb; actorByFloorShade: { ambient: Rgb; directional: Rgb }[] };
    /** What light_setDaylight does in this level (runtime/lights.ts:DaylightSwitch). */
    daylight?: DaylightSwitch;
  };
  sky: SkyInfo | null;
  objects: PlacedObject[];
  characters: PlacedCharacter[];
  zones: ZoneShape[];
  aimPoints: { index: number; pos: [number, number, number]; radius: number }[];
  linkGroups: { index: number; members: { kind: number; kindName: string; index: number; pos: [number, number, number] | null }[] }[];
  spawnPoints: { index: number; pos: [number, number, number]; facing: number; tilt: number; eye: [number, number, number] }[];
  camPoses: { index: number; pos: [number, number, number]; pitch: number; yaw: number; roll: number }[];
  cylinders: { set: number; id: number; index: number; x: number; y: number; z: number; h: number; radius: number; keepOut: boolean }[];
  pathGraph: { asset: string; nodes: { index: number; pos: [number, number, number]; layer: number; id: number; type: number }[]; edges: [number, number][] } | null;
  spawnPaths: { record: number; points: [number, number, number][] }[];
  collision: { map0: CollisionMap | null; map1: CollisionMap | null; map2: ObjectCollisionMap | null; cells: { x: number; z: number; half: number; minY: number; maxY: number; tris: number }[] };
  /**
   * The zone tree (the map-0 quadtree, gCurMapQuadTree) with the quadtree node bitmap: what zone_isPointHiddenFromView
   * walks for the zone culling of objects (effectFlags 0x100) and actors (objFlags 0x800000). Null without geometry.
   */
  zoneTree?: ZoneTree | null;
  /** Bounds of everything placed (the level meshes need their own decode; the view unions them). */
  bounds: { min: [number, number, number]; max: [number, number, number] } | null;
  /** The camera of spawn point 0 (player_moveToSpawn hands it to the camera at level start). */
  startCamera: { eye: [number, number, number]; target: [number, number, number] } | null;
  summary: SceneSummary;
  warnings: string[];
}

export interface SceneSummary {
  objects: { total: number; drawn: number; hidden: number; skipped: number; reasons: Record<string, number> };
  /** records: the level's own (bank 0x0E); base: the non-player base records listed. */
  characters: { records: number; base: number; atLoad: number; scripted: number; skipped: number; reasons: Record<string, number> };
  /** The parts of the part sets of the characters: characters with a set, parts shown at spawn, attachments, child objects, removed. */
  parts: { characters: number; shown: number; attachments: number; children: number; removed: number };
}
