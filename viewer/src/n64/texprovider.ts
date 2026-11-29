// The seam between the display-list interpreter and the texel decoder.
//
// The interpreter describes each texture a material samples as a `DlImage`: where the bytes come
// from (`TextureRef`) and how the tile reads them (format, size, row width, palette). A
// `TextureProvider` turns that into RGBA8 pixels.
//
// `romTextureProvider` decodes with the shared texel decoder (n64/texels.ts). With a palette enabled
// the RDP looks every texel up whatever the tile's format says (Conker's CI tiles say RGBA), so the
// palette state, not the tile format, decides whether a texture is colour-indexed.

import type { DlImage, TextureRef } from './dl.ts';
import { decodePalette, decodeTexels, FMT } from './texels.ts';

export interface DecodedImage {
  width: number;
  height: number;
  /** RGBA8, row-major, top row first. */
  rgba: Uint8Array;
}

export interface TextureProvider {
  /** Pixels of an image, or undefined when its bytes are not available (a runtime slot with no default). */
  decode(image: DlImage): DecodedImage | undefined;
}

/** Gives the bytes behind a texture reference: the whole texture, and its size. */
export type TextureBytes = (ref: TextureRef) => Uint8Array | undefined;

/** Start of a reference's data in its texture: the palette flags place it at the texture's end. */
function refOffset(ref: TextureRef, size: number): number {
  // src: src/game/Texture/TextureLoad/textureload.c:texture_resolveDl
  if (ref.palette === 256) return size - 0x200 + ref.offset;
  if (ref.palette === 16) return size - 0x20 + ref.offset;
  return ref.offset;
}

/** Decodes the images a display list samples, from the texture bytes `bytesOf` returns. */
let probing = 0;
const NO_TEXELS = new Uint8Array(0);

/**
 * Runs `fn` with every romTextureProvider decode giving the image's size but no texels (an empty `rgba`). For
 * callers that only read a decoded model's display-list state and run-time slots (formats/texture/runtimetex.ts,
 * which sweeps every model for the texture index) and throw the value away. No decoder reads the pixels.
 */
export function withoutTexels<T>(fn: () => T): T {
  probing++;
  try {
    return fn();
  } finally {
    probing--;
  }
}

export function romTextureProvider(bytesOf: TextureBytes): TextureProvider {
  return {
    decode(img) {
      const src = bytesOf(img.ref);
      if (!src) return undefined;
      const at = refOffset(img.ref, src.length);
      const w = img.width;
      const h = img.height;
      if (w <= 0 || h <= 0 || w * h > 1 << 22) return undefined;
      if (probing) return { width: w, height: h, rgba: NO_TEXELS };
      const rowBytes = (w * [4, 8, 16, 32][img.siz]) >> 3;
      // Pre-swapped odd rows (dxt 0 block loads): see displaylist.md and texels.ts.
      const interleaved = img.oddRowSwap && rowBytes % 8 === 0;
      let palette: Uint8Array | undefined;
      if (img.tlut) {
        const pal = bytesOf(img.tlut.ref);
        if (pal) {
          const all = decodePalette(pal, refOffset(img.tlut.ref, pal.length), Math.min(256, img.tlut.count), img.tlut.mode === 3 ? 'ia16' : 'rgba16');
          // A 16-colour palette number selects a bank of 16 entries.
          palette = img.siz === 0 && img.palette ? all.subarray(img.palette * 64) : all;
        }
      }
      if (palette && img.siz <= 1) {
        return { width: w, height: h, rgba: decodeTexels(src, at, FMT.CI, img.siz, w, h, { interleaved, palette }) };
      }
      return { width: w, height: h, rgba: decodeTexels(src, at, img.fmt, img.siz, w, h, { interleaved }) };
    },
  };
}
