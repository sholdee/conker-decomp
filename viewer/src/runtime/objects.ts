// Textures world objects bind through texture_addBinding (segment 4, its palette on 5): the texture
// animations of prop_animateTexture. docs/formats/runtime.md.
//
// src: src/game/Prop/TextureAnim/textureanim.c:prop_animateTexture (gTexAnims, generated into src/gen/levelscroll.ts)

import { TEX_ANIMS, type TexAnimRow } from '../gen/levelscroll.ts';

/**
 * The animation prop_animateTexture runs for object `model` (a level model index; bank 4 models carry
 * 0x8000 in WorldObject.modelId and the table's kinds get it too) in level `levelId`: the first row of
 * the level whose kind is 255 or the model.
 */
export function findTexAnim(levelId: number, model: number): TexAnimRow | undefined {
  for (const r of TEX_ANIMS) {
    if (r.levelId !== -1 && r.levelId !== levelId) continue;
    if (r.kind === 0xff || r.kind === model) return r;
  }
  return undefined;
}

/** WorldObject.touch animState: direction << 16 | tick (0 at spawn). */
export interface TexAnimState {
  tick: number;
  direction: number;
}

/** One prop_animateTexture call: the new state and the index of the frame it binds. */
export function stepTexAnim(a: TexAnimRow, s: TexAnimState): { state: TexAnimState; frame: number } {
  let direction = s.direction || 1;
  let tick = s.tick + direction;
  const end = a.frameCount * a.ticksPerFrame;
  if (a.pingPong) {
    if (tick < 0) {
      direction = 1;
      tick = a.ticksPerFrame;
    } else if (tick >= end) {
      direction = -1;
      tick = (a.frameCount - 1) * a.ticksPerFrame;
    }
  } else if (tick >= end) {
    tick -= end;
    direction = 1;
  }
  return { state: { tick, direction }, frame: Math.trunc(tick / a.ticksPerFrame) };
}
