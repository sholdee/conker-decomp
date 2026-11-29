// Where a character looks: the head turn moves the eye textures through the tile sizes of tiles 4
// and 5. docs/formats/runtime.md.
//
// src: src/game/Aim/AimUpdate/aimupdate.c:aim_turnHead (the target headYaw/headPitch)
// src: src/game/Actor/ObjectUpdate/objectupdate.c:actor_setTextureScroll (the tile sizes)

import { CHARACTER_TYPE } from '../gen/names.ts';

const model = (name: string): number => {
  for (const [k, v] of Object.entries(CHARACTER_TYPE)) if (v === name) return Number(k);
  return -1;
};

/** ModelDef.headYaw[2] and headPitch[2] (s8): the head turn range. */
export interface HeadLimits {
  headYaw: [number, number];
  headPitch: [number, number];
}

/** Actor.headYaw[2] and headPitch[2] (s16). */
export interface HeadTurn {
  headYaw: [number, number];
  headPitch: [number, number];
}

/**
 * The head turn aim_turnHead moves towards for a look of `yaw` degrees (clamped to -45..45) and
 * `pitch` degrees (-15..30), the same for both head parts (its `mirror` case).
 */
export function headTurn(def: HeadLimits, yaw: number, pitch: number): HeadTurn {
  const y = Math.max(-45, Math.min(45, yaw));
  const p = Math.max(-15, Math.min(30, pitch));
  const trunc = (x: number) => Math.trunc(x);
  const yaw0 = y >= 0 ? (def.headYaw[1] * y) / 45 : (def.headYaw[0] * y) / -45;
  const yaw1 = -(y >= 0 ? (def.headYaw[0] * y) / 45 : (def.headYaw[1] * y) / -45);
  const pitchV = p >= 0 ? (def.headPitch[0] * p) / 30 : (def.headPitch[1] * p) / -15;
  return { headYaw: [trunc(yaw1), trunc(yaw0)], headPitch: [trunc(pitchV), trunc(pitchV)] };
}

/** The texture table entry whose size actor_setTextureScroll uses as the tile size. */
export function lookTextureIndex(modelId: number): number | undefined {
  const name = CHARACTER_TYPE[modelId];
  // Bombs scroll a progress texture instead (particle_setProgressTextureScroll).
  if (name === 'MODEL_BOMB' || name === 'MODEL_BOMB_SILVER') return undefined;
  if (modelId === model('MODEL_CONKER')) return 14;
  if (modelId === model('MODEL_CONKER_MATRIX_OUTFIT')) return 7;
  if (modelId === model('MODEL_TANK')) return 4;
  if (/^MODEL_CONKER_LOD[1-4]$/.test(name ?? '')) return 5;
  return 0;
}

export interface TileSize {
  uls: number;
  ult: number;
  lrs: number;
  lrt: number;
}

/**
 * actor_setTextureScroll: tile 5 - i gets uls = headYaw[i] + 2, ult = headPitch[i] + 2 (10.2 fixed
 * point, u16) and the size of texture table entry `lookTextureIndex`.
 */
export function eyeTileSizes(texture: { width: number; height: number }, turn: HeadTurn): Record<number, TileSize> {
  const out: Record<number, TileSize> = {};
  for (const i of [0, 1]) {
    out[5 - i] = {
      uls: (turn.headYaw[i] + 2) & 0xfff,
      ult: (turn.headPitch[i] + 2) & 0xfff,
      lrs: (texture.width * 4 - 2) & 0xfff,
      lrt: (texture.height * 4 - 2) & 0xfff,
    };
  }
  return out;
}
