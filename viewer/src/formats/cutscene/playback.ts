// The playback model of a cutscene: one clock in game ticks, and what every track drives at a tick (the
// camera shot, the actors and their animation state, the world objects, the subtitles, the letterbox).
// Pure: no DOM and no three.js, so the view, the .glb export and the tests share it.
//
// Clock (src: src/game/Cutscene/Sequence/sequence.c:cutscene_prescanEvents, cutscene_advanceTime,
// src/game/Game/MainLoop/mainloop.c:game_updateFrameTiming): the scene starts at gCutsceneStartTime and each
// game frame adds gRawFrameTicks, the VI retraces since the last frame (60 a second on NTSC). The game
// runs a cutscene at a whole number of retraces per frame, so the clock moves in steps of that many ticks,
// and stops at gCutsceneEndTimes. The playback shows the idealised grid of 2 ticks a frame (30 frames a
// second). The game's frames vary with load: sched_startGfxTask (src/init/Sched/Scheduler/scheduler.c)
// resets gSchedRetraceCount to 2 only when it is 255, or when it is 11 or more and (21 or more, or no
// cutscene plays), so a cutscene frame can carry 2 to 20 ticks.

import { buildBoneMatrices, type AnimChannel, type Bone } from '../anim/eval.ts';
import type { AnimHeader } from '../anim/header.ts';
import { evalTrack, type TrackState } from './evaluate.ts';
import type { CutsceneValue } from './index.ts';
import { framePlaying, type CutsceneStage, type StageActor, type StageAnim, type WorldStep } from './stage.ts';
import type { SubtitleCue } from './timeline.ts';
import { blendAfter } from '../../runtime/morph.ts';
import { lowerBones } from '../../runtime/jaw.ts';
import type { LevelVisibility } from '../level/scene3d.ts';

const f = Math.fround;
const UNSET = -9999;
export type Vec3 = [number, number, number];

/** gFrameTicks per game frame that the clock steps by (2: 30 frames a second on NTSC; the idealised grid). */
export const DEFAULT_TICKS_PER_FRAME = 2;

export interface Clock {
  ticksPerSecond: number;
  ticksPerFrame: number;
  start: number;
  end: number;
}

export function clockOf(v: CutsceneValue, ticksPerFrame = DEFAULT_TICKS_PER_FRAME): Clock {
  const tl = v.timeline;
  return { ticksPerSecond: tl.ticksPerSecond, ticksPerFrame, start: tl.startTime, end: Math.max(tl.startTime, tl.endTime) };
}

/** The tick the game shows `seconds` after the scene started: whole frames of ticksPerFrame, clamped to the end. */
export function tickAt(c: Clock, seconds: number): number {
  const frames = Math.floor((Math.max(0, seconds) * c.ticksPerSecond) / c.ticksPerFrame + 1e-9);
  return Math.min(c.end, c.start + frames * c.ticksPerFrame);
}

/** Seconds after the scene's start at which the game reaches tick `t`. */
export const secondsAt = (c: Clock, t: number): number => (t - c.start) / c.ticksPerSecond;

/** The game frame (0 at the start) that shows tick `t`, and the number of frames of the whole scene. */
export const frameOf = (c: Clock, t: number): number => Math.floor((t - c.start) / c.ticksPerFrame);
export const frameCount = (c: Clock): number => Math.ceil((c.end - c.start) / c.ticksPerFrame) + 1;
/** The tick of game frame `n` (clamped). */
export const tickOfFrame = (c: Clock, n: number): number => Math.min(c.end, c.start + Math.max(0, n) * c.ticksPerFrame);

// ---- camera ----------------------------------------------------------------------------------------------

/** The view 0 FOVs a one-player game sets (src: src/game/View/Views/views.c: fovX 60.6, fovY 50). */
export const VIEW_FOV_X = 60.6;
export const VIEW_FOV_Y = 50;

/** gCamShot as cutscene_applyTracks fills it, turned into what the camera code makes of it. */
export interface CameraShot {
  track: number;
  /** 0: look at a point (targetId 1-3); 1: aim by the track's own angles (targetId 0). */
  mode: 0 | 1;
  eye: Vec3;
  focus: Vec3;
  /** Camera.Roll, degrees (the track's roll negated): the view matrix is rotated by it about the view axis. */
  roll: number;
  /** view_widenFov: frustumFovX / frustumFovY in degrees (the view FOVs + tilts + gViewFovOffset). */
  fovX: number;
  fovY: number;
}

const clamp = (x: number, lo: number, hi: number) => (x < lo ? lo : x > hi ? hi : x);

/** The camera track the scene shows at tick `t` (cutscene_pickCameraTrack, then the type-3 cuts). */
export function cameraTrackAt(v: CutsceneValue, t: number): number {
  let cam = v.timeline.initialCamera;
  for (const c of v.timeline.cameraCuts) if (c.time <= t) cam = c.track;
  return cam;
}

/**
 * The shot of camera track `track` at the frame's track states. Null when cutscene_applyTracks skips it (no
 * channel or path keys, or the object it looks at does not exist): the camera then keeps its last shot.
 * src: sequence.c:cutscene_applyTracks (type 1); src/game/Camera/CameraMessages/cameramessages.c (message 7);
 *      src/game/View/Projection/projection.c:view_widenFov
 */
export function cameraShot(
  v: CutsceneValue,
  states: TrackState[] | ((track: number) => TrackState | undefined),
  track: number,
  lookup: { actor: (id: number) => Vec3 | undefined; object: (id: number) => Vec3 | undefined },
): CameraShot | null {
  const info = v.file.infos[track];
  if (!info || info.type !== 1 || !v.file.channels[track]?.length || !v.file.paths[track]?.length) return null;
  const state = typeof states === 'function' ? states : (i: number) => states[i];
  const s = state(track)!;
  const fovOffset = s.unk34 === UNSET ? 0 : clamp(s.unk34, -20, 40);
  const tilt3C = s.unk3C === UNSET ? 0 : clamp(s.unk3C, -20, 40);
  const tilt40 = s.unk40 === UNSET ? 0 : clamp(s.unk40, -20, 40);
  const eye: Vec3 = [s.x, s.y, s.z];
  let focus: Vec3;
  let mode: 0 | 1 = 0;
  let roll: number;
  if (info.targetId === 1 || info.targetId === 2 || info.targetId === 3) {
    let p: Vec3 | undefined;
    if (info.targetId === 1) {
      const o = state((info.refId << 24) >> 24);
      p = o ? [o.x, o.y, o.z] : undefined;
    } else p = info.targetId === 2 ? lookup.actor(info.refId) : lookup.object(info.refId);
    if (!p) return null;
    focus = [p[0], f(f(p[1] + info.yOffset) + s.yOffset), p[2]];
    roll = -s.roll;
  } else if (info.targetId === 0) {
    mode = 1;
    eye[1] = f(eye[1] + s.yOffset);
    // src: cameramessages.c (message 7, other modes): the focus is (0, 0, -400) turned by pitch and then yaw.
    const norm = (a: number) => {
      while (a > 180) a -= 360;
      return a;
    };
    const pitch = norm(s.pitch) * 0.01745329238;
    const yaw = norm(s.yaw) * 0.01745329238;
    const z0 = -400;
    const y = Math.sin(pitch) * -z0;
    const z1 = Math.cos(pitch) * z0;
    focus = [Math.sin(yaw) * z1 + eye[0], y + eye[1], Math.cos(yaw) * z1 + eye[2]];
    roll = -norm(s.roll);
  } else return null;
  return { track, mode, eye, focus, roll, fovX: VIEW_FOV_X + tilt3C + fovOffset, fovY: VIEW_FOV_Y + tilt40 + fovOffset };
}

/**
 * The projection guPerspectiveF builds (Rare's version: the "aspect" argument is the horizontal FOV), as a
 * column-major 4x4 for three.js: x scale cot(fovX / 2), y scale cot(fovY / 2).
 * src: src/libultra/gu/guPerspectiveF.c, src/game/View/Projection/projection.c:view_buildProjection
 */
export function projection(shot: Pick<CameraShot, 'fovX' | 'fovY'>, near: number, far: number): number[] {
  const cx = 1 / Math.tan((shot.fovX * Math.PI) / 360);
  const cy = 1 / Math.tan((shot.fovY * Math.PI) / 360);
  const a = (near + far) / (near - far);
  const b = (2 * near * far) / (near - far);
  // Row-vector mf[row][col]: mf[0][0] = cx, mf[1][1] = cy, mf[2][2] = a, mf[2][3] = -1, mf[3][2] = b.
  // Column-major for column vectors is the same array read as mf rows.
  return [cx, 0, 0, 0, 0, cy, 0, 0, 0, 0, a, -1, 0, 0, b, 0];
}

// ---- actors and objects ----------------------------------------------------------------------------------

/** math_mtxRotateRPY(F) rows (degrees): R = Rx * Ry * Rz for row vectors, as the bone code builds it. */
export function rpyRows(x: number, y: number, z: number): [Vec3, Vec3, Vec3] {
  const r = Math.PI / 180;
  const [sx, cx, sy, cy, sz, cz] = [Math.sin(x * r), Math.cos(x * r), Math.sin(y * r), Math.cos(y * r), Math.sin(z * r), Math.cos(z * r)];
  return [
    [cy * cz, cy * sz, -sy],
    [sx * sy * cz - cx * sz, sx * sy * sz + cx * cz, sx * cy],
    [cx * sy * cz + sx * sz, cx * sy * sz - sx * cz, cx * cy],
  ];
}

export interface ActorFrame {
  id: number;
  /** ModelDef.rootOffsetY of the actor's type (StageActor.rootOffsetY). */
  rootOffsetY: number;
  /** The track whose state was applied last this frame, or -1 (the actor stands at its spawn). */
  track: number;
  pos: Vec3;
  /** Actor.vtilt, theta (yaw + 180), lean_angle: degrees. */
  pitch: number;
  theta: number;
  lean: number;
  scaleXZ: number;
  scaleY: number;
  /** actor_fadeCommand alpha, 0-255. */
  alpha: number;
  /** The animation stretch playing, its frame, and the cross-fade from the previous one. */
  anim?: { seg: StageAnim; frame: number; prev?: { seg: StageAnim; frame: number }; blendTimer: number };
  face: { expression: number; defaultExpression: number; expressionTime: number; eyeCode: [number | undefined, number | undefined]; eyeTime: [number, number] };
  /** cutscene_getHeadAngles: unk40 yaw, unk3C pitch (0 where unset). */
  head: { yaw: number; pitch: number };
  /** Command 0x14 removed it (StageActor.removedAt): not drawn. */
  removed?: boolean;
  /** The vertex morph (StageActor.morph): the face blends from keyframe prev to cur by blend (0-1). */
  morph?: MorphFrame;
  /** The jaw bones this frame (StageActor.jaw): bone commands (opcode, value pairs), and bone_lowerBones' level. */
  jaw?: { commands: number[]; lower: number };
  /** Command 0x3D: drawn on bone matrix `bone` of the actor with unique_id `parent` (attachedRoot). */
  attach?: { parent: number; bone: number };
}

export interface ObjectFrame {
  track: number;
  id: number;
  pos: Vec3;
  /** WorldObject.t, u, v (pitch, yaw, roll) in degrees. */
  rot: Vec3;
  scale: Vec3;
  alpha: number;
}

/** The root transform actor_emitModel passes to actor_computeBones (MtxF, row-major, 16 floats): the
 *  rotation and scale, at (xpos, ypos + scale_y * rootOffsetY, zpos). The heightOffset an anim adds when
 *  its frameRom[0] is 0 is gameplay state (0 here).
 *  src: src/game/Actor/ObjectUpdate/objectupdate.c:actor_emitModel (math_mtxRotScaleF(mtx, vtilt, theta,
 *       lean_angle, scale_xz, scale_y, scale_xz); mtx[3][1] = actor->ypos + actor->scale_y * actor->rootOffsetY) */
export function actorRoot(a: Pick<ActorFrame, 'pos' | 'pitch' | 'theta' | 'lean' | 'scaleXZ' | 'scaleY'> & { rootOffsetY?: number }): Float32Array {
  const rows = rpyRows(a.pitch, a.theta, a.lean);
  const sc = [a.scaleXZ, a.scaleY, a.scaleXZ];
  const m = new Float32Array(16);
  for (let r = 0; r < 3; r++) for (let c = 0; c < 3; c++) m[r * 4 + c] = rows[r][c] * sc[r];
  m[12] = a.pos[0];
  m[13] = f(a.pos[1] + f(a.scaleY * (a.rootOffsetY ?? 0)));
  m[14] = a.pos[2];
  m[15] = 1;
  return m;
}

/**
 * The root of an actor that command 0x3D attached (attach_char, basemtx, unk101 bit 4): the parent's bone matrix
 * `bone` with each of its three rows normalised and scaled by the actor's scale_xz (rows 0 and 2) or scale_y (row 1),
 * at the bone's translation. Null when the parent has no such matrix (actor_buildRootMatrix then draws nothing).
 * src: src/game/Actor/ObjectUpdate/objectupdate.c:actor_buildRootMatrix (attach_char && !(unk101 & 0x10), unk101 & 4)
 */
export function attachedRoot(parent: Float32Array, bone: number, scaleXZ: number, scaleY: number): Float32Array | null {
  const o = bone * 16;
  if (bone < 0 || o + 16 > parent.length) return null;
  const m = new Float32Array(16);
  for (let i = 0; i < 3; i++) {
    const len = Math.sqrt(parent[o + i * 4] ** 2 + parent[o + i * 4 + 1] ** 2 + parent[o + i * 4 + 2] ** 2);
    const sc = f((i === 1 ? scaleY : scaleXZ) / len);
    for (let j = 0; j < 3; j++) m[i * 4 + j] = parent[o + i * 4 + j] * sc;
    m[i * 4 + 3] = 0;
    m[12 + i] = parent[o + 12 + i];
  }
  m[15] = 1;
  return m;
}

/** A world object's model matrix: scale, then pitch/roll, then yaw, then the position (row vectors).
 *  src: src/game/Gfx/WorldObject/worldobject.c:gfx_getObjectRotationMtx, gfx_getObjectModelMtx */
export function objectMatrix(o: Pick<ObjectFrame, 'pos' | 'rot' | 'scale'>): Float32Array {
  const yaw = rpyRows(0, o.rot[1], 0);
  const pr = rpyRows(o.rot[0], 0, o.rot[2]);
  const m = new Float32Array(16);
  for (let r = 0; r < 3; r++)
    for (let c = 0; c < 3; c++) {
      let s = 0;
      for (let k = 0; k < 3; k++) s += pr[r][k] * yaw[k][c];
      m[r * 4 + c] = s * o.scale[r];
    }
  m[12] = o.pos[0];
  m[13] = o.pos[1];
  m[14] = o.pos[2];
  m[15] = 1;
  return m;
}

const hasKeys = (v: CutsceneValue, track: number) => !!v.file.channels[track]?.length && !!v.file.paths[track]?.length;

/** The animation state of an actor at tick `t`. src: stage.ts (the schedule); actor_startAnimState (the blend) */
export function animAt(a: StageActor, t: number): ActorFrame['anim'] {
  let i = -1;
  for (let k = 0; k < a.anims.length; k++) if (a.anims[k].start <= t) i = k;
  if (i < 0) return undefined;
  const seg = a.anims[i];
  if (seg.stops || !seg.clip) return undefined;
  const frame = framePlaying(seg, t);
  let prev: { seg: StageAnim; frame: number } | undefined;
  let blendTimer = 0;
  if (seg.blendStep && i > 0) {
    // blendTimer starts at 0x3FF and anim_advance takes blendStep * gFrameTicks from it each frame; the
    // previous clip (channel 1) is not advanced meanwhile.
    blendTimer = 0x3ff - seg.blendStep * (t - seg.start);
    const p = a.anims[i - 1];
    if (blendTimer > 0 && p.clip && !p.stops) prev = { seg: p, frame: framePlaying(p, seg.start) };
    else blendTimer = 0;
  }
  return { seg, frame, prev, blendTimer };
}

export interface MorphFrame {
  prev: number;
  cur: number;
  blend: number;
}

/**
 * The vertex morph at tick `t`: the last blend that started at or before it, advanced by rate * gFrameTicks for each
 * frame from the one that started it (anim_morphVertices adds the first step in that frame). Keyframe 0 before any.
 * src: src/game/Anim/VertexMorph/vertexmorph.c:anim_morphVertices
 */
export function morphAt(a: Pick<StageActor, 'morph'>, t: number): MorphFrame | undefined {
  const m = a.morph;
  if (!m) return undefined;
  let lo = 0;
  let hi = m.changes.length;
  while (lo < hi) {
    const mid = (lo + hi) >> 1;
    if (m.changes[mid].time <= t) lo = mid + 1;
    else hi = mid;
  }
  const c = m.changes[lo - 1];
  if (!c) return { prev: 0, cur: 0, blend: 1 };
  const frames = Math.floor((t - c.time) / m.ticksPerFrame) + 1;
  return { prev: c.prev, cur: c.cur, blend: blendAfter(c.rate, frames, m.ticksPerFrame) };
}

/**
 * The jaw bone commands at tick `t`: those of the game frame that shows it (StageActor.jaw). None before the first
 * frame or for an actor that does not speak.
 * src: src/game/Bone/BoneChannels/bonechannels.c:bone_addLevelCommands
 */
export function jawAt(a: Pick<StageActor, 'jaw'>, t: number): ActorFrame['jaw'] {
  const j = a.jaw;
  if (!j || t < j.start || !j.frames) return undefined;
  const k = Math.min(j.frames - 1, Math.floor((t - j.start) / j.ticksPerFrame));
  const n = j.ops.length;
  const commands: number[] = [];
  for (let i = 0; i < n; i++) commands.push(j.ops[i], j.values[k * n + i]);
  return { commands, lower: j.lower ? j.lower[k] : 0 };
}

function faceAt(a: StageActor, t: number): ActorFrame['face'] {
  let expression = 0, defaultExpression = 0, expressionTime = -1;
  for (const fc of a.faces) {
    if (fc.time > t) break;
    if (fc.setDefault) defaultExpression = fc.expression;
    else if (fc.lip) {
      // A lip-sync cue holds until the next change (expressionTimer 0xFFFE); 0 reverts. Cue 1 only freezes the face.
      if (fc.expression === 1) continue;
      expression = fc.expression;
      expressionTime = fc.time;
    } else if (fc.end === undefined || t < fc.end) {
      expression = fc.expression;
      expressionTime = fc.time;
    } else if (expression === fc.expression) expression = 0;
  }
  const eyeCode: [number | undefined, number | undefined] = [undefined, undefined];
  const eyeTime: [number, number] = [-1, -1];
  for (const e of a.eyes) {
    if (e.time > t) break;
    eyeCode[e.eye] = e.code;
    eyeTime[e.eye] = e.time;
  }
  return { expression, defaultExpression, expressionTime, eyeCode, eyeTime };
}

/** Where the camera code finds an actor (Actor.xpos, ypos, zpos): the last keyed track bound to it, else its
 *  spawn. Undefined when the stage has no actor with that id. */
function actorPosAt(v: CutsceneValue, id: number, state: (track: number) => TrackState): Vec3 | undefined {
  const a = v.stage.actors.find((x) => x.id === id);
  if (!a) return undefined;
  let pos: Vec3 = a.spawn ? [a.spawn.x, a.spawn.y, a.spawn.z] : [0, 0, 0];
  for (const track of a.tracks) {
    if (!hasKeys(v, track)) continue;
    const s = state(track);
    pos = [s.x, f(s.y + s.yOffset), s.z];
  }
  return pos;
}

function objectPosAt(v: CutsceneValue, id: number, state: (track: number) => TrackState): Vec3 | undefined {
  const o = v.stage.objects.find((x) => x.id === id);
  if (!o) return undefined;
  if (hasKeys(v, o.track)) {
    const s = state(o.track);
    return [s.x, f(s.y + s.yOffset), s.z];
  }
  const s = o.spawn ?? state(o.track);
  return [s.x, s.y, s.z];
}

/** The camera shot cutscene_applyTracks makes at tick `t` (null when it skips the track), evaluating only
 *  the tracks the shot needs. */
export function cameraAt(v: CutsceneValue, t: number): CameraShot | null {
  const cache = new Map<number, TrackState>();
  const state = (i: number): TrackState => {
    let s = cache.get(i);
    if (!s) cache.set(i, (s = evalTrack(v.file, v.paths, i, t)));
    return s;
  };
  const track = cameraTrackAt(v, t);
  if (!v.timeline.tracks[track]) return null;
  return cameraShot(v, (i) => (v.timeline.tracks[i] ? state(i) : undefined), track, {
    actor: (id) => actorPosAt(v, id, state),
    object: (id) => objectPosAt(v, id, state),
  });
}

/** Where the shown camera shot comes from: this frame, an earlier frame (the track is skipped now, so the
 *  camera keeps the last shot), the scene's first shot (no shot yet: the game shows its gameplay camera,
 *  which the stage cannot know), or none at all. */
export type ShotSource = 'frame' | 'held' | 'first' | 'none';

interface ShotCache {
  clock: Clock;
  shots: (CameraShot | null)[];
  /** last[f]: the latest frame <= f with a shot, or -1. Filled in order. */
  last: number[];
  first?: number;
}
const shotCaches = new WeakMap<CutsceneValue, ShotCache>();

/**
 * The camera at tick `t` as the game keeps it: the shot of the last game frame up to `t` whose camera track
 * cutscene_applyTracks applied (independent of what was viewed before). Before the first shot, the scene's
 * first shot stands in for the gameplay camera. Cached per value; frames are game frames of `clock`.
 */
export function shotAt(v: CutsceneValue, t: number, clock: Clock = clockOf(v)): { shot: CameraShot | null; source: ShotSource; tick: number } {
  let c = shotCaches.get(v);
  if (!c || c.clock.ticksPerFrame !== clock.ticksPerFrame || c.clock.start !== clock.start || c.clock.end !== clock.end) {
    c = { clock, shots: [], last: [] };
    shotCaches.set(v, c);
  }
  const n = frameCount(clock);
  const shotOf = (k: number) => {
    while (c!.shots.length <= k) {
      const i = c!.shots.length;
      const s = cameraAt(v, tickOfFrame(clock, i));
      c!.shots.push(s);
      c!.last.push(s ? i : i > 0 ? c!.last[i - 1] : -1);
    }
    return c!.shots[k];
  };
  const fi = Math.max(0, Math.min(n - 1, frameOf(clock, t)));
  shotOf(fi);
  const at = c.last[fi];
  if (at === fi) return { shot: c.shots[fi], source: 'frame', tick: tickOfFrame(clock, fi) };
  if (at >= 0) return { shot: c.shots[at], source: 'held', tick: tickOfFrame(clock, at) };
  if (c.first === undefined) {
    c.first = -1;
    for (let k = fi + 1; k < n; k++) {
      if (shotOf(k)) {
        c.first = k;
        break;
      }
    }
  }
  return c.first >= 0 ? { shot: c.shots[c.first], source: 'first', tick: tickOfFrame(clock, c.first) } : { shot: null, source: 'none', tick: t };
}

export interface StageFrame {
  tick: number;
  states: TrackState[];
  cameraTrack: number;
  camera: CameraShot | null;
  actors: ActorFrame[];
  objects: ObjectFrame[];
  /** gLetterbox amount, 0-1, or 0 when off. */
  letterbox: number;
  /** What the game draws of the level and the clip planes (StageWorld at this tick). */
  world: WorldState;
}

export interface WorldState {
  /** gCutsceneShowUnboundActors: the level's characters no track binds are drawn too. */
  showUnboundActors: boolean;
  /** gCutsceneShowUnboundObjects: the world objects no track names are drawn. */
  showUnboundObjects: boolean;
  /** gCutsceneHideWorld: the level display lists are not drawn. */
  hideWorld: boolean;
  /** The near and far planes of the cutscene camera (gNearPlaneOverride / gFarPlaneOverride, else the level's). */
  near: number;
  far: number;
}

/**
 * What the game draws of the assembled level (level/scene3d.ts LevelVisibility) while the scene shows world state `w`.
 *  - A character the stage draws (a track's actor with a spawn record and a model) is the level's own actor, moved by
 *    the track (cutscene_spawnTrackActor: actor_findOnPath, else collision_spawnObject): its level copy is hidden.
 *    actor_drawModel draws no other actor unless it is bound (cutscene_isActorBound) or command 8 is on.
 *  - A world object the stage draws (a type-3 track's) is hidden; with command 9 off only the objects a track names
 *    are drawn (gfx_buildDrawLists, cutscene_isActorIndexBound). The others draw as at load.
 *  - Command 0x6D hides the level display lists (view_buildWorldDisplayList).
 * src: sequence.c:cutscene_spawnTrackActor, cutscene_isActorBound, cutscene_isActorIndexBound;
 *      src/game/Actor/ObjectUpdate/objectupdate.c:actor_drawModel; src/game/Gfx/WorldObject/worldobject.c:gfx_buildDrawLists;
 *      src/game/View/Projection/projection.c:view_buildWorldDisplayList
 */
export function levelVisibilityAt(st: CutsceneStage, w: WorldState): LevelVisibility {
  const boundActors = new Set(st.actors.map((a) => a.id));
  const stageActors = new Set(st.actors.filter((a) => a.spawn && a.model).map((a) => a.id));
  const stageObjects = new Set(st.objects.filter((o) => o.model).map((o) => o.id));
  // An object with id 0 gets a free id at load (level_findFreeObjectId): no track can name it.
  const named = new Set(st.world.boundIds.filter((id) => id !== 0));
  return {
    geometry: !w.hideWorld,
    objects: true,
    characters: true,
    object: (o) => o.drawn && !stageObjects.has(o.id) && (w.showUnboundObjects || named.has(o.id)),
    character: (c) => c.atLoad && !stageActors.has(c.uniqueId) && (w.showUnboundActors || boundActors.has(c.uniqueId)),
  };
}

/** The StageWorld flags and planes at tick `t`: the last step at or before it, else the value cutscene_init sets. */
export function worldAt(st: CutsceneStage, t: number): WorldState {
  const at = (steps: WorldStep[], initial: number) => {
    let v = initial;
    for (const x of steps) if (x.time <= t) v = x.value;
    return v;
  };
  const w = st.world;
  return {
    showUnboundActors: !!at(w.showUnboundActors, 0),
    showUnboundObjects: !!at(w.showUnboundObjects, 1),
    hideWorld: !!at(w.hideWorld, 0),
    near: at(w.near, st.near),
    far: at(w.far, st.far),
  };
}

/** Everything the tracks drive at tick `t`, in the order of one game frame (cutscene_evalTracks, then the
 *  object tracks, then the camera). src: sequence.c:cutscene_evalTracks, cutscene_applyTracks, cutscene_applyObjectTrack */
export function sampleFrame(v: CutsceneValue, t: number): StageFrame {
  const states = v.timeline.tracks.map((tr) => evalTrack(v.file, v.paths, tr.index, t));
  const actors: ActorFrame[] = v.stage.actors.map((a) => {
    const fr: ActorFrame = {
      id: a.id,
      rootOffsetY: a.rootOffsetY ?? 0,
      track: -1,
      pos: a.spawn ? [a.spawn.x, a.spawn.y, a.spawn.z] : [0, 0, 0],
      pitch: 0,
      theta: a.spawn ? a.spawn.angleDeg : 0,
      lean: 0,
      scaleXZ: a.spawn?.xzScale || 1,
      scaleY: a.spawn?.yScale || 1,
      alpha: 255,
      anim: animAt(a, t),
      face: faceAt(a, t),
      morph: morphAt(a, t),
      jaw: jawAt(a, t),
      head: { yaw: 0, pitch: 0 },
    };
    for (const track of a.tracks) {
      if (!hasKeys(v, track)) continue;
      const s = states[track];
      fr.track = track;
      fr.pos = [s.x, f(s.y + s.yOffset), s.z];
      if (s.unk18 !== UNSET) fr.scaleXZ = f(s.unk18 * f(0.009999999776));
      if (s.unk1C !== UNSET) fr.scaleY = f(s.unk1C * f(0.009999999776));
      fr.pitch = s.pitch;
      let angle = f(s.yaw + 180);
      while (angle >= 360) angle = f(angle - 360);
      while (angle < 0) angle = f(angle + 360);
      fr.theta = angle;
      fr.lean = s.roll;
      fr.alpha = clamp(s.unk34, 0, 255);
      fr.head = { yaw: s.unk40 === UNSET ? 0 : s.unk40, pitch: s.unk3C === UNSET ? 0 : s.unk3C };
    }
    // src: seqevents.c:cutscene_handleEvent1 (0x14: actor_remove; 0x3D: attach_char, basemtx)
    if (a.removedAt !== undefined && t >= a.removedAt) {
      fr.removed = true;
      fr.alpha = 0;
    }
    let at: ActorFrame['attach'];
    for (const x of a.attach ?? []) if (x.time <= t) at = x.parent ? { parent: x.parent, bone: x.bone } : undefined;
    if (at) fr.attach = at;
    return fr;
  });
  const objects: ObjectFrame[] = v.stage.objects.map((o) => {
    const s = states[o.track];
    const sp = o.spawn;
    const fr: ObjectFrame = {
      track: o.track,
      id: o.id,
      pos: sp ? [sp.x, sp.y, sp.z] : [s.x, s.y, s.z],
      rot: sp ? [sp.rotX, sp.rotY, sp.rotZ] : [0, 0, 0],
      scale: sp ? [sp.scaleX, sp.scaleY, sp.scaleZ] : [1, 1, 1],
      alpha: 255,
    };
    if (!hasKeys(v, o.track)) return fr;
    // src: cutscene_applyTracks (type 3)
    fr.pos = [s.x, f(s.y + s.yOffset), s.z];
    fr.rot = [s.pitch, s.yaw, s.roll];
    if (s.unk18 !== UNSET) fr.scale[0] = f(s.unk18 * f(0.01));
    if (s.unk1C !== UNSET) fr.scale[1] = f(s.unk1C * f(0.01));
    if (s.unk20 !== UNSET) fr.scale[2] = f(s.unk20 * f(0.01));
    const al = Math.trunc(s.unk34);
    fr.alpha = al >= 0x100 ? 255 : al < 0 ? 0 : al;
    return fr;
  });
  const cameraTrack = cameraTrackAt(v, t);
  const camera = cameraShot(v, states, cameraTrack, {
    actor: (id) => actors.find((a) => a.id === id)?.pos,
    object: (id) => objects.find((o) => o.id === id)?.pos,
  });
  let letterbox = 0;
  for (const l of v.stage.letterbox) {
    if (l.start <= t && t < l.end) {
      // src: src/game/Screen/ViewEffects/vieweffects.c:screen_drawLetterbox (*gLetterbox percent, clamped)
      letterbox = clamp(states[l.track].unk28 * 0.009999999776, 0, 1);
    }
  }
  return { tick: t, states, cameraTrack, camera, actors, objects, letterbox, world: worldAt(v.stage, t) };
}

/** The letterbox bars screen_drawLetterbox draws, as fractions of the view height (top bar, bottom bar). */
export function letterboxBars(amount: number, viewHeight = 240): [number, number] {
  if (amount <= 0) return [0, 0];
  const top = Math.max(0, -30 + (viewHeight * 0.7 + 30) * amount) / viewHeight;
  const bottom = Math.max(0, -30 + (viewHeight * 0.3 + 30) * amount) / viewHeight;
  return [Math.min(1, top), Math.min(1, bottom)];
}

/** The subtitle cues on screen at tick `t` in `language`. */
export const subtitlesAt = (v: CutsceneValue, t: number, language = 0): SubtitleCue[] =>
  v.timeline.subtitles.filter((c) => c.language === language && c.start <= t && t < c.end && c.content.trim() !== '');

// ---- poses -----------------------------------------------------------------------------------------------

/** What buildBoneMatrices needs of a clip (an AnimClipValue has these). */
export interface ClipData {
  header: AnimHeader;
  frames: Uint8Array;
  numFrames: number;
}

/**
 * The bone matrices of an actor at a frame: the clip (and the clip it blends from) evaluated by the port of
 * anim_buildBoneMatrices, under the actor's root transform. Without an animation it is the bind pose
 * under the root transform. Matrices are row-major MtxF by Bone.matrix.
 */
export function actorPose(a: ActorFrame, bones: Bone[], clip: (id: string) => ClipData | undefined, sine?: ArrayLike<number>, root: Float32Array = actorRoot(a)): Float32Array | null {
  const an = a.anim;
  const ch = (seg: StageAnim, frame: number): AnimChannel | undefined => {
    const c = clip(seg.clip!);
    return c ? { h: c.header, frames: c.frames, numFrames: seg.numFrames || c.numFrames, frame } : undefined;
  };
  const c0 = an && ch(an.seg, an.frame);
  if (!c0 || c0.h.numBones !== bones.length) return null;
  const prev = an.prev && an.blendTimer > 0 ? ch(an.prev.seg, an.prev.frame) : undefined;
  const ok = prev && prev.h.numBones === bones.length;
  const r = buildBoneMatrices(c0, bones, { root, sine, previous: ok ? prev : undefined, blendTimer: ok ? an.blendTimer : 0, commands: a.jaw?.commands });
  // bone_updateObject: the scythe of Gregg lowers matrices 10 and 11 by the level (bone_lowerBones).
  if (a.jaw?.lower) lowerBones(r.matrices, a.jaw.lower, a.scaleXZ, 10, 11);
  return r.matrices;
}
