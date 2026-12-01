// The particle playback of a cutscene: the effect events of the stage (effects.ts) run through the particle
// simulation (runtime/particles/) frame by frame from the scene's start, as the game runs them. Pure: the scene
// (actor bones, floor) comes from a host. docs/formats/runtime.md, "Particles".
//
// src: src/game/Game/MainLoop/mainloop.c:game_updateFrame (cutscene_dispatchEvents, then effect_updateObjects)
// src: src/game/Cutscene/SeqEvents/seqevents.c:cutscene_handleEvent2 (0x47, 0x65 sub-command 20)

import type { CutsceneValue } from './index.ts';
import type { StageEffect } from './effects.ts';
import { ParticleWorld, type WorldOptions } from '../../runtime/particles/world.ts';
import type { ParticleHost } from '../../runtime/particles/objects.ts';
import { startObjDustEmitter } from '../../runtime/particles/dust.ts';

/** The owner byte the cutscene effects carry (sceneTag): any value; the playback ends them with the scene. */
const SCENE_TAG = 0;

/** The spawn functions the playback runs (the others are counted as not ported). */
export const PORTED_SPAWNS = new Set(['particle_startObjDustEmitter']);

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
    this.opts = { seed: st.randomSeed ? BigInt(`0x${st.randomSeed}`) : undefined, cosTable: st.cosTable, ...opts };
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
      cur = k >= 0 ? { frame: k * SNAPSHOT_EVERY, world: this.snapshots[k].clone() } : { frame: -1, world: new ParticleWorld(this.hostAt(this.start), this.opts) };
    }
    while (cur.frame < n) {
      cur.frame++;
      this.runFrame(cur.world, cur.frame);
      if (cur.frame % SNAPSHOT_EVERY === 0 && this.snapshots.length === cur.frame / SNAPSHOT_EVERY) this.snapshots.push(cur.world.clone());
    }
    this.current = cur;
    return cur.world;
  }

  /** One game frame: the effect events up to its tick, then effect_updateObjects. Frame 0 also takes the events at or
   *  before the start. */
  private runFrame(w: ParticleWorld, frame: number) {
    const tick = this.start + frame * this.ticksPerFrame;
    const prev = frame === 0 ? -Infinity : tick - this.ticksPerFrame;
    w.host = this.hostAt(tick);
    for (const e of this.v.stage.effects) if (e.time > prev && e.time <= tick) this.spawn(w, e);
    w.step(this.ticksPerFrame);
  }

  private spawn(w: ParticleWorld, e: StageEffect) {
    switch (e.spawn) {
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
