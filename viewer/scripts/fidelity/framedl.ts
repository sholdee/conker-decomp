// Walks the display list of one game frame in a copy of RDRAM (a tools/fidelity capture) and records
// the state the game gave the RSP: the projection and view matrices, the viewport, the fog, the lights,
// the colours and the segment table at each draw. This is the state "the game used" for the frame that
// the capture's frame buffer shows: the game thread waits while fidrun.py saves both.
//
// It does not transform or draw anything. The command set is the one of viewer/src/n64/gbi.ts.
// src: src/game/Game/MainLoop/mainloop.c:game_processMessage (how the frame's list is built)
// src: src/game/View/Projection/projection.c:view_emitRspSetup (projection: load P, then multiply V)

import { G, G_MTX_LOAD, G_MTX_PROJECTION, G_MTX_PUSH, MV, MW } from '../../src/n64/gbi.ts';
import { mulMat4, readMtx } from '../../src/n64/dl.ts';

export interface Rgba {
  r: number;
  g: number;
  b: number;
  a: number;
}

/** One 0x30-byte light record as the game loaded it. src: include/structs.h:PointLightGfx */
export interface LightRecord {
  /** Offset in the microcode's light table (0x00 and 0x30: the look-at vectors). */
  offset: number;
  size: number;
  addr: number;
  bytes: number[];
}

export interface FrameState {
  /** The projection stack: what the microcode multiplies the model view matrix by. Row vectors (N64 order). */
  proj: number[];
  /** When the projection was built as "load P, multiply V" (view_emitRspSetup): the two parts. */
  projLoad: number[];
  view: number[] | null;
  modelView: number[];
  viewport: { scale: number[]; trans: number[] } | null;
  scissor: { ulx: number; uly: number; lrx: number; lry: number } | null;
  perspNorm: number;
  geometryMode: number;
  otherModeH: number;
  otherModeL: number;
  combine: { w0: number; w1: number };
  prim: Rgba;
  env: Rgba;
  fog: Rgba;
  blend: Rgba;
  /** G_SETCONVERT: K0-K5 (9 bits each, as written). */
  convert: number[];
  /** G_SETPRIMCOLOR: the minimum LOD level and the LOD fraction. */
  primLod: [number, number];
  /** G_TEXTURE: on, the tile, the highest mip level, the scales. */
  texture: { on: boolean; tile: number; level: number; scaleS: number; scaleT: number };
  /** G_MW_FOG: the multiplier and offset of the fog factor (s16 each). */
  fogMul: number;
  fogOffset: number;
  /** G_MW_NUMLIGHT as written. */
  numLight: number;
  /** The light table, by offset. */
  lights: LightRecord[];
  /** G_MOVEWORD 0x10 (Rare, light_beginView): the words written, by offset. */
  lightScale: Record<number, number>;
  /** Segment bases (physical addresses). */
  segments: number[];
  /** The microcode text address of the last G_LOAD_UCODE (0: the task's first microcode). */
  ucode: number;
  /** Tile sizes (10.2), tiles 0-7: uls, ult, lrs, lrt. */
  tileSizes: number[][];
  colorImage: number;
}

export interface Draw {
  /** Physical address of the display list that the frame's own list called (0: triangles of the frame's own list). */
  owner: number;
  /** The address as the G_DL command gave it (segmented or K0). */
  ownerRaw: number;
  /** Byte offset of the first triangle command's list position in RDRAM. */
  at: number;
  triangles: number;
  /** Range of the vertex addresses (physical) that the draw loaded. */
  vtxMin: number;
  vtxMax: number;
  /** The state at the draw's first triangle. */
  state: FrameState;
}

export interface FrameWalk {
  commands: number;
  triangles: number;
  draws: Draw[];
  /** Commands the walk met, by opcode. */
  ops: Record<string, number>;
  /** G_LOAD_UCODE targets in order. */
  ucodes: number[];
  /** Every G_SETTILESIZE of the frame, in order: tile, uls, ult, lrs, lrt (10.2). */
  tileSizeCmds: number[][];
  warnings: string[];
}

const IDENTITY = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1];
const col = (w: number): Rgba => ({ r: w >>> 24, g: (w >>> 16) & 0xff, b: (w >>> 8) & 0xff, a: w & 0xff });
const s16 = (v: number) => (v << 16) >> 16;

export function walkFrame(ram: Uint8Array, start: number, end = 0): FrameWalk {
  const u32 = (o: number) => ((ram[o] << 24) | (ram[o + 1] << 16) | (ram[o + 2] << 8) | ram[o + 3]) >>> 0;
  const st: FrameState = {
    proj: IDENTITY.slice(),
    projLoad: IDENTITY.slice(),
    view: null,
    modelView: IDENTITY.slice(),
    viewport: null,
    scissor: null,
    perspNorm: 0,
    geometryMode: 0,
    otherModeH: 0,
    otherModeL: 0,
    combine: { w0: 0, w1: 0 },
    prim: col(0),
    env: col(0),
    fog: col(0),
    blend: col(0),
    convert: [0, 0, 0, 0, 0, 0],
    primLod: [0, 0],
    texture: { on: false, tile: 0, level: 0, scaleS: 0, scaleT: 0 },
    fogMul: 0,
    fogOffset: 0,
    numLight: 0,
    lights: [],
    lightScale: {},
    segments: new Array<number>(16).fill(0),
    ucode: 0,
    tileSizes: Array.from({ length: 8 }, () => [0, 0, 0, 0]),
    colorImage: 0,
  };
  const out: FrameWalk = { commands: 0, triangles: 0, draws: [], ops: {}, ucodes: [], tileSizeCmds: [], warnings: [] };
  const phys = (addr: number) => (st.segments[(addr >>> 24) & 0xf] + (addr & 0xffffff)) & 0x7fffff;
  const mvStack: number[][] = [];
  const stack: number[] = [];
  let projWasLoad = false;
  let owner = 0;
  let ownerRaw = 0;
  let cur: Draw | undefined;
  // A new draw starts when the owner changes or the projection changes.
  let projSerial = 0;
  let curKey = '';
  const pendingVtx: [number, number][] = [];
  const snapshot = (): FrameState => structuredClone(st);
  const tri = (n: number, at: number) => {
    const key = `${owner}:${projSerial}`;
    if (!cur || key !== curKey) {
      cur = { owner, ownerRaw, at, triangles: 0, vtxMin: 0x7fffffff, vtxMax: 0, state: snapshot() };
      curKey = key;
      out.draws.push(cur);
    }
    cur.triangles += n;
    out.triangles += n;
    // the vertex loads since the last triangle belong to this draw
    for (const [a, b] of pendingVtx) {
      if (a < cur.vtxMin) cur.vtxMin = a;
      if (b > cur.vtxMax) cur.vtxMax = b;
    }
    pendingVtx.length = 0;
  };
  let pc = start & 0x7fffff;
  const stop = end ? end & 0x7fffff : 0;
  for (;;) {
    if (pc + 8 > ram.length) {
      out.warnings.push('the list runs off the end of RDRAM');
      break;
    }
    if (++out.commands > 2_000_000) {
      out.warnings.push('command limit reached');
      break;
    }
    const at = pc;
    const w0 = u32(pc);
    const w1 = u32(pc + 4);
    pc += 8;
    const op = w0 >>> 24;
    const name = op >= G.TRI4_FIRST && op <= G.TRI4_LAST ? 'TRI4' : op.toString(16).toUpperCase().padStart(2, '0');
    out.ops[name] = (out.ops[name] ?? 0) + 1;
    if (op === G.ENDDL) {
      const ret = stack.pop();
      if (ret === undefined) break;
      pc = ret;
      if (stack.length === 0) {
        owner = 0;
        ownerRaw = 0;
      }
      continue;
    }
    if (op === G.DL) {
      const noPush = ((w0 >>> 16) & 0xff) === 1;
      const target = phys(w1);
      if (!noPush) {
        if (stack.length >= 18) {
          out.warnings.push('display list nesting deeper than 18');
          continue;
        }
        if (stack.length === 0) {
          owner = target;
          ownerRaw = w1;
        }
        stack.push(pc);
      } else if (stack.length === 0) {
        owner = target;
        ownerRaw = w1;
      }
      pc = target;
      continue;
    }
    switch (op) {
      case G.VTX: {
        const n = (w0 >>> 12) & 0xff;
        const a = phys(w1);
        // The draw the vertices belong to starts at its first triangle; remember the range for it.
        pendingVtx.push([a, a + n * 16]);
        break;
      }
      case G.TRI1:
        tri(1, at);
        break;
      case G.TRI2:
      case G.QUAD:
        tri(2, at);
        break;
      case G.MTX: {
        const params = (w0 & 0xff) ^ G_MTX_PUSH;
        const m = readMtx(ram, phys(w1));
        if (params & G_MTX_PROJECTION) {
          if (params & G_MTX_LOAD) {
            st.proj = m;
            st.projLoad = m;
            st.view = null;
            projWasLoad = true;
          } else {
            st.proj = mulMat4(m, st.proj);
            st.view = projWasLoad ? m : null;
            projWasLoad = false;
          }
          projSerial++;
        } else {
          if (params & G_MTX_PUSH) mvStack.push(st.modelView);
          st.modelView = params & G_MTX_LOAD ? m : mulMat4(m, st.modelView);
        }
        break;
      }
      case G.POPMTX:
        for (let n = Math.max(1, w1 >>> 6); n > 0; n--) {
          const m = mvStack.pop();
          if (m) st.modelView = m;
        }
        break;
      case G.GEOMETRYMODE:
        st.geometryMode = ((st.geometryMode & (w0 & 0xffffff)) | w1) >>> 0;
        break;
      case G.MOVEWORD: {
        const index = (w0 >>> 16) & 0xff;
        const offset = w0 & 0xffff;
        if (index === MW.SEGMENT) st.segments[(offset >> 2) & 0xf] = w1 & 0x7fffff;
        else if (index === MW.FOG) {
          st.fogMul = s16(w1 >>> 16);
          st.fogOffset = s16(w1 & 0xffff);
        } else if (index === MW.NUMLIGHT) st.numLight = w1;
        else if (index === MW.PERSPNORM) st.perspNorm = w1;
        else if (index === MW.LIGHTSCALE) st.lightScale[offset] = w1;
        break;
      }
      case G.MOVEMEM: {
        const index = w0 & 0xff;
        const offset = ((w0 >>> 8) & 0xff) * 8;
        const size = (((w0 >>> 19) & 0x1f) + 1) * 8;
        const a = phys(w1);
        if (index === MV.VIEWPORT) {
          const v: number[] = [];
          for (let k = 0; k < 8; k++) v.push(s16((ram[a + k * 2] << 8) | ram[a + k * 2 + 1]));
          st.viewport = { scale: v.slice(0, 4), trans: v.slice(4, 8) };
        } else if (index === MV.LIGHT) {
          st.lights = st.lights.filter((l) => l.offset !== offset);
          st.lights.push({ offset, size, addr: a, bytes: Array.from(ram.subarray(a, a + size)) });
          st.lights.sort((x, y) => x.offset - y.offset);
        }
        break;
      }
      case G.LOAD_UCODE:
        st.ucode = w1 & 0x7fffff;
        out.ucodes.push(st.ucode);
        break;
      case G.RDPSETOTHERMODE:
        st.otherModeH = w0 & 0xffffff;
        st.otherModeL = w1;
        break;
      case G.SETOTHERMODE_H:
      case G.SETOTHERMODE_L: {
        const len = (w0 & 0xff) + 1;
        const shift = 32 - ((w0 >>> 8) & 0xff) - len;
        const mask = len >= 32 ? 0xffffffff : (((1 << len) - 1) << shift) >>> 0;
        if (op === G.SETOTHERMODE_H) st.otherModeH = ((st.otherModeH & ~mask) | (w1 & mask)) >>> 0;
        else st.otherModeL = ((st.otherModeL & ~mask) | (w1 & mask)) >>> 0;
        break;
      }
      case G.SETCOMBINE:
        st.combine = { w0: w0 & 0xffffff, w1 };
        break;
      case G.SETPRIMCOLOR:
        st.prim = col(w1);
        st.primLod = [(w0 >>> 8) & 0xff, w0 & 0xff];
        break;
      case G.SETCONVERT: {
        // src: include/2.0L/PR/gbi.h:gDPSetConvert (six 9-bit fields, K0 highest)
        const v = (BigInt(w0 & 0x3fffff) << 32n) | BigInt(w1);
        st.convert = [45n, 36n, 27n, 18n, 9n, 0n].map((sh) => Number((v >> sh) & 0x1ffn));
        break;
      }
      case G.TEXTURE:
        st.texture = { on: ((w0 >>> 1) & 0x7f) !== 0, tile: (w0 >>> 8) & 7, level: (w0 >>> 11) & 7, scaleS: w1 >>> 16, scaleT: w1 & 0xffff };
        break;
      case G.SETENVCOLOR:
        st.env = col(w1);
        break;
      case G.SETFOGCOLOR:
        st.fog = col(w1);
        break;
      case G.SETBLENDCOLOR:
        st.blend = col(w1);
        break;
      case G.SETTILESIZE:
        st.tileSizes[(w1 >>> 24) & 7] = [(w0 >>> 12) & 0xfff, w0 & 0xfff, (w1 >>> 12) & 0xfff, w1 & 0xfff];
        out.tileSizeCmds.push([(w1 >>> 24) & 7, (w0 >>> 12) & 0xfff, w0 & 0xfff, (w1 >>> 12) & 0xfff, w1 & 0xfff]);
        break;
      case G.SETSCISSOR:
        st.scissor = { ulx: ((w0 >>> 12) & 0xfff) / 4, uly: (w0 & 0xfff) / 4, lrx: ((w1 >>> 12) & 0xfff) / 4, lry: (w1 & 0xfff) / 4 };
        break;
      case G.SETCIMG:
        st.colorImage = w1 & 0x7fffff;
        break;
      default:
        if (op >= G.TRI4_FIRST && op <= G.TRI4_LAST) tri(4, at);
    }
    if (stop && stack.length === 0 && pc >= stop) break;
  }
  return out;
}

/** Column vector of a row-vector matrix times a point: the clip coordinates of a model point. */
export function transformPoint(m: ArrayLike<number>, p: [number, number, number]): [number, number, number, number] {
  const [x, y, z] = p;
  return [x * m[0] + y * m[4] + z * m[8] + m[12], x * m[1] + y * m[5] + z * m[9] + m[13], x * m[2] + y * m[6] + z * m[10] + m[14], x * m[3] + y * m[7] + z * m[11] + m[15]];
}

// node scripts/fidelity/framedl.ts RAM.bin START [END]: prints a summary of the frame
if (import.meta.main) {
  const { readFileSync } = await import('node:fs');
  const ram = new Uint8Array(readFileSync(process.argv[2]));
  const w = walkFrame(ram, Number(process.argv[3]), process.argv[4] ? Number(process.argv[4]) : 0);
  const hex = (n: number) => (n >>> 0).toString(16).toUpperCase().padStart(8, '0');
  console.log(`${w.commands} commands, ${w.triangles} triangles, ${w.draws.length} draws; ucodes ${w.ucodes.map(hex).join(' ')}`);
  console.log('ops', JSON.stringify(w.ops));
  for (const w0 of w.warnings) console.log('warning:', w0);
  let last = '';
  for (const d of w.draws) {
    const s = d.state;
    const line = `owner ${hex(d.ownerRaw)} tris ${d.triangles} vtx ${hex(d.vtxMin)}-${hex(d.vtxMax)} gm ${hex(s.geometryMode)} om ${hex(s.otherModeH)} ${hex(s.otherModeL)} fog ${s.fogMul},${s.fogOffset} [${s.fog.r},${s.fog.g},${s.fog.b},${s.fog.a}] prim ${s.prim.r},${s.prim.g},${s.prim.b},${s.prim.a} env ${s.env.r},${s.env.g},${s.env.b},${s.env.a} K ${s.convert.join(',')} primLod ${s.primLod.join(',')} nl ${hex(s.numLight)} seg1 ${hex(s.segments[1])} seg3 ${hex(s.segments[3])} seg8 ${hex(s.segments[8])} uc ${hex(s.ucode)} view ${s.view ? 'y' : 'n'}`;
    if (line !== last) console.log(line);
    last = line;
  }
  const s = w.draws[w.draws.length - 1]?.state;
  if (s) {
    console.log('viewport', JSON.stringify(s.viewport), 'scissor', JSON.stringify(s.scissor), 'perspNorm', s.perspNorm);
    for (const l of s.lights) console.log('light', hex(l.offset), l.size, l.bytes.map((b) => b.toString(16).padStart(2, '0')).join(''));
    console.log('lightScale', JSON.stringify(s.lightScale));
  }
}
