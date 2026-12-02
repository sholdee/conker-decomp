// The particle playback's object system: the effect object lists, the frame update in the game's order, and the
// constructors the spawn functions use. Pure: the state is the world's own, and clone() copies it for the
// playback's snapshots. docs/formats/runtime.md, "Particles".
//
// src: src/game/Effects/ObjectList/objectlist.c (gObjectLists, effect_linkObject, effect_newObject,
//      effect_updateObjects, effect_destroyObject)
// src: src/game/Effects/TimedEffect/timedeffect.c (effect_newTimedEffect, effect_updateTimedEffect)
// src: src/game/Particle/SpriteParticle/spriteparticle.c (particle_newSpriteParticleWithFloor, particle_updateSpriteParticle,
//      gSpriteUpdateFuncs)
// src: src/game/Particle/QuadParticle/quadparticle.c:particle_updateQuadSprite (types 0x1B, 0x4A)
// src: src/game/Effects/EffectObj/effectobj.c:effect_updateEffectObj (types 0x22, 0x4D)
// src: src/game/Effects/Trail/MotionTrail/motiontrail.c (gMotionTrailHitFns, gMotionTrailHitKind3Fns)
// src: src/game/Particle/QuadParticle/quadparticle.c (particle_updateQuadParticle, gQuadParticleUpdate2Funcs,
//      particle_sortDrawList: types 0x1C, 0x49, 0x56)
// src: src/game/Particle/ModelParticle/modelparticle.c:particle_updateModelParticle (types 0x19, 0x48)
// src: src/game/Effects/Trail/FallingTrail/fallingtrail.c (types 0x22, 0x4D, update kinds 8)
// src: src/game/Effects/Light/light.c:light_updateEffect (type 0x35)
// src: src/game/Effects/Blood/blood.c:blood_updateTrail (type 0x2A)
// src: src/game/Particle/StyleParticle/styleparticle.c (particle_updateSpriteEmitter: types 0x11, 0x66;
//      particle_updateStyleParticle: types 0x12, 0x67)
// src: src/game/Beam/Tracer/tracer.c:beam_updateTracer (type 0x0B)
// src: src/game/Sprite/ScreenSprite/screensprite.c:sprite_updateScreenSprite (types 0x5D, 0x57)
// src: src/game/Particle/ColorEmitter/coloremitter.c:particle_updateColorEmitter (tick 0x5B);
//      src/game/Screen/ViewEffects/vieweffects.c:screen_updateFlash (tick 0x39);
//      src/game/Particle/SmokeEmitter/smokeemitter.c:particle_wobbleSmoke (sprite update 0x16)
// src: src/game/Effects/Trail/LevelStream/levelstream.c (the level streams: type 0x22, update kinds 9)
// src: src/game/Particle/Drips/drips.c (type 0x20, tick 13, quad update functions 12, 13 and 18)
// src: src/game/Effects/ObjectList/objectlist.c:effect_updateBillboard (types 5, 0x42);
//      src/game/Particle/FallingParticle/fallingparticle.c:particle_updateFallingEmitter (type 7)

import { GameRandom, randomFloat } from '../random.ts';
import type { EffectObject, MotionTrail, ParticleHost, QuadParticle, SpriteParticle, TimedEffect, UnportedSpawn, Vec3 } from './objects.ts';
import { TRAIL_HIT, steamFloorHit, wobbleSteamSize } from './steam.ts';
import { newFloorHit, type FloorHit } from './collision.ts';
import { spriteParticleType, stepSpriteDesc, type ParticleDesc } from './sprite.ts';
import { landDust, pulseDust, updateDustEmitter } from './dust.ts';
import { sortQuadParticles, updateQuadParticle, updateQuadSprite } from './quad.ts';
import { SQUASH, splashBurst, updateSquash } from './splash.ts';
import { updateEffectObj } from './trail.ts';
import { updateModelParticle } from './model.ts';
import { updateFallingTrail } from './fallingtrail.ts';
import { updateDrag, updateDragFade, updateLightEffect } from './blast.ts';
import { updateBloodTrail } from './blood.ts';
import { updateSpriteEmitter, updateStyleParticle } from './style.ts';
import { updateBillboard, updateFallingEmitter } from './billboard.ts';
import type { BoneTrail } from './afterimage.ts';
import { updateTracer } from './tracer.ts';
import { updateScreenSprite } from './screensprite.ts';
import { streamEnded, updateStream } from './stream.ts';
import { DRIP, fadeDrip, fallDrip, retryDripEmitter, updateDripEmitter, wobbleDrip } from './drips.ts';
import { updateColorEmitter, updateScreenFlash, wobbleSmoke } from './coloremitter.ts';

/** OBJ_TYPE_COUNT in US and EU: effect_updateObjects walks types 0 to 100. */
export const OBJECT_TYPES = 101;

/** gTimedEffectTickFuncs indices the playback ports (timedeffect.c). */
export const TICK = { DUST_EMITTER: 0x1d, SCREEN_FLASH: 0x39, COLOR_EMITTER: 0x5b, DRIP_RETRY: 13 } as const;
/** gSpriteUpdateFuncs indices the playback ports (spriteparticle.c). */
export const SPRITE_UPDATE = { PULSE_DUST: 0xd, LAND_DUST: 0xe, DUST_PARTICLE: 0xf, DRAG: 0x10, DRAG_FADE: 0x11, STEAM_PARTICLE: 0x21, STEAM_WOBBLE: 0x22, STEAM_FLOOR_HIT: 0x23, WOBBLE_SMOKE: 0x16 } as const;

export interface WorldOptions {
  /** The 64-bit gRandomState to start from (the .data initial value, GameTables.seed). */
  seed?: bigint;
  /** gCosTable (GameTables.cosTable), for math_cosBinAngleMasked; Math.cos without it. */
  cosTable?: number[];
  /** gEffectTextures[i].frameCount, for the sprite animations; 1 without it. */
  frameCounts?: number[];
  /** gEffectAnimTextures[i].frameCount, for the billboard animations; 1 without it. */
  animFrameCounts?: number[];
  /** The level (enum LevelId), for level_getEffectKind. */
  level?: number;
}

export class ParticleWorld {
  /** gObjectLists[list][type], each from its head (index 0). */
  lists: EffectObject[][][];
  rng: GameRandom;
  /** gFrameTicks and gFrameDelta of the frame being run. */
  ticks = 2;
  delta = 1;
  host: ParticleHost;
  readonly cosTable?: number[];
  readonly frameCounts?: number[];
  readonly animFrameCounts?: number[];
  readonly level?: number;
  /** Spawn calls of functions not ported yet, by function. */
  unported = new Map<string, number>();
  /** gBoneTrailLists[0]: the actors' afterimages (afterimage.ts), in list order. */
  boneTrails: BoneTrail[] = [];
  /** gDrawBufferIndex of the frame being run: the half of the afterimage histories it writes and draws. */
  drawBuffer = 0;
  private serial = 0;

  constructor(host: ParticleHost, o: WorldOptions = {}) {
    this.host = host;
    this.rng = new GameRandom(o.seed ?? 1n);
    this.cosTable = o.cosTable;
    this.frameCounts = o.frameCounts;
    this.animFrameCounts = o.animFrameCounts;
    this.level = o.level;
    this.lists = [0, 1].map(() => Array.from({ length: OBJECT_TYPES }, () => [] as EffectObject[]));
  }

  /** A copy of the whole state (objects, random state, counters) on the same host. */
  clone(): ParticleWorld {
    const w = new ParticleWorld(this.host, { seed: this.rng.state, cosTable: this.cosTable, frameCounts: this.frameCounts, animFrameCounts: this.animFrameCounts, level: this.level });
    w.lists = structuredClone(this.lists);
    w.ticks = this.ticks;
    w.delta = this.delta;
    w.unported = new Map(this.unported);
    w.boneTrails = structuredClone(this.boneTrails);
    w.drawBuffer = this.drawBuffer;
    w.serial = this.serial;
    return w;
  }

  // ---- the random generator and the tables ---------------------------------------------------------------

  /** math_random: the new low 32 bits, unsigned. */
  random(): number {
    return this.rng.next();
  }
  /** math_randomFloat. */
  randomFloat(): number {
    return randomFloat(this.rng);
  }
  /** math_cosBinAngleMasked (mathutil.c): gCosTable by the angle's quadrant. */
  cosBin(angle: number): number {
    const a = angle & 0xff;
    const index = a & 0x40 ? 0x40 - (a & 0x3f) : a & 0x3f;
    const c = this.cosTable ? this.cosTable[index] : Math.fround(Math.cos((index * Math.PI) / 128));
    const q = a & 0xc0;
    return q === 0 || q === 0xc0 ? c : -c;
  }

  // ---- objects ------------------------------------------------------------------------------------------------

  /** effect_newObject + effect_linkObject: the object goes to the head of gObjectLists[list][type]. */
  link<T extends EffectObject>(o: T): T {
    o.serial = this.serial++;
    this.lists[o.list][o.type].unshift(o);
    return o;
  }

  /** effect_destroyObject. */
  destroy(o: EffectObject): void {
    o.dead = true;
  }

  /** effect_newTimedEffect (timedeffect.c): type 95 with flag 2, else 35. `timer` is an s16. */
  newTimedEffect(timer: number, tickCallback: number, flags: number, callbackSet: number, data: TimedEffect['data'], owner: number, list: number, drawCallback = -1): TimedEffect {
    return this.link<TimedEffect>({
      kind: 'timed',
      type: flags & 2 ? 95 : 35,
      list,
      owner,
      dead: false,
      serial: 0,
      state: (timer << 16) >> 16,
      flags,
      tickCallback,
      expireCallback: -1,
      drawCallback,
      callbackSet,
      data,
    });
  }

  /** particle_newSpriteParticleWithFloor: with `floor`, the particle keeps a copy of that CollisionHit (null: flags 0).
   *  Without it (particle_newOwnedSpriteParticle) the particle keeps none. */
  newSpriteParticle(desc: ParticleDesc, kind: number, data: SpriteParticle['data'], owner: number, list: number, floor?: FloorHit | null): SpriteParticle {
    const p: SpriteParticle = { kind: 'sprite', type: spriteParticleType(kind), list, owner, dead: false, serial: 0, desc, data };
    if (floor !== undefined) p.floor = floor ? { ...floor, tri: floor.tri && floor.tri.slice() } : newFloorHit();
    return this.link(p);
  }

  /** Counts a spawn call of a function that is not ported. */
  notPorted(fn: string): void {
    this.unported.set(fn, (this.unported.get(fn) ?? 0) + 1);
  }

  unportedSpawns(): UnportedSpawn[] {
    return [...this.unported].map(([fn, count]) => ({ fn, count }));
  }

  /** Every live object, in list order (list 0 then 1, types ascending, each from its head). */
  *objects(): Generator<EffectObject> {
    for (const l of this.lists) for (const t of l) for (const o of t) if (!o.dead) yield o;
  }

  // ---- the frame ----------------------------------------------------------------------------------------------

  /**
   * effect_updateObjects for one frame of `ticks` retraces (gFrameDelta = ticks * 0.5): list 0 then list 1, types 0 to
   * 100, each list from its head with the next object saved before the call. An object linked at the head of a list
   * that is being walked waits for the next frame; one linked into a type that comes later is updated this frame.
   */
  step(ticks = 2): void {
    this.ticks = ticks;
    this.delta = Math.fround(ticks * 0.5);
    for (let list = 0; list < 2; list++)
      for (let type = 0; type < OBJECT_TYPES; type++) {
        const walk = this.lists[list][type];
        if (!walk.length) continue;
        for (const o of walk.slice()) if (!o.dead) this.update(o);
        this.lists[list][type] = this.lists[list][type].filter((o) => !o.dead);
      }
    // The draw of view 0 sorts the quad particles of types 0x1C and 0x56 in their lists (particle_sortDrawList).
    for (let list = 0; list < 2; list++)
      for (const type of [0x1c, 0x56]) if (this.lists[list][type].length > 1) this.lists[list][type] = sortQuadParticles(this.lists[list][type] as QuadParticle[]);
  }

  private update(o: EffectObject): void {
    switch (o.kind) {
      case 'timed':
        return this.updateTimedEffect(o);
      case 'sprite':
        return this.updateSpriteParticle(o);
      case 'quadSprite':
        if (updateQuadSprite(this, o)) this.destroy(o);
        return;
      case 'trail':
        if (updateEffectObj(this, o)) this.destroy(o);
        return;
      case 'quadParticle':
        if (updateQuadParticle(this, o, (q) => this.quadParticleUpdate2(q), (q) => this.quadParticleUpdate1(q))) this.destroy(o);
        return;
      case 'model':
        if (updateModelParticle(this, o)) this.destroy(o);
        return;
      case 'fallingTrail':
        if (updateFallingTrail(this, o)) this.destroy(o);
        return;
      case 'light':
        if (updateLightEffect(this, o)) this.destroy(o);
        return;
      case 'bloodTrail':
        if (updateBloodTrail(this, o)) this.destroy(o);
        return;
      case 'spriteEmitter':
        if (updateSpriteEmitter(this, o)) this.destroy(o);
        return;
      case 'style':
        if (updateStyleParticle(this, o)) this.destroy(o);
        return;
      case 'billboard':
        if (updateBillboard(this, o)) this.destroy(o);
        return;
      case 'fallingEmitter':
        if (updateFallingEmitter(this, o)) this.destroy(o);
        return;
      case 'tracer':
        if (updateTracer(this, o)) this.destroy(o);
        return;
      case 'screenSprite':
        if (updateScreenSprite(this, o)) this.destroy(o);
        return;
      case 'drip':
        return updateDripEmitter(this, o);
      case 'stream':
        // trail_destroyStreamEmitter runs at once: the spawners of its id forget it.
        if (updateStream(this, o)) {
          this.destroy(o);
          streamEnded(this, o);
        }
        return;
    }
  }

  /** gQuadParticleUpdate1Funcs[updateFn1]: false when the particle ends. */
  private quadParticleUpdate1(q: QuadParticle): boolean {
    if (q.updateFn1 === DRIP.WOBBLE && q.drip) return wobbleDrip(this, q);
    if (q.updateFn1 === DRIP.FALL && q.drip) return fallDrip(this, q);
    this.notPorted(`gQuadParticleUpdate1Funcs[${q.updateFn1}]`);
    return true;
  }

  /** gQuadParticleUpdate2Funcs[updateFn2]: false when the particle ends. */
  private quadParticleUpdate2(q: QuadParticle): boolean {
    if (q.updateFn2 === SQUASH.UPDATE2) return updateSquash(this, q);
    if (q.updateFn2 === DRIP.FADE && q.drip) return fadeDrip(q);
    this.notPorted(`gQuadParticleUpdate2Funcs[${q.updateFn2}]`);
    return true;
  }

  /**
   * A ground hit handler of a motion trail (gMotionTrailHitFns[fn], or gMotionTrailHitKind3Fns[fn] for a hit of
   * collision set 3) with the oldest point's position before the move and the floor height. False ends the trail.
   */
  trailHit(t: MotionTrail, kind3: boolean, fn: number, old: Vec3, floorY: number): boolean {
    void old;
    // particle_splashBurst; the other handlers (particle_splashSpray on collision set 3 among them) are not ported.
    if (!kind3 && fn === TRAIL_HIT.SPLASH_BURST && t.burst) return splashBurst(this, t, floorY, t.collision.tri);
    this.notPorted(kind3 ? `gMotionTrailHitKind3Fns[${fn}]` : `gMotionTrailHitFns[${fn}]`);
    return true;
  }

  /** effect_updateTimedEffect. */
  private updateTimedEffect(o: TimedEffect): void {
    if (o.flags & 1) o.state = (o.state - this.ticks) | 0;
    if (o.tickCallback !== -1) this.tick(o);
    if (o.state < 0) this.destroy(o);
  }

  private tick(o: TimedEffect): void {
    switch (o.tickCallback) {
      case TICK.DUST_EMITTER:
        return updateDustEmitter(this, o);
      case TICK.SCREEN_FLASH:
        return updateScreenFlash(o);
      case TICK.COLOR_EMITTER:
        return updateColorEmitter(this, o);
      case TICK.DRIP_RETRY:
        return retryDripEmitter(this, o);
      default:
        this.notPorted(`gTimedEffectTickFuncs[${o.tickCallback}]`);
    }
  }

  /** particle_updateSpriteParticle (types 0x2B, 0x52, 0x47). */
  private updateSpriteParticle(p: SpriteParticle): void {
    const prev: Vec3 = [0, 0, 0];
    let dead = stepSpriteDesc(p.desc, this.ticks, this.delta, this.frameCounts?.[p.desc.texture] ?? 1, prev);
    if (p.desc.updateFunc !== -1 && !dead && !this.spriteUpdate(p, prev)) dead = true;
    // gSpriteDeathFuncs[0] (particle_releasePoolSlot) frees a pool slot that no ported particle takes.
    if (dead) this.destroy(p);
  }

  /** gSpriteUpdateFuncs[updateFunc]: false when the particle dies. */
  private spriteUpdate(p: SpriteParticle, prev: Vec3): boolean {
    switch (p.desc.updateFunc) {
      case SPRITE_UPDATE.PULSE_DUST:
        return pulseDust(this, p);
      case SPRITE_UPDATE.LAND_DUST:
        return landDust(this, p);
      case SPRITE_UPDATE.DUST_PARTICLE:
        // particle_updateDustParticle: pulse, then land
        return pulseDust(this, p) && landDust(this, p);
      case SPRITE_UPDATE.DRAG:
        return updateDrag(this, p);
      case SPRITE_UPDATE.DRAG_FADE:
        return updateDragFade(this, p);
      case SPRITE_UPDATE.STEAM_PARTICLE:
        // particle_updateSteamParticle: wobble, then the floor
        return wobbleSteamSize(this, p) && steamFloorHit(this, p, prev);
      case SPRITE_UPDATE.STEAM_WOBBLE:
        return wobbleSteamSize(this, p);
      case SPRITE_UPDATE.STEAM_FLOOR_HIT:
        return steamFloorHit(this, p, prev);
      case SPRITE_UPDATE.WOBBLE_SMOKE:
        return wobbleSmoke(this, p);
      default:
        this.notPorted(`gSpriteUpdateFuncs[${p.desc.updateFunc}]`);
        return true;
    }
  }
}
