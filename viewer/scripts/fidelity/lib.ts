// Small image helpers for the fidelity scripts: PNG files (8-bit RGB or RGBA, no interlace), the N64
// frame and Z buffers of a capture, box filters and the metrics. No dependencies beyond node:zlib.

import { deflateSync, inflateSync } from 'node:zlib';
import { readFileSync, writeFileSync } from 'node:fs';

export interface Image {
  width: number;
  height: number;
  /** RGBA, 4 floats per pixel, 0-255. */
  data: Float32Array;
}

export const newImage = (width: number, height: number): Image => ({ width, height, data: new Float32Array(width * height * 4) });

const CRC = (() => {
  const t = new Uint32Array(256);
  for (let n = 0; n < 256; n++) {
    let c = n;
    for (let k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1;
    t[n] = c >>> 0;
  }
  return t;
})();
function crc32(b: Uint8Array): number {
  let c = 0xffffffff;
  for (let i = 0; i < b.length; i++) c = CRC[(c ^ b[i]) & 0xff] ^ (c >>> 8);
  return (c ^ 0xffffffff) >>> 0;
}

/** Writes an image as an 8-bit RGBA PNG (values are rounded and clamped). */
export function writePng(path: string, img: Image, alpha = true) {
  const { width: w, height: h } = img;
  const n = alpha ? 4 : 3;
  const raw = new Uint8Array(h * (1 + w * n));
  for (let y = 0; y < h; y++) {
    const o = y * (1 + w * n) + 1;
    for (let x = 0; x < w; x++)
      for (let c = 0; c < n; c++) raw[o + x * n + c] = Math.max(0, Math.min(255, Math.round(img.data[(y * w + x) * 4 + c])));
  }
  const chunk = (tag: string, data: Uint8Array) => {
    const out = new Uint8Array(12 + data.length);
    const dv = new DataView(out.buffer);
    dv.setUint32(0, data.length);
    for (let i = 0; i < 4; i++) out[4 + i] = tag.charCodeAt(i);
    out.set(data, 8);
    dv.setUint32(8 + data.length, crc32(out.subarray(4, 8 + data.length)));
    return out;
  };
  const ihdr = new Uint8Array(13);
  const dv = new DataView(ihdr.buffer);
  dv.setUint32(0, w);
  dv.setUint32(4, h);
  ihdr[8] = 8;
  ihdr[9] = alpha ? 6 : 2;
  writeFileSync(path, Buffer.concat([Uint8Array.of(0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a), chunk('IHDR', ihdr), chunk('IDAT', deflateSync(raw, { level: 6 })), chunk('IEND', new Uint8Array(0))]));
}

/** Reads an 8-bit RGB or RGBA PNG without interlace (what writePng and fidrun.py write). */
export function readPng(path: string): Image {
  const b = new Uint8Array(readFileSync(path));
  const dv = new DataView(b.buffer, b.byteOffset, b.byteLength);
  let o = 8;
  let w = 0;
  let h = 0;
  let n = 0;
  const idat: Uint8Array[] = [];
  while (o < b.length) {
    const len = dv.getUint32(o);
    const tag = String.fromCharCode(...b.subarray(o + 4, o + 8));
    const data = b.subarray(o + 8, o + 8 + len);
    if (tag === 'IHDR') {
      w = dv.getUint32(o + 8);
      h = dv.getUint32(o + 12);
      if (data[8] !== 8 || (data[9] !== 2 && data[9] !== 6) || data[12] !== 0) throw new Error(`${path}: only 8-bit RGB(A) PNG without interlace`);
      n = data[9] === 6 ? 4 : 3;
    } else if (tag === 'IDAT') idat.push(data);
    o += 12 + len;
  }
  const raw = new Uint8Array(inflateSync(Buffer.concat(idat)));
  const img = newImage(w, h);
  const stride = w * n;
  const prev = new Uint8Array(stride);
  const cur = new Uint8Array(stride);
  for (let y = 0; y < h; y++) {
    const f = raw[y * (stride + 1)];
    const line = raw.subarray(y * (stride + 1) + 1, (y + 1) * (stride + 1));
    for (let i = 0; i < stride; i++) {
      const a = i >= n ? cur[i - n] : 0;
      const up = prev[i];
      const c = i >= n ? prev[i - n] : 0;
      let v = line[i];
      if (f === 1) v += a;
      else if (f === 2) v += up;
      else if (f === 3) v += (a + up) >> 1;
      else if (f === 4) {
        const p = a + up - c;
        const pa = Math.abs(p - a);
        const pb = Math.abs(p - up);
        const pc = Math.abs(p - c);
        v += pa <= pb && pa <= pc ? a : pb <= pc ? up : c;
      }
      cur[i] = v & 0xff;
    }
    for (let x = 0; x < w; x++) {
      for (let c = 0; c < n; c++) img.data[(y * w + x) * 4 + c] = cur[x * n + c];
      if (n === 3) img.data[(y * w + x) * 4 + 3] = 255;
    }
    prev.set(cur);
  }
  return img;
}

/**
 * What one step of a 5-bit frame buffer channel is on the 0-255 scale of a render. The RDP computes a
 * pixel with 8 bits per channel (c) and stores the top 5 after its dither: v = floor(c / 8), plus 1 when
 * c mod 8 is more than the dither value (0-7, each twice in a 4x4 block of the magic square that the
 * compared draws use). So the mean of v * 8 is c: this scale has no bias. (v * 8 + 4 is right only
 * without dither; v * 255 / 31 and the VI's (v << 3) | (v >> 2) are up to 7 too bright.)
 * Measured: scripts/fidelity/scale.ts, tools/fidelity/README.md, "The scale of the game frame".
 */
export const FRAME_STEP = 8;

/**
 * The RDP's 16-bit frame buffer (big-endian RGBA5551) as an image. Each 5-bit channel v becomes
 * v * step. Alpha holds the top coverage bit (0 or 255).
 */
export function frameBuffer(bytes: Uint8Array, width: number, height: number, step = FRAME_STEP): Image {
  const img = newImage(width, height);
  for (let i = 0; i < width * height; i++) {
    const v = (bytes[2 * i] << 8) | bytes[2 * i + 1];
    img.data[i * 4] = ((v >> 11) & 31) * step;
    img.data[i * 4 + 1] = ((v >> 6) & 31) * step;
    img.data[i * 4 + 2] = ((v >> 1) & 31) * step;
    img.data[i * 4 + 3] = v & 1 ? 255 : 0;
  }
  return img;
}

/** The 16-bit Z buffer words of a capture. A pixel that no Z-buffered surface wrote holds the clear value. */
export function zBuffer(bytes: Uint8Array, width: number, height: number): Uint16Array {
  const z = new Uint16Array(width * height);
  for (let i = 0; i < z.length; i++) z[i] = (bytes[2 * i] << 8) | bytes[2 * i + 1];
  return z;
}

/** Raw RGBA bytes (rows from the top) as an image. */
export function fromRgba(bytes: Uint8Array, width: number, height: number): Image {
  const img = newImage(width, height);
  img.data.set(bytes);
  return img;
}

/** Box-filters an image down by an integer factor. */
export function downsample(img: Image, k: number): Image {
  if (k === 1) return img;
  const w = img.width / k;
  const h = img.height / k;
  const out = newImage(w, h);
  for (let y = 0; y < h; y++)
    for (let x = 0; x < w; x++)
      for (let c = 0; c < 4; c++) {
        let s = 0;
        for (let j = 0; j < k; j++) for (let i = 0; i < k; i++) s += img.data[((y * k + j) * img.width + x * k + i) * 4 + c];
        out.data[(y * w + x) * 4 + c] = s / (k * k);
      }
  return out;
}

/** A 3x3 box blur of the colour channels over the pixels of `mask` (pixels outside it do not contribute). */
export function blur3(img: Image, mask?: Uint8Array): Image {
  const { width: w, height: h } = img;
  const out = newImage(w, h);
  for (let y = 0; y < h; y++)
    for (let x = 0; x < w; x++) {
      const s = [0, 0, 0];
      let n = 0;
      for (let j = -1; j <= 1; j++)
        for (let i = -1; i <= 1; i++) {
          const xx = x + i;
          const yy = y + j;
          if (xx < 0 || yy < 0 || xx >= w || yy >= h) continue;
          if (mask && !mask[yy * w + xx]) continue;
          const o = (yy * w + xx) * 4;
          s[0] += img.data[o];
          s[1] += img.data[o + 1];
          s[2] += img.data[o + 2];
          n++;
        }
      const o = (y * w + x) * 4;
      for (let c = 0; c < 3; c++) out.data[o + c] = n ? s[c] / n : img.data[o + c];
      out.data[o + 3] = img.data[o + 3];
    }
  return out;
}

export interface Metrics {
  /** Pixels compared. */
  pixels: number;
  /** Mean absolute difference of the colour channels, 0-255. */
  mae: number;
  /** Mean signed difference per channel (test minus reference): a colour or brightness shift. */
  bias: [number, number, number];
  /** Peak signal-to-noise ratio in dB over the colour channels. */
  psnr: number;
  /** PSNR after a 3x3 box blur of both images: without the frame buffer's dither and 5-bit steps. */
  psnrBlur: number;
  /** Mean structural similarity of the luma (8x8 windows, step 4) over windows that lie in the mask. */
  ssim: number;
  /** Share of the pixels whose largest channel difference, after the blur, is above 24. */
  bad: number;
}

const luma = (d: Float32Array, o: number) => 0.299 * d[o] + 0.587 * d[o + 1] + 0.114 * d[o + 2];

/** Compares `test` with `ref` over the pixels of `mask` (all pixels when absent). */
export function compare(ref: Image, test: Image, mask?: Uint8Array): Metrics {
  const { width: w, height: h } = ref;
  if (test.width !== w || test.height !== h) throw new Error('image sizes differ');
  const rb = blur3(ref, mask);
  const tb = blur3(test, mask);
  let n = 0;
  let abs = 0;
  let sq = 0;
  let sqb = 0;
  let bad = 0;
  const bias: [number, number, number] = [0, 0, 0];
  for (let i = 0; i < w * h; i++) {
    if (mask && !mask[i]) continue;
    n++;
    let worst = 0;
    for (let c = 0; c < 3; c++) {
      const d = test.data[i * 4 + c] - ref.data[i * 4 + c];
      abs += Math.abs(d);
      sq += d * d;
      bias[c] += d;
      const db = tb.data[i * 4 + c] - rb.data[i * 4 + c];
      sqb += db * db;
      worst = Math.max(worst, Math.abs(db));
    }
    if (worst > 24) bad++;
  }
  const psnr = (s: number) => (n === 0 ? NaN : s === 0 ? Infinity : 10 * Math.log10((255 * 255) / (s / (n * 3))));
  // SSIM on 8x8 windows of the luma, with the usual constants.
  const C1 = (0.01 * 255) ** 2;
  const C2 = (0.03 * 255) ** 2;
  let ss = 0;
  let wn = 0;
  for (let y = 0; y + 8 <= h; y += 4)
    for (let x = 0; x + 8 <= w; x += 4) {
      let ok = true;
      let ma = 0;
      let mb = 0;
      for (let j = 0; j < 8 && ok; j++)
        for (let i = 0; i < 8; i++) {
          const p = (y + j) * w + x + i;
          if (mask && !mask[p]) {
            ok = false;
            break;
          }
          ma += luma(ref.data, p * 4);
          mb += luma(test.data, p * 4);
        }
      if (!ok) continue;
      ma /= 64;
      mb /= 64;
      let va = 0;
      let vb = 0;
      let cov = 0;
      for (let j = 0; j < 8; j++)
        for (let i = 0; i < 8; i++) {
          const p = ((y + j) * w + x + i) * 4;
          const a = luma(ref.data, p) - ma;
          const b = luma(test.data, p) - mb;
          va += a * a;
          vb += b * b;
          cov += a * b;
        }
      va /= 63;
      vb /= 63;
      cov /= 63;
      ss += ((2 * ma * mb + C1) * (2 * cov + C2)) / ((ma * ma + mb * mb + C1) * (va + vb + C2));
      wn++;
    }
  return {
    pixels: n,
    mae: n ? abs / (n * 3) : NaN,
    bias: bias.map((b) => (n ? b / n : NaN)) as [number, number, number],
    psnr: psnr(sq),
    psnrBlur: psnr(sqb),
    ssim: wn ? ss / wn : NaN,
    bad: n ? bad / n : NaN,
  };
}

/** Mean absolute difference of the colour channels over the mask (the cheap part of `compare`). */
export function meanAbs(ref: Image, test: Image, mask?: Uint8Array): number {
  let n = 0;
  let abs = 0;
  for (let i = 0; i < ref.width * ref.height; i++) {
    if (mask && !mask[i]) continue;
    n++;
    for (let c = 0; c < 3; c++) abs += Math.abs(test.data[i * 4 + c] - ref.data[i * 4 + c]);
  }
  return n ? abs / (n * 3) : NaN;
}

/** A difference heat map: black (equal) through red and yellow to white (a difference of 96 or more); grey outside the mask. */
export function heatmap(ref: Image, test: Image, mask?: Uint8Array): Image {
  const { width: w, height: h } = ref;
  const out = newImage(w, h);
  for (let i = 0; i < w * h; i++) {
    const o = i * 4;
    out.data[o + 3] = 255;
    if (mask && !mask[i]) {
      out.data[o] = out.data[o + 1] = out.data[o + 2] = 48;
      continue;
    }
    let d = 0;
    for (let c = 0; c < 3; c++) d = Math.max(d, Math.abs(test.data[o + c] - ref.data[o + c]));
    const t = Math.min(1, d / 96);
    out.data[o] = 255 * Math.min(1, t * 3);
    out.data[o + 1] = 255 * Math.max(0, Math.min(1, t * 3 - 1));
    out.data[o + 2] = 255 * Math.max(0, Math.min(1, t * 3 - 2));
  }
  return out;
}

/** Several images of the same height side by side. */
export function sideBySide(...imgs: Image[]): Image {
  const h = imgs[0].height;
  const w = imgs.reduce((s, i) => s + i.width, 0);
  const out = newImage(w, h);
  let x0 = 0;
  for (const im of imgs) {
    for (let y = 0; y < h; y++) out.data.set(im.data.subarray(y * im.width * 4, (y + 1) * im.width * 4), (y * w + x0) * 4);
    x0 += im.width;
  }
  return out;
}

/** Nearest-neighbour enlargement, for viewing. */
export function enlarge(img: Image, k: number): Image {
  const out = newImage(img.width * k, img.height * k);
  for (let y = 0; y < out.height; y++)
    for (let x = 0; x < out.width; x++) {
      const s = (Math.floor(y / k) * img.width + Math.floor(x / k)) * 4;
      out.data.set(img.data.subarray(s, s + 4), (y * out.width + x) * 4);
    }
  return out;
}
