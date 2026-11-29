// Texture scrolling: the TexScroll records the level setup routines register, which rewrite the
// G_SETTILESIZE after a texture's G_SETTIMG every frame. docs/formats/runtime.md.
//
// src: src/game/Effects/CharacterFlameThrower/characterflamethrower.c (flamethrower_newTexScroll,
//      flamethrower_updateTexScrolls, flamethrower_findTileSizeCmd, flamethrower_addTexScroll)

/** A tile size in 10.2 fixed point (the G_SETTILESIZE fields). */
export interface TileRect {
  uls: number;
  ult: number;
  lrs: number;
  lrt: number;
}

/** src: include/conker/flamethrower.h:TexScroll (the fields the update reads) */
export interface TexScroll {
  /** (lrs + 2, lrt + 2) of the registered G_SETTILESIZE, doubled when `doubled`. */
  width: number;
  height: number;
  /** Position in 1/8 of a 10.2 unit (uls << 3 at the start). */
  scrollS: number;
  scrollT: number;
  speedS: number;
  speedT: number;
}

/** flamethrower_newTexScroll for the G_SETTILESIZE `tile` (and the speeds addTexScroll sets). */
export function newTexScroll(tile: TileRect, doubled: boolean, speedS: number, speedT: number): TexScroll {
  let width = tile.lrs + 2;
  let height = tile.lrt + 2;
  if (doubled) {
    width <<= 1;
    height <<= 1;
  }
  return { width, height, scrollS: tile.uls << 3, scrollT: tile.ult << 3, speedS, speedT };
}

/** The (uls, ult) flamethrower_updateTexScrolls writes for the state `s` (mip level `level` halves it). */
export function texScrollTile(s: TexScroll, level = 0): { uls: number; ult: number } {
  let uls = Math.trunc(s.scrollS / 8) + 2;
  let ult = Math.trunc(s.scrollT / 8) + 2;
  if (uls >= s.width) uls -= s.width;
  if (ult >= s.height) ult -= s.height;
  for (let i = 0; i < level; i++) {
    uls = Math.trunc(uls / 2);
    ult = Math.trunc(ult / 2);
  }
  return { uls: uls & 0xfff, ult: ult & 0xfff };
}

const wrap = (x: number, w: number) => (w > 0 ? ((x % w) + w) % w : x);

/**
 * The state after `frames` game frames of `frameTicks` ticks (not paused). The game wraps the
 * position once per frame; for speeds below one period per frame that is the same as a modulo.
 */
export function texScrollAfter(s: TexScroll, frames: number, frameTicks = 2): TexScroll {
  if (frames <= 0) return s;
  return {
    ...s,
    scrollS: wrap(s.scrollS + s.speedS * frameTicks * frames, s.width * 8),
    scrollT: wrap(s.scrollT + s.speedT * frameTicks * frames, s.height * 8),
  };
}

/**
 * The texel offset of a scrolled tile against the file's own tile size: what the shader adds to the
 * tile origin. Positive moves the texture origin forward.
 */
export function tileOffset(file: { uls: number; ult: number }, now: { uls: number; ult: number }): [number, number] {
  return [(now.uls - file.uls) / 4, (now.ult - file.ult) / 4];
}
