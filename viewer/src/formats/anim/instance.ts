// Bank 0A: the animation sets of AnimInstance models (attachments, effect models, HUD models). anim_play starts clip
// `anim` of set `bank` as [0x0A][bank][anim * 2] (header) and [anim * 2 + 1] (frames); the bones come from the
// attachment model (bank 09) that anim_createInstance loads with it. The ROM does not say which model goes with
// which set: the C passes them in pairs. This table lists the pairs the C gives.
//
// src: src/game/Anim/AnimInstance/animinstance.c:anim_play, anim_createInstance
// src: src/game/Actor/ActorMotion/actormotion.c:actor_startAnimState (kind 10, assetId = anim * 2)

import type { Explorer } from '../../core/explorer.ts';
import type { VersionId } from '../../core/versions.ts';

/**
 * The model ids of the C are US ids; the prototypes number bank 09 differently. Per version: [first, last, delta]
 * runs of US ids (inclusive) and the delta to the version's id, or null where the version has no such model. Only the
 * range INSTANCE_MODELS names (0x83-0xA5) is listed; US and EU are the identity.
 *
 * ROM evidence (test/anim.test.ts checks that every pair's model has the bone count of the set's clips):
 *  - debug: one model fewer before 0x82 (US 0x82 has no counterpart): US 0x83-0x88 and 0x8A-0x9E, 0xA0-0xCA are
 *    byte-identical (or the same size and section table) to debug id - 1.
 *  - ECTS (prototype only): US 0x96-0x9B have the same size and section table as ECTS 0x8F-0x94, US 0x9D-0x9E as
 *    0x95-0x96, US 0xA1-0xA2 as 0x98-0x99, US 0xA4 as 0x9A and US 0xA6-0xAC as 0x9B-0xA1. US 0x9C, 0x9F, 0xA3 and 0xA5
 *    have no counterpart. For 0x83-0x95 (changed files) -7 is the only shift under which all 17 sets there get a model
 *    of their clips' bone count; US 0xA0 (4 bones) is ECTS 0x97 (4 bones, the same section sizes).
 */
const BANK09_IDS: Partial<Record<VersionId, [number, number, number | null][]>> = {
  debug: [[0x83, 0xa5, -1]],
  ects: [
    [0x83, 0x9b, -7],
    [0x9c, 0x9c, null],
    [0x9d, 0x9e, -8],
    [0x9f, 0x9f, null],
    [0xa0, 0xa2, -9],
    [0xa3, 0xa3, null],
    [0xa4, 0xa4, -10],
    [0xa5, 0xa5, null],
  ],
};

/** This ROM's bank 09 id for US model `m` of INSTANCE_MODELS, or undefined when the version has no such model. */
export function instanceModelId(ex: Explorer, m: number): number | undefined {
  for (const [lo, hi, d] of BANK09_IDS[ex.version.id] ?? []) if (m >= lo && m <= hi) return d === null ? undefined : m + d;
  return m;
}

/** The bank 09 models of set `set` in this ROM's numbering (the ones the version has). */
export function instanceModels(ex: Explorer, set: number): number[] | undefined {
  const k = INSTANCE_MODELS[set];
  if (!k) return undefined;
  const out = k.models.map((m) => instanceModelId(ex, m)).filter((m): m is number => m !== undefined);
  return out.length ? out : undefined;
}

/** Animation set -> the bank 09 models that the C creates with it, and where. */
export const INSTANCE_MODELS: Record<number, { models: number[]; src: string }> = {
  0: { models: [0x83], src: 'src/game/Collision/PartSets/partsets.c (PartDef type 2, unk6 = set)' },
  1: { models: [0x84], src: 'src/game/Collision/PartSets/partsets.c' },
  2: { models: [0x85], src: 'src/game/Collision/PartSets/partsets.c' },
  4: { models: [0x87], src: 'src/game/Collision/PartSets/partsets.c' },
  5: { models: [0x88, 0x98], src: 'src/game/Collision/PartSets/partsets.c' },
  6: { models: [0x8e], src: 'src/game/Collision/PartSets/partsets.c' },
  7: { models: [0x8d], src: 'src/game/Collision/PartSets/partsets.c' },
  8: { models: [0xa2, 0xa3], src: 'src/game/Effects/StatCounter/statcounter.c, src/game/Hud/HudOverlay/hudoverlay.c:hud_loadModel(0xA2, 8)' },
  9: { models: [0x89], src: 'src/game/Collision/PartSets/partsets.c' },
  11: { models: [0x8b], src: 'src/game/Collision/PartSets/partsets.c' },
  12: { models: [0x8c], src: 'src/game/Collision/PartSets/partsets.c' },
  13: { models: [0x8f], src: 'src/game/Collision/PartSets/partsets.c' },
  14: { models: [0x90], src: 'src/game/Collision/PartSets/partsets.c' },
  15: { models: [0x91], src: 'src/game/Collision/PartSets/partsets.c' },
  16: { models: [0x92, 0x93, 0x94], src: 'src/game/Collision/PartSets/partsets.c' },
  17: { models: [0x95], src: 'src/game/Collision/PartSets/partsets.c' },
  19: { models: [0xa0], src: 'src/game/Particle/SegmentBurst/segmentburst.c' },
  20: { models: [0x97], src: 'src/game/Collision/PartSets/partsets.c' },
  22: { models: [0x99], src: 'src/game/Collision/PartSets/partsets.c' },
  23: { models: [0xa5, 0xa4], src: 'src/game/Text/AmountText/amounttext.c, src/game/Effects/DelayedBurst/delayedburst.c, hudoverlay.c:hud_loadModel(0xA4, 0x17)' },
  24: { models: [0x9a], src: 'src/game/Collision/PartSets/partsets.c' },
  25: { models: [0x9b, 0x9c], src: 'src/game/Collision/PartSets/partsets.c' },
  26: { models: [0x9d], src: 'src/game/Collision/PartSets/partsets.c' },
  27: { models: [0x9e], src: 'src/game/Collision/PartSets/partsets.c' },
  28: { models: [0x9f], src: 'src/game/Collision/PartSets/partsets.c' },
};
