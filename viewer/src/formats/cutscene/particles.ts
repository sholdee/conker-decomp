// The particle playback of a cutscene: the effect events of the stage (effects.ts) run through the particle
// simulation (runtime/particles/) frame by frame from the scene's start, as the game runs them. Pure: the scene
// (actor bones, floor) comes from a host. docs/formats/runtime.md, "Particles".
//
// src: src/game/Game/MainLoop/mainloop.c:game_updateFrame (cutscene_dispatchEvents, then effect_updateObjects)
// src: src/game/Cutscene/SeqEvents/seqevents.c:cutscene_handleEvent2 (0x47, 0x65 sub-command 20), cutscene_handleEvent1
//      (0x24, 0x3A: particle_throwSplashes; 0x10: blood_sprayFromBone), cutscene_handleEvent2 (0x5F cases 8 and 14:
//      particle_spawnBlast, cutscene_spawnDebrisBurst; 0x4D, 0x4E: blood_spawnDebris; 0x1B case 0:
//      particle_spawnEmitterFollowingPos; 0x0A, 0x0B: particle_newFallingEmitter),
//      cutscene_dispatchEvent (pos), cutscene_handleEvent3 (0x2D: trail_startActorAfterimage), cutscene_handleEvent1
//      (0x1A: beam_spawnTracer), cutscene_handleEvent2 (0x02, 0x27: particle_spawnModelDroplets, particle_spawnDroplets;
//      0x48: blood_spawnSplat; 0x52: blood_scatterDecals; 0x65 sub-command 13: cutscene_spawnTrackEffect),
//      cutscene_handleEvent1 (0x21: blood_startShortTrail), cutscene_handleEvent2 (0x1B cases 3 and 4:
//      particle_startColorEmitter), cutscene_handleEvent1 (0x6C cases 6 and 18: trail_startStream, trail_stopStream)
//      cutscene_handleEvent2 (0x65 sub-command 9: particle_newDripEmitter)
// src: src/game/Level/ZoneSpawn/zonespawn.c:level_spawnZones (the stream tasks at level start)
// src: src/game/Game/MainLoop/mainloop.c (trail_updateBoneTrails(0) after the events; bone_collapseAllMaskedBones,
//      actor_flushBoneMatrices and trail_limitHistorySpacing(0) after the display list, before cutscene_sendGfxTask)
// src: src/game/Actor/ObjectUpdate/objectupdate.c (ob_matrix_ptr in gBonePools[gDrawBufferIndex])

import type { CutsceneValue } from './index.ts';
import type { StageEffect } from './effects.ts';
import { ParticleWorld, type WorldOptions } from '../../runtime/particles/world.ts';
import type { ParticleHost, PointRef } from '../../runtime/particles/objects.ts';
import { startObjDustEmitter } from '../../runtime/particles/dust.ts';
import { throwSplashes } from '../../runtime/particles/splash.ts';
import { sprayFromBone } from '../../runtime/particles/blood.ts';
import { cutsceneDebrisBurst, cutsceneTrackEffect } from '../../runtime/particles/model.ts';
import { spawnBlast } from '../../runtime/particles/blast.ts';
import { cutsceneBloodDebris } from '../../runtime/particles/blooddebris.ts';
import { spawnEmitterFollowingPos } from '../../runtime/particles/style.ts';
import { cutsceneFallingEmitter } from '../../runtime/particles/billboard.ts';
import { cutsceneTracer } from '../../runtime/particles/tracer.ts';
import { cutsceneDroplets } from '../../runtime/particles/droplets.ts';
import { cutsceneBloodSplat } from '../../runtime/particles/screensprite.ts';
import { scatterDecals, startShortTrail } from '../../runtime/particles/blood.ts';
import { startColorEmitter } from '../../runtime/particles/coloremitter.ts';
import { spawnStreamTasks, startStream, stopStream } from '../../runtime/particles/stream.ts';
import { cutsceneDripEmitter } from '../../runtime/particles/drips.ts';
import { CHARACTER_TYPE } from '../../gen/names.ts';
import { limitHistorySpacing, removeActorAfterimages, startActorAfterimage, updateBoneTrails } from '../../runtime/particles/afterimage.ts';
import type { Vec3 } from '../../runtime/particles/objects.ts';
import { sampleFrame } from './playback.ts';
import { evalTrack } from './evaluate.ts';

/** The owner byte the cutscene effects carry (sceneTag): any value; the playback ends them with the scene. */
const SCENE_TAG = 0;

/** The spawn functions the playback runs (the others are counted as not ported). */
export const PORTED_SPAWNS = new Set([
  'particle_startObjDustEmitter',
  'particle_throwSplashes',
  'blood_sprayFromBone',
  'cutscene_spawnDebrisBurst',
  'particle_spawnBlast',
  'blood_spawnDebris',
  'particle_spawnEmitterFollowingPos',
  'particle_newFallingEmitter',
  'trail_startActorAfterimage',
  'beam_spawnTracer',
  'particle_spawnModelDroplets',
  'particle_spawnDroplets',
  'blood_spawnSplat',
  'blood_startShortTrail',
  'blood_scatterDecals',
  'cutscene_spawnTrackEffect',
  'particle_startColorEmitter',
  'trail_startStream',
  'trail_stopStream',
  'particle_newDripEmitter',
]);

/** The scene the particles see at one tick: the actor bones and the floor of that game frame. */
export type HostAt = (tick: number) => ParticleHost;

/** Frames between the snapshots that a seek backwards starts from. */
const SNAPSHOT_EVERY = 30;

export class CutsceneParticles {
  private readonly v: CutsceneValue;
  private readonly hostAt: HostAt;
  private readonly opts: WorldOptions;
  private readonly start: number;
  private readonly ticksPerFrame: number;
  /** World after frame k (k = snapshot index * SNAPSHOT_EVERY). */
  private snapshots: ParticleWorld[] = [];
  private current: { frame: number; world: ParticleWorld } | null = null;
  /** The actors' character types, by unique_id. */
  private types = new Map<number, number>();

  constructor(v: CutsceneValue, hostAt: HostAt, opts: WorldOptions = {}, ticksPerFrame = 2) {
    this.v = v;
    this.hostAt = hostAt;
    // The ROM's initial gRandomState and gCosTable (CutsceneStage.randomSeed, cosTable) unless the caller gives others.
    const st = v.stage;
    this.opts = { seed: st.randomSeed ? BigInt(`0x${st.randomSeed}`) : undefined, cosTable: st.cosTable, level: st.level, ...opts };
    this.start = v.timeline.startTime;
    this.ticksPerFrame = ticksPerFrame;
    for (const a of v.stage.actors) if (a.type !== undefined) this.types.set(a.id, a.type);
  }

  /** The game frame whose clock is at `tick` (the playback's grid). */
  frameOf(tick: number): number {
    return Math.max(0, Math.floor((tick - this.start) / this.ticksPerFrame));
  }

  /** The particle world after the frame at `tick`. The returned world is the playback's own: do not step it. */
  at(tick: number): ParticleWorld {
    const n = this.frameOf(tick);
    let cur = this.current;
    if (!cur || cur.frame > n) {
      const k = Math.min(Math.floor(n / SNAPSHOT_EVERY), this.snapshots.length - 1);
      cur = k >= 0 ? { frame: k * SNAPSHOT_EVERY, world: this.snapshots[k].clone() } : { frame: -1, world: this.levelWorld() };
    }
    while (cur.frame < n) {
      cur.frame++;
      this.runFrame(cur.world, cur.frame);
      if (cur.frame % SNAPSHOT_EVERY === 0 && this.snapshots.length === cur.frame / SNAPSHOT_EVERY) this.snapshots.push(cur.world.clone());
    }
    this.current = cur;
    return cur.world;
  }

  /** The world as the level leaves it before the scene: level_spawnZones's stream tasks (owner 0xFF, list 1). The other
   *  effects the level and the play before the scene make are not in it. */
  private levelWorld(): ParticleWorld {
    const w = new ParticleWorld(this.hostAt(this.start), this.opts);
    spawnStreamTasks(w, this.v.stage.streams ?? []);
    return w;
  }

  /** One game frame: the effect events up to its tick, the afterimages (trail_updateBoneTrails), effect_updateObjects,
   *  then trail_limitHistorySpacing. Frame 0 also takes the events at or before the start. The limit runs after the
   *  display list is built but before the task is sent, and the afterimage draws point segment 3 at the history
   *  itself, so the frame draws the limited history (the world after a frame is what that frame draws). */
  private runFrame(w: ParticleWorld, frame: number) {
    const tick = this.start + frame * this.ticksPerFrame;
    const prev = frame === 0 ? -Infinity : tick - this.ticksPerFrame;
    // ob_matrix_ptr before actor_updateObjects: the matrices of the frame before, collapsed by its hiddenBones
    // (bone_collapseAllMaskedBones ran at the end of that frame).
    let before: ParticleHost | undefined;
    const hostBefore = () => (before ??= this.hostAt(tick - this.ticksPerFrame));
    const capture = (id: number) => {
      const b = hostBefore().actorBones(id);
      return b && { bones: b, hiddenBones: hostBefore().hiddenBones?.(id) ?? 0 };
    };
    w.drawBuffer ^= 1;
    const h = this.hostAt(tick);
    let frameActors: ReturnType<typeof sampleFrame>['actors'] | undefined;
    w.host = {
      actorBones: (id) => h.actorBones(id),
      floorUnder: (p) => h.floorUnder(p),
      // A followed pointer is read in effect_updateObjects, after cutscene_applyTracks: this frame's position.
      trackState: (t) => evalTrack(this.v.file, this.v.paths, t, tick),
      point: (r) => {
        if ('track' in r) return this.trackPos(r.track, tick);
        const i = this.v.stage.actors.findIndex((a) => a.id === r.actor);
        if (i < 0) return undefined;
        frameActors ??= sampleFrame(this.v, tick).actors;
        let a = frameActors[i];
        // A removed actor's slot keeps the xpos of its last frame, and the pointer goes on reading it (the playback does
        // not model a later actor taking the slot).
        const gone = this.v.stage.actors[i].removedAt;
        if (a.removed && gone !== undefined) a = sampleFrame(this.v, gone - this.ticksPerFrame).actors[i];
        return [a.pos[0], a.pos[1], a.pos[2]];
      },
    };
    for (const e of this.v.stage.effects) if (e.time > prev && e.time <= tick) this.spawn(w, e, tick);
    if (w.boneTrails.length) {
      // actor_remove (command 0x14) removes the actor's afterimages.
      for (const t of w.boneTrails.slice()) if (h.actorBones(t.actor) === undefined) removeActorAfterimages(w, t.actor);
      updateBoneTrails(w, this.ticksPerFrame, capture);
    }
    w.step(this.ticksPerFrame);
    // After the draw is built: ob_matrix_ptr holds this frame's matrices.
    if (w.boneTrails.length) limitHistorySpacing(w, w.drawBuffer, (id) => h.actorBones(id));
  }

  /**
   * The `pos` cutscene_dispatchEvent gives the handlers at `tick`: the actor's xpos, ypos, zpos for an object track (set by
   * cutscene_applyTracks, which runs after the events: the previous frame's), else the track's state x, y, z
   * (cutscene_evalTracks runs before cutscene_dispatchEvents(0)). Undefined when the actor is gone.
   */
  eventPos(e: StageEffect, tick: number): Vec3 | undefined {
    if (e.actor !== undefined) {
      const i = this.v.stage.actors.findIndex((a) => a.id === e.actor);
      if (i < 0) return undefined;
      const a = sampleFrame(this.v, tick - this.ticksPerFrame).actors[i];
      return a.removed ? undefined : [a.pos[0], a.pos[1], a.pos[2]];
    }
    return this.trackPos(e.track, tick);
  }

  /** The track's state x, y, z at `tick` (cutscene_evalTracks). */
  private trackPos(track: number, tick: number): Vec3 {
    const s = evalTrack(this.v.file, this.v.paths, track, tick);
    return [s.x, s.y, s.z];
  }

  /** cutscene_dispatchEvent's `pos` as a pointer: the actor's xpos of an object track, else the track's state. */
  static pointOf(e: StageEffect): PointRef {
    return e.actor !== undefined ? { actor: e.actor } : { track: e.track };
  }

  private spawn(w: ParticleWorld, e: StageEffect, tick: number) {
    switch (e.spawn) {
      case 'particle_throwSplashes': {
        // 0x24: particle_throwSplashes(&p, unk4 or 10, unk5 (0 from 13 on), sceneTag, 0); 0x3A: kind 6.
        const pos = this.eventPos(e, tick);
        if (!pos) return;
        const count = (e.a4 & 0xff) !== 0 ? e.a4 & 0xff : 10;
        const kind = e.command === 0x3a ? 6 : (e.a5 & 0xff) >= 13 ? 0 : e.a5 & 0xff;
        throwSplashes(w, [Math.fround(pos[0]), Math.fround(pos[1]), Math.fround(pos[2])], count, kind, SCENE_TAG, 0);
        return;
      }
      case 'blood_sprayFromBone': {
        // 0x10: blood_sprayFromBone(obj, unk4 (0 from 0x1B on), sceneTag, 0). The handlers run before
        // actor_updateObjects, so ob_matrix_ptr still holds the matrices of the frame before (its pool of
        // gBonePools[gDrawBufferIndex] is not rebuilt until then).
        if (e.actor === undefined) return;
        const type = (e.a4 & 0xff) >= 0x1b ? 0 : e.a4 & 0xff;
        sprayFromBone(w, this.hostAt(tick - this.ticksPerFrame).actorBones(e.actor), type, SCENE_TAG, 0);
        return;
      }
      case 'particle_spawnBlast': {
        // 0x5F case 8: particle_spawnBlast(&p, sceneTag, 1), p the dispatcher's pos.
        const pos = this.eventPos(e, tick);
        if (!pos) return;
        spawnBlast(w, [Math.fround(pos[0]), Math.fround(pos[1]), Math.fround(pos[2])], SCENE_TAG, 1);
        return;
      }
      case 'cutscene_spawnDebrisBurst': {
        // 0x5F case 14: cutscene_spawnDebrisBurst(pos, unk5 (0 from 0xE9 on), unk6 * 0.01 (1 for 0), sceneTag, 1).
        const pos = this.eventPos(e, tick);
        if (!pos) return;
        const id = (e.a5 & 0xffff) >= 0xe9 ? 0 : e.a5;
        const scale = e.a6 !== 0 ? Math.fround(e.a6 * Math.fround(0.009999999776)) : 1;
        cutsceneDebrisBurst(w, [Math.fround(pos[0]), Math.fround(pos[1]), Math.fround(pos[2])], id, scale, SCENE_TAG, 1);
        return;
      }
      case 'blood_spawnDebris': {
        // 0x4D, 0x4E: blood_spawnDebris(&debris, 1, sceneTag, 1) at the dispatcher's pos; the count's random number first.
        const pos = this.eventPos(e, tick);
        if (!pos) return;
        cutsceneBloodDebris(w, e.command, [Math.fround(pos[0]), Math.fround(pos[1]), Math.fround(pos[2])], SCENE_TAG, 1);
        return;
      }
      case 'particle_spawnEmitterFollowingPos': {
        // 0x1B unk6 0: particle_spawnEmitterFollowingPos(pos, span end - time, unk5, sceneTag, 0). The emitter keeps the
        // pointer `pos` and reads it every frame. The dispatcher drops the event of an actor that is gone.
        if (!this.eventPos(e, tick)) return;
        spawnEmitterFollowingPos(w, CutsceneParticles.pointOf(e), (e.end ?? this.v.timeline.endTime) - e.time, e.a5 & 0xff, SCENE_TAG, 0);
        return;
      }
      case 'particle_startColorEmitter': {
        // 0x1B unk6 3: particle_startColorEmitter(pos, (s16)span, 1, 1, sceneTag, 0); unk6 4: (..., 0, 0, ...). The emitter
        // keeps a copy of the dispatcher's pos.
        // The debug ROM's cutscene_handleEvent2 has only unk6 3, which calls (pos, span, sceneTag, 0): the same emitter.
        if (e.a6 === 4 && this.v.version === 'debug') return;
        const pos = this.eventPos(e, tick);
        if (!pos) return;
        const flags = e.a6 === 3 ? 1 : 0;
        startColorEmitter(w, [Math.fround(pos[0]), Math.fround(pos[1]), Math.fround(pos[2])], (e.end ?? this.v.timeline.endTime) - e.time, flags, flags, SCENE_TAG, 0);
        return;
      }
      case 'trail_startStream':
        // 0x6C case 6: trail_startStream(unk5); case 18: trail_stopStream(unk5).
        startStream(w, e.a5);
        return;
      case 'trail_stopStream':
        stopStream(w, e.a5);
        return;
      case 'particle_newDripEmitter': {
        // 0x65 sub-command 9 on an object track: particle_newDripEmitter(&link, 0, sceneTag, 1), the link's timer the span.
        if (e.actor === undefined) return;
        const type = this.types.get(e.actor);
        cutsceneDripEmitter(w, e.actor, type === undefined ? undefined : CHARACTER_TYPE[type], (e.end ?? this.v.timeline.endTime) - e.time, SCENE_TAG);
        return;
      }
      case 'particle_newFallingEmitter': {
        // 0x0A, 0x0B: particle_newFallingEmitter(..., span end - time, pos, sceneTag, 0); the emitter follows `pos`.
        if (!this.eventPos(e, tick)) return;
        cutsceneFallingEmitter(w, e.command, CutsceneParticles.pointOf(e), (e.end ?? this.v.timeline.endTime) - e.time, SCENE_TAG, 0);
        return;
      }
      case 'beam_spawnTracer': {
        // 0x1A, unk4 not 1: from the track's first path key (gSeqPathKeys[scene][track]) to its state (x, y + yOffset, z),
        // which cutscene_evalTracks worked out before the events. A track without path keys is not followed.
        const key = this.v.file.paths[e.track]?.[0];
        if (!key) return;
        const s = evalTrack(this.v.file, this.v.paths, e.track, tick);
        cutsceneTracer(w, [key.x, key.y, key.z], [s.x, Math.fround(s.y + s.yOffset), s.z]);
        return;
      }
      case 'particle_spawnModelDroplets':
      case 'particle_spawnDroplets': {
        // 0x02, 0x27: at the dispatcher's pos, owner sceneTag (the droplets are in list 0).
        const pos = this.eventPos(e, tick);
        if (!pos) return;
        cutsceneDroplets(w, e.command, [Math.fround(pos[0]), Math.fround(pos[1]), Math.fround(pos[2])], e.a4, e.a5, e.a6, SCENE_TAG);
        return;
      }
      case 'blood_startShortTrail': {
        // 0x21 unk4 0: blood_startShortTrail(pos, pos + 1, pos + 2, span, sceneTag, 0). The trail keeps the pointer `pos`;
        // it starts from the value the pointer has now (the actor's xpos of the frame before, cutscene_applyTracks runs
        // after the events).
        const now = this.eventPos(e, tick);
        if (!now) return;
        startShortTrail(w, CutsceneParticles.pointOf(e), [Math.fround(now[0]), Math.fround(now[1]), Math.fround(now[2])], (e.end ?? this.v.timeline.endTime) - e.time, SCENE_TAG, 0);
        return;
      }
      case 'cutscene_spawnTrackEffect': {
        // 0x65 sub-command 13: cutscene_spawnTrackEffect(&gSeqTrackStates[scene][track], unk6 (0 from 0xE9 on), span,
        // sceneTag, 1), the state as cutscene_evalTracks left it before the events.
        const id = (e.a6 & 0xffff) >= 0xe9 ? 0 : e.a6 & 0xffff;
        cutsceneTrackEffect(w, e.track, evalTrack(this.v.file, this.v.paths, e.track, tick), id, (e.end ?? this.v.timeline.endTime) - e.time, SCENE_TAG, 1);
        return;
      }
      case 'blood_scatterDecals': {
        // 0x52 on an object track: blood_scatterDecals(obj, 90, sceneTag, 1) around the actor's xpos (the frame before's).
        const at = this.eventPos(e, tick);
        if (!at || e.actor === undefined) return;
        scatterDecals(w, [Math.fround(at[0]), Math.fround(at[1]), Math.fround(at[2])], 90, SCENE_TAG, 1);
        return;
      }
      case 'blood_spawnSplat': {
        // 0x48 unk4 0: blood on the screen for the span up to the end event of the same unk5.
        cutsceneBloodSplat(w, (e.end ?? this.v.timeline.endTime) - e.time, SCENE_TAG);
        return;
      }
      case 'trail_startActorAfterimage': {
        // 0x2D unk4 0 on an object track: trail_startActorAfterimage(obj, span end - time, unk5). Its end event (unk4 1)
        // removes the trail only while the scene is being skipped.
        if (e.actor === undefined) return;
        startActorAfterimage(w, e.actor, w.host.actorBones(e.actor), (e.end ?? this.v.timeline.endTime) - e.time, e.a5);
        return;
      }
      case 'particle_startObjDustEmitter': {
        // A null obj returns at once; an actor without a preset makes nothing.
        if (e.actor === undefined) return;
        const type = this.types.get(e.actor);
        if (type === undefined || w.host.actorBones(e.actor) === undefined) return;
        // 0x47: particle_startObjDustEmitter(obj, 0x32, sceneTag, 0); 0x65 sub-command 20: (obj, duration, sceneTag, 1)
        if (e.command === 0x47) startObjDustEmitter(w, e.actor, type, 0x32, SCENE_TAG, 0);
        else startObjDustEmitter(w, e.actor, type, (e.end ?? this.v.timeline.endTime) - e.time, SCENE_TAG, 1);
        return;
      }
      default:
        w.notPorted(e.spawn);
    }
  }
}
