// Turns texture bytes plus a TexInfo into RGBA8 images: frames, their mip levels and the palette. Pure; used
// by the format modules (worker), the view (for user overrides) and the tests.

import type { Range } from '../../core/bytes.ts';
import { FMT, SIZ, decodePalette, decodeTexels, paletteBytes } from '../../n64/texels.ts';
import { frameBytes, mipLevel, type TexInfo } from './texinfo.ts';

export interface Image {
  w: number;
  h: number;
  /** RGBA8, w*h*4 bytes. */
  rgba: Uint8Array;
}

export interface DecodedTexture {
  frames: Image[];
  /** Mip levels after the full-size image, for frame 0. */
  mips: Image[];
  /** CI palette as RGBA8 (16 or 256 entries). */
  palette?: Uint8Array;
  /** Bytes the reading accounts for, from the start of the file. */
  used: number;
  /** With `track`: the byte ranges the decode actually read (texels and palette), sorted and merged. */
  read?: Range[];
}

/**
 * Simulates a G_LOADBLOCK with a non-zero dxt: the RDP word-swaps every odd load line (lineBytes long) as it
 * writes TMEM. Sampling then swaps odd tile rows back, so data loaded this way is stored linear when its
 * tiles have the load's row length, and pre-shuffled when they do not.
 */
export function blockLoad(src: Uint8Array, at: number, bytes: number, lineBytes: number): Uint8Array {
  const out = new Uint8Array(bytes);
  for (let i = 0; i < bytes; i++) {
    const line = Math.floor(i / lineBytes);
    const s = at + (line & 1 ? i ^ 4 : i);
    out[i] = s < src.length ? src[s] : 0;
  }
  return out;
}

/**
 * The RGBA16 colour image plus I4 image of TextureDesc fmt 5 (spritedraw.c:sprite_loadTexture; levelsprites.c
 * draws the particle frames the same way): colour from tile 0 (TEXEL0), alpha from the I4 tile 1 (TEXEL1),
 * as the combiner `0,0,0,TEXEL0, 0,0,0,TEXEL1` of sprite_drawBillboard does. `tmem` is the frame as TMEM
 * holds it; the I4 tile starts w*h*2 bytes in, rows padded to 8 bytes.
 */
export function decodeColourI4(tmem: Uint8Array, at: number, w: number, h: number, touched?: Uint8Array): Image {
  const colour = decodeTexels(tmem, at, FMT.RGBA, SIZ.b16, w, h, { interleaved: true, touched });
  const i4Row = Math.ceil(w / 16) * 8;
  const alpha = decodeTexels(tmem, at + w * h * 2, FMT.I, SIZ.b4, w, h, { interleaved: true, touched }, i4Row);
  for (let p = 0; p < w * h; p++) colour[p * 4 + 3] = alpha[p * 4];
  return { w, h, rgba: colour };
}

/** Sorted, merged runs of the set bytes of `t`. */
export function touchedRanges(t: Uint8Array): Range[] {
  const out: Range[] = [];
  for (let i = 0; i < t.length; ) {
    if (!t[i]) {
      i++;
      continue;
    }
    let j = i;
    while (j < t.length && t[j]) j++;
    out.push({ start: i, end: j });
    i = j;
  }
  return out;
}

/** Decodes a texture-pool file under `info`. Missing bytes read as zero. `track` also reports the bytes read. */
export function decodeTexture(b: Uint8Array, info: TexInfo, track = false): DecodedTexture {
  const per = frameBytes(info);
  const palBytes = info.layout === 'plain' ? paletteBytes(info.fmt, info.siz) : 0;
  const palAt = info.frames * per;
  const palette = palBytes ? decodePalette(b, palAt, palBytes / 2, info.tlut ?? 'rgba16') : undefined;
  const touched = track ? new Uint8Array(b.length) : undefined;
  if (touched && palBytes) touched.fill(1, Math.min(palAt, b.length), Math.min(palAt + palBytes, b.length));
  const frames: Image[] = [];
  const mips: Image[] = [];
  for (let f = 0; f < info.frames; f++) {
    const at = f * per;
    if (info.layout === 'colour+i4') {
      frames.push(decodeColourI4(b, at, info.w, info.h, touched));
      continue;
    }
    for (let k = 0; k < (f === 0 ? info.mips : 1); k++) {
      const m = mipLevel(info, k);
      const rgba = decodeTexels(b, at + m.at, info.fmt, info.siz, m.w, m.h, { interleaved: info.interleaved, palette, touched }, m.stride);
      (k === 0 ? frames : mips).push({ w: m.w, h: m.h, rgba });
    }
  }
  return { frames, mips, palette, used: palAt + palBytes, read: touched && touchedRanges(touched) };
}

/**
 * How noisy an image looks: mean absolute difference between neighbouring pixels (composited over grey),
 * divided by the mean absolute deviation from the image's mean. A natural texture read with the right
 * format and width scores low; a wrong width or format turns into noise and scores high. Flat images
 * (nothing to judge) score Infinity.
 */
export function roughness(img: Image): number {
  const { w, h, rgba } = img;
  const n = w * h;
  if (n < 4) return Infinity;
  const v = new Float32Array(n * 4);
  for (let p = 0; p < n; p++) {
    const a = rgba[p * 4 + 3] / 255;
    for (let k = 0; k < 3; k++) v[p * 4 + k] = rgba[p * 4 + k] * a + 128 * (1 - a);
    v[p * 4 + 3] = rgba[p * 4 + 3];
  }
  const mean = [0, 0, 0, 0];
  for (let p = 0; p < n; p++) for (let k = 0; k < 4; k++) mean[k] += v[p * 4 + k] / n;
  let dev = 0;
  for (let p = 0; p < n; p++) for (let k = 0; k < 4; k++) dev += Math.abs(v[p * 4 + k] - mean[k]);
  dev /= n;
  if (dev < 1) return Infinity;
  let grad = 0;
  let pairs = 0;
  for (let y = 0; y < h; y++)
    for (let x = 0; x < w; x++) {
      const p = (y * w + x) * 4;
      if (x + 1 < w) {
        for (let k = 0; k < 4; k++) grad += Math.abs(v[p + k] - v[p + 4 + k]);
        pairs++;
      }
      if (y + 1 < h) {
        for (let k = 0; k < 4; k++) grad += Math.abs(v[p + k] - v[p + w * 4 + k]);
        pairs++;
      }
    }
  return pairs ? grad / pairs / dev : Infinity;
}

/** Picks the candidate reading whose full-size image is least noisy. Ties keep the earlier (likelier) one. */
export function pickReading<T extends { info: TexInfo; prior?: boolean }>(b: Uint8Array, candidates: T[]): { pick: T; score: number; scores: number[] } {
  const scores = candidates.map((c) => roughness(decodeTexture(b, c.info).frames[0]));
  // The first candidates come from textures of the same size that the game describes; give them a small edge.
  const weight = (i: number) => scores[i] * (candidates[i].prior ? 0.92 : 1);
  let best = 0;
  for (let i = 1; i < candidates.length; i++) if (weight(i) < weight(best)) best = i;
  return { pick: candidates[best], score: scores[best], scores };
}
