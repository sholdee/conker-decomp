// A light F3DEX2 display-list reader for texture evidence: it follows the RDP texture state (G_SETTIMG,
// G_SETTILE, G_LOADBLOCK, G_LOADTILE, G_LOADTLUT, G_SETTILESIZE, the TLUT bits of the other mode) through a
// byte buffer and reports, at each draw command, which texture image fed which render tile. General N64
// knowledge (libultra gbi.h, F3DEX2 opcodes); the Conker-specific part, how a segment-0 G_SETTIMG address
// names a texture, is in formats/texture/texinfo.ts.

import { u32 } from '../core/bytes.ts';

export const G = {
  VTX: 0x01,
  TRI1: 0x05,
  TRI2: 0x06,
  QUAD: 0x07,
  TEXRECT: 0xe4,
  ENDDL: 0xdf,
  SETOTHERMODE_H: 0xe3,
  RDPSETOTHERMODE: 0xef,
  LOADTLUT: 0xf0,
  SETTILESIZE: 0xf2,
  LOADBLOCK: 0xf3,
  LOADTILE: 0xf4,
  SETTILE: 0xf5,
  SETTIMG: 0xfd,
} as const;

/** G_TT_* (other mode bits 14-15). */
export const TT = { NONE: 0, RGBA16: 2, IA16: 3 } as const;

export interface TileDesc {
  fmt: number;
  siz: number;
  /** Row length in 64-bit TMEM words. */
  line: number;
  /** TMEM address in 64-bit words. */
  tmem: number;
  palette: number;
  /** 2^mask wrap sizes (0 = no mask). */
  masks: number;
  maskt: number;
  /** G_SETTILESIZE extent in texels (0 = never set). */
  w: number;
  h: number;
}

/** A G_SETTIMG image: its raw address word, format and width (texels of its size per DRAM row). */
export interface ImageRef {
  fmt: number;
  siz: number;
  addr: number;
  w: number;
}

/** One texture load seen before a draw. */
export interface LoadRecord {
  kind: 'block' | 'tile' | 'tlut';
  image: ImageRef;
  /** TMEM destination in 64-bit words. */
  tmem: number;
  /** LOADBLOCK: texels loaded (in the image's size units) and dxt; LOADTILE: rectangle; LOADTLUT: entries. */
  texels: number;
  dxt: number;
  rect?: { w: number; h: number };
  /** Command offset in the buffer. */
  at: number;
}

/** Reported once per draw for each render tile whose TMEM area was loaded since the previous draw. */
export interface TileUse {
  load: LoadRecord;
  tile: TileDesc;
  tileIndex: number;
  /** The TLUT loaded for this draw (when any), and the other-mode TLUT type at the draw. */
  tlut?: LoadRecord;
  tt: number;
}

const blankTile = (): TileDesc => ({ fmt: 0, siz: 0, line: 0, tmem: 0, palette: 0, masks: 0, maskt: 0, w: 0, h: 0 });

/**
 * Strict field checks for the commands this reader trusts, so that vertex or matrix data that happens to
 * start with an RDP opcode byte is skipped. Reserved bits must be zero.
 */
function plausible(op: number, w0: number, w1: number): boolean {
  switch (op) {
    case G.SETTIMG:
      return (w0 & 0x0007f000) === 0; // bits 12-18 unused
    case G.SETTILE:
      return (w0 & 0x00040000) === 0 && w1 >>> 27 === 0;
    case G.LOADBLOCK:
    case G.LOADTILE:
    case G.LOADTLUT:
    case G.SETTILESIZE:
      return w1 >>> 27 === 0;
    case G.SETOTHERMODE_H:
      return (w0 & 0x00ff0000) === 0;
    case G.VTX: {
      // F3DEX2 G_VTX: n in bits 12-19, (v0 + n) * 2 in bits 0-7.
      const n = (w0 >>> 12) & 0xff;
      return n > 0 && n <= 64 && (w0 & 0xf01) === 0 && ((w0 >>> 1) & 0x7f) >= n;
    }
  }
  return true;
}

/**
 * Walks every 8-byte aligned command in buf[start, end) and calls onUse at each draw (G_VTX, G_TRI1/2,
 * G_QUAD, G_TEXRECT, opcodes 0x10-0x1F) for the render tiles whose TMEM was loaded since the last draw. State carries over G_ENDDL,
 * as it does when the game runs a model's display lists one after another.
 */
export function walkTextureState(buf: Uint8Array, onUse: (u: TileUse, drawAt: number) => void, start = 0, end = buf.length): void {
  const tiles: TileDesc[] = Array.from({ length: 8 }, blankTile);
  let image: ImageRef | undefined;
  let tt: number = TT.NONE;
  let pending: LoadRecord[] = [];
  let tluts: LoadRecord[] = [];
  let sinceLoad = 0;
  for (let o = start - (start & 7); o + 8 <= end; o += 8) {
    const w0 = u32(buf, o);
    const w1 = u32(buf, o + 4);
    const op = w0 >>> 24;
    if (!plausible(op, w0, w1)) continue;
    // Conker's models draw with commands of their own microcode, opcodes 0x10-0x1F (seen in the ROM right
    // where triangles go, after the texture loads and before the next material); count them as draws.
    const draw = op === G.VTX || op === G.TRI1 || op === G.TRI2 || op === G.QUAD || op === G.TEXRECT || (op >= 0x10 && op <= 0x1f);
    switch (draw ? -1 : op) {
      case G.SETTIMG:
        image = { fmt: (w0 >>> 21) & 7, siz: (w0 >>> 19) & 3, addr: w1, w: (w0 & 0xfff) + 1 };
        break;
      case G.SETTILE: {
        const t = tiles[(w1 >>> 24) & 7];
        t.fmt = (w0 >>> 21) & 7;
        t.siz = (w0 >>> 19) & 3;
        t.line = (w0 >>> 9) & 0x1ff;
        t.tmem = w0 & 0x1ff;
        t.palette = (w1 >>> 20) & 0xf;
        t.maskt = (w1 >>> 14) & 0xf;
        t.masks = (w1 >>> 4) & 0xf;
        break;
      }
      case G.SETTILESIZE: {
        const t = tiles[(w1 >>> 24) & 7];
        const uls = (w0 >>> 12) & 0xfff, ult = w0 & 0xfff, lrs = (w1 >>> 12) & 0xfff, lrt = w1 & 0xfff;
        t.w = ((lrs - uls) >> 2) + 1;
        t.h = ((lrt - ult) >> 2) + 1;
        break;
      }
      case G.LOADBLOCK:
      case G.LOADTILE:
      case G.LOADTLUT: {
        if (!image) break;
        const tile = tiles[(w1 >>> 24) & 7];
        const lrs = (w1 >>> 12) & 0xfff;
        const rec: LoadRecord = {
          kind: op === G.LOADBLOCK ? 'block' : op === G.LOADTILE ? 'tile' : 'tlut',
          image,
          tmem: tile.tmem,
          texels: op === G.LOADBLOCK ? lrs + 1 : op === G.LOADTLUT ? (lrs >> 2) + 1 : 0,
          dxt: op === G.LOADBLOCK ? w1 & 0xfff : 0,
          at: o,
        };
        if (op === G.LOADTILE) {
          const uls = (w0 >>> 12) & 0xfff, ult = w0 & 0xfff, lrt = w1 & 0xfff;
          rec.rect = { w: ((lrs - uls) >> 2) + 1, h: ((lrt - ult) >> 2) + 1 };
        }
        if (op === G.LOADTLUT) tluts = [rec, ...tluts.filter((t) => t.tmem !== rec.tmem)];
        else pending = [rec, ...pending.filter((p) => p.tmem !== rec.tmem)];
        sinceLoad = 0;
        break;
      }
      case G.SETOTHERMODE_H: {
        const len = (w0 & 0xff) + 1;
        const sft = 32 - ((w0 >>> 8) & 0xff) - len;
        if (sft <= 14 && sft + len >= 16) tt = (w1 >>> 14) & 3;
        break;
      }
      case G.RDPSETOTHERMODE:
        tt = (w0 >>> 14) & 3;
        break;
      case -1:
        if (pending.length) {
          for (const load of pending) {
            for (let ti = 0; ti < 8; ti++) {
              const tile = tiles[ti];
              if (ti === 7 || tile.tmem !== load.tmem || tile.line === 0) continue;
              // 4/8-bit tiles read through the TLUT when one is enabled, whatever their format field says.
              const tlut = tile.siz <= 1 ? tluts.find((t) => t.tmem === 256 + tile.palette * 16) ?? tluts[0] : undefined;
              onUse({ load, tile: { ...tile }, tileIndex: ti, tlut, tt }, o);
            }
          }
          pending = [];
        }
        break;
    }
    // A load that is never drawn within a few hundred commands belongs to data that only looked like a list.
    if (pending.length && ++sinceLoad > 256) pending = [];
  }
}
