// gEffectTextures as an asset (`game/data/effecttextures`, core/dataassets.ts): the 207 TextureDesc entries that the
// particle descriptors name by index, each with its frames decoded as sprite_loadDescFrameAt loads them. The particle
// playback (runtime/particles/) draws from this table. docs/formats/runtime.md, "Particles".
//
// src: src/game/Texture/TextureTables/texturetables.c (gEffectTextures)
// src: src/game/Effects/ObjectList/objectlist.c:gEffectAnimTextures
// src: src/game/Sprite/SpriteDraw/spritedraw.c:sprite_setSharedTexture, sprite_loadTexture

import type { Range } from '../../core/bytes.ts';
import type { FormatModule } from '../../core/format.ts';
import type { Explorer } from '../../core/explorer.ts';
import { EFFECT_TEXTURE_COUNT, TEXTURE_DESC_SIZE, readEffectAnimTextures, readEffectTextures, readTrailTextures, type EffectTextureDesc } from '../../runtime/particles/textures.ts';
import { decodeTexture, type Image } from '../texture/decode.ts';
import { tableInfo } from '../texture/texinfo.ts';
import { texturePngs } from '../texture/index.ts';
import { gameTables } from '../model/runtime.ts';

/** The asset id of the table, for client.decode. */
export const EFFECT_TEXTURES_ASSET = 'game/data/effecttextures';

export interface EffectTextureEntry extends EffectTextureDesc {
  /** The decoded frames (RGBA8), one per frame id; null where the id or the format gives no image. */
  images: (Image | null)[];
}

export interface EffectTexturesValue {
  entries: EffectTextureEntry[];
  /** gTrailTexIds decoded as gTrailTexture describes them (the motion trails' textures), or empty without them. */
  trails: (Image | null)[];
  /** gEffectAnimTextures (the style particles' table), decoded the same way: null for a NULL entry; empty without them. */
  anims: (EffectTextureEntry | null)[];
}

/** Frame `id` of an entry as sprite_loadTexture loads it: one frame of the entry's size and format from pool texture `id`. */
function frameImage(ex: Explorer, e: Pick<EffectTextureDesc, 'fmt' | 'siz' | 'width' | 'height'>, id: number | undefined): Image | null {
  if (id === undefined) return null;
  const a = ex.asset(`tex/${id}`);
  const info = tableInfo(e.fmt, e.siz, e.width, e.height, 1);
  if (!a || !info) return null;
  try {
    return decodeTexture(ex.unpacked(a), info).frames[0] ?? null;
  } catch {
    return null;
  }
}

/** The decoded table of this ROM (cached per Explorer), or undefined when the version has none (ECTS). */
export function effectTextures(ex: Explorer): EffectTextureEntry[] | undefined {
  return ex.memo('effecttextures:entries', (ex) => {
    const descs = readEffectTextures(gameTables(ex), ex.game.dataVram);
    return descs?.map((e) => ({ ...e, images: e.frames.map((id) => frameImage(ex, e, id)) }));
  });
}

/** gEffectAnimTextures of this ROM, decoded (cached per Explorer); empty where the version has no texturetables.c words. */
export function effectAnimTextures(ex: Explorer): (EffectTextureEntry | null)[] {
  return ex.memo('effecttextures:anims', (ex) => {
    const descs = readEffectAnimTextures(gameTables(ex), ex.game.dataVram);
    return descs?.map((e) => (e ? { ...e, images: e.frames.map((id) => frameImage(ex, e, id)) } : null)) ?? [];
  });
}

/** The trail textures of this ROM (gTrailTexIds as gTrailTexture loads them, cached per Explorer); empty without them. */
export function trailTextures(ex: Explorer): (Image | null)[] {
  return ex.memo('effecttextures:trails', (ex) => {
    const t = readTrailTextures(gameTables(ex));
    return t ? t.ids.map((id) => frameImage(ex, t, id)) : [];
  });
}

export const effecttextures: FormatModule<EffectTexturesValue> = {
  id: 'effecttextures',
  label: 'Effect texture table (gEffectTextures)',
  category: 'textures',
  match: (a) => a.id === EFFECT_TEXTURES_ASSET,
  decode(b, _a, ex) {
    if (b.length !== EFFECT_TEXTURE_COUNT * TEXTURE_DESC_SIZE) throw new Error(`gEffectTextures is ${b.length} bytes, expected ${EFFECT_TEXTURE_COUNT * TEXTURE_DESC_SIZE}`);
    const entries = effectTextures(ex);
    if (!entries) throw new Error('this version has no gEffectTextures in the US layout');
    const warnings: string[] = [];
    const covered: Range[] = [];
    const padding: Range[] = [];
    const links = new Map<string, string>();
    for (const e of entries) {
      const at = e.index * TEXTURE_DESC_SIZE;
      // The game reads addr, frameCount, width, height, fmt and siz (sprite_setSharedTexture); pad5 is never read.
      covered.push({ start: at, end: at + 5 }, { start: at + 6, end: at + 12 });
      if (e.pad === 0) padding.push({ start: at + 5, end: at + 6 });
      else warnings.push(`entry ${e.index}: pad5 is ${e.pad}`);
      if (e.addr === 0) continue;
      e.frames.forEach((id, k) => {
        if (id === undefined) warnings.push(`entry ${e.index}: frame ${k} names no pool texture`);
        else links.set(`tex/${id}`, `entry ${e.index} frame ${k}`);
      });
    }
    const trails = trailTextures(ex);
    trails.forEach((img, k) => {
      if (!img) warnings.push(`gTrailTexIds[${k}] names no texture that decodes`);
    });
    readTrailTextures(gameTables(ex))?.ids.forEach((id, k) => id !== undefined && !links.has(`tex/${id}`) && links.set(`tex/${id}`, `gTrailTexIds[${k}]`));
    return {
      value: { entries, trails, anims: effectAnimTextures(ex) },
      covered,
      padding,
      warnings: warnings.length ? warnings : undefined,
      links: [...links].map(([id, rel]) => ({ id, rel })),
    };
  },
  exporters: [
    {
      id: 'png',
      label: 'PNG frames',
      run: (v) =>
        v.entries.flatMap((e) => {
          const frames = e.images.filter((i): i is Image => !!i);
          return frames.length ? texturePngs(`effect_${String(e.index).padStart(3, '0')}`, frames, []) : [];
        }),
    },
  ],
};
