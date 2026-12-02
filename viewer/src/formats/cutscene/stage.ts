// The cutscene stage: who and what a cutscene moves, resolved in the worker from the level's data, so the
// playback view only has to load the models and clips it names. Pure (no DOM), structured-clone-able.
//
//  - Object tracks (SeqTrackInfo.type 2) bind an actor by its spawn id: cutscene_spawnTrackActor finds the
//    SpawnRecord with that unique_id (collision_findSpawnById) in gSpawnRecords, which is the base records of
//    the debugger segment (the single-player set, or the multiplayer set for the WMP levels) followed by the
//    level's bank 0x0E records (level_loadSpawnTable). Its `type` is the actor's CharacterType (record 0, the
//    player, rewritten as level_loadSpawnTable does): bank 01 model `t/1/<type>`, bank 0x11 ModelDef
//    (rootOffsetY), anim table bank 0F of the type's anim group leader (model_getAnimGroupLeader, gModelAnimGroups)
//    and clips bank 02 of its base character type (player_getBaseCharacterType, gCharacterTypeGroups).
//  - World object tracks (type 3) bind a WorldObject by its unique_id (gfx_findObjectById over
//    db_Object_array: bank 0x0B, then bank 0x0C entry 2).
//  - Animation events (type 2), expressions (type 12) and eye codes (type 9) on those tracks become
//    per-actor schedules with the timing the event handlers give them.
//
// src: src/game/Cutscene/Sequence/sequence.c:cutscene_spawnTrackActor, cutscene_applyTracks
// src: src/game/Collision/Spawn/spawn.c:collision_findSpawnById
// src: src/game/Level/SpawnTable/spawntable.c:level_loadSpawnTable
// src: src/game/Gfx/WorldObject/worldobject.c:gfx_findObjectById

import type { Explorer } from '../../core/explorer.ts';
import { CHARACTER_TYPE, LEVEL_ID } from '../../gen/names.ts';
import { frameCountFor, parseAnimHeader } from '../anim/header.ts';
import { baseCharacterType } from '../anim/index.ts';
import { animGroupLeader, baseSpawnRecords, playerCharacterType } from '../level/assemble.ts';
import { ANIM_STOP, decodeAnimTable, type AnimTable } from '../anim/table.ts';
import { levelFog } from '../level/env.ts';
import { sceneId } from '../level/index.ts';
import { headerLayout } from '../leveldata/index.ts';
import { newParts, readLevelHeader, readObjectSpawns, readTriggerZones, type ObjectSpawn } from '../leveldata/structs.ts';
import type { StreamSource } from '../../runtime/particles/stream.ts';
import { expressionMorphsOf, rootOffsetYOf } from '../modeldef/index.ts';
import { VTX_MORPH_GROUPS } from '../anim/morph.ts';
import {
  applyScriptedExpressionMorph,
  requestExpressionMorph,
  setDefaultExpressionMorph,
  spawnMorph,
  spawnMorphActor,
  stepMorph,
  updateFaceMorph,
  type MorphExpression,
} from '../../runtime/morph.ts';
import { readSpawnRecord, SPAWN_RECORD_SIZE, type SpawnRecord } from '../spawn/decode.ts';
import { parseStream } from '../voice/stream.ts';
import type { SeqFile } from './seqfile.ts';
import { findEvent, type CutsceneTimeline, type TimedEvent } from './timeline.ts';
import type { TimedEvent as AnimTimedEvent } from '../anim/table.ts';
import { TIMED_EVENT_PROCS } from '../../gen/procs.ts';
import { readSections } from '../model/common.ts';
import { gameTables } from '../model/runtime.ts';
import { GameRandom } from '../../runtime/random.ts';
import { addLevelCommands, levelChannel, levelCommandEvent, lowersBones, moveMouthForTicks, spawnLevel, type LevelState } from '../../runtime/jaw.ts';
import { effectParticleModels, stageEffects, type StageEffect } from './effects.ts';
import { PARTICLE_MODEL_IDS } from '../../gen/particles.ts';
import { bank09Id } from '../anim/instance.ts';

/** One stretch of an actor's animation, from an animation event to the next one of its track. */
export interface StageAnim {
  /** Track and event index of the event that starts it. */
  track: number;
  index: number;
  start: number;
  /** cutscene_findEvent: the next type-2 event of the track, else the scene's end. */
  end: number;
  /** The anim id (index into the model's anim table). */
  anim: number;
  /** Bank 02 header entry of the clip (`t/2/<leader>/<entry>`), or undefined when the table has none. */
  clip?: string;
  /** AnimInstance.numFrames of the clip. */
  numFrames: number;
  /** Frames per tick: speed numFrames / duration * 2, times gFrameDelta = ticks / 2 per frame. 0: held. */
  rate: number;
  /** flag8000: the clip stops on its last frame instead of wrapping (anim_advance). */
  hold: boolean;
  /** The frame at `start`: 0, or where the same clip was when it carries on (no restart). */
  startFrame: number;
  /** blendStep of the cross-fade from the previous clip (blendTimer 0x3FF down by blendStep per tick); 0: none. */
  blendStep: number;
  /** The table entry is >= 30000 (actor_stopAnim) or the anim is past the table. */
  stops?: boolean;
  /** Not an event: anim 0 held at frame 0, which cutscene_spawnTrackActor starts on the actors it spawns
   *  (actor_playAnim(obj, 0, 0.0f, ...)), shown until the first animation event. track and index are -1. */
  spawn?: boolean;
}

/** A face_requestExpression / face_setDefaultExpression call (event type 12). */
export interface StageFace {
  time: number;
  /** Last tick of the expression (time + duration); undefined: until replaced (hold) or a default. */
  end?: number;
  expression: number;
  morph: number;
  setDefault: boolean;
  /** A lip-sync cue of a voice stream (face_processMessages -> face_applyScriptedExpression), not an event. */
  lip?: boolean;
}

/**
 * The vertex morph of an actor whose model has a morph group (gVtxMorphGroups: Conker, the fire imp): what
 * anim_morphVertices shows, game frame by game frame. Keyframe 0 is the model's own vertices.
 */
export interface StageMorph {
  /** gVtxMorphGroups index: the bank 13 group. */
  group: number;
  /** The frame grid the schedule was run on (gFrameTicks). */
  ticksPerFrame: number;
  /** Each frame at which a new target starts a blend, in time order. Before the first one the face is keyframe 0. */
  changes: StageMorphChange[];
}

/** anim_morphVertices took a new target at `time`: from keyframe `prev` to `cur`, blend += rate * gFrameTicks a frame. */
export interface StageMorphChange {
  time: number;
  prev: number;
  cur: number;
  rate: number;
}

/** One write to the expression or morph fields of an actor, in the order a game frame applies them. */
export type MorphOp = { time: number; track?: number; index?: number } & (
  | { kind: 'cue'; expression: number; duration: number }
  | { kind: 'request'; expression: number; timer: number; duration: number }
  | { kind: 'default'; expression: number }
  | { kind: 'morph'; target: number; duration: number }
);

/** Actor.eyeCode[eye] = value + 10 (event type 9). */
export interface StageEye {
  time: number;
  eye: number;
  code: number;
}

export interface StageSpawn {
  /** Index in gSpawnRecords (base records first). */
  index: number;
  base: boolean;
  type: number;
  x: number;
  y: number;
  z: number;
  angleDeg: number;
  xzScale: number;
  yScale: number;
}

export interface StageActor {
  /** SpawnRecord.unique_id (SeqTrackInfo.targetId). */
  id: number;
  /** The object tracks bound to it, in track order (the last one applied wins each frame). */
  tracks: number[];
  spawn?: StageSpawn;
  /** enum CharacterType. */
  type?: number;
  /** ModelDef.rootOffsetY (bank 0x11 +0x06): actor_emitModel lifts the root by scale_y * rootOffsetY. 0 for none. */
  rootOffsetY: number;
  typeName?: string;
  /** Bank 01 model asset id. */
  model?: string;
  /** Anim group leader (model_getAnimGroupLeader): the bank 0F anim table. */
  leader?: number;
  /** player_getBaseCharacterType: the bank 02 clip set (collision_setObjectModel: Actor.animBankTable). */
  clipBank?: number;
  animTable?: string;
  anims: StageAnim[];
  faces: StageFace[];
  eyes: StageEye[];
  /**
   * Part sets: the spawn record's (collision_spawnObject: collision_createPartSet(obj, spawn->partSet, 1.0f, 0)) and
   * the type 0xD events of its tracks (seqevents.c: action 0 create, 1 remove, 2 seg6Id, 3 seg7Id = gCutsceneAttachTexIds[texture]).
   */
  partSets: { initial: number[]; events: StagePartEvent[] };
  /**
   * Command 0x14 with unk4 != 0 on one of its tracks: actor_remove at this tick. The actor is gone for the rest of the
   * scene (cutscene_spawnTrackActor runs only at the start, and the events of a removed actor find no object).
   * src: seqevents.c:cutscene_handleEvent1 (event->value == 0x14)
   */
  removedAt?: number;
  /** Command 0x3D on its tracks: the actor drawn on a bone of another actor (attach_char, basemtx), in time order. */
  attach: StageAttach[];
  /** The anim timed events that ran (TimedEvent lists of its anim table, while command 0x15 lets them run). */
  timedEvents: StageTimedEvent[];
  /** Its vertex morph (lip sync), when its model has a morph group. */
  morph?: StageMorph;
  /** Its jaw bones (bone_addLevelCommands), when its model has level channels and its tracks make it speak. */
  jaw?: StageJaw;
  notes: string[];
}

/**
 * The bone commands bone_addLevelCommands gives an actor, game frame by game frame from `start` (the idealised grid of
 * `ticksPerFrame` ticks): frame k's command i is (ops[i], values[k * ops.length + i]). `lower`: per frame, the level
 * bone_lowerBones lowers matrices 10 and 11 by (the scythe of Gregg).
 */
export interface StageJaw {
  /** model_getLevelChannel(type, 0) and (type, 1): animation channels, 0xFF none. */
  channels: [number, number];
  start: number;
  ticksPerFrame: number;
  frames: number;
  ops: number[];
  values: Int16Array;
  lower?: Int16Array;
}

/** One write to an actor's level fields: command 0x17 (second false) or 0x16 (second true), or event_moveMouthForTicks. */
export type JawOp = { time: number; track?: number; index?: number } & (
  | { kind: 'command'; second: boolean; unk4: number; unk5: number; unk6: number }
  | { kind: 'moveMouth'; ticks: number }
);

/** One part set event: SeqEvent type 0xD (`set` is event.value + 1, the 1-based part set id), or an anim timed event
 *  (event_createPartSet / event_removePartSet: `set` is the event's parameter; `anim` is set). */
export interface StagePartEvent {
  time: number;
  set: number;
  action: number;
  texture: number;
  /** From an anim timed event of this anim id, not from a cutscene event. */
  anim?: number;
}

/**
 * Command 0x3D: with unk4 0, attach_char = the slot of the actor with unique_id unk6 (collision_findObjectSlotById) + 1,
 * basemtx = unk5 and unk101 |= 4; with unk4 != 0, attach_char = 0. While attached, actor_buildRootMatrix builds the
 * actor's root on bone matrix `bone` of the parent (its rows normalised, then scaled by the actor's own scale).
 * src: seqevents.c:cutscene_handleEvent1 (event->value == 0x3D); src/game/Actor/ObjectUpdate/objectupdate.c:actor_buildRootMatrix
 */
export interface StageAttach {
  time: number;
  /** The parent's unique_id; 0: detached. */
  parent: number;
  bone: number;
}

/** An anim timed event that ran: TimedEvent `id` (gTimedEventProcs index) of anim `anim` at tick `time`. */
export interface StageTimedEvent {
  time: number;
  anim: number;
  /** TimedEvent.time: the anim frame it runs at. */
  frame: number;
  id: number;
  parameter: number;
}

export interface StageObject {
  track: number;
  id: number;
  /** The WorldObject spawn (bank 0x0B / 0x0C 2) whose id it is. */
  spawn?: Pick<ObjectSpawn, 'index' | 'x' | 'y' | 'z' | 'rotX' | 'rotY' | 'rotZ' | 'scaleX' | 'scaleY' | 'scaleZ' | 'modelSource' | 'modelId'> & { list: 'ungrouped' | 'grouped' };
  /** Model asset: `t/3/<modelId>`, or the level model table `t/4/<level>` with `part`. */
  model?: string;
  part?: number;
  notes: string[];
}

/** A command's value from `time` on (until the next step). */
export interface WorldStep {
  time: number;
  value: number;
}

/**
 * The type-5 commands that change what the game draws of the level while the scene plays, as steps in time order
 * (cutscene_init resets the flags at the start). src: seqevents.c:cutscene_handleEvent1; sequence.c:cutscene_init
 */
export interface StageWorld {
  /** Command 8: gCutsceneShowUnboundActors = !unk4. 0 at the start: actor_drawModel draws only the actors a track
   *  binds (cutscene_isActorBound), so the level's other characters are hidden. */
  showUnboundActors: WorldStep[];
  /** Command 9: gCutsceneShowUnboundObjects = !unk4. 1 at the start; with 0 gfx_buildDrawLists draws only the world
   *  objects a track names (cutscene_isActorIndexBound). */
  showUnboundObjects: WorldStep[];
  /** Command 0x6D: gCutsceneHideWorld = !unk4: view_buildWorldDisplayList skips the level display lists. */
  hideWorld: WorldStep[];
  /** Command 0x25: gNearPlaneOverride = unk4, or gDefaultNear for 0 (view_setClipPlanes). */
  near: WorldStep[];
  /** Command 0x58: gFarPlaneOverride = unk6 * 10, or gDefaultFar for 0. */
  far: WorldStep[];
  /** Command 0x15: gCutsceneRunTimedEvents = !unk4 (0 at the start, cutscene_init): the actors' anim timed events run
   *  only while it is set (anim_advance, event_runTimedEvents). */
  runTimedEvents: WorldStep[];
  /** SeqTrackInfo.targetId of every track with path keys: cutscene_isActorIndexBound binds the world objects with
   *  that unique_id (any track type, as the C compares). */
  boundIds: number[];
}

export interface CutsceneStage {
  /** enum LevelId: bank 06 [level] is the map cutscene_start loads it for. */
  level: number;
  levelName?: string;
  /** The level scene (lvl/<level>, format levelscene): the assembled level the scene plays in. */
  backdrop: string | null;
  /** gDefaultNear / gDefaultFar: the level fog's planes (env_blendFog, view_initDefaultProjection), or the defaults. */
  near: number;
  far: number;
  world: StageWorld;
  actors: StageActor[];
  objects: StageObject[];
  /** The events that spawn effects (effects.ts), in time order. */
  effects: StageEffect[];
  /** The initial gRandomState (hex, so that the value stays JSON) and gCosTable of this ROM (runtime/tables.ts), for the
   *  particle playback. */
  randomSeed?: string;
  cosTable?: number[];
  /** The asset of each particle model (gParticleModelIds index -> bank 09 model of this ROM) that the effects spawn. */
  particleModels?: Record<number, string>;
  /** The level's stream zones (ZONE_TYPE_EFFECT, subTypeData 10) in table order, when an effect of the scene starts or
   *  stops a stream: level_spawnZones gives each a stream task at level start. */
  streams?: StreamSource[];
  /** Command 0x3B: gLetterbox points at the track's unk28 (percent) from `start` to `end`. */
  letterbox: { track: number; start: number; end: number }[];
  /** Asset ids the stage links (models, tables). */
  links: { id: string; rel: string }[];
  notes: string[];
}

const DEFAULT_NEAR = 10;
const DEFAULT_FAR = 10000;

export function levelSpawnRecords(ex: Explorer, level: number): SpawnRecord[] {
  return ex.memo(`cutscene:spawns:${level}`, (ex) => {
    const a = ex.retailAsset([0x0e, level]);
    if (!a) return [];
    const b = ex.unpacked(a);
    const out: SpawnRecord[] = [];
    for (let o = 0; o + SPAWN_RECORD_SIZE <= b.length; o += SPAWN_RECORD_SIZE) out.push(readSpawnRecord(b, o, out.length));
    return out;
  });
}

function levelObjects(ex: Explorer, level: number): (ObjectSpawn & { list: 'ungrouped' | 'grouped' })[] {
  return ex.memo(`cutscene:objects:${level}`, (ex) => {
    const out: (ObjectSpawn & { list: 'ungrouped' | 'grouped' })[] = [];
    const read = (a: ReturnType<Explorer['retailAsset']>, list: 'ungrouped' | 'grouped') => {
      if (!a) return;
      try {
        for (const s of readObjectSpawns(ex.unpacked(a), newParts(), list)) out.push({ ...s, list });
      } catch {
        // not an object list in this ROM
      }
    };
    read(ex.retailAsset([0x0b, level]), 'ungrouped');
    read(ex.retailAsset([0x0c, level, 2]), 'grouped');
    return out;
  });
}

function animTableOf(ex: Explorer, leader: number): AnimTable | null {
  return ex.memo(`cutscene:animTable:${leader}`, (ex) => {
    const a = ex.retailAsset([0x0f, leader]);
    if (!a) return null;
    try {
      return decodeAnimTable(ex.unpacked(a)).table;
    } catch {
      return null;
    }
  });
}

/** numFrames of a bank 02 clip as actor_startAnimState sets it (header[3], or the long-anim counts). */
function clipFrames(ex: Explorer, leader: number, entry: number, actorType: number, anim: number): number | undefined {
  return ex.memo(`cutscene:clipFrames:${leader}:${entry}:${actorType}:${anim}`, (ex) => {
    const a = ex.retailAsset([0x02, leader, entry]);
    if (!a) return undefined;
    try {
      return frameCountFor(parseAnimHeader(ex.unpacked(a)), actorType, anim);
    } catch {
      return undefined;
    }
  });
}

const isMarker = (e: TimedEvent) => e.type === 0 && e.delta === 0;

/**
 * The animation schedule of one actor: every type-2 event of its tracks, as cutscene_handleEvent3 runs it.
 * src: src/game/Cutscene/SeqEvents/seqevents.c:cutscene_handleEvent3 (event->type == 2)
 * src: src/game/Actor/ActorMotion/actormotion.c:actor_playAnim, actor_startAnimState
 * src: src/game/Anim/AnimPlayback/animplayback.c:anim_advance
 */
export function animSchedule(
  events: { track: number; list: TimedEvent[] }[],
  endTime: number,
  startTime: number,
  lookup: (anim: number) => { clip?: string; numFrames: number; stops?: boolean } | undefined,
  initial?: StageAnim,
): StageAnim[] {
  const all = events
    .flatMap(({ track, list }) => list.filter((e) => e.type === 2 && !isMarker(e)).map((e) => ({ track, e, list })))
    .sort((a, b) => a.e.time - b.e.time || a.track - b.track || a.e.index - b.e.index);
  const out: StageAnim[] = initial ? [initial] : [];
  for (const { track, e, list } of all) {
    if (e.a4 !== 0) continue; // an end marker: only decides the previous clip's flag8000
    const found = findEvent(list, e.index, 2, {}, endTime);
    const duration = found.time - e.time;
    // loop (flag8000): the next event is an animation, or an end marker with unk5 1, or there is none.
    const hold = found.event ? found.event.a4 === 0 || (found.event.a4 === 1 && found.event.a5 === 1) : true;
    let blend = e.a6 > 0 ? e.a6 - 1 : 5;
    if (e.time === startTime) blend = 0;
    const info = lookup(e.value);
    if (!info) continue; // gModelAnimCounts: past the table, the call is ignored
    const prev = out.length ? out[out.length - 1] : undefined;
    const changed = !prev || prev.anim !== e.value;
    const numFrames = info.numFrames;
    // speed = numFrames / duration * 2; anim_advance adds speed * gFrameDelta (ticks * 0.5) per frame.
    const rate = duration > 0 && !e.a5 ? numFrames / duration : 0;
    // Not changed: actor_startAnimState only sets the speed, and with flag8000 in a cutscene restarts at 0.
    const startFrame = changed || hold ? 0 : framePlaying(prev!, e.time);
    out.push({
      track,
      index: e.index,
      start: e.time,
      end: found.time,
      anim: e.value,
      clip: info.clip,
      numFrames,
      rate,
      hold,
      startFrame,
      // src: actor_startAnimState: blendStep = 500 / (s16)blendFrames when blendFrames >= 1
      blendStep: changed && prev && blend >= 1 ? Math.trunc(500 / Math.trunc(blend)) : 0,
      stops: info.stops,
    });
  }
  return out;
}

/** AnimInstance.frame[0] of a stretch at tick `t` (anim_advance with the stretch's speed and flag8000). */
export function framePlaying(a: StageAnim, t: number): number {
  const n = a.numFrames;
  if (n <= 0) return 0;
  let fr = a.startFrame + Math.max(0, t - a.start) * a.rate;
  if (a.hold) return fr >= n - 1 ? Math.max(0, n - 1) : fr;
  // Without flag8000 the frame wraps by numFrames (loopStart 0).
  if (fr >= n) fr -= Math.floor(fr / n) * n;
  return fr;
}

/**
 * The anim timed events an actor runs, game frame by game frame (the idealised grid of `ticksPerFrame` ticks), from
 * `start` to `until`. Each frame anim_advance moves the frame and calls event_runTimedEvents with the new time: the
 * events of the anim's list from Actor.speccnt whose TimedEvent.time is at or before it run (a time below
 * lastEventTime, after a wrap, starts the list again). anim_advance makes that call only while
 * gCutsceneRunTimedEvents is set (command 0x15), so the events wait for the flag; the call it makes after a wrap
 * is made either way and uses up the events it passes, whose handlers run only with the flag. actor_startAnimState gives a new anim its list
 * (speccnt 0); the same anim again keeps the list. A wrap runs the events up to the unwrapped time, then from the
 * start of the list up to the wrapped frame; a held clip runs them up to the unclamped time.
 * src: src/game/Anim/AnimPlayback/animplayback.c:anim_advance; src/game/Event/TimedEvent/timedevent.c:event_runTimedEvents;
 *      src/game/Actor/ActorMotion/actormotion.c:actor_startAnimState
 */
export function animTimedEvents(
  anims: StageAnim[],
  eventsOf: (anim: number) => AnimTimedEvent[] | undefined,
  gate: WorldStep[],
  start: number,
  until: number,
  ticksPerFrame = 2,
  /** The gTimedEventProcs index of event_skipNextEventInCutscene, which uses up the next event too (speccnt++). */
  skipNext = -1,
): StageTimedEvent[] {
  const out: StageTimedEvent[] = [];
  let seg = -1;
  let list: AnimTimedEvent[] = [];
  let speccnt = 0;
  let lastEventTime = 0;
  let prevU = 0;
  const gateAt = (t: number) => {
    let on = 0;
    for (const g of gate) if (g.time <= t) on = g.value;
    return !!on;
  };
  for (let t = start; t <= until; t += ticksPerFrame) {
    let k = seg;
    while (k + 1 < anims.length && anims[k + 1].start <= t) k++;
    if (k < 0) continue;
    const a = anims[k];
    if (k !== seg) {
      const prev = seg >= 0 ? anims[seg] : undefined;
      if (!prev || prev.anim !== a.anim) {
        list = a.stops || !a.clip ? [] : (eventsOf(a.anim) ?? []);
        speccnt = 0;
        lastEventTime = 0;
      }
      seg = k;
      prevU = a.startFrame;
    }
    if (a.stops || !a.clip || a.numFrames <= 0) continue;
    const on = gateAt(t);
    const run = (time: number) => {
      if (time < lastEventTime) speccnt = 0;
      while (speccnt < list.length && list[speccnt].time <= time) {
        const e = list[speccnt];
        if (e.time < 900 && on && e.id !== 0) {
          out.push({ time: t, anim: a.anim, frame: e.time, id: e.id, parameter: e.parameter });
          // src: timedevent.c:event_skipNextEventInCutscene (gCutsceneStates[0] == 1: speccnt++)
          if (e.id === skipNext) speccnt++;
        }
        speccnt++;
      }
    };
    const n = a.numFrames;
    const u = a.startFrame + Math.max(0, t - a.start) * a.rate;
    const frame = framePlaying(a, t);
    if (!a.hold && Math.floor(u / n) > Math.floor(prevU / n)) {
      // The wrap: up to the unwrapped time, then (the frame is below lastEventTime) from the list's start up to the frame.
      // anim_advance calls event_runTimedEvents with the time only while the flag is set; the call after a wrap
      // (jumped) is made either way, and uses up the events it passes (their handlers run only with the flag).
      if (on) run(u - Math.floor(prevU / n) * n);
      run(frame);
    } else if (on) run(a.hold ? u : frame);
    lastEventTime = frame;
    prevU = u;
  }
  return out;
}

/** The face schedule of one actor (event types 12 and 9). src: seqevents.c:cutscene_handleEvent1 (types 9, 0xC) */
export function faceSchedule(events: { track: number; list: TimedEvent[] }[], endTime: number): { faces: StageFace[]; eyes: StageEye[] } {
  const faces: StageFace[] = [];
  const eyes: StageEye[] = [];
  for (const { list } of events) {
    for (const e of list) {
      if (isMarker(e)) continue;
      if (e.type === 9) eyes.push({ time: e.time, eye: e.a4 & 1, code: e.value + 10 });
      if (e.type === 12 && e.value !== 0) {
        if (e.a6) faces.push({ time: e.time, expression: e.value, morph: e.a4, setDefault: true });
        else {
          // hold: duration 0xFFFF; else up to the next type-12 event of the track (face_requestExpression).
          const end = e.a5 ? undefined : findEvent(list, e.index, 12, {}, endTime).time;
          faces.push({ time: e.time, end, expression: e.value, morph: e.a4, setDefault: false });
        }
      }
    }
  }
  faces.sort((a, b) => a.time - b.time);
  eyes.sort((a, b) => a.time - b.time);
  return { faces, eyes };
}

/**
 * The morph duration face_processMessages passes on for a cue's value (samples to the next cue): value / 367, or 20
 * when that is 0; EU divides by 441 and defaults to 16. The debug ROM's code has 367 and 20 (its face_processMessages
 * is asm); ECTS is taken to have them too.
 * src: src/game/Face/ScriptedExpression/scriptedexpression.c:face_processMessages
 */
export function cueMorphDuration(value: number, version: string): number {
  const eu = version === 'eu';
  return Math.trunc(value / (eu ? 441 : 367)) || (eu ? 16 : 20);
}

/** The expression cues of a voice stream (type 0x4C 'L' messages), seconds from the stream's start. */
function voiceCues(ex: Explorer, mp3: number): { time: number; expression: number; morph: number }[] {
  return ex.memo(`cutscene:voiceCues:${mp3}`, (ex) => {
    const a = ex.retailAsset([0x16, mp3]);
    if (!a) return [];
    try {
      return parseStream(ex.unpacked(a))
        .cues.filter((c) => c.type === 0x4c && c.expression !== undefined)
        .map((c) => ({ time: c.time, expression: c.expression!, morph: cueMorphDuration(c.value ?? 0, ex.version.id) }));
    } catch {
      return [];
    }
  });
}

/**
 * Lip sync: while a voice stream plays, cutscene_advanceTime calls face_processMessages, which applies each
 * 'L' cue of the stream as an expression of movement_obj[gExpressionTarget] (face_applyScriptedExpression:
 * 0 reverts to the default, 1 starts the scripted mouth cycle, others face_setExpression). Command 0x7E sets
 * gExpressionTarget to the track's object; it is 0 (the player, spawn id 1) until then.
 * src: src/game/Face/ScriptedExpression/scriptedexpression.c:face_processMessages, face_applyScriptedExpression;
 *      seqevents.c:cutscene_handleEvent2 (command 0x7E); src/game/Actor/ClearActors/clearactors.c
 */
function lipSync(ex: Explorer, timeline: CutsceneTimeline, actors: Map<number, StageActor>) {
  const targets: { time: number; id: number }[] = [];
  for (const t of timeline.tracks) {
    if (t.info?.type !== 2) continue;
    for (const e of t.events) if (e.type === 5 && e.value === 0x7e && !e.marker) targets.push({ time: e.time, id: t.info.targetId });
  }
  targets.sort((a, b) => a.time - b.time);
  const targetAt = (tick: number) => {
    let id = 1;
    for (const x of targets) if (x.time <= tick) id = x.id;
    return id;
  };
  const tps = timeline.ticksPerSecond;
  for (const c of timeline.voice) {
    for (const q of voiceCues(ex, c.mp3)) {
      const time = Math.round(c.start + q.time * tps);
      if (c.until !== undefined && time >= c.until) continue;
      if (time > timeline.endTime) continue;
      // Expression 1 only freezes the face (expressionTimer 0xFFFE) and sets gScriptedExpressionMode 2, whose mouth
      // cycle never steps because nothing sets D_800427F0 (docs/formats/voice.md): faceAt skips it, the morph keeps it.
      actors.get(targetAt(time))?.faces.push({ time, expression: q.expression, morph: q.morph, setDefault: false, lip: true });
    }
  }
  for (const a of actors.values()) a.faces.sort((x, y) => x.time - y.time);
}

/**
 * The vertex morph of one actor, game frame by game frame on the idealised grid (`ticksPerFrame` ticks) from `start`
 * to `until`, in the order of game_updateFrame: the voice cues of that frame (cutscene_advanceTime runs
 * face_processMessages), then face_update (game_updateActors -> cutscene_updateActors: the expression timer and the
 * revert), then the type 0xC and type 4 events of that frame by track and index (cutscene_dispatchEvents), then
 * anim_morphVertices(morphTarget, morphDuration) (actor_updateObjects). `recs` is the model's expression table.
 * src: src/game/Game/MainLoop/mainloop.c:game_updateFrame; sequence.c:cutscene_advanceTime, cutscene_updateActors;
 *      objectupdate.c (anim_morphVertices at the end of the actor update); seqevents.c:cutscene_handleEvent1 (types 4
 *      and 0xC); runtime/morph.ts
 */
export function morphSchedule(ops: MorphOp[], recs: readonly MorphExpression[], start: number, until: number, ticksPerFrame = 2): StageMorphChange[] {
  const inOrder = (list: MorphOp[]) =>
    list
      .map((o, i) => ({ o, i }))
      .sort((x, y) => x.o.time - y.o.time || (x.o.track ?? 0) - (y.o.track ?? 0) || (x.o.index ?? 0) - (y.o.index ?? 0) || x.i - y.i)
      .map((x) => x.o);
  const cues = inOrder(ops.filter((o) => o.kind === 'cue'));
  const frameOf = (o: MorphOp) => Math.max(0, Math.ceil((o.time - start) / ticksPerFrame));
  // Within a frame the dispatcher runs the events track by track.
  const events = ops
    .filter((o) => o.kind !== 'cue')
    .map((o, i) => ({ o, i, k: frameOf(o) }))
    .sort((x, y) => x.k - y.k || (x.o.track ?? 0) - (y.o.track ?? 0) || (x.o.index ?? 0) - (y.o.index ?? 0) || x.i - y.i)
    .map((x) => x.o);
  const a = spawnMorphActor();
  let m = spawnMorph();
  const out: StageMorphChange[] = [];
  let ci = 0;
  let ei = 0;
  for (let t = start; t <= until; t += ticksPerFrame) {
    for (; ci < cues.length && cues[ci].time <= t; ci++) {
      const o = cues[ci];
      if (o.kind === 'cue') applyScriptedExpressionMorph(recs, a, o.expression, o.duration);
    }
    updateFaceMorph(recs, a, ticksPerFrame);
    for (; ei < events.length && events[ei].time <= t; ei++) {
      const o = events[ei];
      if (o.kind === 'request') requestExpressionMorph(recs, a, o.expression, 3, o.timer, o.duration);
      else if (o.kind === 'default') setDefaultExpressionMorph(recs, a, o.expression);
      else if (o.kind === 'morph') {
        a.morphTarget = o.target & 0xff;
        a.morphDuration = o.duration;
      }
    }
    const cur = m.cur;
    m = stepMorph(m, a.morphTarget, a.morphDuration, ticksPerFrame);
    if (m.cur !== cur) out.push({ time: t, prev: m.prev, cur: m.cur, rate: m.rate });
  }
  return out;
}

/**
 * The morph writes of an actor's tracks: type 0xC (face_requestExpression with priority 3, the timer up to the next
 * type-0xC event or 0xFFFF held, morph duration unk4; or face_setDefaultExpression) and type 4 (morphTarget = value,
 * morphDuration = half the ticks to the next type-4 event, 1 to 255; an end marker writes nothing).
 * src: seqevents.c:cutscene_handleEvent1 (event->type == 0xC, event->type == 4)
 */
export function morphOps(events: { track: number; list: TimedEvent[] }[], endTime: number): MorphOp[] {
  const ops: MorphOp[] = [];
  for (const { track, list } of events) {
    for (const e of list) {
      if (isMarker(e)) continue;
      if (e.type === 12 && e.value !== 0) {
        if (e.a6) ops.push({ time: e.time, track, index: e.index, kind: 'default', expression: e.value });
        else {
          const timer = e.a5 ? 0xffff : findEvent(list, e.index, 12, {}, endTime).time - e.time;
          ops.push({ time: e.time, track, index: e.index, kind: 'request', expression: e.value, timer, duration: e.a4 });
        }
      } else if (e.type === 4 && e.a4 === 0) {
        let duration = Math.trunc((findEvent(list, e.index, 4, {}, endTime).time - e.time) / 2);
        if (duration >= 0x100) duration = 0xff;
        else if (duration === 0) duration = 1;
        ops.push({ time: e.time, track, index: e.index, kind: 'morph', target: e.value, duration });
      }
    }
  }
  return ops;
}

/** ModelHeader.levelChannels of a character model (bank 01): the bytes model_getLevelChannel reads. */
export function levelChannelsOf(ex: Explorer, type: number): number[] {
  return ex.memo(`cutscene:levelChannels:${type}`, (ex) => {
    const a = ex.retailAsset([0x01, type]);
    if (!a) return [];
    try {
      const b = ex.unpacked(a);
      const sec = readSections(b, 0, 7)[6];
      return sec.offset ? Array.from(b.subarray(sec.offset, sec.offset + sec.size)) : [];
    } catch {
      return [];
    }
  });
}

/** Commands 0x17 and 0x16 of an actor's tracks. src: seqevents.c:cutscene_handleEvent1 (event->value == 0x17, 0x16) */
export function jawCommandOps(events: { track: number; list: TimedEvent[] }[]): JawOp[] {
  const ops: JawOp[] = [];
  for (const { track, list } of events)
    for (const e of list)
      if (e.type === 5 && !isMarker(e) && (e.value === 0x17 || e.value === 0x16))
        ops.push({ time: e.time, track, index: e.index, kind: 'command', second: e.value === 0x16, unk4: e.a4, unk5: e.a5, unk6: e.a6 });
  return ops;
}

/**
 * The jaw bones of the actors that speak, game frame by game frame on the idealised grid, all actors on one
 * math_random stream (the game's is shared with everything else that runs, so the walk is a labelled stand-in; its
 * seed is the initial gRandomState). Each frame follows game_updateFrame: the commands of that frame
 * (cutscene_dispatchEvents, by track and index), then bone_addLevelCommands (actor_updateObjects, in slot order:
 * `actors` order, the attached actors after their parents), then the anim timed events of that frame (anim_advanceObjects runs at the end of
 * actor_updateObjects, so event_moveMouthForTicks shows from the next frame). The game skips an actor that is culled
 * (actor_buildRootMatrix), which the stage does not know.
 * src: src/game/Game/MainLoop/mainloop.c:game_updateFrame; seqevents.c:cutscene_dispatchEvents;
 *      objectupdate.c:actor_updateObjects, actor_buildRootMatrix, actor_computeBones (bone_buildCommands);
 *      src/game/Anim/AnimPlayback/animplayback.c:anim_advanceObjects; runtime/jaw.ts
 */
export function jawSchedule(
  /** In movement_obj slot order; `depthAt`: the attachment depth at a tick (actor_updateObjects runs depth 0 first). */
  actors: { type: number; channels: number[]; ops: JawOp[]; until: number; depthAt?: (t: number) => number }[],
  start: number,
  end: number,
  seed: bigint,
  ticksPerFrame = 2,
): (StageJaw | undefined)[] {
  const rng = new GameRandom(seed);
  const frames = Math.max(0, Math.floor((end - start) / ticksPerFrame) + 1);
  const st = actors.map((a) => {
    const channels: [number, number] = [levelChannel(a.channels, 0), levelChannel(a.channels, 1)];
    const order = (list: JawOp[]) =>
      list
        .map((o, i) => ({ o, i, k: Math.max(0, Math.ceil((o.time - start) / ticksPerFrame)) }))
        .sort((x, y) => x.k - y.k || (x.o.track ?? 0) - (y.o.track ?? 0) || (x.o.index ?? 0) - (y.o.index ?? 0) || x.i - y.i)
        .map((x) => x.o);
    const sorted = order(a.ops.filter((o) => o.kind === 'command'));
    const timed = order(a.ops.filter((o) => o.kind === 'moveMouth'));
    const s: LevelState = spawnLevel();
    const probe = addLevelCommands({ ...s }, a.type, channels[0], channels[1], ticksPerFrame, new GameRandom(1n));
    const ops = probe.commands.filter((_, i) => i % 2 === 0);
    const lower = lowersBones(a.type) && channels[0] !== 0xff ? new Int16Array(frames) : undefined;
    const jaw: StageJaw = { channels, start, ticksPerFrame, frames, ops, values: new Int16Array(frames * ops.length), lower };
    return { a, s, sorted, timed, next: 0, nextTimed: 0, jaw, active: a.ops.length > 0 && (channels[0] !== 0xff || channels[1] !== 0xff) };
  });
  const anyAttached = actors.some((a) => a.depthAt);
  for (let k = 0; k < frames; k++) {
    const t = start + k * ticksPerFrame;
    const order = anyAttached ? st.map((x, i) => ({ x, i, d: x.a.depthAt?.(t) ?? 0 })).sort((p, q) => p.d - q.d || p.i - q.i).map((p) => p.x) : st;
    for (const x of order) {
      if (!x.active || t > x.a.until) continue;
      for (; x.next < x.sorted.length && x.sorted[x.next].time <= t; x.next++) {
        const o = x.sorted[x.next];
        if (o.kind === 'command') levelCommandEvent(x.s, o.second, o.unk4, o.unk5, o.unk6);
      }
      const out = addLevelCommands(x.s, x.a.type, x.jaw.channels[0], x.jaw.channels[1], ticksPerFrame, rng);
      for (let i = 0; i < x.jaw.ops.length; i++) x.jaw.values[k * x.jaw.ops.length + i] = out.commands[i * 2 + 1] ?? 0;
      if (x.jaw.lower) x.jaw.lower[k] = out.lastLevel ?? 0;
    }
    for (const x of st) {
      if (!x.active || t > x.a.until) continue;
      for (; x.nextTimed < x.timed.length && x.timed[x.nextTimed].time <= t; x.nextTimed++) {
        const o = x.timed[x.nextTimed];
        if (o.kind === 'moveMouth') moveMouthForTicks(x.s, o.ticks);
      }
    }
  }
  return st.map((x) => (x.active ? x.jaw : undefined));
}

/** The StageWorld steps of a scene's commands, in dispatch order (time, then track, then event). */
export function worldSteps(file: SeqFile, timeline: CutsceneTimeline, near: number, far: number): StageWorld {
  const cmds = timeline.tracks
    .flatMap((t) => t.events.filter((e) => e.type === 5 && !e.marker).map((e) => ({ e, track: t.index })))
    .sort((a, b) => a.e.time - b.e.time || a.track - b.track || a.e.index - b.e.index);
  const steps = (value: number, f: (e: TimedEvent) => number) => cmds.filter((c) => c.e.value === value).map((c) => ({ time: c.e.time, value: f(c.e) }));
  return {
    showUnboundActors: steps(8, (e) => +!e.a4),
    showUnboundObjects: steps(9, (e) => +!e.a4),
    hideWorld: steps(0x6d, (e) => +!e.a4),
    near: steps(0x25, (e) => e.a4 || near),
    far: steps(0x58, (e) => (e.a6 ? e.a6 * 10 : far)),
    runTimedEvents: steps(0x15, (e) => +!e.a4),
    boundIds: [...new Set(file.infos.flatMap((info, track) => (track < file.numTracks && file.paths[track]?.length ? [info.targetId] : [])))],
  };
}

export function buildStage(ex: Explorer, file: SeqFile, timeline: CutsceneTimeline, level: number): CutsceneStage {
  const notes: string[] = [];
  const links = new Map<string, string>();
  // Every version, ECTS too, reaches the retail banks through ex.retailAsset (versions.ts banks).
  const geo = ex.retailAsset([0x04, level]);
  const scene = ex.asset(sceneId(level)) ? sceneId(level) : null;
  if (scene) links.set(scene, 'level scene (backdrop)');
  if (geo) links.set(geo.id, 'level geometry');
  let near = DEFAULT_NEAR;
  let far = DEFAULT_FAR;
  const hdr = ex.retailAsset([0x15, level, 0]);
  if (hdr) {
    try {
      // gDefaultNear / gDefaultFar = gFogNear / gFogFar after env_blendFog at load, as the level scene has them.
      // src: src/game/View/Projection/projection.c:view_initDefaultProjection; level/env.ts:levelFog
      const fog = levelFog(readLevelHeader(ex.unpacked(hdr), newParts(), headerLayout(ex)));
      if (fog.near > 0 && fog.far > fog.near) [near, far] = [fog.near, fog.far];
      else notes.push(`level fog planes ${fog.near}/${fog.far}: default near/far planes`);
    } catch {
      notes.push('level header unreadable: default near/far planes');
    }
  } else notes.push('no level header: default near/far planes');

  const timed = timeline.tracks.map((t) => t.events as TimedEvent[]);
  const world = worldSteps(file, timeline, near, far);
  // gTimedEventProcs is the same table in US and EU (timedevent.c has no version condition there); the prototypes'
  // anim tables are not checked against it, so their anim timed events are not run.
  const procs = ex.version.id === 'us' || ex.version.id === 'eu' ? TIMED_EVENT_PROCS : undefined;
  const timedIds = procs
    ? { create: procs.indexOf('event_createPartSet'), remove: procs.indexOf('event_removePartSet'), skip: procs.indexOf('event_skipNextEventInCutscene') }
    : undefined;
  // gSpawnRecords: the base records, then the level's own (level_loadSpawnTable; level/assemble.ts reads the base set).
  const base = baseSpawnRecords(ex, level).records;
  const own = levelSpawnRecords(ex, level);
  const records = [...base, ...own];

  // ---- actors (type 2) ----
  const byId = new Map<number, StageActor>();
  const actorEvents = new Map<StageActor, { track: number; list: TimedEvent[] }[]>();
  file.infos.forEach((info, track) => {
    if (info.type !== 2 || !file.paths[track]?.length) return;
    let a = byId.get(info.targetId);
    if (!a) {
      a = { id: info.targetId, tracks: [], rootOffsetY: 0, anims: [], faces: [], eyes: [], partSets: { initial: [], events: [] }, attach: [], timedEvents: [], notes: [] };
      byId.set(info.targetId, a);
    }
    a.tracks.push(track);
  });
  for (const a of byId.values()) {
    // src: spawn.c:collision_findSpawnById (id 0 never matches; the first record with the id wins)
    const slot = a.id === 0 ? -1 : records.findIndex((r) => r.unique_id === a.id);
    if (slot < 0) {
      a.notes.push(a.id === 0 ? 'targetId 0: collision_findObjectById never matches it' : `no spawn record with unique_id ${a.id}`);
    } else {
      const r = records[slot];
      // In a one-player game gPlayerCount is 1: level_loadSpawnTable rewrites record 0, the player, with the
      // type player_getStat(0, 1) gives (0, Conker, unless a mode changes it): MODEL_CONKER_MATRIX_OUTFIT in
      // the bank levels, MODEL_CONKER elsewhere. src: spawntable.c:level_loadSpawnTable
      const type = slot === 0 && base.length ? playerCharacterType(level) : r.type;
      a.spawn = { index: slot, base: slot < base.length, type, x: r.x, y: r.y, z: r.z, angleDeg: r.angleDeg, xzScale: r.xz_scale, yScale: r.y_scale };
      if (r.partSet && type !== 0xff) a.partSets.initial.push(r.partSet);
      // The first gPlayerCount base records are rewritten for the players (level_loadSpawnTable): in a one-player
      // game record 0 is the player, whose type player_getStat gives (Conker unless a mode changes it).
      a.type = type === 0xff ? undefined : type;
      if (slot === 0 && base.length) a.notes.push(`base record 0: the player, ${CHARACTER_TYPE[type] ?? type} (level_loadSpawnTable, player_getStat(0, 1) = 0)`);
    }
    if (a.type !== undefined) {
      a.typeName = CHARACTER_TYPE[a.type];
      const model = ex.retailAsset([0x01, a.type]);
      if (model) {
        a.model = model.id;
        links.set(model.id, `actor ${a.id} model`);
      } else a.notes.push(`no bank 01 model ${a.type}`);
      a.rootOffsetY = rootOffsetYOf(ex, a.type);
      a.leader = animGroupLeader(a.type);
      a.clipBank = baseCharacterType(a.type);
      const tab = ex.retailAsset([0x0f, a.leader]);
      if (tab) a.animTable = tab.id;
    }
    const evs = a.tracks.map((track) => ({ track, list: timed[track] ?? [] }));
    actorEvents.set(a, evs);
    const table = a.leader !== undefined ? animTableOf(ex, a.leader) : null;
    const type = a.type;
    const clipBank = a.clipBank;
    const lookup = (anim: number) => {
      if (!table || type === undefined || clipBank === undefined) return undefined;
      const entry = table.entries[anim];
      if (!entry) return undefined;
      if (entry.asset >= ANIM_STOP) return { numFrames: 0, stops: true };
      // The clips are bank 02 [baseCharacterType] (Actor.animBankTable), not the table's group leader.
      const asset = ex.retailAsset([0x02, clipBank, entry.asset]);
      const n = clipFrames(ex, clipBank, entry.asset, type, anim);
      return asset && n !== undefined ? { clip: asset.id, numFrames: n } : { numFrames: 0, stops: true };
    };
    // cutscene_spawnTrackActor starts anim 0 at speed 0 on an actor it spawns (actor_playAnim(obj, 0, 0.0f, ...)).
    // An actor already in the level keeps its gameplay animation, which the stage cannot know: it gets the same.
    const a0 = a.spawn ? lookup(0) : undefined;
    const initial: StageAnim | undefined =
      a0 && a0.clip && !a0.stops
        ? { track: -1, index: -1, start: timeline.startTime, end: timeline.endTime, anim: 0, clip: a0.clip, numFrames: a0.numFrames, rate: 0, hold: true, startFrame: 0, blendStep: 0, spawn: true }
        : undefined;
    a.anims = animSchedule(evs, timeline.endTime, timeline.startTime, lookup, initial);
    if (initial && a.anims.length > 1) initial.end = a.anims[1].start;
    const fs = faceSchedule(evs, timeline.endTime);
    a.faces = fs.faces;
    a.eyes = fs.eyes;
    // src: seqevents.c (event->type == 0xD): u.partSet.action at +4, u.partSet.texture at +5
    const seqParts: StagePartEvent[] = evs.flatMap(({ list }) => list.filter((e) => e.type === 0xd).map((e) => ({ time: e.time, set: e.value + 1, action: e.a4, texture: e.a5 })));
    // ---- commands on its tracks: 0x14 removes it, 0x3D attaches it to a bone of another actor ----
    const cmds = evs.flatMap(({ list }) => list.filter((e) => e.type === 5 && !isMarker(e))).sort((x, y) => x.time - y.time);
    for (const e of cmds) {
      if (e.value === 0x14) {
        // src: seqevents.c (0x14): unk4 0 calls actor_handleDeath (the type's death reaction, gameplay), else actor_remove.
        if (e.a4 !== 0) a.removedAt ??= e.time;
        else a.notes.push(`tick ${e.time}: command 0x14 calls actor_handleDeath (its death reaction is not modelled)`);
      } else if (e.value === 0x3d && (a.removedAt === undefined || e.time < a.removedAt)) {
        a.attach.push(e.a4 === 0 ? { time: e.time, parent: e.a6, bone: e.a5 } : { time: e.time, parent: 0, bone: 0 });
      }
    }
    // ---- the anim timed events (retail: the gTimedEventProcs indices of US and EU) ----
    if (table && timedIds) {
      a.timedEvents = animTimedEvents(a.anims, (anim) => table.entries[anim]?.events, world.runTimedEvents, timeline.startTime, a.removedAt ?? timeline.endTime, 2, timedIds.skip);
    }
    const animParts: StagePartEvent[] = a.timedEvents.flatMap((e) =>
      e.id === timedIds?.create || e.id === timedIds?.remove ? [{ time: e.time, set: e.parameter, action: e.id === timedIds.create ? 0 : 1, texture: 0, anim: e.anim }] : [],
    );
    a.partSets.events = [...seqParts, ...animParts].sort((x, y) => x.time - y.time);
  }

  // ---- lip sync: the voice streams' 'L' cues go to gExpressionTarget ----
  lipSync(ex, timeline, byId);

  // ---- vertex morphs (Conker's and the fire imp's faces): the lip-sync cues, expressions and morph events ----
  for (const a of byId.values()) {
    // collision_getModelId is modelIds[0], the actor's type for the actors a track spawns.
    const group = a.type === undefined ? -1 : VTX_MORPH_GROUPS.findIndex((g) => g.kind === a.type);
    if (group < 0) continue;
    const cues: MorphOp[] = a.faces.filter((fc) => fc.lip).map((fc) => ({ time: fc.time, kind: 'cue', expression: fc.expression, duration: fc.morph }));
    const ops = [...cues, ...morphOps(actorEvents.get(a) ?? [], timeline.endTime)];
    if (!ops.length) continue;
    const changes = morphSchedule(ops, expressionMorphsOf(ex, a.type!), timeline.startTime, a.removedAt ?? timeline.endTime, 2);
    a.morph = { group, ticksPerFrame: 2, changes };
  }

  // ---- jaw bones: commands 0x17 / 0x16 and event_moveMouthForTicks drive bone_addLevelCommands ----
  {
    const moveMouth = procs ? procs.indexOf('event_moveMouthForTicks') : -1;
    // actor_updateObjects runs the actors in movement_obj slot order, parents before the actors attached to them
    // (command 0x3D). The player is slot 0; cutscene_spawnTrackActor spawns the others in track order.
    const isPlayer = (a: StageActor) => a.spawn?.index === 0 && a.spawn.base;
    const depthAt = (a: StageActor, t: number): number => {
      let d = 0;
      let x: StageActor | undefined = a;
      while (x && d < 25) {
        let parent = 0;
        for (const s of x.attach) if (s.time <= t) parent = s.parent;
        if (!parent) break;
        d++;
        x = byId.get(parent);
      }
      return d;
    };
    const speakers = [...byId.values()]
      .sort((x, y) => +isPlayer(y) - +isPlayer(x) || x.tracks[0] - y.tracks[0])
      .flatMap((a) => {
        if (a.type === undefined) return [];
        const ops = jawCommandOps(actorEvents.get(a) ?? []);
        for (const e of a.timedEvents) if (e.id === moveMouth) ops.push({ time: e.time, kind: 'moveMouth', ticks: e.parameter });
        if (!ops.length) return [];
        return [{ actor: a, type: a.type, channels: levelChannelsOf(ex, a.type), ops, until: a.removedAt ?? timeline.endTime, depthAt: a.attach.length ? (t: number) => depthAt(a, t) : undefined }];
      });
    if (speakers.length) {
      const jaws = jawSchedule(speakers, timeline.startTime, timeline.endTime, gameTables(ex).seed ?? 1n, 2);
      speakers.forEach((x, i) => (x.actor.jaw = jaws[i]));
    }
  }

  // ---- world objects (type 3) ----
  const objects: StageObject[] = [];
  const objs = levelObjects(ex, level);
  file.infos.forEach((info, track) => {
    if (info.type !== 3 || !file.paths[track]?.length) return;
    const o: StageObject = { track, id: info.targetId, notes: [] };
    // Ungrouped spawns with id 0 get a free id at load (level_findFreeObjectId): only records with an id match.
    const s = info.targetId ? objs.find((x) => x.id === info.targetId) : undefined;
    if (!s) o.notes.push(info.targetId ? `no object spawn with id ${info.targetId} (or it gets its id at load)` : 'targetId 0 never matches');
    else {
      o.spawn = { index: s.index, list: s.list, x: s.x, y: s.y, z: s.z, rotX: s.rotX, rotY: s.rotY, rotZ: s.rotZ, scaleX: s.scaleX, scaleY: s.scaleY, scaleZ: s.scaleZ, modelSource: s.modelSource, modelId: s.modelId };
      if (s.modelSource === 'object') {
        const m = ex.retailAsset([0x03, s.modelId]);
        if (m) {
          o.model = m.id;
          links.set(m.id, `object ${info.targetId} model`);
        } else o.notes.push(`no bank 03 model ${s.modelId}`);
      } else if (s.modelSource === 'level' || s.modelSource === 'levelHidden') {
        if (geo) {
          o.model = geo.id;
          o.part = s.modelId;
        } else o.notes.push('level model, but the level has no model table');
      }
    }
    objects.push(o);
  });

  // ---- letterbox (command 0x3B) ----
  const letterbox: CutsceneStage['letterbox'] = [];
  timeline.tracks.forEach((t) => {
    let open: number | null = null;
    for (const e of t.events) {
      if (e.type !== 5 || e.value !== 0x3b || e.marker) continue;
      if (e.a4 === 0) open ??= e.time;
      else if (open !== null) {
        letterbox.push({ track: t.index, start: open, end: e.time });
        open = null;
      }
    }
    if (open !== null) letterbox.push({ track: t.index, start: open, end: timeline.endTime });
  });

  const actors = [...byId.values()].sort((a, b) => a.tracks[0] - b.tracks[0]);
  const effects = stageEffects(file, timeline, (id) => byId.get(id)?.type);
  const particleModels = particleModelAssets(ex, effects);
  for (const [m, id] of Object.entries(particleModels ?? {})) if (!links.has(id)) links.set(id, `particle model ${m}`);
  return {
    level,
    levelName: LEVEL_ID[level],
    backdrop: scene,
    near,
    far,
    world,
    actors,
    objects,
    effects,
    ...(particleModels ? { particleModels } : {}),
    ...(effects.some((e) => e.spawn === 'trail_startStream' || e.spawn === 'trail_stopStream') ? { streams: levelStreams(ex, level) } : {}),
    randomSeed: gameTables(ex).seed?.toString(16),
    cosTable: gameTables(ex).cosTable,
    letterbox: letterbox.sort((a, b) => a.start - b.start),
    links: [...links].map(([id, rel]) => ({ id, rel })),
    notes,
  };
}

/**
 * The part sets an actor has at cutscene tick `t`: its spawn record's set from the start (tick `start`), then the
 * type 0xD events up to `t` in time order. `created` is the tick each set was made (the clock of its animated
 * parts); `seg6` / `seg7` the gCutsceneAttachTexIds index actions 2 and 3 set on the set's first attachment (attach_find(obj,
 * set, 0)). collision_createPartSet makes nothing new for a set the actor has (attach_add returns NULL for the same
 * owner, set and model).
 */
export function activePartSets(p: StageActor['partSets'], t: number, start: number): { sets: number[]; created: Map<number, number>; seg6: Map<number, number>; seg7: Map<number, number> } {
  const created = new Map<number, number>();
  const seg6 = new Map<number, number>();
  const seg7 = new Map<number, number>();
  for (const s of p.initial) created.set(s, start);
  for (const e of p.events) {
    if (e.time > t) break;
    if (e.action === 0) {
      if (!created.has(e.set)) created.set(e.set, e.time);
    } else if (e.action === 1) {
      created.delete(e.set);
      seg6.delete(e.set);
      seg7.delete(e.set);
    } else if (created.has(e.set)) (e.action === 2 ? seg6 : seg7).set(e.set, e.texture);
  }
  return { sets: [...created.keys()], created, seg6, seg7 };
}

/** The bank 09 asset of each particle model the effects spawn (particle_loadModel: gParticleModelIds, US ids, through
 *  this ROM's bank 09 numbering). Undefined when the scene spawns none. */
/**
 * The stream zones of the level (bank 0x0C entry 5, TriggerZone records): type 12 (ZONE_TYPE_EFFECT) with subTypeData
 * 10 (gEffectZoneSpawnHandlers[10], level_spawnStreamZone), in table order. data1 is the id (s32), data2's low byte the
 * texture index.
 * src: src/game/Level/ZoneSpawn/zonespawn.c (level_spawnZones, level_spawnEffectZone, level_spawnStreamZone)
 */
function levelStreams(ex: Explorer, level: number): StreamSource[] {
  return ex.memo(`cutscene:streams:${level}`, (ex) => {
    const a = ex.retailAsset([0x0c, level, 5]);
    if (!a) return [];
    try {
      return readTriggerZones(ex.unpacked(a), newParts())
        .filter((z) => z.type === 12 && z.subTypeData === 10)
        .map((z) => ({ x: z.x, y: z.y, z: z.z, xSize: z.xSize, ySize: z.ySize, id: z.data1 | 0, textureIndex: z.data2 & 0xff }));
    } catch {
      return [];
    }
  });
}

function particleModelAssets(ex: Explorer, effects: StageEffect[]): Record<number, string> | undefined {
  const out: Record<number, string> = {};
  for (const e of effects)
    for (const m of effectParticleModels(e)) {
      const id = bank09Id(ex, PARTICLE_MODEL_IDS[m]);
      const asset = id === undefined ? undefined : ex.retailId([9, id]);
      if (asset) out[m] = asset;
    }
  return Object.keys(out).length ? out : undefined;
}
