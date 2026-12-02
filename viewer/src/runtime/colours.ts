// Prim, env and fog colours the draw code sets before a model's display lists. docs/formats/runtime.md.

import type { DlColor } from '../n64/dl.ts';
import { cosBinAngle, type GameTables } from './tables.ts';

export type Rgb = [number, number, number];

/** The level tint: gTintPrimColors / gTintEnvColors of one view. */
export interface Tint {
  prim: Rgb;
  env: Rgb;
}

export const NO_TINT: Tint = { prim: [0, 0, 0], env: [0, 0, 0] };

/**
 * The level tint `frame` game frames after the level started, for tint preset `preset`
 * (LevelHeader.tintPreset). The game draws it only while the camera is under water
 * (Camera.SpecialFlags bit 0, src/game/Camera/camera_camera.c); otherwise the colours stay 0, because
 * env_drawSky clears them every frame (src/game/Env/Sky/sky.c).
 * src: src/game/Level/LevelTints/leveltints.c:level_initTintWaves (phases 0, levels at their targets)
 * src: src/game/Texture/TextureTint/texturetint.c:texture_updateTint (one wave step per frame)
 */
export function levelTint(t: Pick<GameTables, 'tint' | 'cosTable'>, preset: number, frame: number, underwater: boolean): Tint | undefined {
  if (!underwater) return NO_TINT;
  const p = t.tint;
  if (!p) return undefined;
  const row = p.presets[preset];
  if (!row) return undefined;
  const prim: Rgb = [0, 0, 0];
  const env: Rgb = [0, 0, 0];
  for (let i = 0; i < 3; i++) {
    const step = p.steps[row[0]]?.[i] ?? 0;
    const amp = p.amps[row[1]]?.[i] ?? 0;
    const target = p.targets[row[2]]?.[i] ?? 0;
    // The phase is advanced after the colour of the frame is taken; it is 12 bits, read >> 4.
    const phase = (step * frame) & 0xfff;
    const amount = Math.trunc(amp * cosBinAngle(t, phase >> 4)) + target - 127;
    // Added to 0 (u8) and clamped to 127.
    if (amount >= 0) prim[i] = (amount & 0xff) >= 128 ? 127 : amount & 0xff;
    else env[i] = (-amount & 0xff) >= 128 ? 127 : -amount & 0xff;
  }
  return { prim, env };
}

export interface DrawColours {
  prim: DlColor;
  env: DlColor;
  fog: DlColor;
}

/**
 * actor_getDrawColours and the colours actor_emitModel sets for a part: prim = tint with alpha 0,
 * env = tint with the actor's alpha, fog = the actor's fog colour (0 without a fog mode) or, when the
 * level has fog (LevelHeader.fogEnd != 0), the level fog colour; the fog alpha is the distance fade
 * (colour[3], actor_getFogAlpha).
 * src: src/game/Actor/ObjectUpdate/objectupdate.c:actor_getDrawColours, actor_emitModel
 */
export function actorColours(tint: Tint, alpha: number, fogAlpha: number, levelFog?: { on: boolean; colour: Rgb }, actorFog: Rgb = [0, 0, 0]): DrawColours {
  const fog = levelFog?.on ? levelFog.colour : actorFog;
  return {
    prim: { r: tint.prim[0], g: tint.prim[1], b: tint.prim[2], a: 0 },
    env: { r: tint.env[0], g: tint.env[1], b: tint.env[2], a: alpha & 0xff },
    fog: { r: fog[0], g: fog[1], b: fog[2], a: fogAlpha & 0xff },
  };
}

/**
 * World objects: texture_setTintColors(gfx, 255, alpha). The fog colour is not set by the object
 * draw code; the world display list's state stands (fog alpha 255 here: no fade).
 * src: src/game/Gfx/WorldObject/worldobject.c:gfx_drawObject, texturetint.c:texture_setTintColors
 */
export function worldObjectColours(tint: Tint, alpha: number): DrawColours {
  return {
    prim: { r: tint.prim[0], g: tint.prim[1], b: tint.prim[2], a: 0xff },
    env: { r: tint.env[0], g: tint.env[1], b: tint.env[2], a: alpha & 0xff },
    fog: { r: 0, g: 0, b: 0, a: 0xff },
  };
}

/**
 * Level meshes: texture_setTintColors(gfx, 0xFF, 0xFF, view) before the level display lists.
 * src: src/game/View/Projection/projection.c:view_buildWorldDisplayList
 */
export function levelColours(tint: Tint): DrawColours {
  return worldObjectColours(tint, 0xff);
}

/**
 * Attachments: prim alpha 0xF2 is the min level, prim colour alpha 0, env = tint with the
 * attachment's alpha; the fog is the owner's (level fog colour when the owner has a fog override).
 * src: src/game/Attach/Attachment/attachment.c:attach_draw
 */
export function attachmentColours(tint: Tint, alpha: number, fogAlpha = 0xff): DrawColours {
  return actorColours(tint, alpha, fogAlpha);
}
