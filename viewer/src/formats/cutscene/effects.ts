// The cutscene events that spawn effects (particles, trails, beams, effect models): which C function each one
// calls. The playback stage (stage.ts) lists them as `CutsceneStage.effects`; the particle playback
// (runtime/particles/) runs the ones it ports. docs/formats/runtime.md, "Particles".
//
// src: src/game/Cutscene/SeqEvents/seqevents.c:cutscene_handleEvent1, cutscene_handleEvent2 (the type-5 commands;
//      `obj` is the actor of the event's object track, `pos` the track's position)

import type { TimelineEvent, CutsceneTimeline } from './timeline.ts';
import type { SeqFile } from './seqfile.ts';

/** The spawn function of each effect command that calls one function whatever its arguments. */
export const EFFECT_COMMANDS: Record<number, string> = {
  0x00: 'trail_spawnActorBoneTrail',
  0x02: 'particle_spawnModelDroplets',
  0x05: 'particle_startActorEmitter',
  0x07: 'particle_spawnObjGroundBurst',
  0x0a: 'particle_newFallingEmitter',
  0x0b: 'particle_newFallingEmitter',
  0x0c: 'effect_spawnSpriteFx',
  0x0f: 'blood_attachMirroredStrips',
  0x10: 'blood_sprayFromBone',
  0x11: 'particle_newSpriteEmitter',
  0x1a: 'particle_fireTrailProjectile',
  0x1c: 'beam_spawnBoneTracer',
  0x1f: 'particle_attachOwnerEmitter',
  0x20: 'effect_spawnQuadEffect',
  0x21: 'blood_startShortTrail',
  0x22: 'func_1516F1C0',
  0x23: 'func_1516F2F8',
  0x24: 'particle_throwSplashes',
  0x27: 'particle_spawnDroplets',
  0x28: 'effect_spawnObjectRectangleParticles',
  0x29: 'effect_spawnLevelModelBurst',
  0x2b: 'particle_spawnModelBurstWithBillboard',
  0x2f: 'particle_spawnFireImpEmitter',
  0x31: 'beam_spawnBoneQuad',
  0x32: 'beam_spawnLinkedQuad',
  0x33: 'trail_launchMotionTrail',
  0x35: 'effect_startPuffJets',
  0x36: 'trail_startMatrixTrail',
  0x39: 'particle_startSteamTrail',
  0x3a: 'particle_throwSplashes',
  0x40: 'particle_startSparkEmitter',
  0x47: 'particle_startObjDustEmitter',
  0x48: 'blood_spawnSplat',
  0x4c: 'particle_startActorEmitter',
  0x4d: 'blood_spawnDebris',
  0x4e: 'blood_spawnDebris',
  0x4f: 'particle_spawnSplashSprayAtAngles',
  0x50: 'effect_attachBone8SegmentStrip',
  0x51: 'effect_attachDriftEmitter',
  0x52: 'blood_scatterDecals',
  0x53: 'blood_spawnTrail',
  0x5b: 'beam_spawnWavyBeam',
  0x5d: 'particle_attachBoneSideEmitter',
  0x5e: 'effect_startJointEmitterTask',
  0x6e: 'particle_startAnchorEmitter',
};

/** Command 0x1B with unk4 0, by unk6. */
export const EMITTER_PRESETS: Record<number, string> = {
  0: 'particle_spawnEmitterFollowingPos',
  1: 'prop_startMirroredEmitters',
  2: 'func_1516F548',
  3: 'particle_startColorEmitter',
  4: 'particle_startColorEmitter',
};

/** Command 0x65, by unk5: the sub-commands that spawn an effect in the world (the text boxes, screen effects,
 *  lights, messages and rumble are left out). */
export const TIMED_EFFECT_SPAWNS: Record<number, string> = {
  1: 'particle_startSegmentEmitter',
  2: 'particle_startSegmentEmitter',
  3: 'particle_startMatrixSegmentEmitter',
  4: 'particle_startMatrixSegmentEmitter',
  5: 'particle_startPointPairEmitter',
  8: 'beam_spawnEmitterPreset',
  9: 'particle_newDripEmitter',
  10: 'effect_spawnPuffFollower',
  12: 'beam_spawnBoneSparks',
  13: 'cutscene_spawnTrackEffect',
  15: 'effect_spawnPulseEffect',
  16: 'beam_spawnBoneBloodStrip',
  20: 'particle_startObjDustEmitter',
  22: 'cutscene_spawnTrackParticle',
  24: 'blood_spawnGrowingParticle',
  25: 'effect_startFollowingHoming',
};

/** Command 0x5F, by unk4: the cases that spawn an effect in the world (17 is a rumble, 11 and 13 sight commands). */
export const HIT_EFFECT_SPAWNS: Record<number, string> = {
  0: 'effect_emitGroundCircle',
  2: 'weapon_spawnImpactBurst',
  3: 'effect_spawnStatPickup',
  4: 'trail_breakApart',
  5: 'weapon_fireJointShot',
  6: 'particle_spawnObjEffects',
  7: 'effect_spawnScorchExplosion',
  8: 'particle_spawnBlast',
  9: 'blood_spawnHitEffects',
  10: 'weapon_spawnImpactBurst',
  12: 'beam_spawnBoundsImpact',
  14: 'cutscene_spawnDebrisBurst',
  15: 'beam_spawnBoundsBolt',
  16: 'beam_spawnMuzzleBurst',
  18: 'particle_spawnFlash',
  19: 'particle_spawnFlash',
  20: 'effect_spawnModelBurst',
  21: 'blood_spawnFatalHit',
  22: 'particle_spawnBoneModelBurst',
};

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

/** The spawn function an event calls, or undefined when it spawns no effect. */
export function effectSpawn(e: Pick<TimelineEvent, 'type' | 'value' | 'a4' | 'a5' | 'a6' | 'marker'>): string | undefined {
  if (e.type !== 5 || e.marker) return undefined;
  if (e.value === 0x65) return e.a4 === 0 ? TIMED_EFFECT_SPAWNS[e.a5] : undefined; // unk4 1 ends the span
  if (e.value === 0x5f) return HIT_EFFECT_SPAWNS[e.a4];
  if (e.value === 0x1b) return e.a4 === 0 ? EMITTER_PRESETS[e.a6] : undefined;
  return EFFECT_COMMANDS[e.value];
}

/** Every effect-spawning event of a scene, in time order (then track, then list order). */
export function stageEffects(file: SeqFile, timeline: CutsceneTimeline): StageEffect[] {
  const out: (StageEffect & { index: number })[] = [];
  for (const t of timeline.tracks)
    for (const e of t.events) {
      const spawn = effectSpawn(e);
      if (!spawn) continue;
      const info = file.infos[t.index];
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
  out.sort((a, b) => a.time - b.time || a.track - b.track || a.index - b.index);
  return out.map(({ index: _index, ...rest }) => rest);
}
