// 2D screen sprites (Sprite2D effects) drawn by sprite_drawImage: a width x height image cut into tiles of
// its TextureDesc's size, one texture id per tile. The TextureDescs are in texturetables.c and are read from
// the ROM (relative to the unit's first word, src/runtime/tables.ts); the image sizes, flags and frames are
// code constants of the sites that create the sprites, copied here with their source.
//
// src: src/game/Sprite/SpriteDraw/spritedraw.c:sprite_drawImage - cols = ceil(width / tileW), rows = ceil(height
//      / tileH); with draw flag 1 (Sprite2DParams.flags & 0x10, sprite2d.c:sprite_drawSprite2D) tileW and tileH are
//      the desc size - 2 and each loaded tile is 2 texels larger. Tile (column i, row j) of frame f is texture
//      desc->addr + f * cols * rows + i * rows + j. The last column is width - (cols - 1) * tileW wide, the first
//      row of each column height - (rows - 1) * tileH high, the others the desc's height.
// src: spritedraw.c:sprite_loadTexture - one dxt = 0 G_LOADBLOCK of w * h texels; the render tile's line is
//      (bytes per texel * w + 7) >> 3 words, so a tile's rows are stored a whole number of words apart.

import type { Explorer } from '../../core/explorer.ts';
import { readGameTables, TEXTURE_TABLES_US } from '../../runtime/tables.ts';

export interface SpriteTile {
  id: number;
  fmt: number;
  siz: number;
  /** The tile as loaded: width and height in texels. */
  w: number;
  h: number;
  src: string;
}

export interface SpriteSite {
  /** US address of the TextureDesc in texturetables.c. */
  desc: number;
  name: string;
  width: number;
  height: number;
  /** Draw flag 1: the 1-texel border (Sprite2DParams.flags & 0x10). */
  border: boolean;
  /** Animation frames drawn (Sprite2DParams.frame >> 8). */
  frames: number[];
  src: string;
}

export const SPRITE2D_SITES: SpriteSite[] = [
  // src: src/game/Sprite/FadeSprite/fadesprite.c:sprite_showFadeSprite - D_800917EC (a HudSprite read as a TextureDesc), 64 x 32
  { desc: 0x800917ec, name: 'D_800917EC', width: 64, height: 32, border: false, frames: [0], src: 'fadesprite.c:sprite_showFadeSprite' },
  // src: src/game/Beam/ModelBeam/modelbeam.c:beam_showFadeSprite - style 0: D_800917F8 160 x 192, flags 0x20
  { desc: 0x800917f8, name: 'D_800917F8', width: 160, height: 192, border: false, frames: [0], src: 'modelbeam.c:beam_showFadeSprite (style 0)' },
  // style 1: D_80091930, else D_8009193C: 270 x 124; style 2: D_80091948 240 x 186; flags 0x10
  { desc: 0x80091930, name: 'D_80091930', width: 270, height: 124, border: true, frames: [0], src: 'modelbeam.c:beam_showFadeSprite (style 1)' },
  { desc: 0x8009193c, name: 'D_8009193C', width: 270, height: 124, border: true, frames: [0], src: 'modelbeam.c:beam_showFadeSprite (styles 3 and up)' },
  { desc: 0x80091948, name: 'D_80091948', width: 240, height: 186, border: true, frames: [0], src: 'modelbeam.c:beam_showFadeSprite (style 2)' },
  // src: src/game/Sprite/SpriteRoutines/spriteroutines.c:func_150B7484 (88 x 88, frame 0), func_150B7560 (88 x 88, 15 frames)
  { desc: 0x800918dc, name: 'D_800918DC', width: 88, height: 88, border: false, frames: Array.from({ length: 15 }, (_, i) => i), src: 'spriteroutines.c:func_150B7484, func_150B7560' },
  // src: spriteroutines.c:sprite_spawnGrowing, func_150B77A8, func_150B791C - D_800918E8 88 x 64
  { desc: 0x800918e8, name: 'D_800918E8', width: 88, height: 64, border: false, frames: [0], src: 'spriteroutines.c:sprite_spawnGrowing, func_150B77A8, func_150B791C' },
  // src: spriteroutines.c:func_150B77A8 - D_800918F4 64 x 64 (flags 3: tile 1 is D_80091900, no border)
  { desc: 0x800918f4, name: 'D_800918F4', width: 64, height: 64, border: false, frames: [0], src: 'spriteroutines.c:func_150B77A8' },
  // src: spriteroutines.c:func_150B791C - D_8009190C 64 x 16, frames 0, 1, 2 (three sprites)
  { desc: 0x8009190c, name: 'D_8009190C', width: 64, height: 16, border: false, frames: [0, 1, 2], src: 'spriteroutines.c:func_150B791C' },
  // src: spriteroutines.c:sprite_updateFrameScroll - D_80091918 128 x 16
  { desc: 0x80091918, name: 'D_80091918', width: 128, height: 16, border: false, frames: [0], src: 'spriteroutines.c:sprite_updateFrameScroll' },
  // src: spriteroutines.c:sprite_spawnConverging - D_80091924 16 x 16, frames 0 and 1
  { desc: 0x80091924, name: 'D_80091924', width: 16, height: 16, border: false, frames: [0, 1], src: 'spriteroutines.c:sprite_spawnConverging' },
];

/** Every tile the 2D sprite sites load, with the texture id and the tile's size. */
export function sprite2dTiles(ex: Explorer): SpriteTile[] {
  const words = readGameTables(ex.game, ex.version).textureWords;
  if (!words) return [];
  const out: SpriteTile[] = [];
  for (const s of SPRITE2D_SITES) {
    const i = (s.desc - TEXTURE_TABLES_US) / 4;
    if (i + 3 > words.length) continue;
    // src: include/structs.h:TextureDesc {u32 addr; u8 frameCount; u8 pad5; u16 width; u16 height; u8 fmt; u8 siz}
    const addr = words[i];
    const dw = words[i + 1] & 0xffff, dh = words[i + 2] >>> 16, fmt = (words[i + 2] >>> 8) & 0xff, siz = words[i + 2] & 0xff;
    if (addr >= 0x10000000 || !dw || !dh || fmt > 4 || siz > 3) continue;
    const b = s.border ? 2 : 0;
    const tileW = dw - b, tileH = dh - b;
    const cols = Math.ceil(s.width / tileW), rows = Math.ceil(s.height / tileH);
    for (const f of s.frames) {
      for (let c = 0; c < cols; c++) {
        const w = (c === cols - 1 ? s.width - (cols - 1) * tileW : tileW) + b;
        for (let r = 0; r < rows; r++) {
          const h = r === 0 ? s.height - (rows - 1) * tileH + b : dh;
          const id = addr + f * cols * rows + c * rows + r;
          out.push({ id, fmt, siz, w, h, src: `${s.src} (${s.name}, ${s.width}x${s.height}: frame ${f}, column ${c}, row ${r})` });
        }
      }
    }
  }
  return out;
}
