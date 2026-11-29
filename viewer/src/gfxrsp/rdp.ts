// Reads an RDP command stream (what a graphics microcode hands to the RDP) and turns each triangle
// command back into its three vertices: screen position, shade colour, texture coordinates and depth.
//
// The command formats are the RDP's own (hardware, not game-specific):
// src: include/2.0L/PR/gbi.h (the "RDP command" comments: G_TRI_FILL .. G_TRI_SHADE_TXTR_ZBUFF, 0xC8-0xCF)
// A triangle is 4 words of edge coefficients, then 8 words of shade, 8 of texture and 2 of depth
// coefficients when the command has them. All values are s15.16 (y: s11.2).

export interface RdpVertex {
  /** Screen position in pixels. */
  x: number;
  y: number;
  /** Shade colour, 0-255 scale (not rounded). Present when the triangle has shade coefficients. */
  r?: number;
  g?: number;
  b?: number;
  a?: number;
  /** Texture coordinates after the perspective division, in S10.5 units (32 per texel). */
  s?: number;
  t?: number;
  /** The W coefficient at the vertex (1/w, scaled so that the largest of the three is about 0x7FFF). */
  w?: number;
  /** Depth, in the 15.3 units of the Z coefficient's integer part (0x7FE0 is the far plane after the viewport). */
  z?: number;
}

export interface RdpTriangle {
  /** Byte offset of the command in the stream. */
  at: number;
  shade: boolean;
  texture: boolean;
  zbuffer: boolean;
  /** Left-major flag, mip level count - 1 and tile of the command. */
  lft: boolean;
  level: number;
  tile: number;
  /** The vertices: top (smallest y), middle, bottom, from the triangle command alone. */
  v: [RdpVertex, RdpVertex, RdpVertex];
  /** The y of the three vertices (exact: s11.2) and the x of the edges at their first scanline. */
  yh: number;
  ym: number;
  yl: number;
  xh: number;
  xm: number;
  xl: number;
  /**
   * The attributes at a screen position, from the coefficients (base value at the major edge, the
   * change along that edge and the change per pixel in x). With the exact position of a vertex this is
   * better conditioned than `v`, whose x comes from the edge slopes.
   */
  evalAt(x: number, y: number): RdpVertex;
  /**
   * How well the coefficients determine the vertex values: the smaller of the triangle's height and
   * its width at the middle vertex, in pixels. Below about 2 the slopes are too steep to trust.
   */
  extent: number;
}

export interface RdpCommand {
  at: number;
  /** The command byte the microcode wrote (0xC8-0xCF for triangles, the GBI byte for the rest). */
  op: number;
  w0: number;
  w1: number;
  tri?: RdpTriangle;
}

const s32at = (dv: DataView, o: number) => dv.getInt32(o);
/** Four s15.16 values whose integer halves are at `hi` and fraction halves at `lo`. */
const fix4 = (dv: DataView, hi: number, lo: number): number[] =>
  [0, 2, 4, 6].map((k) => dv.getInt16(hi + k) + dv.getUint16(lo + k) / 65536);

/** Number of 64-bit words of the RDP command whose first byte is `op`. */
export function rdpCommandWords(op: number): number {
  const c = op & 0x3f;
  if (c >= 0x08 && c <= 0x0f) return 4 + (c & 4 ? 8 : 0) + (c & 2 ? 8 : 0) + (c & 1 ? 2 : 0);
  if (c === 0x24 || c === 0x25) return 2; // texture rectangle
  return 1;
}

function decodeTriangle(dv: DataView, at: number, op: number): RdpTriangle {
  const c = op & 0x3f;
  const shade = (c & 4) !== 0;
  const texture = (c & 2) !== 0;
  const zbuffer = (c & 1) !== 0;
  const w0 = dv.getUint32(at);
  const w1 = dv.getUint32(at + 4);
  const sext14 = (v: number) => ((v & 0x3fff) << 18) >> 18;
  const yl = sext14(w0) / 4;
  const ym = sext14(w1 >>> 16) / 4;
  const yh = sext14(w1) / 4;
  const xl = s32at(dv, at + 8) / 65536;
  const xh = s32at(dv, at + 16) / 65536;
  const dxhdy = s32at(dv, at + 20) / 65536;
  const xm = s32at(dv, at + 24) / 65536;

  // XH and XM are the x of the major edge (top to bottom vertex) and of the top-to-middle edge at the
  // scanline of the top vertex, floor(YH). The attributes are given at (XH, floor(YH)).
  const y0 = Math.floor(yh);
  const major = (y: number) => xh + dxhdy * (y - y0);

  type Coef = { base: number[]; ddx: number[]; dde: number[] };
  let o = at + 32;
  const read = (): Coef => {
    const k: Coef = { base: fix4(dv, o, o + 16), ddx: fix4(dv, o + 8, o + 24), dde: fix4(dv, o + 32, o + 48) };
    o += 64;
    return k;
  };
  const sh = shade ? read() : undefined;
  const tx = texture ? read() : undefined;
  const zc = zbuffer ? { z: s32at(dv, o) / 65536, dzdx: s32at(dv, o + 4) / 65536, dzde: s32at(dv, o + 8) / 65536 } : undefined;

  const evalAt = (x: number, y: number): RdpVertex => {
    const dy = y - y0;
    const dx = x - major(y);
    const f = (k: Coef, i: number) => k.base[i] + k.dde[i] * dy + k.ddx[i] * dx;
    const v: RdpVertex = { x, y };
    if (sh) {
      v.r = f(sh, 0);
      v.g = f(sh, 1);
      v.b = f(sh, 2);
      v.a = f(sh, 3);
    }
    if (tx) {
      // The RDP divides S and T by W, with W = 0x7FFF as one.
      const w = f(tx, 2);
      v.w = w;
      v.s = w !== 0 ? (f(tx, 0) / w) * 32768 : 0;
      v.t = w !== 0 ? (f(tx, 1) / w) * 32768 : 0;
    }
    if (zc) v.z = zc.z + zc.dzde * dy + zc.dzdx * dx;
    return v;
  };
  // The middle vertex: these microcodes write its x as XL, unchanged (measured: XL is within 0.5 pixel
  // of the x in the vertex buffer for every triangle; XM + DxMDy * dy is far off when the top and
  // middle vertices share a scanline).
  const xMid = xl;
  const v: [RdpVertex, RdpVertex, RdpVertex] = [evalAt(major(yh), yh), evalAt(xMid, ym), evalAt(major(yl), yl)];
  return {
    at,
    shade,
    texture,
    zbuffer,
    lft: ((w0 >>> 23) & 1) !== 0,
    level: (w0 >>> 19) & 7,
    tile: (w0 >>> 16) & 7,
    v,
    yh,
    ym,
    yl,
    xh,
    xm,
    xl,
    evalAt,
    extent: Math.min(yl - yh, Math.abs(xMid - major(ym))),
  };
}

/** Splits an RDP command stream into commands and decodes the triangles. */
export function parseRdp(stream: Uint8Array): RdpCommand[] {
  const dv = new DataView(stream.buffer, stream.byteOffset, stream.byteLength);
  const out: RdpCommand[] = [];
  let at = 0;
  while (at + 8 <= stream.length) {
    const op = stream[at];
    const words = rdpCommandWords(op);
    if (at + words * 8 > stream.length) break;
    const c: RdpCommand = { at, op, w0: dv.getUint32(at), w1: dv.getUint32(at + 4) };
    const k = op & 0x3f;
    if (k >= 0x08 && k <= 0x0f) c.tri = decodeTriangle(dv, at, op);
    out.push(c);
    at += words * 8;
  }
  return out;
}
