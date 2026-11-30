// Evidence module 'hudfront' (package hud-frontend): the guessed files of the HUD and front-end id range
// (0x7E4-0x7E6, 0x820-0x821, 0x829-0x82E, 0x875, 0x879-0x87A, 0x87D-0x87F, 0x883, 0x898-0x899, 0x8A9, 0x8AD,
// 0x8AF, 0x98A-0x9B1 on US).
//
// What was checked (docs/formats/textures.md, "HUD and front-end id range"):
//  - Every way the US code computes a HUD texture id: the hud_drawSprite grids (texId + tile, + frame), the
//    gHudIcons table (all 92 records; flags & 1 draws icon - 1; icon 25 adds pulse frames 0-5), the menu statics
//    gMenuStopImages[6], gModeMenuPageImages[8], gModeMenuListImages[5] (and + 2), the link-time constants (AssetSym_087B, AssetSym_088C, AssetSym_0891,
//    AssetSym_089C + 2, AssetSym_085D, ...), the HudSprite structs of texturetables.c, sprite_drawImage tiles and frames
//    (sprite_loadTexture steps frames inside one file, not across ids). None of them reaches these ids.
//  - A dyntrace run of the game's own code (probes: tools/dyntrace/hudfront-probes.tsv) in attract mode, the front
//    end with scripted presses through every stop, the multiplayer, options and chapters menus, a level with the
//    pause menu, and the 13 multiplayer rows M0-M12: no run loads any of these ids. HUD_TRACE_DRAWS (below) is
//    every distinct hud_drawSprite call that the runs saw; each one agrees with the index (positive control).
//  - The prototypes: the ECTS hud_drawModeMenuOverlay draws its page-image table entry 6, tex 0x81E, as a 3x1
//    grid of gHudSprite (RGBA32 32x32). ECTS 0x81E-0x820 are byte-identical to US 0x829-0x82B (HUD_PROTOTYPE_DRAWS).
//    No debug or ECTS HUD table names any other of these files.
// So the files are dropped content (by pixel inspection only, not evidence: an old "Conker 64" face and logo, old
// menu page names, labels); only 0x829-0x82B get a reading from a game draw, of kind 'prototype'. Proving that this ROM never loads them is the
// load-census module's job (every texture_getAddress path of the game), so this module gives no load status.

import type { VersionId } from '../../../core/versions.ts';
import { FMT, SIZ } from '../../../n64/texels.ts';
import { hexId, type EvidenceCtx, type EvidenceModule, type Reading } from './types.ts';

/** A HUD grid that a prototype ROM draws, from files that are byte-identical in every version. */
export interface HudPrototypeDraw {
  /** First id of the grid in each version (the byte-identical file). */
  ids: Record<VersionId, number>;
  columns: number;
  rows: number;
  fmt: number;
  siz: number;
  w: number;
  h: number;
  /** ECTS .data VRAM of the table word that holds ids.ects (checked by the test). */
  ectsWord: number;
  src: string;
}

export const HUD_PROTOTYPE_DRAWS: HudPrototypeDraw[] = [
  {
    ids: { us: 0x829, eu: 0x829, debug: 0x846, ects: 0x81e },
    columns: 3,
    rows: 1,
    fmt: FMT.RGBA,
    siz: SIZ.b32,
    w: 32,
    h: 32,
    ectsWord: 0x80077488,
    // ECTS code (no decomp): 0x151D07C4 reads the page byte (0x80077490, US gModeMenuShownPage) and the word table at
    // 0x80077470 (US gModeMenuPageImages); for a page other than 4 it stores the entry in gHudSprite.texId (0x800773F8:
    // {texId, 0x100, 32, 32, G_IM_FMT_RGBA, G_IM_SIZ_32b}) and calls hud_drawSprite (0x151D1370) at 0x151D0854
    // with 3 columns, 1 row. hud_drawSprite loads texId + tile with texture_getAddress, as US does.
    src: 'ECTS prototype hud_drawModeMenuOverlay (page-image table 0x80077470[6] = tex 0x81E, 3x1 of gHudSprite RGBA32 32x32; call 0x151D0854)',
  },
];

/**
 * One distinct hud_drawSprite call of the US game, from the dyntrace probe u200 (tools/dyntrace/hudfront-probes.tsv):
 * the HudSprite fields, the grid, the frame argument and the call site. Numbers only.
 */
export interface HudTraceDraw {
  texId: number;
  w: number;
  h: number;
  fmt: number;
  siz: number;
  columns: number;
  rows: number;
  /** hud_drawSprite's frame argument (-1: no horizontal scale, frame 0). */
  frame: number;
  site: string;
}

// prettier-ignore
export const HUD_TRACE_DRAWS: HudTraceDraw[] = [
  { texId: 0x6db, w: 32, h: 32, fmt: 0, siz: 3, columns: 2, rows: 1, frame: 0, site: 'hudoverlay.c:hud_drawStartupScene' },
  { texId: 0x7bc, w: 32, h: 32, fmt: 0, siz: 3, columns: 2, rows: 2, frame: 0, site: 'hudoverlay.c:hud_drawModeMenuOverlay' },
  { texId: 0x7c0, w: 32, h: 32, fmt: 0, siz: 3, columns: 2, rows: 1, frame: -1, site: 'hudoverlay.c:hud_drawModeMenuOverlay' },
  { texId: 0x7c2, w: 32, h: 32, fmt: 0, siz: 3, columns: 2, rows: 1, frame: -1, site: 'hudoverlay.c:hud_drawModeMenuOverlay' },
  { texId: 0x7c6, w: 32, h: 32, fmt: 0, siz: 3, columns: 2, rows: 1, frame: -1, site: 'hudoverlay.c:hud_drawModeMenuOverlay' },
  { texId: 0x7c8, w: 32, h: 32, fmt: 0, siz: 3, columns: 2, rows: 1, frame: -1, site: 'hudoverlay.c:hud_drawModeMenuOverlay' },
  { texId: 0x7ca, w: 32, h: 32, fmt: 0, siz: 3, columns: 3, rows: 1, frame: 0, site: 'hudoverlay.c:hud_drawMenuOverlay' },
  { texId: 0x7cd, w: 32, h: 32, fmt: 0, siz: 3, columns: 2, rows: 1, frame: 0, site: 'textqueue.c:text_drawQueue' },
  { texId: 0x7cf, w: 32, h: 32, fmt: 0, siz: 3, columns: 2, rows: 1, frame: -1, site: 'hudoverlay.c:hud_drawModeMenuOverlay' },
  { texId: 0x7d1, w: 32, h: 32, fmt: 0, siz: 3, columns: 2, rows: 1, frame: -1, site: 'hudoverlay.c:hud_drawModeMenuOverlay' },
  { texId: 0x7d3, w: 32, h: 32, fmt: 0, siz: 3, columns: 2, rows: 1, frame: 0, site: 'textqueue.c:text_drawQueue' },
  { texId: 0x7d5, w: 32, h: 32, fmt: 0, siz: 3, columns: 2, rows: 1, frame: 0, site: 'textqueue.c:text_drawQueue' },
  { texId: 0x7db, w: 32, h: 32, fmt: 0, siz: 3, columns: 3, rows: 1, frame: 0, site: 'hudoverlay.c:hud_drawMenuOverlay' },
  { texId: 0x7de, w: 32, h: 32, fmt: 0, siz: 3, columns: 3, rows: 1, frame: 0, site: 'hudoverlay.c:hud_drawMenuOverlay' },
  { texId: 0x7e1, w: 32, h: 32, fmt: 0, siz: 3, columns: 3, rows: 1, frame: 0, site: 'hudoverlay.c:hud_drawMenuOverlay' },
  { texId: 0x7e7, w: 32, h: 32, fmt: 0, siz: 3, columns: 1, rows: 1, frame: 0, site: 'textqueue.c:text_drawQueue' },
  { texId: 0x7e8, w: 32, h: 32, fmt: 0, siz: 3, columns: 1, rows: 1, frame: 0, site: 'textqueue.c:text_drawQueue' },
  { texId: 0x7e9, w: 32, h: 32, fmt: 0, siz: 3, columns: 1, rows: 1, frame: 0, site: 'textqueue.c:text_drawQueue' },
  { texId: 0x7ea, w: 32, h: 32, fmt: 0, siz: 3, columns: 1, rows: 1, frame: 0, site: 'textqueue.c:text_drawQueue' },
  { texId: 0x7eb, w: 32, h: 32, fmt: 0, siz: 3, columns: 1, rows: 1, frame: 0, site: 'textqueue.c:text_drawQueue' },
  { texId: 0x7ec, w: 32, h: 32, fmt: 0, siz: 3, columns: 1, rows: 1, frame: 0, site: 'textqueue.c:text_drawQueue' },
  { texId: 0x7ee, w: 32, h: 32, fmt: 0, siz: 3, columns: 3, rows: 1, frame: 0, site: 'textqueue.c:text_drawQueue' },
  { texId: 0x7f3, w: 32, h: 32, fmt: 0, siz: 3, columns: 3, rows: 1, frame: 0, site: 'hudoverlay.c:hud_drawMenuOverlay' },
  { texId: 0x7fc, w: 32, h: 32, fmt: 0, siz: 3, columns: 2, rows: 1, frame: 0, site: 'textqueue.c:text_drawQueue' },
  { texId: 0x80e, w: 32, h: 32, fmt: 0, siz: 3, columns: 2, rows: 1, frame: 0, site: 'textqueue.c:text_drawQueue' },
  { texId: 0x810, w: 32, h: 32, fmt: 0, siz: 3, columns: 2, rows: 1, frame: 0, site: 'textqueue.c:text_drawQueue' },
  { texId: 0x812, w: 32, h: 32, fmt: 0, siz: 3, columns: 2, rows: 1, frame: 0, site: 'textqueue.c:text_drawQueue' },
  { texId: 0x816, w: 32, h: 32, fmt: 0, siz: 3, columns: 2, rows: 1, frame: 0, site: 'textqueue.c:text_drawQueue' },
  { texId: 0x818, w: 32, h: 32, fmt: 0, siz: 3, columns: 2, rows: 1, frame: 0, site: 'textqueue.c:text_drawQueue' },
  { texId: 0x81c, w: 32, h: 32, fmt: 0, siz: 3, columns: 2, rows: 1, frame: -1, site: 'hudoverlay.c:hud_drawModeMenuOverlay' },
  { texId: 0x81e, w: 32, h: 32, fmt: 0, siz: 3, columns: 2, rows: 1, frame: -1, site: 'hudoverlay.c:hud_drawModeMenuOverlay' },
  { texId: 0x825, w: 32, h: 32, fmt: 0, siz: 3, columns: 2, rows: 1, frame: -1, site: 'hudoverlay.c:hud_drawModeMenuOverlay' },
  { texId: 0x827, w: 32, h: 32, fmt: 0, siz: 3, columns: 2, rows: 1, frame: -1, site: 'hudoverlay.c:hud_drawModeMenuOverlay' },
  { texId: 0x83c, w: 32, h: 32, fmt: 0, siz: 3, columns: 3, rows: 1, frame: 0, site: 'textqueue.c:text_drawQueue' },
  { texId: 0x85b, w: 32, h: 32, fmt: 0, siz: 3, columns: 2, rows: 1, frame: 0, site: 'textqueue.c:text_drawQueue' },
  { texId: 0x85d, w: 64, h: 64, fmt: 4, siz: 1, columns: 3, rows: 1, frame: 0, site: 'hudoverlay.c:hud_drawStartupScene' },
  { texId: 0x86d, w: 32, h: 32, fmt: 0, siz: 3, columns: 2, rows: 1, frame: 0, site: 'textqueue.c:text_drawQueue' },
  { texId: 0x872, w: 32, h: 32, fmt: 0, siz: 3, columns: 2, rows: 1, frame: 0, site: 'textqueue.c:text_drawQueue' },
  { texId: 0x87b, w: 32, h: 32, fmt: 0, siz: 3, columns: 1, rows: 1, frame: 0, site: 'hudoverlay.c:hud_drawModeMenuOverlay' },
  { texId: 0x87b, w: 32, h: 32, fmt: 0, siz: 3, columns: 1, rows: 1, frame: 0, site: 'textqueue.c:text_drawQueue' },
  { texId: 0x88c, w: 32, h: 32, fmt: 0, siz: 3, columns: 3, rows: 1, frame: 0, site: 'hudoverlay.c:hud_drawMenuOverlay' },
  { texId: 0x88c, w: 32, h: 32, fmt: 0, siz: 3, columns: 3, rows: 1, frame: 0, site: 'hudoverlay.c:hud_drawModeMenuOverlay' },
  { texId: 0x891, w: 32, h: 32, fmt: 0, siz: 3, columns: 3, rows: 1, frame: 0, site: 'hudoverlay.c:hud_drawSinglePlayerHud' },
  { texId: 0x894, w: 32, h: 32, fmt: 0, siz: 3, columns: 1, rows: 1, frame: 0, site: 'textqueue.c:text_drawQueue' },
  { texId: 0x895, w: 32, h: 32, fmt: 0, siz: 3, columns: 1, rows: 1, frame: 0, site: 'textqueue.c:text_drawQueue' },
  { texId: 0x896, w: 32, h: 32, fmt: 0, siz: 3, columns: 1, rows: 1, frame: 0, site: 'textqueue.c:text_drawQueue' },
  { texId: 0x897, w: 32, h: 32, fmt: 0, siz: 3, columns: 1, rows: 1, frame: 0, site: 'textqueue.c:text_drawQueue' },
  { texId: 0x89c, w: 16, h: 16, fmt: 0, siz: 3, columns: 1, rows: 1, frame: 0, site: 'hudoverlay.c:hud_drawStartupScene' },
  { texId: 0x89e, w: 32, h: 32, fmt: 0, siz: 3, columns: 1, rows: 1, frame: 0, site: 'hudoverlay.c:hud_drawModeMenuOverlay' },
  { texId: 0x89e, w: 32, h: 32, fmt: 0, siz: 3, columns: 1, rows: 1, frame: 1, site: 'hudoverlay.c:hud_drawModeMenuOverlay' },
  { texId: 0x96c, w: 32, h: 32, fmt: 0, siz: 3, columns: 5, rows: 6, frame: 0, site: 'hudoverlay.c:hud_drawStartupScene' },
];

/** The scenarios of the sweep and what they loaded (probe u201: texture_getAddress of an id 0x7B0-0xA3F). */
export const HUD_TRACE_SWEEP = { scenarios: 20, loadedIds: 211, packageIdsLoaded: 0 };

function readings(ctx: EvidenceCtx): Reading[] {
  const v = ctx.ex.version.id;
  const out: Reading[] = [];
  // src: ECTS hud_drawModeMenuOverlay / hud_drawSprite (see HUD_PROTOTYPE_DRAWS)
  for (const p of HUD_PROTOTYPE_DRAWS) {
    const first = p.ids[v];
    const kind = v === 'ects' ? 'code' : 'prototype';
    for (let k = 0; k < p.columns * p.rows; k++) {
      const id = first + k;
      if (ctx.sizes.get(id) !== (p.w * p.h * 32) / 8) continue;
      const src = v === 'ects' ? `${p.src}, tile ${k}` : `${p.src}, tile ${k}: ECTS tex ${hexId(p.ids.ects + k)} has the same bytes as ${hexId(id)}`;
      out.push({ id, kind, src, info: ctx.plain(p.fmt, p.siz, p.w, p.h) });
    }
  }
  // src: hudoverlay.c:hud_drawSprite (probe u200) - the US run's own draws: texId + frame, then one id per tile
  if (v === 'us')
    for (const t of HUD_TRACE_DRAWS) {
      const first = t.texId + Math.max(t.frame, 0);
      for (let k = 0; k < t.columns * t.rows; k++) {
        // a file over 0x1000 bytes holds several tiles (hud_drawSprite: remaining > 0x1000); no traced draw has one
        if ((ctx.sizes.get(first + k) ?? 0x1001) > 0x1000) break;
        const src = `${t.site} (dyntrace: hud_drawSprite {${hexId(t.texId)}, ${t.w}x${t.h}}, ${t.columns}x${t.rows}${t.frame > 0 ? `, frame ${t.frame}` : ''}, tile ${k})`;
        out.push({ id: first + k, kind: 'code', src, info: ctx.plain(t.fmt, t.siz, t.w, t.h) });
      }
    }
  return out;
}

export const hudfront: EvidenceModule = { key: 'hudfront', readings };
