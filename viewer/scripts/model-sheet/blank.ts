// Finds renders of the model review sheet that show only the background, for example the back of a model whose
// faces are one-sided (culled from behind). Reads the 8-bit, non-interlaced RGB or RGBA PNGs that the headless
// browser writes; any other kind returns undefined (unknown).

import { unzlibSync } from 'fflate';

/** The pixels of a PNG, or undefined when it is not 8-bit RGB/RGBA without interlace. */
export function readPng(png: Uint8Array): { w: number; h: number; ch: number; px: Uint8Array } | undefined {
  const dv = new DataView(png.buffer, png.byteOffset, png.byteLength);
  if (png.length < 33 || dv.getUint32(0) !== 0x89504e47) return undefined;
  let o = 8;
  let w = 0;
  let h = 0;
  let ch = 0;
  const idat: Uint8Array[] = [];
  while (o + 8 <= png.length) {
    const len = dv.getUint32(o);
    const type = String.fromCharCode(...png.subarray(o + 4, o + 8));
    const body = png.subarray(o + 8, o + 8 + len);
    if (type === 'IHDR') {
      w = dv.getUint32(o + 8);
      h = dv.getUint32(o + 12);
      const depth = body[8];
      const color = body[9];
      if (depth !== 8 || body[12] !== 0 || (color !== 2 && color !== 6)) return undefined;
      ch = color === 6 ? 4 : 3;
    } else if (type === 'IDAT') idat.push(body);
    else if (type === 'IEND') break;
    o += 12 + len;
  }
  if (!ch) return undefined;
  const all = new Uint8Array(idat.reduce((n, b) => n + b.length, 0));
  let p = 0;
  for (const b of idat) {
    all.set(b, p);
    p += b.length;
  }
  const raw = unzlibSync(all);
  const stride = w * ch;
  const px = new Uint8Array(h * stride);
  for (let y = 0; y < h; y++) {
    const f = raw[y * (stride + 1)];
    const src = raw.subarray(y * (stride + 1) + 1, (y + 1) * (stride + 1));
    const row = px.subarray(y * stride, (y + 1) * stride);
    const up = y ? px.subarray((y - 1) * stride, y * stride) : new Uint8Array(stride);
    for (let x = 0; x < stride; x++) {
      const a = x >= ch ? row[x - ch] : 0;
      const b = up[x];
      const c = x >= ch ? up[x - ch] : 0;
      let v = src[x];
      if (f === 1) v += a;
      else if (f === 2) v += b;
      else if (f === 3) v += (a + b) >> 1;
      else if (f === 4) {
        const pp = a + b - c;
        const pa = Math.abs(pp - a);
        const pb = Math.abs(pp - b);
        const pc = Math.abs(pp - c);
        v += pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
      }
      row[x] = v & 0xff;
    }
  }
  return { w, h, ch, px };
}

/**
 * True when (almost) every pixel equals the top-left one: the picture is the plain background. `tolerance` is the
 * share of pixels that may differ (anti-aliasing specks), `delta` the per-channel difference that counts.
 */
export function isBlankPng(png: Uint8Array, tolerance = 0.0005, delta = 6): boolean | undefined {
  const img = readPng(png);
  if (!img) return undefined;
  const { px, ch } = img;
  let differ = 0;
  const n = px.length / ch;
  for (let i = 0; i < px.length; i += ch) {
    if (Math.abs(px[i] - px[0]) > delta || Math.abs(px[i + 1] - px[1]) > delta || Math.abs(px[i + 2] - px[2]) > delta) differ++;
  }
  return differ <= n * tolerance;
}
