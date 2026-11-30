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

/** One scrolled tile, as far as the clock search needs it (runtime/model.ts:ScrollTarget, kind 'texScroll'). */
export interface ScrolledTile {
  mip: number;
  file: TileRect;
  base?: TileRect;
  doubled: boolean;
  speedS: number;
  speedT: number;
}

/**
 * The level clock, in ticks (the sum of gFrameTicks since the level's setup routine made the scrolls), at which
 * the scrolls give the tile sizes of a frame. `frameRects` are the G_SETTILESIZE commands of the frame's display
 * list (uls, ult, lrs, lrt); `fileRects` those of the file. The game rewrites only uls and ult, so a command of
 * the frame that the file does not have is a scrolled one. Of the clocks that explain the most of them, the one
 * nearest to `hint` is returned (the scrolls repeat; the tile sizes do not say which round it is). Undefined when
 * no clock explains any.
 * src: src/game/Effects/CharacterFlameThrower/characterflamethrower.c:flamethrower_updateTexScrolls
 */
export function texScrollClock(tiles: readonly ScrolledTile[], fileRects: readonly TileRect[], frameRects: readonly TileRect[], hint: number, span = 4096): number | undefined {
  const key = (r: TileRect) => `${r.uls},${r.ult},${r.lrs},${r.lrt}`;
  const file = new Set(fileRects.map(key));
  const moved = new Set(frameRects.map(key).filter((k) => !file.has(k)));
  if (!moved.size || !tiles.length) return undefined;
  let best: number | undefined;
  let bestScore = 0;
  const score = (t: number) => {
    let n = 0;
    for (const s of tiles) {
      const now = texScrollTile(texScrollAfter(newTexScroll(s.base ?? s.file, s.doubled, s.speedS, s.speedT), t, 1), s.mip);
      if (moved.has(`${now.uls},${now.ult},${s.file.lrs},${s.file.lrt}`)) n++;
    }
    return n;
  };
  // outwards from the hint, so that the first of equal scores is the nearest
  for (let d = 0; d <= span; d++)
    for (const t of d ? [hint - d, hint + d] : [hint]) {
      if (t < 0) continue;
      const n = score(t);
      if (n > bestScore) {
        bestScore = n;
        best = t;
      }
    }
  return best;
}

/**
 * The texel offset of a scrolled tile against the file's own tile size: what the shader adds to the
 * tile origin. Positive moves the texture origin forward.
 */
export function tileOffset(file: { uls: number; ult: number }, now: { uls: number; ult: number }): [number, number] {
  return [(now.uls - file.uls) / 4, (now.ult - file.ult) / 4];
}
