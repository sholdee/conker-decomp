// Bank 0A: the animation sets of AnimInstance models (attachments, effect models, HUD models). anim_play starts clip
// `anim` of set `bank` as [0x0A][bank][anim * 2] (header) and [anim * 2 + 1] (frames); the bones come from the
// attachment model (bank 09) that anim_createInstance loads with it. The ROM does not say which model goes with
// which set: the C passes them in pairs. This table lists the pairs the C gives.
//
// src: src/game/Anim/AnimInstance/animinstance.c:anim_play, anim_createInstance
// src: src/game/Actor/ActorMotion/actormotion.c:actor_startAnimState (kind 10, assetId = anim * 2)

import type { Explorer } from '../../core/explorer.ts';
import { attachSkeleton } from './skeleton.ts';

/**
 * The model ids of the C are US ids. The debug prototype's bank 09 has one model fewer before 0x82, so its ids from
 * there on are one lower. The shift is found once per ROM: the one under which every pair's bone counts agree.
 */
const shiftCache = new WeakMap<Explorer, number>();
export function instanceModelShift(ex: Explorer): number {
  const hit = shiftCache.get(ex);
  if (hit !== undefined) return hit;
  let best = 0;
  let bestScore = -1;
  for (const s of [0, -1, -2, 1]) {
    let score = 0;
    for (const [set, { models }] of Object.entries(INSTANCE_MODELS)) {
      const t = ex.node([0x0a, Number(set)]);
      const h = t?.children?.[0];
      if (!h || h.empty) continue;
      const nb = ex.rom[h.rom.start + 1] - 1;
      for (const m of models) if (attachSkeleton(ex, m + s)?.bones.length === nb) score++;
    }
    if (score > bestScore) [best, bestScore] = [s, score];
  }
  shiftCache.set(ex, best);
  return best;
}

/** The bank 09 models of set `set` in this ROM's numbering. */
export function instanceModels(ex: Explorer, set: number): number[] | undefined {
  const k = INSTANCE_MODELS[set];
  if (!k) return undefined;
  const s = instanceModelShift(ex);
  return k.models.map((m) => (m >= 0x82 ? m + s : m));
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
