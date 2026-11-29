// Readers for the level data structs (bank 0x15 settings, bank 0x0B/0x0C placements). Every layout and field
// name is the decomp's (conker/include/structs.h, conker/include/conker/level.h); each reader cites the
// header and the loader that reads the records. Readers are pure: bytes in, plain objects out, plus the byte
// ranges they interpret (`covered`) and the filler bytes they checked (`padding`).

import { f32, s16, s32, s8, u16, u32, u8, type Range } from '../../core/bytes.ts';
import { ZONE_AREA_TYPE, ZONE_TYPE } from '../../gen/names.ts';

/** What a reader returns besides its value. */
export interface Parts {
  covered: Range[];
  padding: Range[];
  warnings: string[];
}

export const newParts = (): Parts => ({ covered: [], padding: [], warnings: [] });

/** Raw bytes of fields that no code reads, by field name, when they are not all zero (hex). */
export type Unread = Record<string, string>;

/**
 * Accounts for one record at `o` of `size` bytes: its pad fields (named [start, end) ranges that, as checked against
 * the C, no code reads) count as padding and the rest as covered. Returns the pad fields that are not zero, so the
 * value can show them.
 */
export function account(p: Parts, b: Uint8Array, o: number, size: number, pads: [number, number, string][]): Unread | undefined {
  let at = o;
  let unread: Unread | undefined;
  for (const [ps, pe, name] of pads) {
    if (o + ps > at) p.covered.push({ start: at, end: o + ps });
    p.padding.push({ start: o + ps, end: o + pe });
    let hexs = '';
    let zero = true;
    for (let i = o + ps; i < o + pe; i++) {
      if (b[i] !== 0) zero = false;
      hexs += b[i].toString(16).padStart(2, '0');
    }
    if (!zero) (unread ??= {})[name] = hexs;
    at = o + pe;
  }
  if (at < o + size) p.covered.push({ start: at, end: o + size });
  return unread;
}

/** Rounds an f32 read to the precision it has (avoids 0.30000001192092896 in tables and JSON). */
const f = (b: Uint8Array, o: number): number => Number(f32(b, o).toPrecision(7));

// ---- bank 0x15: level settings --------------------------------------------------------------------------

/** struct LevelMusic (include/structs.h), LevelHeader.music. */
export interface LevelMusic {
  song: number;
  volume: number;
  mutedChannels: number;
  song2: number;
  volume2: number;
  mutedChannels2: number;
  mode: number;
  unkD: number;
}

/** struct LevelHeader (include/structs.h, size 0x4C). Pad fields are left out (checked zero). */
export interface LevelHeader {
  farPlane: number;
  nearPlane: number;
  unk4: number;
  backgroundRed: number;
  backgroundGreen: number;
  backgroundBlue: number;
  skyMode: number;
  skyModeName: string;
  skyTextureSet: number;
  setupCallback: number;
  updateCallback: number;
  drawCallback1: number;
  drawCallback2: number;
  cameraSetupCallback: number;
  hookCallback: number;
  sunPosition: number;
  /** null in the debug build, which has no unk11 (taskCount, unk13 and hasCameraLimit sit one byte earlier). */
  unk11: number | null;
  taskCount: number;
  unk13: number;
  hasCameraLimit: number;
  cameraLimitY: number;
  maxParticles: number;
  bonePoolSize: number;
  gfxCount: number;
  unk1E: number;
  vtxColorFlags: number;
  tintPreset: number;
  flags: number;
  ucode: number;
  music: LevelMusic;
  fogStart: number;
  unk3C: number;
  fogEnd: number;
  unk40: number;
  fogColour: [number, number, number, number];
  fogPreset: number;
  preUpdateCallback: number;
  postUpdateCallback: number;
  assetList: number;
  /** Pad fields that hold non-zero bytes (no code reads them). */
  unread?: Unread;
}

export const LEVEL_HEADER_SIZE = 0x4c;

/**
 * The draw routine names of gSkyDrawFuncs, indexed by LevelHeader.skyMode.
 * src: src/game/Env/Sky/sky.c:gSkyDrawFuncs
 */
export const SKY_MODES = ['env_drawBackgroundFill', 'screen_drawStarSky', 'env_drawSkyGradient', 'env_drawMapBackgroundFill', 'env_drawSkybox'];

// src: include/structs.h:LevelHeader; read by src/game/Collision/QuadTree/quadtree.c:collision_loadMapSettings
/**
 * 'retail' is the US/EU layout of include/structs.h. The October 2000 debug build has no unk11: taskCount, unk13 and
 * hasCameraLimit are at 0x11-0x13 and 0x14-0x15 are pad (ROM evidence: its taskCount at 0x11 equals the length of
 * every level's task list, as 0x12 does in US/EU).
 */
export type LevelHeaderLayout = 'retail' | 'debug';

/** Offset of LevelHeader.taskCount. */
export const taskCountOffset = (layout: LevelHeaderLayout): number => (layout === 'debug' ? 0x11 : 0x12);

export function readLevelHeader(b: Uint8Array, p: Parts, layout: LevelHeaderLayout = 'retail'): LevelHeader {
  const d = layout === 'debug' ? -1 : 0;
  if (b.length !== LEVEL_HEADER_SIZE) p.warnings.push(`LevelHeader is ${b.length} bytes, expected 0x4C`);
  const skyMode = u8(b, 0x08);
  const h: LevelHeader = {
    farPlane: u16(b, 0x00),
    nearPlane: u16(b, 0x02),
    unk4: u8(b, 0x04),
    backgroundRed: u8(b, 0x05),
    backgroundGreen: u8(b, 0x06),
    backgroundBlue: u8(b, 0x07),
    skyMode,
    skyModeName: SKY_MODES[skyMode] ?? `unknown (${skyMode})`,
    skyTextureSet: u8(b, 0x09),
    setupCallback: u8(b, 0x0a),
    updateCallback: u8(b, 0x0b),
    drawCallback1: u8(b, 0x0c),
    drawCallback2: u8(b, 0x0d),
    cameraSetupCallback: u8(b, 0x0e),
    hookCallback: u8(b, 0x0f),
    sunPosition: u8(b, 0x10),
    unk11: layout === 'debug' ? null : s8(b, 0x11),
    taskCount: u8(b, 0x12 + d),
    unk13: u8(b, 0x13 + d),
    hasCameraLimit: u8(b, 0x14 + d),
    cameraLimitY: s16(b, 0x16),
    maxParticles: u16(b, 0x18),
    bonePoolSize: u16(b, 0x1a),
    gfxCount: u16(b, 0x1c),
    unk1E: u16(b, 0x1e),
    vtxColorFlags: u8(b, 0x21),
    tintPreset: u8(b, 0x29),
    flags: u8(b, 0x2a),
    ucode: u8(b, 0x2b),
    // src: include/structs.h:LevelMusic (applied by music_startLevelMusic)
    music: {
      song: s16(b, 0x2c),
      volume: u16(b, 0x2e),
      mutedChannels: u16(b, 0x30),
      song2: s16(b, 0x32),
      volume2: u16(b, 0x34),
      mutedChannels2: u16(b, 0x36),
      mode: u8(b, 0x38),
      unkD: u8(b, 0x39),
    },
    fogStart: s16(b, 0x3a),
    unk3C: s16(b, 0x3c),
    fogEnd: s16(b, 0x3e),
    unk40: s16(b, 0x40),
    fogColour: [u8(b, 0x42), u8(b, 0x43), u8(b, 0x44), u8(b, 0x45)],
    fogPreset: s8(b, 0x46),
    preUpdateCallback: u8(b, 0x49),
    postUpdateCallback: u8(b, 0x4a),
    assetList: u8(b, 0x4b),
  };
  // No code reads pad15, pad20, pad22[7] or pad47[2] (every gLevelHeader access in src/ checked); pad22 is not zero
  // in any US level, pad20 in 5 and pad15 in 2.
  const pad15: [number, number, string] = layout === 'debug' ? [0x14, 0x16, 'pad14'] : [0x15, 0x16, 'pad15'];
  const unread = account(p, b, 0, LEVEL_HEADER_SIZE, [pad15, [0x20, 0x21, 'pad20'], [0x22, 0x29, 'pad22'], [0x47, 0x49, 'pad47']]);
  if (unread) h.unread = unread;
  return h;
}

// ---- object spawns (bank 0x0B, bank 0x0C index 2) ------------------------------------------------------

/** How an ObjectSpawn gets its model (ObjectSpawn.displayList, level_spawnObjects). */
export type SpawnModelSource = 'object' | 'level' | 'levelHidden' | 'pointer';

/** struct ObjectSpawn (include/conker/level.h, size 0x44). */
export interface ObjectSpawn {
  index: number;
  x: number;
  y: number;
  z: number;
  rotX: number;
  rotY: number;
  rotZ: number;
  displayList: number;
  /** 'object': model `modelId` of bank 0x03; 'level'/'levelHidden': level model `modelId` (displayList 1/2). */
  modelSource: SpawnModelSource;
  modelId: number;
  /** behavior.index when below 0xFFFF (gObjectBehaviors), else null. */
  behaviorIndex: number | null;
  /** behavior.func when it is a function address. */
  behaviorFunc: number | null;
  data: number;
  scaleX: number;
  scaleY: number;
  scaleZ: number;
  hasShadow: number;
  shadowSize: number;
  cullRadiusXZ: number;
  cullRadiusY: number;
  flags: number;
  id: number;
  inactive: number;
  material: number;
  state: number;
  effectFlags: number;
  drawDistance: number;
  unread?: Unread;
}

export const OBJECT_SPAWN_SIZE = 0x44;

// src: include/conker/level.h:ObjectSpawn; read by src/game/Level/LevelObjects/levelobjects.c:level_spawnObjects
export function readObjectSpawns(b: Uint8Array, p: Parts, what: string): ObjectSpawn[] {
  const out: ObjectSpawn[] = [];
  const n = Math.floor(b.length / OBJECT_SPAWN_SIZE);
  for (let i = 0; i < n; i++) {
    const o = i * OBJECT_SPAWN_SIZE;
    const dl = u32(b, o + 0x0c);
    const beh = u32(b, o + 0x14);
    // src: src/game/Level/LevelObjects/levelobjects.c:level_spawnObjects (NULL: load model modelId from table 3;
    // 1 or 2: level model modelId, 2 hidden (viewFlags 0))
    const modelSource: SpawnModelSource = dl === 0 ? 'object' : dl === 1 ? 'level' : dl === 2 ? 'levelHidden' : 'pointer';
    if (modelSource === 'pointer') p.warnings.push(`${what} ${i}: displayList 0x${dl.toString(16)} is not 0, 1 or 2`);
    const spawn: ObjectSpawn = {
      index: i,
      x: s16(b, o + 0x00),
      y: s16(b, o + 0x02),
      z: s16(b, o + 0x04),
      rotX: s16(b, o + 0x06),
      rotY: s16(b, o + 0x08),
      rotZ: s16(b, o + 0x0a),
      displayList: dl,
      modelSource,
      modelId: s32(b, o + 0x10),
      // src: levelobjects.c:level_spawnObjects (behavior.index < 0xFFFF indexes gObjectBehaviors)
      behaviorIndex: beh < 0xffff ? beh : null,
      behaviorFunc: beh < 0xffff ? null : beh,
      data: u32(b, o + 0x18),
      scaleX: f(b, o + 0x20),
      scaleY: f(b, o + 0x24),
      scaleZ: f(b, o + 0x28),
      hasShadow: u8(b, o + 0x2c),
      shadowSize: u8(b, o + 0x2d),
      cullRadiusXZ: u16(b, o + 0x2e),
      cullRadiusY: u16(b, o + 0x30),
      flags: u8(b, o + 0x32),
      id: u8(b, o + 0x33),
      inactive: u8(b, o + 0x34),
      material: s32(b, o + 0x38),
      state: u8(b, o + 0x3c),
      effectFlags: u16(b, o + 0x3e),
      drawDistance: u16(b, o + 0x40),
    };
    const unread = account(p, b, o, OBJECT_SPAWN_SIZE, [[0x1c, 0x20, 'pad1C'], [0x35, 0x38, 'pad35'], [0x3d, 0x3e, 'pad3D'], [0x42, 0x44, 'pad42']]);
    if (unread) spawn.unread = unread;
    out.push(spawn);
  }
  // rom_loadPathTo returns the unpacked size, which the packer rounds up to 16; level_spawnObjects divides by 0x44
  // and never reads the rest.
  const tail = n * OBJECT_SPAWN_SIZE;
  if (tail < b.length) {
    let zero = true;
    for (let i = tail; i < b.length; i++) if (b[i]) zero = false;
    if (zero && b.length - tail < 16 && b.length % 16 === 0) p.padding.push({ start: tail, end: b.length });
    else p.warnings.push(`${what}: ${b.length - tail} bytes after the last record`);
  }
  return out;
}

// ---- bank 0x0C index 3: aim points ----------------------------------------------------------------------

/** struct AimPointDef (include/structs.h, size 0x18). */
export interface AimPointDef {
  index: number;
  x: number;
  y: number;
  z: number;
  radius: number;
  unk10: number;
  unk14: number;
}

export const AIM_POINT_DEF_SIZE = 0x18;

// src: include/structs.h:AimPointDef; read by src/game/Aim/AimPoints/aimpoints.c:aim_loadPoints
export function readAimPointDefs(b: Uint8Array, p: Parts, what = 'AimPointDef'): AimPointDef[] {
  const out: AimPointDef[] = [];
  if (b.length % AIM_POINT_DEF_SIZE) p.warnings.push(`${what}: ${b.length} bytes is not a multiple of 0x18`);
  for (let i = 0; i + AIM_POINT_DEF_SIZE <= b.length; i += AIM_POINT_DEF_SIZE) {
    out.push({
      index: out.length,
      x: f(b, i),
      y: f(b, i + 4),
      z: f(b, i + 8),
      radius: f(b, i + 0x0c),
      unk10: f(b, i + 0x10),
      unk14: f(b, i + 0x14),
    });
    p.covered.push({ start: i, end: i + AIM_POINT_DEF_SIZE });
  }
  return out;
}

// ---- bank 0x0C index 4: link groups ---------------------------------------------------------------------

/**
 * Member kinds of a link group (member >> 12). The C acts on kind 2 (objects: indices into the grouped list,
 * offset by gUngroupedObjectCount on load) and kind 3 (aim points).
 * src: src/game/Mp/MpGame/mpgame.c:mp_fireLinkGroup, src/game/Player/LinkGroups/linkgroups.c:player_offsetLinkGroupObjects
 */
export const LINK_KINDS: Record<number, string> = { 2: 'object', 3: 'aimPoint' };

export interface LinkMember {
  raw: number;
  kind: number;
  kindName: string | null;
  index: number;
}

/** struct ObjGroup (include/structs.h, size 0x18). */
export interface ObjGroup {
  index: number;
  unk0: number;
  count: number;
  unk4: number;
  /** The first `count` of members[8]. */
  members: LinkMember[];
  unread?: Unread;
}

export const OBJ_GROUP_SIZE = 0x18;

// src: include/structs.h:ObjGroup; read by src/game/Player/LinkGroups/linkgroups.c:player_loadLinkGroups
export function readObjGroups(b: Uint8Array, p: Parts): ObjGroup[] {
  const out: ObjGroup[] = [];
  if (b.length % OBJ_GROUP_SIZE) p.warnings.push(`ObjGroup: ${b.length} bytes is not a multiple of 0x18`);
  for (let o = 0; o + OBJ_GROUP_SIZE <= b.length; o += OBJ_GROUP_SIZE) {
    const count = u16(b, o + 2);
    if (count > 8) p.warnings.push(`ObjGroup ${out.length}: count ${count} > 8`);
    const members: LinkMember[] = [];
    for (let j = 0; j < Math.min(count, 8); j++) {
      const raw = u16(b, o + 8 + j * 2);
      members.push({ raw, kind: raw >> 12, kindName: LINK_KINDS[raw >> 12] ?? null, index: raw & 0xfff });
    }
    const g: ObjGroup = { index: out.length, unk0: s16(b, o), count, unk4: s32(b, o + 4), members };
    // Every reader stops at `count` (mpgame.c, worldobject.c, linkgroups.c): the member slots after it are unread.
    const used = 8 + Math.min(count, 8) * 2;
    const unread = account(p, b, o, OBJ_GROUP_SIZE, used < OBJ_GROUP_SIZE ? [[used, OBJ_GROUP_SIZE, 'members[count..7]']] : []);
    if (unread) g.unread = unread;
    out.push(g);
  }
  return out;
}

// ---- bank 0x0C index 5: trigger zones -------------------------------------------------------------------

/** struct TriggerZone (include/structs.h, size 0x34); the cached sines (0x24-0x33) are filled at load. */
export interface TriggerZone {
  index: number;
  x: number;
  y: number;
  z: number;
  xSize: number;
  ySize: number;
  zSize: number;
  pitch: number;
  yaw: number;
  inactive: number;
  kind: number;
  /** ZONE_TYPE(zone) = kind >> 2, enum ZoneType. */
  type: number;
  typeName: string;
  /** ZONE_AREA_TYPE(zone) = kind & 3, enum ZoneAreaType. */
  areaType: number;
  areaTypeName: string;
  flags: number;
  subTypeData: number;
  data1: number;
  data2: number;
  data3: number;
  unread?: Unread;
}

export const TRIGGER_ZONE_SIZE = 0x34;

// src: include/structs.h:TriggerZone; read by src/game/Zone/ZoneBounds/zonebounds.c:zone_loadObjects
export function readTriggerZones(b: Uint8Array, p: Parts): TriggerZone[] {
  const out: TriggerZone[] = [];
  if (b.length % TRIGGER_ZONE_SIZE) p.warnings.push(`TriggerZone: ${b.length} bytes is not a multiple of 0x34`);
  for (let o = 0; o + TRIGGER_ZONE_SIZE <= b.length; o += TRIGGER_ZONE_SIZE) {
    const kind = u8(b, o + 0x15);
    out.push({
      index: out.length,
      x: s16(b, o),
      y: s16(b, o + 2),
      z: s16(b, o + 4),
      xSize: s16(b, o + 6),
      ySize: s16(b, o + 8),
      zSize: s16(b, o + 0x0a),
      pitch: f(b, o + 0x0c),
      yaw: f(b, o + 0x10),
      inactive: u8(b, o + 0x14),
      kind,
      // src: include/structs.h:ZONE_TYPE, ZONE_AREA_TYPE
      type: kind >> 2,
      typeName: ZONE_TYPE[kind >> 2] ?? `unknown (${kind >> 2})`,
      areaType: kind & 3,
      areaTypeName: ZONE_AREA_TYPE[kind & 3],
      flags: u8(b, o + 0x16),
      subTypeData: u8(b, o + 0x17),
      data1: u32(b, o + 0x18),
      data2: u32(b, o + 0x1c),
      data3: u32(b, o + 0x20),
    });
    // sinPitch, cosPitch, sinYaw, cosYaw: overwritten on load by src/game/Zone/ZoneState/zonestate.c:zone_cacheAngles
    // (called from zone_computeAllBounds) before anything reads them.
    const unread = account(p, b, o, TRIGGER_ZONE_SIZE, [[0x24, 0x34, 'sinPitch..cosYaw']]);
    if (unread) out[out.length - 1].unread = unread;
  }
  return out;
}

// ---- bank 0x0C index 6: spawn points --------------------------------------------------------------------

/** struct SpawnPoint (include/structs.h, size 0x18). */
export interface SpawnPoint {
  index: number;
  pos: [number, number, number];
  tilt: number;
  facing: number;
  /** facing in degrees (256 units per turn). */
  facingDeg: number;
  cameraEye: { x: number; y: number; z: number };
  unk14: number;
  doorWalkTime: number;
  link: number;
  unread?: Unread;
}

export const SPAWN_POINT_SIZE = 0x18;

// src: include/structs.h:SpawnPoint; read by src/game/Player/SpawnLoad/spawnload.c:player_loadSpawnPoints
export function readSpawnPoints(b: Uint8Array, p: Parts): SpawnPoint[] {
  const out: SpawnPoint[] = [];
  if (b.length % SPAWN_POINT_SIZE) p.warnings.push(`SpawnPoint: ${b.length} bytes is not a multiple of 0x18`);
  for (let o = 0; o + SPAWN_POINT_SIZE <= b.length; o += SPAWN_POINT_SIZE) {
    const facing = u8(b, o + 7);
    out.push({
      index: out.length,
      pos: [s16(b, o), s16(b, o + 2), s16(b, o + 4)],
      tilt: u8(b, o + 6),
      facing,
      facingDeg: (facing * 360) / 256,
      cameraEye: { x: f(b, o + 8), y: f(b, o + 0x0c), z: f(b, o + 0x10) },
      unk14: u8(b, o + 0x14),
      doorWalkTime: s8(b, o + 0x15),
      link: s8(b, o + 0x16),
    });
    const unread = account(p, b, o, SPAWN_POINT_SIZE, [[0x17, 0x18, 'pad17']]);
    if (unread) out[out.length - 1].unread = unread;
  }
  return out;
}

// ---- bank 0x0C index 8: camera poses --------------------------------------------------------------------

/** struct CamPose (include/structs.h, size 0x18). */
export interface CamPose {
  index: number;
  x: number;
  y: number;
  z: number;
  pitch: number;
  yaw: number;
  roll: number;
  /** pad6[6]: no code reads it, but it is not always zero (see docs/formats/leveldata.md). */
  unread?: Unread;
}

export const CAM_POSE_SIZE = 0x18;

// src: include/structs.h:CamPose; read by src/game/Camera/CameraViews/cameraviews.c:camera_initViews,
// src/game/Camera/CameraCommands/cameracommands.c, src/game/Script/CameraCmd/cameracmd.c:script_updatePoseCommand
export function readCamPoses(b: Uint8Array, p: Parts): CamPose[] {
  const out: CamPose[] = [];
  if (b.length % CAM_POSE_SIZE) p.warnings.push(`CamPose: ${b.length} bytes is not a multiple of 0x18`);
  for (let o = 0; o + CAM_POSE_SIZE <= b.length; o += CAM_POSE_SIZE) {
    const pose: CamPose = {
      index: out.length,
      x: s16(b, o),
      y: s16(b, o + 2),
      z: s16(b, o + 4),
      pitch: f(b, o + 0x0c),
      yaw: f(b, o + 0x10),
      roll: f(b, o + 0x14),
    };
    // pad6: the CamPose readers (cameracommands.c, cameracmd.c) read x, y, z, pitch, yaw and roll only.
    const unread = account(p, b, o, CAM_POSE_SIZE, [[6, 12, 'pad6']]);
    if (unread) pose.unread = unread;
    out.push(pose);
  }
  return out;
}

// ---- bank 0x0C index 9: cylinder sets -------------------------------------------------------------------

/** BoundCylinder (include/structs.h, size 0xA). */
export interface BoundCylinder {
  x: number;
  z: number;
  y: number;
  h: number;
  /** r & 0x7FFF. */
  radius: number;
  /** r bit 15: a keep-out cylinder (else the actor must stay inside one of the set's cylinders). */
  keepOut: boolean;
}

/** BoundCylinderSet (include/structs.h, size 0x8). */
export interface BoundCylinderSet {
  index: number;
  offset: number;
  count: number;
  id: number;
  cylinders: BoundCylinder[];
}

// src: include/structs.h:BoundCylinderSet, BoundCylinder; read by
// src/game/Collision/CylinderSets/cylindersets.c:collision_loadCylinderSets (table ends at cylinders == NULL)
export function readCylinderSets(b: Uint8Array, p: Parts): BoundCylinderSet[] {
  const out: BoundCylinderSet[] = [];
  let o = 0;
  for (; o + 8 <= b.length; o += 8) {
    const offset = u32(b, o);
    if (offset === 0) break;
    const count = u16(b, o + 4);
    const cylinders: BoundCylinder[] = [];
    for (let j = 0; j < count; j++) {
      const c = offset + j * 10;
      if (c + 10 > b.length) {
        p.warnings.push(`cylinder set ${out.length}: cylinder ${j} past the end`);
        break;
      }
      // src: actor_clampToZoneSet reads r bit 15 as keep-out (see BoundCylinder in include/structs.h)
      const r = u16(b, c + 8);
      cylinders.push({ x: s16(b, c), z: s16(b, c + 2), y: s16(b, c + 4), h: s16(b, c + 6), radius: r & 0x7fff, keepOut: (r & 0x8000) !== 0 });
      p.covered.push({ start: c, end: c + 10 });
    }
    out.push({ index: out.length, offset, count, id: u16(b, o + 6), cylinders });
    p.covered.push({ start: o, end: o + 8 });
  }
  if (o + 8 <= b.length) {
    // The terminator: cylinders == NULL. count/id of the terminator are not read.
    // count and id of the terminator are not read.
    account(p, b, o, 8, [[4, 8, 'terminator count/id']]);
  } else p.warnings.push('cylinder set table has no terminator');
  return out;
}

// ---- bank 0x0C index 10: particle slot resources --------------------------------------------------------

/** struct ParticleResource (include/structs.h, size 0x4), gParticleSlotResources[15]. */
export interface ParticleResource {
  slot: number;
  /** Bank 0x00 entry (particle sprite texture), 0xFF = unused. */
  id: number;
  flags: number;
  /** flags & 0xFF7F: gSpriteTypeKindRows. */
  kindRows: number;
  /** flags bit 0x80: gSpriteParityPhaseTypes. */
  parityPhase: boolean;
}

// src: include/structs.h:ParticleResource; read by src/game/Sprite/LevelSpriteSetup/levelspritesetup.c:sprite_initParticleSlots
// (rom_loadPathInto into gParticleSlotResources[15]) and sprite_setupParticleSlot
export function readParticleResources(b: Uint8Array, p: Parts): ParticleResource[] {
  const out: ParticleResource[] = [];
  if (b.length > 60) p.warnings.push(`particle slots: ${b.length} bytes, gParticleSlotResources holds 60`);
  for (let o = 0; o + 4 <= Math.min(b.length, 60); o += 4) {
    const flags = u16(b, o + 2);
    out.push({ slot: out.length, id: u16(b, o), flags, kindRows: flags & 0xff7f, parityPhase: (flags & 0x80) !== 0 });
    p.covered.push({ start: o, end: o + 4 });
  }
  return out;
}
