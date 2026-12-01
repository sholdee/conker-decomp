// The effect texture table gEffectTextures: the `texture` index of every particle descriptor names one of its 207
// TextureDesc entries. docs/formats/runtime.md, "Particles".
//
// src: src/game/Texture/TextureTables/texturetables.c (gEffectTextures[207] and the frame id lists it points to)
// src: src/game/Effects/ObjectList/objectlist.c:gEffectAnimTextures (pointers to TextureDescs of texturetables.c)
// src: include/structs.h:TextureDesc { u32 addr; u8 frameCount; u8 pad5; u16 width; u16 height; u8 fmt; u8 siz; }
// src: src/game/Sprite/SpriteDraw/spritedraw.c:sprite_setSharedTexture (addr below 0x10000000: the id; else
//      ((u32 *)addr)[frame]), reached from mathutil.c:math_gfxLoadTextureFrame -> sprite_loadDescFrameAt

import { US_SYMBOLS } from '../../gen/symbols.us.ts';
import { TEXTURE_TABLES_US, textureWord, type GameTables } from '../tables.ts';
import { EFFECT_ANIM_TEXTURES } from '../../gen/particles.ts';

/** Entries of gEffectTextures. */
export const EFFECT_TEXTURE_COUNT = 207;
/** Bytes of one TextureDesc. */
export const TEXTURE_DESC_SIZE = 12;

export interface EffectTextureDesc {
  index: number;
  /** TextureDesc.addr: a VRAM address (a frame id list) or, below 0x10000000, the asset id itself. 0 names nothing. */
  addr: number;
  frameCount: number;
  /** TextureDesc.pad5 (never read). */
  pad: number;
  width: number;
  height: number;
  /** G_IM_FMT_*; 5 is the colour image followed by a 4-bit tile (sprite_loadDescFrameAt). */
  fmt: number;
  siz: number;
  /** The pool texture id of each frame (math_getTextureFrameId), as this ROM gives it; undefined where none. */
  frames: (number | undefined)[];
}

/**
 * The 207 entries of gEffectTextures in this version, or undefined when its texturetables.c copy has no TextureDescs
 * (the ECTS prototype lays the unit out differently, see core/versions.ts). `dataVram` is the VRAM of `.data`: a
 * frame list address is taken relative to the unit, which has the US layout in US, EU and debug.
 */
export function readEffectTextures(tables: GameTables, dataVram: number | undefined): EffectTextureDesc[] | undefined {
  if (!tables.textureWords || dataVram === undefined || tables.textureTablesAt < 0) return undefined;
  const unitVram = dataVram + tables.textureTablesAt;
  const out: EffectTextureDesc[] = [];
  for (let i = 0; i < EFFECT_TEXTURE_COUNT; i++) out.push(readTextureDesc(tables, unitVram, US_SYMBOLS.gEffectTextures + i * TEXTURE_DESC_SIZE, i)!);
  return out;
}

/**
 * The entries of gEffectAnimTextures (objectlist.c, copied by scripts/gen.ts as the US VRAMs of their texturetables.c
 * TextureDescs): null for a NULL entry. Undefined where the version has no texturetables.c words (ECTS).
 */
export function readEffectAnimTextures(tables: GameTables, dataVram: number | undefined): (EffectTextureDesc | null)[] | undefined {
  if (!tables.textureWords || dataVram === undefined || tables.textureTablesAt < 0) return undefined;
  const unitVram = dataVram + tables.textureTablesAt;
  return EFFECT_ANIM_TEXTURES.map((vram, i) => (vram ? (readTextureDesc(tables, unitVram, vram, i) ?? null) : null));
}

/** The TextureDesc at US VRAM `vram` of the texturetables.c unit (at `unitVram` in this version), as entry `index`. */
function readTextureDesc(tables: GameTables, unitVram: number, vram: number, index: number): EffectTextureDesc | undefined {
  const words = tables.textureWords!;
  const at = (vram - TEXTURE_TABLES_US) / 4;
  if (!Number.isInteger(at) || at < 0 || at + 3 > words.length) return undefined;
  const w0 = words[at];
  const w1 = words[at + 1];
  const w2 = words[at + 2];
  const e: EffectTextureDesc = {
    index,
    addr: w0,
    frameCount: w1 >>> 24,
    pad: (w1 >>> 16) & 0xff,
    width: w1 & 0xffff,
    height: w2 >>> 16,
    fmt: (w2 >>> 8) & 0xff,
    siz: w2 & 0xff,
    frames: [],
  };
  if (w0 !== 0 && w0 < 0x10000000) {
    // An asset id in place of the list (gEffectTextures[55] = { ASSET_0734, ... }): every frame loads it.
    // src: spritedraw.c:sprite_setSharedTexture
    e.frames = Array.from({ length: Math.max(1, e.frameCount) }, () => (w0 < tables.poolCount ? w0 : undefined));
  } else if (w0 !== 0) {
    const us = w0 - unitVram + TEXTURE_TABLES_US;
    for (let k = 0; k < e.frameCount; k++) e.frames.push(textureWord(tables, us + k * 4));
  }
  return e;
}

/** Entries of gTrailTexIds. */
export const TRAIL_TEXTURE_COUNT = 16;

/** gTrailTexture (a Texture: addr, width, height, fmt, siz, frames) with the texture ids of gTrailTexIds. */
export interface TrailTextures {
  width: number;
  height: number;
  fmt: number;
  siz: number;
  /** The pool texture id of each gTrailTexIds entry; undefined where none. */
  ids: (number | undefined)[];
}

/**
 * gTrailTexIds and gTrailTexture (texturetables.c): trail_drawMotionTrail points gTrailTexture.addr at
 * gTrailTexIds[TrailMotion.texture] and loads it with sprite_loadTexture. Undefined where the version has no
 * texturetables.c words (ECTS).
 * src: src/game/Effects/Trail/MotionTrail/motiontrail.c:trail_drawMotionTrail
 */
export function readTrailTextures(tables: GameTables): TrailTextures | undefined {
  const words = tables.textureWords;
  if (!words) return undefined;
  const tex = (US_SYMBOLS.gTrailTexture - TEXTURE_TABLES_US) / 4;
  // struct Texture { u32 addr; u16 width; u16 height; u8 fmt; u8 siz; u8 frames; } (include/structs.h)
  const w1 = words[tex + 1];
  const w2 = words[tex + 2];
  return {
    width: w1 >>> 16,
    height: w1 & 0xffff,
    fmt: w2 >>> 24,
    siz: (w2 >>> 16) & 0xff,
    ids: Array.from({ length: TRAIL_TEXTURE_COUNT }, (_, i) => textureWord(tables, US_SYMBOLS.gTrailTexIds + i * 4)),
  };
}
