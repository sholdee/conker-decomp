// The seam between the display-list interpreter and the texel decoder.
//
// The interpreter describes each texture a material samples as a `DlImage`: where the bytes come
// from (`TextureRef`) and how the tile reads them (format, size, row width, palette). A
// `TextureProvider` turns that into RGBA8 pixels.
//
// TEMPORARY: `temporaryTextureProvider` below is a minimal decoder so that models can be shown
// before the real texel decoder (viewer/src/n64/texels.ts, textures branch) lands. At merge, replace
// its body with calls into texels.ts and keep the `TextureProvider` interface.
//
// The texel layouts are general N64 knowledge; the loops were written against
// noclip.website's src/Common/N64/Image.ts (MIT, Copyright (c) 2018 Jasper St. Pierre; see
// THIRD_PARTY.md).

import type { DlImage, TextureRef } from './dl.ts';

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

const e5 = (v: number) => (v << 3) | (v >> 2);
const e4 = (v: number) => (v << 4) | v;
const e3 = (v: number) => (v << 5) | (v << 2) | (v >> 1);

function rgba5551(d: Uint8Array, o: number, p: number) {
  d[o] = e5((p >> 11) & 31);
  d[o + 1] = e5((p >> 6) & 31);
  d[o + 2] = e5((p >> 1) & 31);
  d[o + 3] = p & 1 ? 255 : 0;
}

function ia16(d: Uint8Array, o: number, p: number) {
  d[o] = d[o + 1] = d[o + 2] = p >> 8;
  d[o + 3] = p & 0xff;
}

/** Start of a reference's data in its texture: the palette flags place it at the texture's end. */
function refOffset(ref: TextureRef, size: number): number {
  // src: src/game/Texture/TextureLoad/textureload.c:texture_resolveDl
  if (ref.palette === 256) return size - 0x200 + ref.offset;
  if (ref.palette === 16) return size - 0x20 + ref.offset;
  return ref.offset;
}

/** TEMPORARY texel decoder (see the file comment). */
export function temporaryTextureProvider(bytesOf: TextureBytes): TextureProvider {
  return {
    decode(img) {
      const src = bytesOf(img.ref);
      if (!src) return undefined;
      const at = refOffset(img.ref, src.length);
      const w = img.width;
      const h = img.height;
      if (w <= 0 || h <= 0 || w * h > 1 << 22) return undefined;
      const out = new Uint8Array(w * h * 4);
      // Bytes per TMEM row. On odd rows of a pre-swapped texture the two 32-bit words of each TMEM
      // word are exchanged: the byte at o is stored at o ^ 4. A 32-bit texture is split over the two
      // halves of TMEM (red and green in one, blue and alpha in the other), so a TMEM word holds 4
      // texels there and the exchange moves texels in pairs: o ^ 8. Evidence: displaylist.md.
      const rowBytes = (w * [4, 8, 16, 32][img.siz]) >> 3;
      const swap = img.oddRowSwap && rowBytes % 8 === 0;
      const swapMask = img.siz === 3 ? 8 : 4;
      const byte = (i: number) => {
        const o = swap && Math.floor(i / rowBytes) & 1 ? i ^ swapMask : i;
        return at + o < src.length ? src[at + o] : 0;
      };

      let lut: Uint8Array | undefined;
      if (img.tlut) {
        const pal = bytesOf(img.tlut.ref);
        if (pal) {
          const pat = refOffset(img.tlut.ref, pal.length);
          lut = new Uint8Array(256 * 4);
          for (let i = 0; i < Math.min(256, img.tlut.count); i++) {
            const o = pat + i * 2;
            if (o + 1 >= pal.length) break;
            const p = (pal[o] << 8) | pal[o + 1];
            if (img.tlut.mode === 3) ia16(lut, i * 4, p);
            else rgba5551(lut, i * 4, p);
          }
        }
      }

      for (let y = 0; y < h; y++) {
        for (let x = 0; x < w; x++) {
          const o = (y * w + x) * 4;
          const i = y * w + x;
          if (lut) {
            // With a palette enabled the RDP looks every texel up, whatever the tile's format says.
            let idx: number;
            if (img.siz === 0) idx = ((byte(i >> 1) >> (i & 1 ? 0 : 4)) & 0xf) | (img.palette << 4);
            else if (img.siz === 1) idx = byte(i);
            else idx = byte(i * (img.siz === 2 ? 2 : 4));
            out.set(lut.subarray(idx * 4, idx * 4 + 4), o);
            continue;
          }
          switch (img.siz) {
            case 0: {
              const n = (byte(i >> 1) >> (i & 1 ? 0 : 4)) & 0xf;
              if (img.fmt === 3) {
                out[o] = out[o + 1] = out[o + 2] = e3(n >> 1);
                out[o + 3] = n & 1 ? 255 : 0;
              } else {
                out[o] = out[o + 1] = out[o + 2] = out[o + 3] = e4(n);
              }
              break;
            }
            case 1: {
              const p = byte(i);
              if (img.fmt === 3) {
                out[o] = out[o + 1] = out[o + 2] = e4(p >> 4);
                out[o + 3] = e4(p & 0xf);
              } else {
                out[o] = out[o + 1] = out[o + 2] = out[o + 3] = p;
              }
              break;
            }
            case 2: {
              const p = (byte(i * 2) << 8) | byte(i * 2 + 1);
              if (img.fmt === 3) ia16(out, o, p);
              else if (img.fmt === 4) {
                out[o] = out[o + 1] = out[o + 2] = out[o + 3] = p >> 8;
              } else rgba5551(out, o, p);
              break;
            }
            default:
              out[o] = byte(i * 4);
              out[o + 1] = byte(i * 4 + 1);
              out[o + 2] = byte(i * 4 + 2);
              out[o + 3] = byte(i * 4 + 3);
          }
        }
      }
      return { width: w, height: h, rgba: out };
    },
  };
}
