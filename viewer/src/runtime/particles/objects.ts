// The effect objects of the particle playback: their shapes, and what the simulation asks of the scene it runs in.
// docs/formats/runtime.md, "Particles".
//
// src: src/game/Effects/ObjectList/objectlist.c (EffectHeader: type, kind = list, owner)
// src: src/game/Effects/TimedEffect/timedeffect.c (TimedEffect)

import type { ParticleDesc } from './sprite.ts';

export type Vec3 = [number, number, number];

/** The header every effect object has (EffectHeader). */
export interface ObjectHeader {
  /** Object type (gObjectTypes index). */
  type: number;
  /** EffectHeader.kind: the list (0 or 1) it is linked in. */
  list: number;
  /** EffectHeader.owner (a cutscene's scene tag, 0xFF for none). */
  owner: number;
  /** Set by effect_destroyObject: the walk skips it and the next walk drops it. */
  dead: boolean;
  /** A serial number in spawn order (not in the game): a stable key for the renderer. */
  serial: number;
}

/** DustEmitterData (include/conker/particle.h): the dust emitter's state (particle_spawnDustEmitter). */
export interface DustEmitterData {
  /** The owner actor's unique_id (data.owner / data.ownerId). */
  ownerId: number;
  offset: Vec3;
  /** Bone matrix index (matrixOffset = bone << 6). */
  bone: number;
  rateBase: number;
  accum: number;
  rateRandom: number;
  gravityBase: number;
  gravityRandom: number;
  lifetimeBase: number;
  lifetimeRandom: number;
  alphaBase: number;
  alphaRandom: number;
  sizeBase: number;
  sizeRandom: number;
  /** DustEmitterData.unk60: the chance that a particle lands; above 0 the emitter probes the floor. */
  landChance: number;
  kind: number;
}

/** A timed effect (type 35, or 95 with flag 2): a timer and a tick callback (gTimedEffectTickFuncs). */
export interface TimedEffect extends ObjectHeader {
  kind: 'timed';
  /** EffectHeader.state: the timer, counted down by gFrameTicks when flag 1 is set. */
  state: number;
  flags: number;
  tickCallback: number;
  expireCallback: number;
  /** The callback set (destroy, free and message handlers). */
  callbackSet: number;
  data: DustEmitterData;
}

/** DustData (include/conker/particle.h): a dust particle's pulse and landing. */
export interface DustData {
  baseSize: number;
  /** u8 phases and s8 steps (particle_wobblePair). */
  phase: [number, number];
  phaseStep: [number, number];
  amplitude: [number, number];
  floorY: number;
  kind: number;
}

/** A sprite particle (types 0x2B, 0x52, 0x47): its ParticleDesc and the data of its update function. */
export interface SpriteParticle extends ObjectHeader {
  kind: 'sprite';
  desc: ParticleDesc;
  data: DustData | null;
}

export type EffectObject = TimedEffect | SpriteParticle;

/** What the simulation needs of the scene. The cutscene playback answers from its actors and the level collision. */
export interface ParticleHost {
  /**
   * The bone matrices (row-major MtxF, 16 floats each, by Bone.matrix) of the actor with unique_id `id` this frame.
   * null when the actor exists but has no matrices (ob_matrix_ptr NULL); undefined when the actor is gone
   * (type ACTOR_TYPE_NONE or another unique_id in its slot).
   */
  actorBones(id: number): Float32Array | null | undefined;
  /**
   * collision_probeFloorWithSet3Cached: the height of the highest floor under `pos` between `bottom` and pos.y, or
   * null when there is none.
   */
  floorBelow(pos: Vec3, bottom: number): number | null;
}

/** A spawn call of a function the playback does not port yet: counted so that the view can say so. */
export interface UnportedSpawn {
  fn: string;
  count: number;
}
