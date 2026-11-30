// Bank 0x0D: textured sky data, one file per sky texture set (LevelHeader.skyTextureSet). A level with
// LevelHeader.skyMode 4 (env_drawSkybox) loads file skyTextureSet into gSkyData
// (src/game/Collision/MapBackground/mapbackground.c:collision_initMapBackground, src/game/Env/Sky/sky.c:env_setSky).
//
// The sky is a cube of faces 360x360, each cut into 60x30 tiles: 6 columns x 12 rows (env_drawSkybox passes
// tileW 60, tileH 30 to env_drawSkyFace). Face f of set s draws texture gSkyTextureSets[s][f] + col * 12 + row;
// the bottom face (5, drawn only in LEVEL_W1_BARN_OUTSIDE) reuses face 0's textures and format bytes of the same set
// (texSet = i == 5 ? 0 : i is a face index). The file holds one byte per tile, the tile's texture format:
//   gSkyData[col * 12 + row + face * 72]  for faces 0..4 (360 bytes)
// Format 0 is CI8 (palette at +0x800, 256 colours), format 1 CI4 (palette at +0x400, 16 colours): gSkyFormatSizes,
// gSkyFormatPalOffsets, gSkyFormatTlutCounts and gSkyFormatTiles in src/game/Env/Sky/sky.c.
// One run-time override: with gSkyReplaceTiles set (task done bit 0x14 & 1 at load, or seq event 0x7F), sky texture set 1
// face 2 draws texture AssetSym_1673 + col * 3 + row - 10 for rows 4-6 of columns 2-3 instead (env_drawSkyFace).
// AssetSym_1673 is an asset id symbol (include/assetids.h), 0x1673 in US (conker/assetsyms.us.txt).

import { newParts, type Parts } from './structs.ts';
import type { LevelDataTables } from './datatables.ts';

export const SKY_COLS = 6;
export const SKY_ROWS = 12;
export const SKY_FACES = 5;
export const SKY_TILE_W = 60;
export const SKY_TILE_H = 30;

/**
 * gSkyFaces (src/game/Env/Sky/sky.c, struct SkyFace {width, height, x0, y0, z0, x1, y1, z1}): two opposite corners;
 * the axis whose coordinates match is the face's plane. env_drawSkybox draws faces 0-4 (and 5 only in
 * LEVEL_W1_BARN_OUTSIDE); face 5 uses face 0's textures (texList[0]) and format bytes of the same set
 * (texSet = i == 5 ? 0 : i is a face index, not a set).
 */
export const SKY_FACE_GEOMETRY = [
  { plane: 'z = -180', x0: -180, y0: 180, z0: -180, x1: 180, y1: -180, z1: -180 },
  { plane: 'x = -180', x0: -180, y0: 180, z0: -180, x1: -180, y1: -180, z1: 180 },
  { plane: 'z = 180', x0: -180, y0: 180, z0: 180, x1: 180, y1: -180, z1: 180 },
  { plane: 'x = 180', x0: 180, y0: 180, z0: -180, x1: 180, y1: -180, z1: 180 },
  { plane: 'y = 180 (top)', x0: -180, y0: 180, z0: 180, x1: 180, y1: 180, z1: -180 },
  { plane: 'y = -180 (bottom)', x0: -180, y0: -180, z0: 180, x1: 180, y1: -180, z1: -180 },
];

/** gSkyFormat* (src/game/Env/Sky/sky.c), per tile format. */
export const SKY_FORMATS = [
  { name: 'CI8', paletteOffset: 0x800, colours: 256, renderTile: 0 },
  { name: 'CI4', paletteOffset: 0x400, colours: 16, renderTile: 1 },
];

export interface SkyTile {
  face: number;
  col: number;
  row: number;
  format: number;
  formatName: string;
  /** Texture pool id (tex/N), when gSkyTextureSets is known for this ROM. */
  texture: number | null;
}

export interface SkyData {
  set: number;
  /** gSkyTextureSets[set]: the first texture of faces 0..4. */
  firstTextures: number[] | null;
  /** faces[face][col][row]. */
  faces: SkyTile[][][];
}

// src: src/game/Env/Sky/sky.c:env_drawSkyFace (format byte), env_drawSkybox (faces, tile size, texList[texSet])
export function readSkyData(b: Uint8Array, set: number, tables: LevelDataTables, p: Parts = newParts()): SkyData {
  const need = SKY_FACES * SKY_COLS * SKY_ROWS;
  if (b.length < need) throw new Error(`sky data is ${b.length} bytes, expected ${need}`);
  if (b.length > need) p.warnings.push(`sky data has ${b.length - need} extra bytes`);
  const first = tables.skyTextureSets?.[set] ?? null;
  const faces: SkyTile[][][] = [];
  for (let face = 0; face < SKY_FACES; face++) {
    const cols: SkyTile[][] = [];
    for (let col = 0; col < SKY_COLS; col++) {
      const rows: SkyTile[] = [];
      for (let row = 0; row < SKY_ROWS; row++) {
        const format = b[col * SKY_ROWS + row + face * SKY_COLS * SKY_ROWS];
        if (format > 1) p.warnings.push(`face ${face} tile ${col},${row}: format ${format}`);
        rows.push({
          face,
          col,
          row,
          format,
          formatName: SKY_FORMATS[format]?.name ?? `unknown (${format})`,
          texture: first ? first[face] + col * SKY_ROWS + row : null,
        });
      }
      cols.push(rows);
    }
    faces.push(cols);
  }
  p.covered.push({ start: 0, end: need });
  return { set, firstTextures: first, faces };
}
