// Assets that live inside the game's .data (the decompressed `ex.game.data`) rather than in a ROM region
// of their own: a font texture, a table, ... Each entry finds its bytes for a version (from the US linker
// map when the version has the symbol, otherwise by a signature search) and becomes the asset
// `game/data/<id>`. Its `inData` is the byte range in .data; `rom` is empty (the bytes are part of the
// compressed .data blob, which stays the `game/data` code asset).
//
// Add an entry here for each such asset; the format module that decodes it matches on its id.

import type { Category } from './asset.ts';
import type { Range } from './bytes.ts';
import type { GameCode } from './gamecode.ts';
import type { VersionInfo } from './versions.ts';
import { readPartSets } from '../runtime/partsets.ts';

export interface DataAssetDef {
  id: string;
  label: string;
  category: Category;
  src?: string[];
  note?: string;
  /** The asset's byte range in `g.data`, or undefined when this version does not have it. */
  locate(g: GameCode, v: VersionInfo): Range | undefined;
}

/** Finds the first occurrence of `needle` in `hay` at or after `from`, or -1. */
export function findBytes(hay: Uint8Array, needle: Uint8Array, from = 0): number {
  const n = needle.length;
  if (n === 0) return from;
  const first = needle[0];
  outer: for (let i = hay.indexOf(first, from); i !== -1 && i + n <= hay.length; i = hay.indexOf(first, i + 1)) {
    for (let k = 1; k < n; k++) if (hay[i + k] !== needle[k]) continue outer;
    return i;
  }
  return -1;
}

const ascii = (s: string) => Uint8Array.from(s, (c) => c.charCodeAt(0) & 0xff);

/** The charset of the fixed font (game/Text/FixedFont/fixedfont.c: gFixedFontCharset). */
export const FIXED_FONT_CHARSET = 'abcdefhiuvsnorm.klxz4321567890_!gjpqytw,EFGHKLNOPRSUVXZ@JM:WIYABCD_T"+-=Q%/?() *';

/**
 * src: src/game/Text/FixedFont/fixedfont.c (.data order): the static charset string, then the unused
 * one-command display list D_80084928 (gsSPEndDisplayList), then the 64x128 I4 texture gFixedFontTexture.
 * Returns the offset of the texture in .data, checking the end-DL command right before it.
 */
export function locateFixedFont(g: GameCode, v: VersionInfo): Range | undefined {
  const d = g.data;
  if (!d) return undefined;
  const size = (64 * 128) / 2;
  const known = v.symbols.gFixedFontTexture;
  let at: number;
  if (known !== undefined && g.dataVram !== undefined) {
    at = known - g.dataVram;
  } else {
    const c = findBytes(d, ascii(FIXED_FONT_CHARSET + '\0'));
    if (c < 0) return undefined;
    at = ((c + FIXED_FONT_CHARSET.length + 1 + 7) & ~7) + 8;
  }
  // gsSPEndDisplayList (F3DEX2 G_ENDDL = 0xDF) right before the texture.
  if (at < 8 || at + size > d.length || d[at - 8] !== 0xdf) return undefined;
  return { start: at, end: at + size };
}

export const DATA_ASSETS: DataAssetDef[] = [
  {
    id: 'fixedfont',
    label: 'Fixed font (8×12, I4)',
    category: 'fonts',
    src: ['src/game/Text/FixedFont/fixedfont.c:text_setupFixedFont'],
    note: 'gFixedFontTexture: the 64x128 I4 texture of the fixed-width debug font',
    locate: locateFixedFont,
  },
  {
    id: 'partsets',
    label: 'Part sets (gPartSets)',
    category: 'data',
    src: ['src/game/Collision/PartSets/partsets.c:gPartSets', 'src/game/Collision/Spawn/spawn.c:collision_createPartSet'],
    note: 'the part sets: child objects and bank 09 attachments that characters carry (8 bytes per set; the PartDef lists are in .rodata)',
    // src: partsets.c: gPartSets[175] (US, EU); the prototypes have fewer sets (runtime/partsets.ts:readPartSets)
    locate(g, v) {
      const vram = v.symbols.gPartSets;
      if (!g.data || vram === undefined) return undefined;
      try {
        const t = readPartSets(g.data, v.dataVram, vram);
        const at = vram - v.dataVram;
        return { start: at, end: at + t.sets.length * 8 };
      } catch {
        return undefined;
      }
    },
  },
  {
    id: 'effecttextures',
    label: 'Effect textures (gEffectTextures)',
    category: 'textures',
    src: ['src/game/Texture/TextureTables/texturetables.c:gEffectTextures', 'src/game/Sprite/SpriteDraw/spritedraw.c:sprite_setSharedTexture'],
    note: 'the 207 TextureDesc entries (12 bytes each) that the particle descriptors name by index; ECTS lays texturetables.c out differently and has no entry here',
    locate(g, v) {
      const vram = v.symbols.gEffectTextures;
      if (!g.data || vram === undefined) return undefined;
      const at = vram - v.dataVram;
      const end = at + 207 * 12;
      return at >= 0 && end <= g.data.length ? { start: at, end } : undefined;
    },
  },
];
