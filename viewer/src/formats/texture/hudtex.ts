// HUD sprites drawn by hud_drawSprite from texture ids that .data tables hold: the icon table of the text
// queue, the menu image tables of hudoverlay.c and the HudSprite structs of texturetables.c. Each draw is a
// columns x rows grid of w x h tiles streamed from the first id on (a file over 0x1000 bytes holds several
// tiles stacked; then the next id). The ids differ between versions, so they are always read from the ROM.
//
// src: src/game/Hud/HudOverlay/hudoverlay.c:hud_drawSprite, hud_setupSpriteTiles (one dxt = 0 G_LOADBLOCK
//      of w * h texels, render tile fmt/siz with a line of w texels, G_SETTILESIZE (w-1, h-1))

import { u32, u8 } from '../../core/bytes.ts';
import { readGameTables, TEXTURE_TABLES_US } from '../../runtime/tables.ts';
import type { Explorer } from '../../core/explorer.ts';
import { FMT, SIZ } from '../../n64/texels.ts';

export interface HudDraw {
  /** First texture id of the grid. */
  first: number;
  /** Tiles drawn: columns * rows. */
  tiles: number;
  fmt: number;
  siz: number;
  w: number;
  h: number;
  src: string;
}

// src: hudoverlay.c:gHudSprite = { 0x7BC, 0x100, 32, 32, G_IM_FMT_RGBA, G_IM_SIZ_32b }
const HUD_SPRITE: { fmt: number; siz: number; w: number; h: number } = { fmt: FMT.RGBA, siz: SIZ.b32, w: 32, h: 32 };

const hex = (n: number) => `0x${n.toString(16).toUpperCase()}`;

/**
 * gHudIcons (src/game/Text/TextQueue/textqueue.c, static): HudIcon {u8 width (columns); u8 height (rows);
 * u8 scale; u8 flags; u8 *image (a texture id)}, found by its shape: the longest run of at least 40 records
 * with 1-8 columns and rows, a non-zero scale, flags below 4 and an id of the pool.
 */
export function findHudIcons(d: Uint8Array, valid: (id: number) => boolean): { at: number; count: number } | undefined {
  let best: { at: number; count: number } | undefined;
  const ok = (o: number) => {
    const c = u8(d, o), r = u8(d, o + 1), s = u8(d, o + 2), f = u8(d, o + 3), id = u32(d, o + 4);
    return c >= 1 && c <= 8 && r >= 1 && r <= 8 && s > 0 && f < 4 && valid(id);
  };
  for (let o = 0; o + 8 <= d.length; o += 4) {
    let n = 0;
    while (o + (n + 1) * 8 <= d.length && ok(o + n * 8)) n++;
    if (n >= 40 && (!best || n > best.count)) best = { at: o, count: n };
    if (n) o += n * 8 - 4;
  }
  return best;
}

/**
 * gPlaceValues (hudoverlay.c) = {1, 10, ..., 1000000}; the function statics of hud_drawMenuOverlay and
 * hud_drawModeMenuOverlay follow it in .data: gMenuStopImages[6] at +0x20 (after a zero word), gMenuOverlayFadeIn, gModeMenuPageImages[8]
 * at +0x3C, gModeMenuShownPage, gModeMenuListImages[5] at +0x60 (US 0x8009009C, 0x800900BC, 0x800900D8, 0x800900FC).
 */
export function findPlaceValues(d: Uint8Array): number | undefined {
  const want = [1, 10, 100, 1000, 10000, 100000, 1000000];
  for (let o = 0; o + 0x74 <= d.length; o += 4) if (want.every((v, k) => u32(d, o + k * 4) === v)) return o;
  return undefined;
}

/**
 * Where a prototype's own code does not make a draw of the US layout, that draw gives no reading there. ECTS: its
 * menu image tables have another layout (evidence/protocensus.ts menuTableRefs; hudfront.ts reads the one draw its
 * code makes), and its code draws no HudSprite D_800917EC (protocensus.ts hudSites; the test checks both lists).
 */
export const HUD_US_MENU_LAYOUT = (v: string): boolean => v !== 'ects';
export const HUD_SPRITES_NOT_DRAWN: Record<string, number[]> = { ects: [0x800917ec] };

/** Every hud_drawSprite draw whose ids come from a .data table. `valid` says whether an id is a pool texture. */
export function hudSpriteDraws(ex: Explorer, valid: (id: number) => boolean): HudDraw[] {
  const d = ex.game.data;
  if (!d) return [];
  const out: HudDraw[] = [];
  const push = (first: number, cols: number, rows: number, src: string, sprite = HUD_SPRITE) => {
    if (valid(first)) out.push({ first, tiles: cols * rows, ...sprite, src });
  };

  // src: src/game/Text/TextQueue/textqueue.c:text_drawQueue - gHudSprite.texId = gHudIcons[icon].image, drawn
  // width x height; flags & 2 sets the sprite to 16 x 16 first; flags & 1 draws gHudIcons[icon - 1] behind it;
  // icon 25 adds a pulse frame of 0..5 to the id.
  const icons = findHudIcons(d, valid);
  if (icons) {
    for (let i = 0; i < icons.count; i++) {
      const o = icons.at + i * 8;
      const cols = u8(d, o), rows = u8(d, o + 1), flags = u8(d, o + 3), id = u32(d, o + 4);
      const sprite = flags & 2 ? { ...HUD_SPRITE, w: 16, h: 16 } : HUD_SPRITE;
      const src = `textqueue.c:text_drawQueue (gHudIcons[${i}] @.data+${hex(o)}, ${cols}x${rows}${flags & 2 ? ', 16x16' : ''})`;
      for (let f = 0; f <= (i === 25 ? 5 : 0); f++) push(id + f, cols, rows, f ? `${src}, pulse frame ${f}` : src, sprite);
    }
  }

  const pv = findPlaceValues(d);
  if (pv !== undefined && HUD_US_MENU_LAYOUT(ex.version.id)) {
    const word = (o: number) => u32(d, pv + o);
    // src: hudoverlay.c:hud_drawMenuOverlay - gMenuStopImages[displayedStop], 3 x 1
    for (let k = 0; k < 6; k++) push(word(0x20 + k * 4), 3, 1, `hudoverlay.c:hud_drawMenuOverlay (gMenuStopImages[${k}], 3x1)`);
    // src: hudoverlay.c:hud_drawModeMenuOverlay - gModeMenuPageImages[page]: 2 x 2 for page 4, 2 x 1 for page 0, else 3 x 1
    for (let k = 0; k < 8; k++) {
      const [c, r] = k === 4 ? [2, 2] : k === 0 ? [2, 1] : [3, 1];
      push(word(0x3c + k * 4), c, r, `hudoverlay.c:hud_drawModeMenuOverlay (gModeMenuPageImages[${k}], ${c}x${r})`);
    }
    // src: hudoverlay.c:hud_drawModeMenuOverlay - gModeMenuListImages[j] and gModeMenuListImages[j] + 2, 2 x 1 each
    for (let k = 0; k < 5; k++) {
      push(word(0x60 + k * 4), 2, 1, `hudoverlay.c:hud_drawModeMenuOverlay (gModeMenuListImages[${k}], 2x1)`);
      push(word(0x60 + k * 4) + 2, 2, 1, `hudoverlay.c:hud_drawModeMenuOverlay (gModeMenuListImages[${k}] + 2, 2x1)`);
    }
  }

  // The HudSprite structs of texturetables.c, with the grids their callers draw. Read relative to the unit's
  // first word, as the other texture tables are (src/runtime/tables.ts).
  // src: hudoverlay.c:hud_drawStartupScene (D_800917F8 5x6, D_800917EC 2x1), hud_drawDemoScreen (D_800917F8 5x6,
  //      gDemoScreenSprite 5x2, gDemoScreenPulseSprite 5x2), func_151ED09C (D_8009181C 8x3, D_80091828 8x3)
  const tables = readGameTables(ex.game, ex.version);
  const words = tables.textureWords;
  if (words) {
    const sprites: [number, string, number, number, string][] = [
      [0x800917ec, 'D_800917EC', 2, 1, 'hudoverlay.c:hud_drawStartupScene'],
      [0x800917f8, 'D_800917F8', 5, 6, 'hudoverlay.c:hud_drawStartupScene, hud_drawDemoScreen'],
      [0x80091804, 'gDemoScreenSprite', 5, 2, 'hudoverlay.c:hud_drawDemoScreen'],
      [0x80091810, 'gDemoScreenPulseSprite', 5, 2, 'hudoverlay.c:hud_drawDemoScreen'],
      [0x8009181c, 'D_8009181C', 8, 3, 'hudoverlay.c:func_151ED09C'],
      [0x80091828, 'D_80091828', 8, 3, 'hudoverlay.c:func_151ED09C'],
    ];
    for (const [vram, name, c, r, where] of sprites) {
      if (HUD_SPRITES_NOT_DRAWN[ex.version.id]?.includes(vram)) continue;
      const i = (vram - TEXTURE_TABLES_US) / 4;
      if (i + 3 > words.length) continue;
      const id = words[i];
      const w = words[i + 1] & 0xffff, h = words[i + 2] >>> 16, fmt = (words[i + 2] >>> 8) & 0xff, siz = words[i + 2] & 0xff;
      // src: include/structs.h:HudSprite {texId, pad4, width, height, fmt, siz}
      if (!w || !h || w > 256 || h > 256 || fmt > 4 || siz > 3) continue;
      push(id, c, r, `${where} (${name} = {${hex(id)}, ${w}x${h}}, ${c}x${r})`, { fmt, siz, w, h });
    }
  }
  return out;
}
