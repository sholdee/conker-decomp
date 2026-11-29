// Writes display-list commands and the data structures they point to, in the encodings of PR/gbi.h
// with F3DEX_GBI_2 (the macros the game's C uses). Used to rebuild the commands the game's draw code
// emits around a model's display list.
// src: include/2.0L/PR/gbi.h

import { G, MV, MW } from '../n64/gbi.ts';
import type { Mat4 } from '../n64/dl.ts';

export const G_MTX_MODELVIEW = 0;
export const G_MTX_PROJECTION = 4;
export const G_MTX_MUL = 0;
export const G_MTX_LOAD = 2;
export const G_MTX_NOPUSH = 0;

/** A display list being written. Addresses are RDRAM addresses (physical or segmented). */
export class DlWriter {
  private w: number[] = [];

  get length(): number {
    return this.w.length * 4;
  }

  cmd(w0: number, w1: number): this {
    this.w.push(w0 >>> 0, w1 >>> 0);
    return this;
  }

  bytes(): Uint8Array {
    const b = new Uint8Array(this.w.length * 4);
    const dv = new DataView(b.buffer);
    this.w.forEach((v, i) => dv.setUint32(i * 4, v));
    return b;
  }

  /** gDma2p: `len` bytes from `addr`, index and offset in the low half. */
  private dma2p(op: number, addr: number, len: number, index: number, offset: number): this {
    return this.cmd((op << 24) | ((((len - 1) / 8) & 0x1f) << 19) | (((offset / 8) & 0xff) << 8) | (index & 0xff), addr);
  }

  /** gSPMatrix(m, params): the parameter is stored XOR G_MTX_PUSH. */
  matrix(addr: number, params: number): this {
    return this.dma2p(G.MTX, addr, 64, params ^ 1, 0);
  }

  /** gSPViewport */
  viewport(addr: number): this {
    return this.dma2p(G.MOVEMEM, addr, 16, MV.VIEWPORT, 0);
  }

  /** gSPLookAtX (offset 0) and gSPLookAtY, which the game writes as gSPLight(l, 1) (offset 0x30). */
  lookAt(index: 0 | 1, addr: number): this {
    return this.dma2p(G.MOVEMEM, addr, 16, MV.LIGHT, index * 0x30);
  }

  /** src: src/game/Lighting/PointLight/pointlight.c:gSPPointLight (0x30 bytes at light table offset `offset`) */
  pointLight(addr: number, offset: number): this {
    return this.dma2p(G.MOVEMEM, addr, 0x30, MV.LIGHT, offset);
  }

  /** gMoveWd(index, offset, data) */
  moveWord(index: number, offset: number, data: number): this {
    return this.cmd((G.MOVEWORD << 24) | ((index & 0xff) << 16) | (offset & 0xffff), data);
  }

  /** gSPSegment */
  segment(n: number, base: number): this {
    return this.moveWord(MW.SEGMENT, n * 4, base);
  }

  /** gSPPerspNormalize */
  perspNormalize(scale: number): this {
    return this.moveWord(MW.PERSPNORM, 0, scale & 0xffff);
  }

  /**
   * gSPClipRatio(r): the four G_MW_CLIP words. The positive planes take minus the ratio as 16 bits
   * (FR_POS_FRUSTRATIO_3 is 0x0000FFFD): the high half of the word is the plane's z coefficient and stays 0.
   */
  clipRatio(r: number): this {
    const neg = -r & 0xffff;
    return this.moveWord(MW.CLIP, 0x04, r).moveWord(MW.CLIP, 0x0c, r).moveWord(MW.CLIP, 0x14, neg).moveWord(MW.CLIP, 0x1c, neg);
  }

  /** gSPGeometryMode(clear, set) */
  geometryMode(clear: number, set: number): this {
    return this.cmd((G.GEOMETRYMODE << 24) | (~clear & 0xffffff), set);
  }

  /** gSPTexture(s, t, level, tile, on) */
  texture(s: number, t: number, level: number, tile: number, on: boolean): this {
    return this.cmd((G.TEXTURE << 24) | ((level & 7) << 11) | ((tile & 7) << 8) | (on ? 2 : 0), ((s & 0xffff) << 16) | (t & 0xffff));
  }

  displayList(addr: number): this {
    return this.cmd(G.DL << 24, addr);
  }

  endDisplayList(): this {
    return this.cmd(G.ENDDL << 24, 0);
  }

  /**
   * gSPLoadUcode(text, data), as the main loop writes it.
   * src: src/game/Game/MainLoop/mainloop.c:DL_LOAD_UCODE
   */
  loadUcode(text: number, data: number): this {
    return this.cmd(G.RDPHALF_1 << 24, data).cmd((G.LOAD_UCODE << 24) | (0x800 - 1), text);
  }
}

/**
 * A Mtx: 16 s16 integer parts, then 16 u16 fractions.
 * src: src/libultra/gu/mtxutil.c:guMtxF2L (FTOFIX32: the float times 65536, truncated)
 */
export function mtxBytes(m: Mat4): Uint8Array {
  const b = new Uint8Array(64);
  const dv = new DataView(b.buffer);
  for (let i = 0; i < 16; i++) {
    const f = Math.trunc(m[i] * 65536) | 0;
    dv.setInt16(i * 2, f >> 16);
    dv.setUint16(32 + i * 2, f & 0xffff);
  }
  return b;
}

/** The value a Mtx holds for element i (what the RSP computes with). */
export function mtxFixed(m: Mat4): number[] {
  return Array.from({ length: 16 }, (_, i) => (Math.trunc(m[i] * 65536) | 0) / 65536);
}

/** A Vp: scale and translation in 13.2 fixed point (x, y) and 10-bit depth units (z). */
export function viewportBytes(width: number, height: number): Uint8Array {
  const b = new Uint8Array(16);
  const dv = new DataView(b.buffer);
  // src: include/2.0L/PR/gbi.h (Vp_t): vscale = (width / 2, height / 2, G_MAXZ / 2) and the same as vtrans
  [width * 2, height * 2, 0x1ff, 0, width * 2, height * 2, 0x1ff, 0].forEach((v, i) => dv.setInt16(i * 2, v));
  return b;
}

export interface GfxLight {
  /** 0-255. */
  col: [number, number, number];
  /** Signed bytes. */
  dir?: [number, number, number];
  radius?: number;
  /** View-space position (s16). */
  pos?: [number, number, number];
}

/**
 * One 0x30-byte record of the microcode's light table.
 * src: include/structs.h:PointLightGfx, src/game/Lighting/PointLight/pointlight.c:light_fillGfxLight
 */
export function lightBytes(l: GfxLight): Uint8Array {
  const b = new Uint8Array(0x30);
  const dv = new DataView(b.buffer);
  for (let i = 0; i < 3; i++) {
    b[i] = b[4 + i] = l.col[i];
    dv.setInt8(8 + i, l.dir?.[i] ?? 0);
    dv.setInt16(0x20 + i * 2, l.pos?.[i] ?? 0);
    dv.setInt16(0x28 + i * 2, l.pos?.[i] ?? 0);
  }
  b[0x0c] = l.radius ?? 0;
  return b;
}
