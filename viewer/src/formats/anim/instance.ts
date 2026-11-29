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
 * runs of US ids (inclusive) and the delta to the version's id, or null where the version has no such model. A US id
 * in no run has no known counterpart in that version. US and EU are the identity.
 *
 * ROM evidence (test/anim.test.ts checks that every 0A pair's model has the bone count of the set's clips; the runs
 * without a pair were found by a byte-identical file, or one of the same size and leading section table, near the
 * running delta):
 *  - debug: US 0x00-0x81 are the same ids. One model fewer before 0x82 (US 0x82 has no counterpart): US 0x83-0x88,
 *    0x8A-0x9E, 0xA0-0xCA and 0xCC-0xE4 are debug id - 1 (0xB9, 0x1688 bytes, is debug 0xB8; 0x89 and 0x9F changed and
 *    are paired by bone count), US 0xE6-0x151 and 0x153-0x1E2 are debug id - 2.
 *  - ECTS (prototype only): US 0x96-0x9B have the same size and section table as ECTS 0x8F-0x94, US 0x9D-0x9E as
 *    0x95-0x96, US 0xA1-0xA2 as 0x98-0x99, US 0xA4 as 0x9A and US 0xA6-0xAC as 0x9B-0xA1. US 0x9C, 0x9F, 0xA3 and 0xA5
 *    have no counterpart. For 0x83-0x95 (changed files) -7 is the only shift under which all 17 sets there get a model
 *    of their clips' bone count; US 0xA0 (4 bones) is ECTS 0x97 (4 bones, the same section sizes). US 0xA6-0xAC are
 *    ECTS 0x9B-0xA1 and US 0xAD-0xBB are ECTS 0xA7-0xB5 (same sizes and sections; 0xB9, 0x1688 bytes, is ECTS 0xB3).
 *    Below 0x83: US 0x00-0x06 (+0), 0x0B-0x1C (-4), 0x1D-0x23 (-1), 0x24-0x2A and 0x2D-0x38 (+2), 0x3A-0x3E and
 *    0x40-0x50 (+1), 0x51-0x56 (+2), 0x57-0x5D, 0x5F-0x6D and 0x70-0x76 (+4); the attachment models the runtime names
 *    (US 0x13, 0x19, 0x31, 0x50, 0x8D, 0x99) have the same size there. US 0x38 and 0x39 are two 424-byte files with
 *    the same header; ECTS has one (0x3A), 4 bytes from US 0x38 and 36 from 0x39, so US 0x39 has no counterpart.
 *    Above 0xBB (no 0A pair there): each US file was paired with the ECTS file of the same unpacked size and the same
 *    first 0x20 bytes (the ModelAsset header), keeping both ids increasing (the longest such chain over the whole bank;
 *    it gives the same id as the runs above for all 157 US ids where both exist, and 17 of the new 199 pairs are
 *    byte-identical). US 0xBC-0xBD, 0xC6, 0xCB, 0xD5, 0xE4-0x10C, 0x130-0x131, 0x152, 0x157, 0x15C, 0x1A1-0x1A9, 0x1B1
 *    and 0x1C0-0x1E2 have no such file (ECTS has 422 bank 09 files, US 483); 61 ECTS ids have no US id.
 */
const BANK09_IDS: Partial<Record<VersionId, [number, number, number | null][]>> = {
  debug: [
    [0x00, 0x81, 0],
    [0x82, 0x82, null],
    [0x83, 0xca, -1],
    [0xcc, 0xe4, -1],
    [0xe6, 0x151, -2],
    [0x153, 0x1e2, -2],
  ],
  ects: [
    [0x00, 0x06, 0],
    [0x0b, 0x1c, -4],
    [0x1d, 0x23, -1],
    [0x24, 0x2a, 2],
    [0x2d, 0x38, 2],
    [0x3a, 0x3e, 1],
    [0x40, 0x50, 1],
    [0x51, 0x56, 2],
    [0x57, 0x5d, 4],
    [0x5f, 0x6d, 4],
    [0x70, 0x76, 4],
    [0x83, 0x9b, -7],
    [0x9c, 0x9c, null],
    [0x9d, 0x9e, -8],
    [0x9f, 0x9f, null],
    [0xa0, 0xa2, -9],
    [0xa3, 0xa3, null],
    [0xa4, 0xa4, -10],
    [0xa5, 0xa5, null],
    [0xa6, 0xac, -11],
    [0xad, 0xbb, -6],
    [0xbe, 0xc5, -8],
    [0xc7, 0xc8, -8],
    [0xc9, 0xca, -7],
    [0xcc, 0xd4, -6],
    [0xd6, 0xe3, -7],
    [0x10d, 0x12e, -46],
    [0x12f, 0x12f, -45],
    [0x132, 0x151, -45],
    [0x153, 0x156, -45],
    [0x158, 0x15b, -45],
    [0x15d, 0x1a0, -46],
    [0x1aa, 0x1b0, -55],
    [0x1b2, 0x1bf, -56],
  ],
};

/** This ROM's bank 09 id for US model `m`, or undefined when the version has no such model or none is known. */
export function bank09Id(ex: Explorer, m: number): number | undefined {
  const runs = BANK09_IDS[ex.version.id];
  if (!runs) return m;
  for (const [lo, hi, d] of runs) if (m >= lo && m <= hi) return d === null ? undefined : m + d;
  return undefined;
}

/** The US id of this ROM's bank 09 model `id` (the inverse of bank09Id), or undefined when none is known. */
export function usBank09Id(ex: Explorer, id: number): number | undefined {
  const runs = BANK09_IDS[ex.version.id];
  if (!runs) return id;
  for (const [lo, hi, d] of runs) if (d !== null && id - d >= lo && id - d <= hi) return id - d;
  return undefined;
}

/** bank09Id for the models of INSTANCE_MODELS. */
export const instanceModelId = bank09Id;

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
