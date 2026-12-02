// The cutscene events that spawn effects (particles, trails, beams, effect models): which C function each one
// calls, by the conditions of the handler that takes it. The playback stage (stage.ts) lists them as
// `CutsceneStage.effects`; the particle playback (runtime/particles/) runs the ones it ports.
// docs/formats/runtime.md, "Particles".
//
// src: src/game/Cutscene/SeqEvents/seqevents.c:cutscene_dispatchEvent (an object track, type 2, gives `obj`, the
//      actor; a world object track, type 3, gives `actor`, the WorldObject), cutscene_handleEvent1,
//      cutscene_handleEvent2, cutscene_handleEvent3 (the type-5 commands)

import type { TimelineEvent, CutsceneTimeline } from './timeline.ts';
import type { SeqFile } from './seqfile.ts';
import { CHARACTER_TYPE } from '../../gen/names.ts';

/** What a handler knows of the event's track: its type (2: `obj` is an actor; 3: `actor` is a WorldObject) and, for
 *  an object track, the actor's CharacterType. The stage assumes that the object exists (the dispatcher drops the
 *  event when it does not). */
export interface SpawnContext {
  trackType?: number;
  characterType?: number;
}

const typeName = (t: number | undefined) => (t === undefined ? undefined : CHARACTER_TYPE[t]);

/** Command 0x65 (cutscene_handleEvent2), by unk5, with unk4 0: the sub-commands that spawn an effect in the world.
 *  The text boxes, screen effects, lights, messages and rumble are left out. */
function timedEffectSpawn(e: Ev, obj: boolean): string | undefined {
  switch (e.a5) {
    case 1:
    case 2:
      return 'particle_startSegmentEmitter';
    case 3:
    case 4:
      return 'particle_startMatrixSegmentEmitter';
    case 5:
      return 'particle_startPointPairEmitter';
    case 8:
      return 'beam_spawnEmitterPreset';
    case 9:
      return 'particle_newDripEmitter';
    case 10:
      return 'effect_spawnPuffFollower';
    case 12:
      return 'beam_spawnBoneSparks';
    case 13:
      return 'cutscene_spawnTrackEffect';
    case 15:
      return obj ? 'effect_spawnPulseEffect' : undefined;
    case 16:
      return obj ? 'beam_spawnBoneBloodStrip' : undefined;
    case 20:
      return 'particle_startObjDustEmitter';
    case 22:
      return 'cutscene_spawnTrackParticle';
    case 24:
      return 'blood_spawnGrowingParticle';
    case 25:
      return 'effect_startFollowingHoming';
    default:
      return undefined;
  }
}

/** Command 0x5F (cutscene_handleEvent2), by unk4: the cases that spawn an effect in the world (1 toggles a lamp, 11
 *  and 13 are sight commands, 17 a rumble). */
function hitEffectSpawn(e: Ev, obj: boolean, character: string | undefined): string | undefined {
  switch (e.a4) {
    case 0:
      return obj ? 'effect_emitGroundCircle' : undefined;
    case 2:
      // A per-character shot; other characters make nothing.
      if (!obj) return undefined;
      switch (character) {
        case 'MODEL_TEDIZ':
        case 'MODEL_TEDIZ_VARIANT_1':
        case 'MODEL_TEDIZ_VARIANT_2':
        case 'MODEL_TEDIZ_VARIANT_3':
          return 'weapon_spawnSegmentBeam';
        case 'MODEL_DON_WEASO':
          return 'effect_spawnBoneBeamAndDirParticle';
        case 'MODEL_SUBMARINE':
          return 'effect_spawnSlotBoneBeam';
        case 'MODEL_BERRI_MATRIX_OUTFIT':
          return 'effect_spawnCutsceneBoneBeam';
        case 'MODEL_WEASEL_BLACK_HELMET_AND_UNIFORM':
          return 'effect_spawnGunMuzzleEffects';
        default:
          return undefined;
      }
    case 3:
      return 'effect_spawnStatPickup';
    case 4:
      return 'trail_breakApart';
    case 5:
      return obj ? 'weapon_fireJointShot' : undefined;
    case 6:
      return 'particle_spawnObjEffects';
    case 7:
      return 'effect_spawnScorchExplosion';
    case 8:
      return 'particle_spawnBlast';
    case 9:
      return 'blood_spawnHitEffects';
    case 10:
      return obj ? 'weapon_spawnImpactBurst' : undefined;
    case 12:
      return 'beam_spawnBoundsImpact';
    case 14:
      return 'cutscene_spawnDebrisBurst';
    case 15:
      return 'beam_spawnBoundsBolt';
    case 16:
      return 'beam_spawnMuzzleBurst';
    case 18:
    case 19:
      return obj ? 'particle_spawnFlash' : undefined;
    case 20:
      return 'effect_spawnModelBurst';
    case 21:
      return obj ? 'blood_spawnFatalHit' : undefined;
    case 22:
      return obj ? 'particle_spawnBoneModelBurst' : undefined;
    default:
      return undefined;
  }
}

/** Command 0x6C (cutscene_handleEvent1), by unk4: the cases that spawn an effect (the others set lights, send
 *  messages or start sight effects). */
function levelEffectSpawn(e: Ev, obj: boolean): string | undefined {
  switch (e.a4) {
    case 0:
      return 'effect_spawnStatPickup';
    case 1:
      return 'beam_spawnEmitterPreset';
    case 6:
      return 'trail_startStream';
    case 8:
      return 'effect_spawnScatterTrailVariant';
    case 15:
      return 'effect_startLineEmitter';
    case 18:
      // stops a stream that case 6 started
      return 'trail_stopStream';
    case 22:
      return obj ? 'particle_attachBloodStrip' : undefined;
    default:
      return undefined;
  }
}

type Ev = Pick<TimelineEvent, 'type' | 'value' | 'a4' | 'a5' | 'a6' | 'marker'>;

/**
 * The spawn function a type-5 event calls, or undefined when it spawns no effect: the conditions of its branch in
 * cutscene_handleEvent1/2/3. A span command spawns with unk4 0 only (unk4 1 is the end of its span).
 */
export function effectSpawn(e: Ev, ctx: SpawnContext = {}): string | undefined {
  if (e.type !== 5 || e.marker) return undefined;
  const obj = ctx.trackType === 2;
  const actor = ctx.trackType === 3;
  const start = e.a4 === 0;
  switch (e.value) {
    case 0x00:
      return obj ? 'trail_spawnActorBoneTrail' : undefined;
    case 0x02:
      return 'particle_spawnModelDroplets';
    case 0x05:
      return start ? 'particle_startActorEmitter' : undefined;
    case 0x07:
      return 'particle_spawnObjGroundBurst';
    case 0x0a:
    case 0x0b:
      return start ? 'particle_newFallingEmitter' : undefined;
    case 0x0c:
      return 'effect_spawnSpriteFx';
    case 0x0f:
      return start ? 'blood_attachMirroredStrips' : undefined;
    case 0x10:
      return 'blood_sprayFromBone';
    case 0x11:
      return start ? 'particle_newSpriteEmitter' : undefined;
    case 0x1a:
      // unk4 1: a projectile with a smoke trail; any other value: a tracer beam.
      return e.a4 === 1 ? 'particle_fireTrailProjectile' : 'beam_spawnTracer';
    case 0x1b:
      if (!start) return undefined;
      return ({ 0: 'particle_spawnEmitterFollowingPos', 1: 'prop_startMirroredEmitters', 2: 'func_1516F548', 3: 'particle_startColorEmitter', 4: 'particle_startColorEmitter' } as Record<number, string>)[e.a6];
    case 0x1c:
      return obj && (e.a4 === 0 || e.a4 === 1) ? 'beam_spawnBoneTracer' : undefined;
    case 0x1f:
      return obj ? 'particle_attachOwnerEmitter' : undefined;
    case 0x20:
      return 'effect_spawnQuadEffect';
    case 0x21:
      return start ? 'blood_startShortTrail' : undefined;
    case 0x22:
      return obj && start ? 'func_1516F1C0' : undefined;
    case 0x23:
      return obj && start ? 'func_1516F2F8' : undefined;
    case 0x24:
    case 0x3a:
      return 'particle_throwSplashes';
    case 0x27:
      return 'particle_spawnDroplets';
    case 0x28:
      return actor ? 'effect_spawnObjectRectangleParticles' : obj ? 'func_15171BF4' : undefined;
    case 0x29:
      return actor ? 'effect_spawnLevelModelBurst' : obj ? 'effect_removeActorWithLavaBallBurst' : undefined;
    case 0x2b:
      return 'particle_spawnModelBurstWithBillboard';
    case 0x2d:
      // cutscene_handleEvent3
      return !start ? undefined : actor ? 'trail_startObjectAfterimage' : obj ? 'trail_startActorAfterimage' : undefined;
    case 0x2f:
      return obj && start ? 'particle_spawnFireImpEmitter' : undefined;
    case 0x31:
      return 'beam_spawnBoneQuad';
    case 0x32:
      return start ? 'beam_spawnLinkedQuad' : undefined;
    case 0x33:
      return 'trail_launchMotionTrail';
    case 0x35:
      return 'effect_startPuffJets';
    case 0x36:
      return start ? 'trail_startMatrixTrail' : undefined;
    case 0x39:
      return start ? 'particle_startSteamTrail' : undefined;
    case 0x40:
      return 'particle_startSparkEmitter';
    case 0x47:
      return 'particle_startObjDustEmitter';
    case 0x48:
      return start ? 'blood_spawnSplat' : undefined;
    case 0x4c: {
      if (!start) return undefined;
      const t = typeName(ctx.characterType);
      return t === 'MODEL_HIGGINS_BOAT' || t === 'MODEL_SHC_SOLDIER' ? 'particle_startAnchorEmitter' : 'particle_startActorEmitter';
    }
    case 0x4d:
    case 0x4e:
      return 'blood_spawnDebris';
    case 0x4f:
      return 'particle_spawnSplashSprayAtAngles';
    case 0x50:
      return start ? 'effect_attachBone8SegmentStrip' : undefined;
    case 0x51:
      return start ? 'effect_attachDriftEmitter' : undefined;
    case 0x52:
      return obj ? 'blood_scatterDecals' : undefined;
    case 0x53:
      return start ? 'blood_spawnTrail' : undefined;
    case 0x5b:
      return start ? 'beam_spawnWavyBeam' : undefined;
    case 0x5d:
      return start ? 'particle_attachBoneSideEmitter' : undefined;
    case 0x5e:
      return e.a5 === 1 || start ? 'effect_startJointEmitterTask' : undefined;
    case 0x5f:
      return hitEffectSpawn(e, obj, typeName(ctx.characterType));
    case 0x65:
      return start ? timedEffectSpawn(e, obj) : undefined;
    case 0x6c:
      return levelEffectSpawn(e, obj);
    case 0x6e:
      return obj ? 'particle_startAnchorEmitter' : undefined;
    default:
      return undefined;
  }
}

/** One cutscene event that spawns an effect. */
export interface StageEffect {
  time: number;
  /** The span end the handler takes (TimelineEvent.end), for the commands that have one. */
  end?: number;
  track: number;
  /** SeqTrackInfo.targetId of an object track: the actor whose bones or position the effect uses. */
  actor?: number;
  command: number;
  a4: number;
  a5: number;
  a6: number;
  /** The C function the handler calls. */
  spawn: string;
}

/** Every effect-spawning event of a scene, in time order (then track, then list order). `characterType` gives the
 *  CharacterType of the actor with a unique_id (the stage's actors). */
export function stageEffects(file: SeqFile, timeline: CutsceneTimeline, characterType: (id: number) => number | undefined = () => undefined): StageEffect[] {
  const out: (StageEffect & { index: number })[] = [];
  for (const t of timeline.tracks) {
    const info = file.infos[t.index];
    const ctx: SpawnContext = { trackType: info?.type, characterType: info?.type === 2 ? characterType(info.targetId) : undefined };
    for (const e of t.events) {
      const spawn = effectSpawn(e, ctx);
      if (!spawn) continue;
      out.push({
        time: e.time,
        ...(e.end !== undefined ? { end: e.end } : {}),
        track: t.index,
        ...(info?.type === 2 ? { actor: info.targetId } : {}),
        command: e.value,
        a4: e.a4,
        a5: e.a5,
        a6: e.a6,
        spawn,
        index: e.index,
      });
    }
  }
  out.sort((a, b) => a.time - b.time || a.track - b.track || a.index - b.index);
  return out.map(({ index: _index, ...rest }) => rest);
}

/** The particle models (gParticleModelIds indices) an effect event spawns, as far as the ported spawns go:
 *  cutscene_spawnDebrisBurst's `unk5` (0 from 0xE9 on, unk5 is an s8 widened to u16), particle_spawnBlast's fireball
 *  (particle_spawnGrowFade: model 84), blood_spawnDebris's pieces (model 0x1B), the droplets (0x1E and 4), the track effects (unk6). */
export function effectParticleModels(e: StageEffect): number[] {
  if (e.spawn === 'cutscene_spawnDebrisBurst') return [(e.a5 & 0xffff) >= 0xe9 ? 0 : e.a5];
  if (e.spawn === 'particle_spawnBlast') return [84];
  if (e.spawn === 'blood_spawnDebris') return [0x1b];
  // particle_spawnModelDroplets: model 0x1E (command 0x02), particle_spawnDroplets: model 4 (0x27); their splashes are the same model.
  if (e.spawn === 'particle_spawnModelDroplets') return [0x1e];
  if (e.spawn === 'particle_spawnDroplets') return [4];
  // cutscene_spawnTrackEffect: unk6 as a u16, 0 from 0xE9 on.
  if (e.spawn === 'cutscene_spawnTrackEffect') return [(e.a6 & 0xffff) >= 0xe9 ? 0 : e.a6 & 0xffff];
  return [];
}
