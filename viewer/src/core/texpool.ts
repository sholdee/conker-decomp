// The texture pool (game/Texture/TextureLoad/textureload.c: texture_getRomAddress): NUM_TEXTURES rzip
// files packed back to back from compressed_ROM_START, with no table in ROM. Their stored sizes are the
// u16 array gTextureRomSizes in the game's .data (game/Level/LevelModels/levelmodels.c); texture N
// starts at the pool start plus the sum of the sizes before it. A size of 0 means no texture.

import { u16, type Range } from './bytes.ts';
import { dataOffset, type GameCode } from './gamecode.ts';
import type { VersionInfo } from './versions.ts';

export interface PoolTexture {
  index: number;
  rom: Range;
  empty: boolean;
}

export interface TexturePool {
  /** Offset of gTextureRomSizes in .data (for the dev panel). */
  sizesAt: number;
  sizesVram?: number;
  items: PoolTexture[];
  range: Range;
}

/**
 * Finds gTextureRomSizes. Uses the known address when this version has one; otherwise searches .data for
 * `count` u16s (2-aligned) whose sum is exactly the pool length - a table that sums to the exact byte length
 * of a 9 MB region does not occur by chance.
 */
export function locateTextureSizes(g: GameCode, v: VersionInfo): { at: number; vram?: number } {
  const want = v.texturePool.end - v.texturePool.start;
  const known = v.symbols.gTextureRomSizes;
  if (known !== undefined) {
    const at = dataOffset(g, known);
    if (sumU16(g.data!, at, v.texturePool.count) === want) return { at, vram: known };
    throw new Error(`gTextureRomSizes at ${known.toString(16)} does not sum to the pool length`);
  }
  if (!g.data) throw new Error('game .data unavailable');
  const d = g.data;
  const n = v.texturePool.count;
  if (d.length < n * 2) throw new Error('game .data too small for gTextureRomSizes');
  let sum = sumU16(d, 0, n);
  for (let at = 0; at + n * 2 <= d.length; at += 2) {
    if (at > 0) sum += u16(d, at + (n - 1) * 2) - u16(d, at - 2);
    if (sum === want) return { at, vram: g.dataVram !== undefined ? g.dataVram + at : undefined };
  }
  throw new Error('gTextureRomSizes not found in .data');
}

function sumU16(d: Uint8Array, at: number, n: number): number {
  let s = 0;
  for (let i = 0; i < n; i++) s += u16(d, at + i * 2);
  return s;
}

export function readTexturePool(g: GameCode, v: VersionInfo): TexturePool {
  const { at, vram } = locateTextureSizes(g, v);
  const items: PoolTexture[] = [];
  let addr = v.texturePool.start;
  for (let i = 0; i < v.texturePool.count; i++) {
    const size = u16(g.data!, at + i * 2);
    items.push({ index: i, rom: { start: addr, end: addr + size }, empty: size === 0 });
    addr += size;
  }
  return { sizesAt: at, sizesVram: vram, items, range: { start: v.texturePool.start, end: addr } };
}
