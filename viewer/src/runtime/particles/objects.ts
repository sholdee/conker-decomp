// The effect objects of the particle playback: their shapes, and what the simulation asks of the scene it runs in.
// docs/formats/runtime.md, "Particles".
//
// src: src/game/Effects/ObjectList/objectlist.c (EffectHeader: type, kind = list, owner)
// src: src/game/Effects/TimedEffect/timedeffect.c (TimedEffect)

import type { ParticleDesc } from './sprite.ts';
import type { CollisionTri, FloorHit } from './collision.ts';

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
  /** DustEmitterData.floor: the emitter's floor probe, kept between frames (collision_probeFloorWithSet3Cached). */
  floor: FloorHit;
}

/** A timed effect (type 35, or 95 with flag 2): a timer and a tick callback (gTimedEffectTickFuncs). */
export interface TimedEffect<D = DustEmitterData | ColorEmitterData | FlashData | StreamSpawnerData | DripLink> extends ObjectHeader {
  kind: 'timed';
  /** EffectHeader.state: the timer, counted down by gFrameTicks when flag 1 is set. */
  state: number;
  flags: number;
  tickCallback: number;
  expireCallback: number;
  /** The callback set (destroy, free and message handlers). */
  callbackSet: number;
  /** gTimedEffectDrawFuncs index, -1 for none (effect_drawTimedEffect). */
  drawCallback: number;
  data: D;
}

/** ColorEmitterData (include/conker/particle.h): particle_startColorEmitter's emitter (tick callback 0x5B). */
export interface ColorEmitterData {
  pos: Vec3;
  /** Particles still to emit: one per whole unit. */
  accum: number;
  /** Non-zero: each particle takes one of three colour pairs at random. */
  randomColors: number;
}

/** FlashData (include/conker/screen.h): screen_spawnFlash's colour flash of a view (tick 0x39, draw 3). */
export interface FlashData {
  r: number;
  g: number;
  b: number;
  /** u8: alphaStep times the time left (screen_updateFlash). */
  alpha: number;
  view: number;
  /** s16: alpha / duration. */
  alphaStep: number;
}

/** StreamSpawner (include/conker/trail.h): a stream task's zone, id, emitter and texture (trail_createStreamTask). */
export interface StreamSpawnerData {
  /** The TriggerZone fields the emitter reads (StreamSpawner.source). */
  source: { x: number; y: number; z: number; xSize: number; ySize: number; id: number; textureIndex: number };
  /** s32: the zone's data1. */
  id: number;
  /** The serial of its LevelStream, or null (StreamSpawner.emitter). */
  emitter: number | null;
  textureIndex: number;
}

/** StreamParticle (include/conker/trail.h): a point of a level stream. */
export interface StreamParticle {
  pos: Vec3;
  velocity: number;
  width: number;
  /** s16 (written as a u8). */
  alpha: number;
  /** The texture t coordinate (S10.5). */
  tc: number;
}

/** StreamData (include/conker/trail.h): a level stream's sway, width wobble, texture t and spawn state. */
export interface StreamData {
  swayAmpX: number;
  swayAmpZ: number;
  swayPhaseX: number;
  swayPhaseZ: number;
  swayRateX: number;
  swayRateZ: number;
  /** x and z where the last particle was spawned. */
  spawnPos: [number, number];
  unk20: number;
  baseWidth: number;
  widthAmp: number;
  widthPhase: number;
  widthRate: number;
  width: number;
  spawnTc: number;
  tc: number;
  /** Particles owed: one is spawned for each whole unit. */
  spawnCount: number;
  floorY: number;
  id: number;
  textureIndex: number;
}

/** A level stream (LevelStream: effect_newEffectObj type 0x22 with trail_createStreamEmitter's data). */
export interface LevelStream extends ObjectHeader {
  kind: 'stream';
  /** EffectTemplate: the emitter's position, life (not counted: flag 1 is off) and flags. */
  pos: Vec3;
  life: number;
  flags: number;
  itemCount: number;
  /** The ring of particles: count of them from start; end is the next free slot. */
  items: StreamParticle[];
  count: number;
  start: number;
  end: number;
  /** head.updateKind and updateKind2 (9: trail_moveStreamParticles, trail_spawnStreamParticles; 0: none). */
  updateKind: number;
  updateKind2: number;
  modelPos: Vec3;
  data: StreamData;
}

/** WobbleData (include/effects.h): an offset wobble and a drag (particle_wobbleSmoke, sprite update function 0x16). */
export interface WobbleData {
  /** u8 x and z angles of the wobble ellipse. */
  phase: [number, number];
  /** u8: added to the phases each tick. */
  phaseStep: [number, number];
  /** The x and z radii. */
  amplitude: [number, number];
  /** The velocity scale per tick. */
  drag: number;
}

/** DustData (include/conker/particle.h): a dust particle's pulse and landing. */
export interface DustData {
  baseSize: number;
  /** u8 phases and s8 steps (particle_wobblePair). */
  phase: [number, number];
  phaseStep: [number, number];
  amplitude: [number, number];
  floorY: number;
  /** DustData.floor: the emitter's floor triangle when the particle was spawned (the mark is laid on it). */
  floor: CollisionTri | null;
  kind: number;
}

/** SteamWobble (include/conker/particle.h): a particle_spawnSteamParticle particle's size wobble and landing. */
export interface SteamData {
  /** The base size the wobble is around. */
  size: number;
  /** u8 phases and s8 steps. */
  phase: [number, number];
  step: [number, number];
  amplitude: [number, number];
  /** The size factors of the mark and (on collision set 3) the splash it leaves where it lands. */
  burstScale: number;
  altBurstScale: number;
  kind: number;
  /** 1: no size wobble; 2: bounce on the floor instead of bursting. */
  flags: number;
}

/** DragFadeSpawnData (sphereemitter.c): a particle_spawnDragFadeSprite particle's drag, darkening and one-shot event. */
export interface DragFadeData {
  /** The velocity's factor a tick. */
  drag: number;
  /** Below this timer the brightness is timer * fadeOutStep. */
  fadeOutStart: number;
  fadeOutStep: number;
  /** At this timer or below, gDragFadeEventFuncs[eventFunc] runs once (-1: none). */
  eventTime: number;
  eventFunc: number;
}

/** A sprite particle (types 0x2B, 0x52, 0x47): its ParticleDesc and the data of its update function. */
export interface SpriteParticle extends ObjectHeader {
  kind: 'sprite';
  desc: ParticleDesc;
  data: DustData | SteamData | DragFadeData | WobbleData | null;
  /** DescParticleHead.floor: the CollisionHit of particle_newSpriteParticleWithFloor (a copy of `ground`, else flags 0).
   *  Only the update functions that probe the floor keep it. */
  floor?: FloorHit;
}

/** SpriteDef (include/effects.h): the template of a quad sprite, copied into it. */
export interface SpriteDef {
  flags: number;
  /** s16. */
  lifetime: number;
  /** gEffectTextures index, 0xFF untextured. */
  texture: number;
  handlerSet: number;
  /** 16.16 animation frame and speed. */
  frame: number;
  frameSpeed: number;
  /** u8: faded with the lifetime (flag 0x8000). */
  alpha: number;
  colorLevel: number;
  rgba: [number, number, number, number];
  primMode: number;
  envMode: number;
  /** Low byte: gEffectRenderModes index; high half: the combiner. */
  renderModes: number;
  material: number;
  viewportMask: number;
  fadeStart: number;
  fadeRate: number;
}

/**
 * A quad sprite (types 0x1B, 0x4A: particle_newQuadSprite): four vertices fixed in the world, laid flat or on a floor
 * triangle, with the SpriteDef's lifetime, fade and animation.
 */
export interface QuadSprite extends ObjectHeader {
  kind: 'quadSprite';
  def: SpriteDef;
  /** The four Vtx positions (s16), x y z each. */
  vtx: number[];
  /** particle_setQuadTexCoords' flip: bit 0 s, bit 1 t. */
  flip: number;
  /** gQuadSpriteUpdateFuncs and gQuadSpriteExpireFuncs indices (0 none). */
  updateFn: number;
  expireFn: number;
  /** ModelLink: the point lights picked for it (maxLights 0: none). */
  maxLights: number;
  lightMask: number;
  /** Where its lights are picked (QuadSprite.pos), null when not given. */
  pos: Vec3 | null;
}

/** MotionTrailPoint: a point of a motion trail. */
export interface TrailPoint {
  pos: Vec3;
  velocityY: number;
  /** u16: the texture t of the point, 0 to 0x1000 along the trail. */
  phase: number;
}

/** TrailMotion (include/effects.h). */
export interface TrailMotion {
  halfWidth: number;
  velocity: Vec3;
  gravity: number;
  flags: number;
  /** gTrailTexIds index. */
  texture: number;
  shade: number;
  /** u8: faded with the life (flag 0x40). */
  alpha: number;
  fadeStart: number;
  fadeRate: number;
}

/** TrailRender: how the trail is drawn. */
export interface TrailRender {
  setGeometryMode: number;
  clearGeometryMode: number;
  renderMode: number;
  combiner: number;
  primMode: number;
  envMode: number;
}

/** SplashBurst: what a splash spawns where it lands (particle_splashBurst, particle_splashSpray). */
export interface SplashBurst {
  kind: number;
  burstScale: number;
  altBurstScale: number;
}

/**
 * A motion trail (types 0x22, 0x4D: effect_newEffectObj with trail_createMotionTrail): a ribbon of points that leave
 * the spawn point one a frame and fly with the trail's velocity and gravity. particle_spawnSplash makes the splashes.
 */
export interface MotionTrail extends ObjectHeader {
  kind: 'trail';
  /** EffectTemplate: the spawn point, the item count, the life (s16, counted down with flag 1) and the flags. */
  tmpl: { pos: Vec3; itemCount: number; life: number; flags: number; material: number };
  /** The ring of points: count of them from start, end is the next free slot. */
  items: TrailPoint[];
  count: number;
  start: number;
  end: number;
  motion: TrailMotion;
  /** TrailParams.state (gMotionTrailStateProcs) and the handler indices. */
  state: number;
  updateFn: number;
  hitFn: number;
  hitKind3Fn: number;
  render: TrailRender;
  /** EffectObj.collision: the floor probe of trail_movePointsGroundTest. */
  collision: FloorHit;
  maxLights: number;
  lightMask: number;
  /** EffectObj.modelPos: the oldest point, where the lights are picked. */
  modelPos: Vec3;
  /** SplashState.burst (particle_spawnSplash), null for other trails. */
  burst: SplashBurst | null;
}

/** ParticleDef (include/effects.h): the template of a quad particle, copied into it (the zone is left out: no ported spawn sets one). */
export interface ParticleDef {
  /** gEffectTextures index, 0xFF untextured. */
  texture: number;
  /** u16: low byte the gEffectRenderModes index, high byte the combiner. */
  renderModes: number;
  /** s16. */
  lifetime: number;
  frame: number;
  frameSpeed: number;
  rgba: [number, number, number, number];
  width: number;
  height: number;
  pos: Vec3;
  /** ParticleDef.rot (or a point): the drops keep their position of the frame before in it. Absent where unused. */
  rot?: Vec3;
  scale: Vec3;
  flags: number;
  /** u8: faded with the lifetime (flag 0x8000000). */
  alpha: number;
  colorLevel: number;
  primMode: number;
  envMode: number;
  viewportMask: number;
  material: number;
  fadeStart: number;
  fadeRate: number;
}

/** SquashData (include/conker/particle.h): u8 phase, s8 step, the two amplitudes. */
export interface SquashData {
  phase: number;
  step: number;
  amplitudeX: number;
  amplitudeY: number;
}

/**
 * A quad particle (types 0x1C, 0x49, 0x56: particle_newQuadParticle): a ParticleDef whose vertex function builds its
 * quad each draw, with up to two update functions. The playback makes the squashes of particle_spawnSquash.
 */
export interface QuadParticle extends ObjectHeader {
  kind: 'quadParticle';
  def: ParticleDef;
  /** gQuadParticleUpdate1Funcs, gQuadParticleUpdate2Funcs, gQuadParticleExpireFuncs and gQuadParticleVertexFuncs indices. */
  updateFn1: number;
  updateFn2: number;
  expireFn: number;
  vertexFn: number;
  /** particle_setQuadTexCoords' flip of the vertex template. */
  flip: number;
  maxLights: number;
  lightMask: number;
  /** The data after the particle: the squash's (particle_spawnSquash). */
  squash: SquashData | null;
  /** The data after the particle of a drop (particle_updateDripEmitter). */
  drip?: DripMotion;
}

/** ActorLink (include/conker/particle.h): an actor (by unique_id), a timer (counted down with flags bit 0) and the
 *  gDripEmitterKinds index. A drip retry task (tick 13) keeps one. */
export interface DripLink {
  actorId: number;
  timer: number;
  flags: number;
  kind: number;
}

/** DripMotion (include/conker/particle.h): a drop's motion, wobble and floor probe. */
export interface DripMotion {
  vel: Vec3;
  gravity: number;
  drag: number;
  fadeStart: number;
  fadeRate: number;
  /** How far rot (the tail) lags behind pos. */
  trail: number;
  /** Tilt per sqrt of sideways speed (particle_buildDripQuad). */
  stretch: number;
  dropKind: number;
  /** u8 width and height wobble angles and their s8 steps a tick. */
  phase: [number, number];
  phaseSpeed: [number, number];
  baseSize: [number, number];
  wobble: [number, number];
  ground: FloorHit;
  /** The effect kind, for the splash spawners. */
  kind: number;
}

/** A drip emitter (type 0x20: particle_newDripEmitter): the drops it holds on the mounts of its actor's bones. */
export interface DripEmitter extends ObjectHeader {
  kind: 'drip';
  link: DripLink;
  spawnAccum: number;
  dropCount: number;
  /** DRIP_SLOT_COUNT slots: the held drop and the ticks until it falls. */
  slots: { drop: QuadParticle | null; timer: number }[];
  /** gKindSpriteTextures / D_800AB404 index (particle_getContextEffectKind). */
  effectKind: number;
}

/**
 * A model particle (types 0x19 and 0x48: particle_newModelParticle): particle model `model` (a bank 09 model, by
 * gParticleModelIds) at its own position, rotation (degrees) and size. The fields from `radius` to `fadeRate` are the
 * spawn template's (ParticleSpawn); the handler fields index the gModelParticle*Funcs tables.
 */
export interface ModelParticle extends ObjectHeader {
  kind: 'model';
  radius: number;
  elasticity: number;
  sizeXZ: number;
  sizeY: number;
  rot: Vec3;
  scale: Vec3;
  pos: Vec3;
  vel: Vec3;
  rotVel: Vec3;
  gravity: number;
  flags: number;
  /** s16. */
  lifetime: number;
  /** gParticleModelIds index. */
  model: number;
  variant: number;
  /** u8. */
  alpha: number;
  updateFn: number;
  update2Fn: number;
  floorHitFn: number;
  destroyFn: number;
  matrixFn: number;
  drawFn: number;
  lightMode: number;
  fadeStart: number;
  fadeRate: number;
  /** |vel| at the spawn. */
  speed: number;
  /** ModelLink: light_pickLights's count and mask for the draw. */
  maxLights: number;
  lightMask: number;
  floor: FloorHit;
  /** ModelParticle.hitFlags: 1 floor hit (collision set 1, or 2 with flag 1), 2 a hit on set 3, 4 wall hit, 8 and
   *  0x10 a fast floor or wall hit (with flag 0x10, the squash). */
  hitFlags: number;
  /** GrowFadeData after the particle (particle_spawnGrowFade). */
  grow?: GrowFadeData;
  /** DebrisData after the particle (blood_spawnDebris). */
  debris?: DebrisData;
  /** FloorParticle.floorY after the particle (the droplets of particle_spawnModelDroplets). */
  floorY?: number;
  /** TrackPhysicsParticle.track (cutscene_spawnTrackEffect): the cutscene track whose state it copies. */
  track?: number;
}

/** DebrisData (include/conker/blood.h): a blood_spawnDebris piece's landing and its blood trail. */
export interface DebrisData {
  /** A landing with vel.y above this stops the piece. */
  stopSpeed: number;
  trail: BloodTrail | null;
  /** Scatter particle_scatterChannelParticles puffs on the landing (not ported: no cutscene event sets it). */
  landPuffs: number;
  landPuffFlag: number;
  landPuffLifeBase: number;
  landPuffLifeRange: number;
}

/**
 * A blood trail (type 0x2A: blood_spawnTrail): it follows a point and, by the distance the point moved, emits drops
 * along the way through gBloodTrailEmitters[emitter]. It draws nothing itself.
 */
export interface BloodTrail extends ObjectHeader {
  kind: 'bloodTrail';
  /** The followed point: the same array as the followed object's position (the C's x, y and z pointers). */
  point: Vec3;
  /** A followed point the host answers instead (a cutscene dispatcher's `pos`: an actor's xpos or a track's state). */
  follow?: PointRef;
  radius: number;
  rate: number;
  /** s16: counted down with flag 1. */
  lifetime: number;
  /** 1 lifetime, 2 skip the next update's drops, 4 run the callback. */
  flags: number;
  emitter: number;
  callback: number;
  previous: Vec3;
  /** 1 / (radius * 2). */
  inverseDiameter: number;
  accumulator: number;
  /** The extra data: the size of the debris piece (DebrisBloodTrail.size, emitter 1). */
  size: number;
}

/** GrowFadeData (burstconfigs.c): particle_updateGrowFade's clock and curves. */
export interface GrowFadeData {
  elapsed: number;
  duration: number;
  growth: number;
  alpha: number;
  /** alpha / duration^2. */
  fade: number;
  /** Grow along xz only (sizeY given). */
  oneAxis: boolean;
}

/** TrailBurstParams (include/effects.h): a falling trail's motion, colours, fade and draw settings. */
export interface TrailBurstParams {
  /** TRAIL_BURST_* (fallingtrail.ts). */
  flags: number;
  primMode: number;
  envMode: number;
  renderMode: number;
  combiner: number;
  setGeometryMode: number;
  clearGeometryMode: number;
  fadeStart: number;
  fadeRate: number;
  /** gFallingTrailMoveProcs and gFallingTrailShapeProcs indices (-1: none). */
  moveFn: number;
  shapeFn: number;
  shrinkStart: number;
  shrinkPaused: number;
  shrinkFactor: number;
  /** The ribbon's half width. */
  width: number;
  gravity: number;
  vel: Vec3;
  /** u8 [r, g, b, a] each. */
  color: [number, number, number, number];
  color2: [number, number, number, number];
  colorLevel: number;
}

/** A falling trail (types 0x22, 0x4D: trail_spawnFallingTrail): points that leave the spawn point one a frame and fall. */
export interface FallingTrail extends ObjectHeader {
  kind: 'fallingTrail';
  tmpl: { pos: Vec3; itemCount: number; life: number; flags: number; material: number };
  items: { pos: Vec3; velY: number }[];
  count: number;
  start: number;
  end: number;
  data: TrailBurstParams;
  /** The oldest point (trail_moveFallingTrail). */
  modelPos: Vec3;
}

/** A light effect (type 0x35: light_createWithEffect): a point light that lives `lifetime` ticks. The playback keeps it
 *  but does not light the scene with it. */
export interface LightEffect extends ObjectHeader {
  kind: 'light';
  /** 1: the lifetime counts down. */
  flags: number;
  /** s16. */
  lifetime: number;
  /** Vec3i. */
  pos: Vec3;
  radius: number;
  color: [number, number, number];
}

/**
 * A point an effect follows by pointer: the C keeps `&obj->xpos` (an actor's position, by unique_id) or the
 * `&gSeqTrackStates[scene][track].x` of a cutscene track (cutscene_dispatchEvent's `pos`). The host resolves it each frame.
 */
export type PointRef = { actor: number } | { track: number };

/** A sprite emitter (types 0x11 and 0x66: particle_newSpriteEmitter): the template of the style particles it makes
 *  (particle_updateSpriteEmitter). The fields are SpriteEmitter's (include/conker/particle.h). */
export interface SpriteEmitter extends ObjectHeader {
  kind: 'spriteEmitter';
  /** s16; x and y also hold a pointer (flags 0x10, 0x20: `follow`) or x a gSpriteEmitterSegments row (with an object). */
  x: number;
  y: number;
  z: number;
  /** The followed point of flags 0x10 and 0x20. */
  follow: PointRef | null;
  scaleX: number;
  scaleY: number;
  scaleXRandom: number;
  scaleYRandom: number;
  velocityY: number;
  /** u16. */
  velocityYRandom: number;
  /** u16: ticks left; 0xFFFF runs for ever. */
  timer: number;
  flags: number;
  texture: number;
  frame: number;
  r: number;
  g: number;
  b: number;
  alpha: number;
  envR: number;
  envG: number;
  envB: number;
  /** gStyleUpdateFuncs index of the particles. */
  update: number;
  /** velocityXHigh, velocityXLow, velocityZHigh, velocityZLow, unk32 to unk37: the particles' StyleParticle.u bytes. */
  u: number[];
  velocityXHighRandom: number;
  velocityXLowRandom: number;
  velocityZHighRandom: number;
  velocityZLowRandom: number;
  /** u8 (the timer's low byte). */
  initialTimer: number;
  radiusXZ: number;
  radiusY: number;
  /** movement_obj index whose bone it follows; 0xFF for none. */
  object: number;
  particleLifetime: number;
  interval: number;
  /** u8. */
  countdown: number;
  chance: number;
  burst: number;
  speed: number;
  startOffset: number;
  bone: number;
  particleLink: number;
}

/** A style particle (types 0x12 and 0x67: particle_newStyleParticle): a sprite on the integer grid, y in 8.8 fixed point,
 *  run by gStyleUpdateFuncs[update]. The fields are StyleParticle's (include/conker/particle.h). */
export interface StyleParticle extends ObjectHeader {
  kind: 'style';
  /** s16. */
  x: number;
  y: number;
  z: number;
  scaleX: number;
  scaleY: number;
  velocityY: number;
  /** gEffectAnimTextures index. */
  texture: number;
  frame: number;
  r: number;
  g: number;
  b: number;
  alpha: number;
  envR: number;
  envG: number;
  envB: number;
  /** StyleParticle.kind: the gStyleUpdateFuncs index. */
  update: number;
  /** u8: fades in while not 0, out once it runs down. */
  lifetime: number;
  yFraction: number;
  /** The ten union bytes at 0x26 (drift: velocityXHigh, velocityXLow, velocityZHigh, velocityZLow, xFraction, zFraction,
   *  unk2C to unk2F; tint: r0, g0, b0, r1, g1, b1, blend, growX, growY, fadeShift). */
  u: number[];
}

/** BillboardTemplate (include/effects.h): a billboard's sprite, motion, animation, life and colours. */
export interface BillboardTemplate {
  /** gEffectAnimTextures index (the C keeps the TextureDesc pointer). */
  anim: number;
  /** CUSTOM_MODE: bits 0-7 the render mode, 16-31 the combiner; else the callback's (falling: minimum size << 16 | floor y). */
  unk4: number;
  /** Low byte: an angle offset (1/256 turn) of the view-scaled width; the falling particles keep their kind here. */
  unk8: number;
  /** s16, 8.8: the animation frame. */
  frame: number;
  frameStep: number;
  /** s16 each, 24.8 with subX, subY, subZ. */
  x: number;
  y: number;
  z: number;
  velX: number;
  velZ: number;
  /** The callback's (falling: the base size). */
  unk1A: number;
  subX: number;
  subZ: number;
  subY: number;
  /** gParticleCallbacks index, -1 none. */
  callback: number;
  velY: number;
  accelY: number;
  /** s16 scales (below 0: scaled by the view angle). */
  width: number;
  height: number;
  /** s16: 0x7FFF lives for ever. */
  life: number;
  /** s8. */
  fadeStep: number;
  /** The callback's (falling: the pulse phase). */
  unk2B: number;
  primR: number;
  primG: number;
  primB: number;
  primA: number;
  envR: number;
  envG: number;
  envB: number;
  /** BILLBOARD_* (billboard.ts). */
  flags: number;
}

/** A billboard (types 5 and 0x42: effect_spawnBillboard): its template and its gObjectCallbacks death callback. */
export interface Billboard extends ObjectHeader {
  kind: 'billboard';
  tmpl: BillboardTemplate;
  /** s8, -1 none. */
  onDeath: number;
}

/** A falling emitter (type 7: particle_newFallingEmitter): falling billboards every frame for `timer` ticks. */
export interface FallingEmitter extends ObjectHeader {
  kind: 'fallingEmitter';
  /** followPos: where it emits, else (x, y, z). */
  follow: PointRef | null;
  animIndex: number;
  /** FallingEmitter.kind: the particles' kind (0 splash, 1 pulse, 2 brown, 3 shrink). */
  fall: number;
  x: number;
  y: number;
  z: number;
  velY: number;
  velYRange: number;
  speed: number;
  speedRange: number;
  minSize: number;
  size: number;
  count: number;
  /** s16. */
  timer: number;
}

/** A tracer (type 0x0B: beam_spawnTracer, Tracer of include/conker/beam.h): a textured quad from its position along its
 *  direction. The playback ports mode 0 (no owner): it flies at `speed` a tick for `lifetime` ticks. */
export interface Tracer extends ObjectHeader {
  kind: 'tracer';
  /** s16 ticks. */
  lifetime: number;
  x: number;
  y: number;
  z: number;
  /** Radians (math_atan2). */
  pitch: number;
  yaw: number;
  speed: number;
  stopDist: number;
  targetX: number;
  targetY: number;
  targetZ: number;
  halfWidth: number;
  length: number;
  /** The direction of the last step (half of it before the first draw). */
  dx: number;
  dy: number;
  dz: number;
  mode: number;
  /** s16: drawn while above 0. */
  timer: number;
  /** gEffectAnimTextures index. */
  texture: number;
  /** Set by its draw (beam_drawTracer); 0 before the first one. */
  drawn: number;
  impactEffect: number;
  hitsObjects: number;
}

/** ScreenSpriteInfo (include/effects.h): a screen sprite's state, copied in by sprite_newScreenSprite. */
export interface ScreenSpriteInfo {
  /** The centre, in pixels from the view's centre (y down). */
  pos: [number, number];
  halfWidth: number;
  halfHeight: number;
  /** gEffectTextures index, 0xFF none. */
  texture: number;
  /** s16: counted down by gFrameTicks with flag 1. */
  timer: number;
  /** 1 timer, 2 and 4 flip s and t, 8 fade below fadeStart, 0x20 type 0x57, 0x80 scaled, 0x100 offset. */
  flags: number;
  fadeStart: number;
  fadeRate: number;
  /** The sprite kind (gScreenSpriteMsgHandlers index; sprite_overlapsScreenSprite matches it). */
  kind: number;
  /** r, g, b, a each (0-255). */
  color1: [number, number, number, number];
  color2: [number, number, number, number];
  colorLevel: number;
  /** TrailRender: gEffectRenderModes and gCombineModes indices, the colour modes and the dithers. */
  renderMode: number;
  combiner: number;
  primMode: number;
  envMode: number;
  colorDither: number;
  alphaDither: number;
}

/** A screen sprite (types 0x5D and 0x57: sprite_newScreenSprite): a texture rectangle on the screen, such as blood on the
 *  camera (blood_spawnSplat). */
export interface ScreenSprite extends ObjectHeader {
  kind: 'screenSprite';
  info: ScreenSpriteInfo;
  /** gScreenSpriteUpdates index (low 4 bits; 0 none). */
  updateFunc: number;
  /** BloodSplatMotion after the sprite (blood_spawnSplat). */
  splat?: { timer: number; growth: number; velocity: [number, number]; gravity: number; spread: number };
}

export type EffectObject =
  | TimedEffect
  | SpriteParticle
  | QuadSprite
  | MotionTrail
  | QuadParticle
  | ModelParticle
  | FallingTrail
  | LightEffect
  | BloodTrail
  | SpriteEmitter
  | StyleParticle
  | Billboard
  | FallingEmitter
  | Tracer
  | ScreenSprite
  | LevelStream
  | DripEmitter;

/** What the simulation needs of the scene. The cutscene playback answers from its actors and the level collision. */
export interface ParticleHost {
  /**
   * The bone matrices (row-major MtxF, 16 floats each, by Bone.matrix) of the actor with unique_id `id` this frame.
   * null when the actor exists but has no matrices (ob_matrix_ptr NULL); undefined when the actor is gone
   * (type ACTOR_TYPE_NONE or another unique_id in its slot).
   */
  actorBones(id: number): Float32Array | null | undefined;
  /**
   * collision_probeFloorSet0's pick: the highest level mesh triangle under (x, z) at or below pos.y, with its height
   * there, or null when there is none. collision.ts:probeFloor builds the game's cached probes on it.
   */
  floorUnder(pos: Vec3): { height: number; tri: CollisionTri } | null;
  /** Actor.hiddenBones of the actor this frame (the bones bone_collapseMaskedBones collapses); 0 when not given. */
  hiddenBones?(id: number): number;
  /** The current value of a followed point (PointRef); undefined when it is gone or the host does not know it. */
  point?(ref: PointRef): Vec3 | undefined;
  /** gSeqTrackStates[scene][track] now (cutscene_evalTracks); undefined when the host has no cutscene. */
  trackState?(track: number): TrackStateView | undefined;
}

/** The SeqTrackState fields the effects read: the position, the angles (degrees) and the two scales unk18 and unk1C. */
export interface TrackStateView {
  x: number;
  y: number;
  z: number;
  pitch: number;
  yaw: number;
  roll: number;
  unk18: number;
  unk1C: number;
}

/** A spawn call of a function the playback does not port yet: counted so that the view can say so. */
export interface UnportedSpawn {
  fn: string;
  count: number;
}
