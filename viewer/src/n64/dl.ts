// Display-list interpreter for Conker's F3DEX2-derived microcode. It runs the RSP side of a display
// list (matrices, vertex loads, triangles) and tracks the RDP state, and returns a renderer-neutral
// mesh: vertex buffers plus triangle lists grouped by material, where a material is the whole RDP/RSP
// state needed to draw. It decodes no texels: materials refer to `DlImage` descriptors, which a
// `TextureProvider` (texprovider.ts) turns into pixels.
//
// Pure: no DOM, no globals. docs/formats/displaylist.md is the spec.

import { mergeRanges, type Range } from '../core/bytes.ts';
import { G, GM, G_MTX_LOAD, G_MTX_PROJECTION, G_MTX_PUSH, MV, MW, SIZ_BITS, isKnownOp, opName } from './gbi.ts';

// ---- inputs ---------------------------------------------------------------------------------------

/** A 4x4 matrix in N64 order: m[row*4 + col], points are row vectors (x' = x*m[0] + y*m[4] + z*m[8] + m[12]). */
export type Mat4 = ArrayLike<number>;

/** What a segment number (bits 24-27 of an address) maps to while a display list runs. */
export type Segment =
  /** Bytes (display lists, vertices, normals, matrices). Segment offset o is bytes[base + o]. */
  | { kind: 'data'; bytes: Uint8Array; base: number; label: string; track?: boolean; imageSlot?: string }
  /** A matrix table (the bone matrices of an animated model): offset o is matrices[o / 0x40]. */
  | { kind: 'matrices'; matrices: (Mat4 | undefined)[]; label: string }
  /**
   * A render mode table: entry n (offset n * 16) is one gsDPSetOtherMode + gsSPEndDisplayList.
   * src: src/game/View/Views/views.c:gModelOpaRenderModes
   */
  | { kind: 'rendermodes'; table: readonly (readonly [number, number])[]; label: string }
  /** A texture bound by game state. `texture` is the texture pool id to show by default, if one is known. */
  | { kind: 'texture'; slot: string; texture?: number; note?: string }
  /** Bound by game state, with nothing to show in its place. */
  | { kind: 'runtime'; slot: string; note?: string };

export interface DlColor {
  r: number;
  g: number;
  b: number;
  a: number;
}

/** State the game's own code sets before it calls the display list. */
export interface DlInitialState {
  geometryMode?: number;
  /**
   * Which of the game's eight graphics microcodes runs the list: an index into gUcodeRomTable
   * (0 when absent). They differ in how they light a vertex: n64/vertexlight.ts:lightingVariant.
   * src: src/game/Cutscene/Sequence/sequence.c:cutscene_loadMicrocodes
   */
  ucode?: number;
  otherModeH?: number;
  otherModeL?: number;
  combine?: { w0: number; w1: number };
  prim?: DlColor;
  env?: DlColor;
  fog?: DlColor;
  blend?: DlColor;
  /**
   * The convert constants K4 and K5 (gDPSetConvert) the game's code sets before the call. K5 is a
   * combiner input. src: src/game/Actor/ObjectUpdate/objectupdate.c:gObjectPassBeginDL
   */
  k4?: number;
  k5?: number;
  /**
   * The minimum level of detail the game's code sets with the prim colour before the call
   * (gDPSetPrimColor's m: 0xF2 everywhere). src: src/game/Texture/TextureLoad/textureload.c:texture_setTintColors
   */
  primMinLevel?: number;
  /**
   * Tile sizes the game's code sets before the call (gDPSetTileSize), in 10.2 fixed point, by tile
   * number. A tile keeps them until the display list sets its own size; its DlTile then has
   * `sizeFromState`. src: src/game/Actor/ObjectUpdate/objectupdate.c:actor_setTextureScroll (tiles 4, 5)
   */
  tileSizes?: Record<number, { uls: number; ult: number; lrs: number; lrt: number }>;
}

/**
 * Callbacks that report what each vertex and triangle command did, in command order. The differential
 * test uses them to line the interpreter's output up with what the game's microcode produces for the
 * same commands (viewer/src/gfxrsp/replay.ts).
 */
export interface DlTrace {
  /**
   * One G_VTX command: `n` vertices into cache slots `v0`..`v0 + n - 1`. `vertices[k]` is the output
   * vertex in slot `v0 + k`. `raw[k]` holds what the command read for it: the three signed bytes of
   * its normal (x and y are 0 without a normals address: `hasNormals`) and the high byte of Vtx.flag. `matrix` is the
   * model matrix in effect.
   */
  vtx?(e: {
    v0: number;
    n: number;
    vertices: number[];
    raw: { normal: [number, number, number]; flagHi: number; hasNormals: boolean }[];
    matrix: number[];
    geometryMode: number;
    /** The G_TEXTURE scale in effect (s, t). */
    texScale: [number, number];
  }): void;
  /**
   * One triangle a command asks for (a four-triangle command reports four): the cache slots, their
   * output vertices (-1: never loaded), and the material when the triangle was kept (-1 when dropped).
   */
  tri?(e: { slots: [number, number, number]; vertices: [number, number, number]; material: number }): void;
}

export interface DlOptions {
  /** Segment table. Segment 0 holds the file's own unsegmented addresses. */
  segments: (Segment | undefined)[];
  initial?: DlInitialState;
  /** Safety limits. */
  maxCommands?: number;
  trace?: DlTrace;
}

// ---- outputs --------------------------------------------------------------------------------------

/** Where the texels of an image come from. */
export interface TextureRef {
  /** 'pool': texture pool id `id`. 'slot': a runtime texture slot. 'data': bytes of a data segment. */
  kind: 'pool' | 'slot' | 'data';
  /** pool: the texture id. slot/data: the segment number. */
  id: number;
  /** slot: the slot's name. */
  slot?: string;
  /** Byte offset from the start of the texture (or of the segment's bytes). */
  offset: number;
  /**
   * pool only: the address is the texture's palette, stored at its end: 256 entries at size - 0x200
   * or 16 entries at size - 0x20. src: src/game/Texture/TextureLoad/textureload.c:texture_resolveDl
   */
  palette?: 256 | 16;
}

/** One texture as a tile samples it: the TMEM contents behind a tile descriptor. */
export interface DlImage {
  ref: TextureRef;
  /** Format and texel size the tile samples with (FMT, SIZ). */
  fmt: number;
  siz: number;
  /** Texels per TMEM row and rows loaded. */
  width: number;
  height: number;
  /** Palette, when the other mode enables one (textLut != 0). */
  tlut?: { ref: TextureRef; count: number; mode: number };
  /** Tile palette number (CI4: which 16 colours). */
  palette: number;
  /**
   * True when the texels were loaded with G_LOADBLOCK and dxt 0: one long TMEM line, so the RDP did not
   * exchange the two 32-bit words of each 64-bit word on odd rows as it does when it loads row by row.
   * The sampler still reads odd rows exchanged, so the stored texture has them exchanged already and a
   * decoder must undo it: on odd rows the byte at offset o is at o ^ 4 (o ^ 8 for 32-bit texels, which
   * TMEM splits over its two halves). Evidence: displaylist.md.
   */
  oddRowSwap: boolean;
  /** How the texels got into TMEM. 'tile' loads read a sub-rectangle of a wider image. */
  load: 'block' | 'tile';
  /** load == 'tile': the source image's row width in texels and the rectangle's origin. */
  srcWidth?: number;
  srcX?: number;
  srcY?: number;
}

export interface DlTile {
  fmt: number;
  siz: number;
  line: number;
  tmem: number;
  palette: number;
  /** Bit 0 mirror, bit 1 clamp. */
  cmS: number;
  cmT: number;
  maskS: number;
  maskT: number;
  shiftS: number;
  shiftT: number;
  /** Tile size in 10.2 fixed point. */
  uls: number;
  ult: number;
  lrs: number;
  lrt: number;
  /** Index into DlResult.images, or -1 when nothing the interpreter saw was loaded for this tile. */
  image: number;
  /** Set when the size is the one the game's code set before the call (DlInitialState.tileSizes): game state, not the file. */
  sizeFromState?: boolean;
}

export interface DlMaterial {
  /** Low 24 bits of the first G_SETCOMBINE word, and the second word. */
  combine: { w0: number; w1: number };
  otherModeH: number;
  otherModeL: number;
  /** Set when the other modes came from a render mode table: which table entry. */
  renderMode: number;
  geometryMode: number;
  /** The microcode that ran the triangles (DlInitialState.ucode). */
  ucode: number;
  prim: DlColor;
  primLodFrac: number;
  primMinLevel: number;
  env: DlColor;
  fog: DlColor;
  blend: DlColor;
  k4: number;
  k5: number;
  texture: { on: boolean; tile: number; level: number; scaleS: number; scaleT: number };
  /** The tile G_TEXTURE selects and the next one (TEXEL0, TEXEL1). */
  tiles: [DlTile, DlTile];
  /**
   * With G_TL_LOD: the tiles after the second that hold further mip levels (G_TEXTURE's level counts them; a
   * G_TD_DETAIL material has its detail texture on the first tile and one tile more). The RDP picks two
   * neighbouring levels for each pixel. Absent when the material has none.
   */
  mips?: DlTile[];
}

export interface DlGroup {
  /** The caller's label for the display list this group came from (run()'s `part`). */
  part: number;
  material: number;
  indices: Uint32Array;
}

export interface RuntimeSlot {
  name: string;
  segment: number;
  /** What the display lists do with it. */
  use: 'texture' | 'palette' | 'vertices' | 'matrices' | 'display list' | 'normals' | 'unknown';
  /** How often the display lists refer to it. */
  uses: number;
  /** True when the interpreter had something to put in its place. */
  resolved: boolean;
  note?: string;
}

export interface DlStats {
  commands: number;
  triangles: number;
  /** Triangles dropped: degenerate (two equal indices) or using a vertex that was never loaded. */
  degenerate: number;
  dropped: number;
  /**
   * Triangles the commands of each part label ask for, the dropped ones included (G_TRI4 counts 4):
   * the triangle numbering the game's collision tables use (model_countTris).
   */
  commandTriangles: Record<number, number>;
  ops: Record<string, number>;
  /** Command bytes that are no command of this microcode. */
  unknownOps: Record<string, number>;
  /** Commands the interpreter knows but does not act on (2D rectangles, frame buffer setup, ...). */
  ignoredOps: Record<string, number>;
  warnings: string[];
}

export interface DlResult {
  vertexCount: number;
  /** xyz per vertex, in model space (after the model matrix in effect when it was loaded). */
  positions: Float32Array;
  /**
   * xyz per vertex: the normal's three signed bytes divided by 127 and rotated by the model matrix in
   * effect. Not normalised: the microcode does not normalise a normal either, so its length (about 1)
   * scales the light it gets (n64/vertexlight.ts). A vertex loaded with no normals address has only
   * the z byte (see vtx()).
   */
  normals: Float32Array;
  /** rgba per vertex (Vtx.cn). */
  colors: Uint8Array;
  /**
   * Per vertex: 1 when a G_MOVEMEM 14 gave the x and y of its normal. 0: the normal has only the z
   * byte of Vtx.flag, and no meaning unless the game draws the vertex with a light that has a direction.
   */
  hasNormals: Uint8Array;
  /**
   * Per vertex: 1 when bit 7 of the high byte of Vtx.flag is set. The microcode then keeps the vertex
   * colour as it is under G_LIGHTING (n64/vertexlight.ts:litShade).
   */
  unlit: Uint8Array;
  /** st per vertex in texels, after the G_TEXTURE scale and before any tile shift or offset. */
  uvs: Float32Array;
  /** Matrix table index each vertex was loaded under, or -1. */
  matrixIds: Int16Array;
  /**
   * Where each vertex was read: the byte offset of its Vtx in the data segment named by `vtxSegments`
   * (an index into `vtxSegmentLabels`). Vertex morphs use it to find the model vertex a mesh vertex
   * comes from. Optional for DlResults made elsewhere.
   */
  vtxOffsets?: Int32Array;
  vtxSegments?: Uint8Array;
  vtxSegmentLabels?: string[];
  groups: DlGroup[];
  materials: DlMaterial[];
  images: DlImage[];
  slots: RuntimeSlot[];
  stats: DlStats;
  /** Byte ranges read from each tracked data segment, by segment label. */
  ranges: Record<string, Range[]>;
}

// ---- implementation -------------------------------------------------------------------------------

interface TileState {
  fmt: number;
  siz: number;
  line: number;
  tmem: number;
  palette: number;
  cmS: number;
  cmT: number;
  maskS: number;
  maskT: number;
  shiftS: number;
  shiftT: number;
  uls: number;
  ult: number;
  lrs: number;
  lrt: number;
  /** The size came from DlInitialState.tileSizes and no command of the list changed it. */
  fromState: boolean;
}

interface TmemLoad {
  ref: TextureRef;
  bytes: number;
  kind: 'block' | 'tile';
  srcWidth: number;
  srcX: number;
  srcY: number;
  rows: number;
  dxt: number;
}

const IDENTITY: number[] = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1];
const col = (w: number): DlColor => ({ r: w >>> 24, g: (w >>> 16) & 0xff, b: (w >>> 8) & 0xff, a: w & 0xff });
const colKey = (c: DlColor) => ((c.r << 24) | (c.g << 16) | (c.b << 8) | c.a) >>> 0;
const hex = (n: number) => (n >>> 0).toString(16).toUpperCase().padStart(8, '0');

/** a * b for N64 row-vector matrices (apply a, then b). */
export function mulMat4(a: Mat4, b: Mat4): number[] {
  const o = new Array<number>(16);
  for (let r = 0; r < 4; r++)
    for (let c = 0; c < 4; c++) {
      let s = 0;
      for (let k = 0; k < 4; k++) s += a[r * 4 + k] * b[k * 4 + c];
      o[r * 4 + c] = s;
    }
  return o;
}

/** Reads an N64 fixed-point Mtx (16 s16 integer parts, then 16 u16 fractions). */
export function readMtx(b: Uint8Array, o: number): number[] {
  const m = new Array<number>(16);
  for (let i = 0; i < 16; i++) {
    const hi = ((b[o + i * 2] << 24) >> 16) | b[o + i * 2 + 1];
    const lo = (b[o + 32 + i * 2] << 8) | b[o + 32 + i * 2 + 1];
    m[i] = hi + lo / 65536;
  }
  return m;
}

class Grow<T extends Float32Array | Uint8Array | Int16Array | Int32Array> {
  a: T;
  n = 0;
  private make: (n: number) => T;
  constructor(make: (n: number) => T) {
    this.make = make;
    this.a = make(1024);
  }
  need(k: number) {
    if (this.n + k <= this.a.length) return;
    const b = this.make(Math.max(this.a.length * 2, this.n + k));
    (b as Uint8Array).set(this.a as Uint8Array);
    this.a = b;
  }
  done(): T {
    return this.a.slice(0, this.n) as T;
  }
}

export class DlInterpreter {
  private seg: (Segment | undefined)[];
  private maxCommands: number;
  private initial: DlInitialState;
  private trace: DlTrace | undefined;

  // RSP state
  private mtx: number[] = IDENTITY.slice();
  private mtxId = -1;
  /**
   * Identifies the matrix in effect, for sharing vertices: 'i' identity, 't<e>:<n>' entry n of a
   * matrix table (e counts rebinds of matrix segments), 'u<n>' any other matrix (a fresh key each time it changes).
   */
  private mtxKey = 'i';
  private mtxSerial = 0;
  private segEpoch = 0;
  private mtxStack: { m: number[]; id: number; key: string }[] = [];
  private geometryMode = 0;
  private texOn = false;
  private texTile = 0;
  private texLevel = 0;
  private texScaleS = 0xffff;
  private texScaleT = 0xffff;
  /** Normals of the vertices that G_VTX loads next (G_MOVEMEM index 14). */
  private normals: { bytes: Uint8Array; at: number } | undefined;
  private cache = new Int32Array(128).fill(-1);

  // RDP state
  private otherH = 0;
  private otherL = 0;
  private renderMode = -1;
  private combine = { w0: 0, w1: 0 };
  private prim: DlColor = { r: 0, g: 0, b: 0, a: 0 };
  private primLodFrac = 0;
  private primMinLevel = 0;
  private env: DlColor = { r: 0, g: 0, b: 0, a: 0 };
  private fog: DlColor = { r: 0, g: 0, b: 0, a: 0 };
  private blend: DlColor = { r: 0, g: 0, b: 0, a: 0 };
  private k4 = 0;
  private k5 = 0;
  private tiles: TileState[] = [];
  private timg = { fmt: 0, siz: 0, width: 1, addr: 0 };
  private tmem = new Map<number, TmemLoad>();
  private tlut = new Map<number, { ref: TextureRef; count: number }>();

  // output
  private pos = new Grow((n) => new Float32Array(n * 3));
  private nrm = new Grow((n) => new Float32Array(n * 3));
  private clr = new Grow((n) => new Uint8Array(n * 4));
  private unl = new Grow((n) => new Uint8Array(n));
  private hasN = new Grow((n) => new Uint8Array(n));
  private uv = new Grow((n) => new Float32Array(n * 2));
  private mid = new Grow((n) => new Int16Array(n));
  private vsrc = new Grow((n) => new Int32Array(n));
  private vseg = new Grow((n) => new Uint8Array(n));
  private vsegLabels: string[] = [];
  private vcount = 0;
  private vkeys = new Map<string, number>();
  private materials: DlMaterial[] = [];
  private matKeys = new Map<string, number>();
  private images: DlImage[] = [];
  private imageKeys = new Map<string, number>();
  private groups = new Map<string, { part: number; material: number; idx: number[] }>();
  private slots = new Map<string, RuntimeSlot>();
  private ranges = new Map<string, Range[]>();
  private stats: DlStats = { commands: 0, triangles: 0, degenerate: 0, dropped: 0, commandTriangles: {}, ops: {}, unknownOps: {}, ignoredOps: {}, warnings: [] };
  private warned = new Set<string>();

  private part = 0;
  private matDirty = true;
  private curMat = 0;
  private curGroup: number[] | undefined;

  constructor(opts: DlOptions) {
    this.seg = opts.segments;
    this.maxCommands = opts.maxCommands ?? 4_000_000;
    this.initial = opts.initial ?? {};
    this.trace = opts.trace;
    for (let i = 0; i < 8; i++) this.tiles.push({ fmt: 0, siz: 0, line: 0, tmem: 0, palette: 0, cmS: 0, cmT: 0, maskS: 0, maskT: 0, shiftS: 0, shiftT: 0, uls: 0, ult: 0, lrs: 0, lrt: 0, fromState: false });
    this.reset();
  }

  /** Puts the RSP/RDP state back to the initial state (the output is kept). */
  reset() {
    const i = this.initial;
    this.mtx = IDENTITY.slice();
    this.mtxId = -1;
    this.mtxKey = 'i';
    this.mtxStack = [];
    this.geometryMode = i.geometryMode ?? 0;
    this.otherH = i.otherModeH ?? 0;
    this.otherL = i.otherModeL ?? 0;
    this.renderMode = -1;
    this.combine = i.combine ? { ...i.combine } : { w0: 0, w1: 0 };
    this.prim = i.prim ?? { r: 0, g: 0, b: 0, a: 0 };
    this.env = i.env ?? { r: 0, g: 0, b: 0, a: 0 };
    this.fog = i.fog ?? { r: 0, g: 0, b: 0, a: 0 };
    this.blend = i.blend ?? { r: 0, g: 0, b: 0, a: 0 };
    this.k4 = i.k4 ?? 0;
    this.k5 = i.k5 ?? 0;
    this.primMinLevel = i.primMinLevel ?? 0;
    this.texOn = false;
    this.texTile = 0;
    this.texLevel = 0;
    this.texScaleS = this.texScaleT = 0xffff;
    this.normals = undefined;
    this.cache.fill(-1);
    for (const t of this.tiles) t.fromState = false;
    for (const [n, z] of Object.entries(i.tileSizes ?? {})) {
      const t = this.tiles[Number(n) & 7];
      Object.assign(t, z);
      t.fromState = true;
    }
    this.matDirty = true;
  }

  /** Rebinds a segment, as the game does between draws (gSPSegment). */
  setSegment(n: number, s: Segment | undefined) {
    if (s?.kind === 'matrices' || this.seg[n]?.kind === 'matrices') this.segEpoch++;
    this.seg = this.seg.slice();
    this.seg[n] = s;
  }

  /** Replaces the initial state that reset() restores. */
  setInitial(i: DlInitialState) {
    this.initial = i;
  }

  /** Loads a model matrix as the game's code does before it calls a display list. */
  setMatrix(m: Mat4, id = -1) {
    this.mtx = Array.from(m);
    this.mtxId = id;
    this.mtxKey = `u${++this.mtxSerial}`;
  }

  private warn(msg: string) {
    if (this.warned.has(msg)) return;
    this.warned.add(msg);
    if (this.stats.warnings.length < 40) this.stats.warnings.push(msg);
  }

  private slot(segment: number, use: RuntimeSlot['use'], resolved: boolean): RuntimeSlot {
    const s = this.seg[segment];
    const name = s && (s.kind === 'texture' || s.kind === 'runtime') ? s.slot : s ? ('label' in s ? s.label : `segment ${segment}`) : `segment ${segment}`;
    const key = `${segment}:${use}`;
    let r = this.slots.get(key);
    if (!r) {
      r = { name, segment, use, uses: 0, resolved, note: s && 'note' in s ? s.note : undefined };
      this.slots.set(key, r);
    }
    r.uses++;
    return r;
  }

  private track(s: Segment & { kind: 'data' }, start: number, end: number) {
    if (!s.track) return;
    let list = this.ranges.get(s.label);
    if (!list) this.ranges.set(s.label, (list = []));
    const last = list[list.length - 1];
    if (last && last.end === start) last.end = end;
    else list.push({ start, end });
    if (list.length > 4096) this.ranges.set(s.label, mergeRanges(list));
  }

  /** Resolves an address to bytes of a data segment. */
  private data(addr: number, len: number): { s: Segment & { kind: 'data' }; at: number } | undefined {
    const s = this.seg[(addr >>> 24) & 0xf];
    if (!s || s.kind !== 'data') return undefined;
    const at = s.base + (addr & 0xffffff);
    if (at < 0 || at + len > s.bytes.length) return undefined;
    return { s, at };
  }

  /**
   * Runs the display list at `addr`. `part` labels the triangle groups it produces (a model's display
   * list index). The state carries over from the previous run, as it does in the game when one piece
   * of code calls several display lists in a row.
   */
  run(addr: number, part = 0) {
    this.part = part;
    this.curGroup = undefined;
    this.matDirty = true;
    const stack: { s: Segment & { kind: 'data' }; at: number }[] = [];
    let cur = this.data(addr, 8);
    if (!cur) {
      this.warn(`display list ${hex(addr)} is outside the data`);
      return;
    }
    let { s, at } = cur;
    let runStart = at;
    const closeRun = () => this.track(s, runStart, at);
    for (;;) {
      if (at + 8 > s.bytes.length) {
        this.warn(`display list runs off the end of ${s.label}`);
        closeRun();
        return;
      }
      if (++this.stats.commands > this.maxCommands) {
        this.warn('command limit reached');
        closeRun();
        return;
      }
      const b = s.bytes;
      const w0 = ((b[at] << 24) | (b[at + 1] << 16) | (b[at + 2] << 8) | b[at + 3]) >>> 0;
      const w1 = ((b[at + 4] << 24) | (b[at + 5] << 16) | (b[at + 6] << 8) | b[at + 7]) >>> 0;
      at += 8;
      const op = w0 >>> 24;
      const name = opName(op);
      this.stats.ops[name] = (this.stats.ops[name] ?? 0) + 1;

      if (op === G.ENDDL) {
        closeRun();
        const ret = stack.pop();
        if (!ret) return;
        ({ s, at } = ret);
        runStart = at;
        continue;
      }
      if (op === G.DL) {
        const target = this.seg[(w1 >>> 24) & 0xf];
        if (target?.kind === 'rendermodes') {
          // src: src/game/View/Views/views.c (RENDER_MODE tables): entry n is at offset n * 16
          const n = (w1 & 0xffffff) >>> 4;
          const e = target.table[n];
          this.slot((w1 >>> 24) & 0xf, 'display list', true);
          if (e && (w1 & 0xf) === 0) {
            this.otherH = e[0];
            this.otherL = e[1];
            this.renderMode = n;
            this.matDirty = true;
          } else this.warn(`render mode table entry ${hex(w1)} does not exist`);
          // A branch (G_DL_NOPUSH) into the entry ends at the entry's G_ENDDL: back to the caller.
          if (((w0 >>> 16) & 0xff) === 1) {
            closeRun();
            const ret = stack.pop();
            if (!ret) return;
            ({ s, at } = ret);
            runStart = at;
          }
          continue;
        }
        const t = this.data(w1, 8);
        if (!t) {
          if (!target) this.warn(`G_DL to unbound segment ${(w1 >>> 24) & 0xf} (${hex(w1)})`);
          this.slot((w1 >>> 24) & 0xf, 'display list', false);
          continue;
        }
        const noPush = ((w0 >>> 16) & 0xff) === 1;
        closeRun();
        if (!noPush) {
          if (stack.length >= 18) {
            this.warn('display list nesting deeper than 18');
            runStart = at;
            continue;
          }
          stack.push({ s, at });
        }
        ({ s, at } = t);
        runStart = at;
        continue;
      }
      this.exec(op, w0, w1);
    }
  }

  private exec(op: number, w0: number, w1: number) {
    switch (op) {
      case G.VTX:
        return this.vtx(w0, w1);
      case G.TRI1:
        return this.tri((w0 >>> 17) & 0x7f, (w0 >>> 9) & 0x7f, (w0 >>> 1) & 0x7f);
      case G.TRI2:
      case G.QUAD:
        this.tri((w0 >>> 17) & 0x7f, (w0 >>> 9) & 0x7f, (w0 >>> 1) & 0x7f);
        return this.tri((w1 >>> 17) & 0x7f, (w1 >>> 9) & 0x7f, (w1 >>> 1) & 0x7f);
      case G.MTX:
        return this.matrix(w0, w1);
      case G.POPMTX: {
        for (let n = Math.max(1, w1 >>> 6); n > 0; n--) {
          const m = this.mtxStack.pop();
          if (!m) break;
          this.mtx = m.m;
          this.mtxId = m.id;
          this.mtxKey = m.key;
        }
        return;
      }
      case G.GEOMETRYMODE:
        this.geometryMode = ((this.geometryMode & (w0 & 0xffffff)) | w1) >>> 0;
        this.matDirty = true;
        return;
      case G.TEXTURE:
        this.texLevel = (w0 >>> 11) & 7;
        this.texTile = (w0 >>> 8) & 7;
        this.texOn = ((w0 >>> 1) & 0x7f) !== 0;
        this.texScaleS = w1 >>> 16;
        this.texScaleT = w1 & 0xffff;
        this.matDirty = true;
        return;
      case G.MOVEWORD:
        return this.moveWord(w0, w1);
      case G.MOVEMEM:
        return this.moveMem(w0, w1);
      case G.SETOTHERMODE_H:
      case G.SETOTHERMODE_L: {
        const len = (w0 & 0xff) + 1;
        const shift = 32 - ((w0 >>> 8) & 0xff) - len;
        const mask = len >= 32 ? 0xffffffff : (((1 << len) - 1) << shift) >>> 0;
        if (op === G.SETOTHERMODE_H) this.otherH = ((this.otherH & ~mask) | (w1 & mask)) >>> 0;
        else this.otherL = ((this.otherL & ~mask) | (w1 & mask)) >>> 0;
        this.renderMode = -1;
        this.matDirty = true;
        return;
      }
      case G.RDPSETOTHERMODE:
        this.otherH = w0 & 0xffffff;
        this.otherL = w1;
        this.renderMode = -1;
        this.matDirty = true;
        return;
      case G.SETCOMBINE:
        this.combine = { w0: w0 & 0xffffff, w1 };
        this.matDirty = true;
        return;
      case G.SETPRIMCOLOR:
        this.primMinLevel = (w0 >>> 8) & 0xff;
        this.primLodFrac = w0 & 0xff;
        this.prim = col(w1);
        this.matDirty = true;
        return;
      case G.SETENVCOLOR:
        this.env = col(w1);
        this.matDirty = true;
        return;
      case G.SETFOGCOLOR:
        this.fog = col(w1);
        this.matDirty = true;
        return;
      case G.SETBLENDCOLOR:
        this.blend = col(w1);
        this.matDirty = true;
        return;
      case G.SETCONVERT:
        // K4 and K5 are the last two 9-bit fields of gDPSetConvert.
        this.k4 = (w1 >>> 9) & 0x1ff;
        this.k5 = w1 & 0x1ff;
        this.matDirty = true;
        return;
      case G.SETTIMG:
        this.timg = { fmt: (w0 >>> 21) & 7, siz: (w0 >>> 19) & 3, width: (w0 & 0xfff) + 1, addr: w1 };
        return;
      case G.SETTILE: {
        const t = this.tiles[(w1 >>> 24) & 7];
        t.fmt = (w0 >>> 21) & 7;
        t.siz = (w0 >>> 19) & 3;
        t.line = (w0 >>> 9) & 0x1ff;
        t.tmem = w0 & 0x1ff;
        t.palette = (w1 >>> 20) & 0xf;
        t.cmT = (w1 >>> 18) & 3;
        t.maskT = (w1 >>> 14) & 0xf;
        t.shiftT = (w1 >>> 10) & 0xf;
        t.cmS = (w1 >>> 8) & 3;
        t.maskS = (w1 >>> 4) & 0xf;
        t.shiftS = w1 & 0xf;
        this.matDirty = true;
        return;
      }
      case G.SETTILESIZE: {
        const t = this.tiles[(w1 >>> 24) & 7];
        t.uls = (w0 >>> 12) & 0xfff;
        t.ult = w0 & 0xfff;
        t.lrs = (w1 >>> 12) & 0xfff;
        t.lrt = w1 & 0xfff;
        t.fromState = false;
        this.matDirty = true;
        return;
      }
      case G.LOADBLOCK: {
        const t = this.tiles[(w1 >>> 24) & 7];
        const uls = (w0 >>> 12) & 0xfff;
        const lrs = (w1 >>> 12) & 0xfff;
        // The RDP copies (lrs - uls + 1) texels of the load tile's size, as one run of bytes.
        const bytes = ((lrs - uls + 1) * SIZ_BITS[t.siz]) >>> 3;
        const ref = this.textureRef(this.timg.addr, 'texture');
        this.tmem.set(t.tmem, { ref, bytes, kind: 'block', srcWidth: 0, srcX: 0, srcY: 0, rows: 0, dxt: w1 & 0xfff });
        this.matDirty = true;
        return;
      }
      case G.LOADTILE: {
        const t = this.tiles[(w1 >>> 24) & 7];
        const uls = (w0 >>> 12) & 0xfff;
        const ult = w0 & 0xfff;
        const lrs = (w1 >>> 12) & 0xfff;
        const lrt = w1 & 0xfff;
        const rows = ((lrt - ult) >> 2) + 1;
        const ref = this.textureRef(this.timg.addr, 'texture');
        this.tmem.set(t.tmem, { ref, bytes: rows * t.line * 8, kind: 'tile', srcWidth: this.timg.width, srcX: uls >> 2, srcY: ult >> 2, rows, dxt: -1 });
        t.uls = uls;
        t.ult = ult;
        t.lrs = lrs;
        t.lrt = lrt;
        t.fromState = false;
        this.matDirty = true;
        return;
      }
      case G.LOADTLUT: {
        const t = this.tiles[(w1 >>> 24) & 7];
        const count = ((w1 >>> 14) & 0x3ff) + 1;
        this.tlut.set(t.tmem, { ref: this.textureRef(this.timg.addr, 'palette'), count });
        this.matDirty = true;
        return;
      }
      case G.NOOP:
      case G.SPNOOP:
      case G.RDPLOADSYNC:
      case G.RDPPIPESYNC:
      case G.RDPTILESYNC:
      case G.RDPFULLSYNC:
      case G.CULLDL: // the viewer never culls
        return;
      default: {
        const name = opName(op);
        // src: src/game/Model/ModelLoad/modelload.c:model_countTris (ops 0x10-0x1F count four triangles)
        if (op >= G.TRI4_FIRST && op <= G.TRI4_LAST) return this.tri4(w0, w1);
        if (isKnownOp(op)) this.stats.ignoredOps[name] = (this.stats.ignoredOps[name] ?? 0) + 1;
        else this.stats.unknownOps[name] = (this.stats.unknownOps[name] ?? 0) + 1;
      }
    }
  }

  /**
   * Rare's four-triangle command. 12 vertex indices of 5 bits each fill the 60 bits below the opcode
   * nibble. src: src/game/Collision/QuadTree/quadtree.c:collision_buildVertexRuns
   */
  private tri4(w0: number, w1: number) {
    this.tri((w1 >>> 25) & 0x1f, (w1 >>> 20) & 0x1f, (w1 >>> 15) & 0x1f);
    this.tri((w1 >>> 10) & 0x1f, (w1 >>> 5) & 0x1f, w1 & 0x1f);
    this.tri((w0 >>> 10) & 0x1f, (w0 >>> 5) & 0x1f, w0 & 0x1f);
    this.tri((w0 >>> 23) & 0x1f, (w0 >>> 18) & 0x1f, ((w0 >>> 13) & 0x1c) | ((w1 >>> 30) & 3));
  }

  private tri(a: number, b: number, c: number) {
    this.stats.commandTriangles[this.part] = (this.stats.commandTriangles[this.part] ?? 0) + 1;
    const va = this.cache[a];
    const vb = this.cache[b];
    const vc = this.cache[c];
    if (a === b || b === c || a === c) {
      this.stats.degenerate++;
      this.trace?.tri?.({ slots: [a, b, c], vertices: [va, vb, vc], material: -1 });
      return;
    }
    if (va < 0 || vb < 0 || vc < 0) {
      this.stats.dropped++;
      this.trace?.tri?.({ slots: [a, b, c], vertices: [va, vb, vc], material: -1 });
      return;
    }
    if (this.matDirty || !this.curGroup) {
      this.curMat = this.material();
      const key = `${this.part}:${this.curMat}`;
      let g = this.groups.get(key);
      if (!g) this.groups.set(key, (g = { part: this.part, material: this.curMat, idx: [] }));
      this.curGroup = g.idx;
      this.matDirty = false;
    }
    this.curGroup.push(va, vb, vc);
    this.stats.triangles++;
    this.trace?.tri?.({ slots: [a, b, c], vertices: [va, vb, vc], material: this.curMat });
  }

  private matrix(w0: number, w1: number) {
    // src: include/2.0L/PR/gbi.h:gSPMatrix (F3DEX_GBI_2 stores the parameter XOR G_MTX_PUSH)
    const params = (w0 & 0xff) ^ G_MTX_PUSH;
    if (params & G_MTX_PROJECTION) return;
    const s = this.seg[(w1 >>> 24) & 0xf];
    let m: Mat4 | undefined;
    let id = -1;
    if (s?.kind === 'matrices') {
      // src: src/game/Collision/QuadTree/quadtree.c:collision_buildVertexRuns (the matrix index is
      // the segment offset >> 6)
      id = (w1 & 0xffffff) >>> 6;
      m = s.matrices[id];
      this.slot((w1 >>> 24) & 0xf, 'matrices', !!m);
      if (!m) this.warn(`matrix ${id} of ${s.label} does not exist`);
    } else {
      const d = this.data(w1, 64);
      if (d) {
        m = readMtx(d.s.bytes, d.at);
        this.track(d.s, d.at, d.at + 64);
      } else this.slot((w1 >>> 24) & 0xf, 'matrices', false);
    }
    if (params & G_MTX_PUSH) this.mtxStack.push({ m: this.mtx, id: this.mtxId, key: this.mtxKey });
    if (!m) return;
    if (params & G_MTX_LOAD) {
      this.mtx = Array.from(m);
      this.mtxId = id;
      this.mtxKey = id >= 0 ? `t${this.segEpoch}:${id}` : `u${++this.mtxSerial}`;
    } else {
      this.mtx = mulMat4(m, this.mtx);
      if (this.mtxId < 0) this.mtxId = id;
      this.mtxKey = `u${++this.mtxSerial}`;
    }
  }

  private moveWord(w0: number, w1: number) {
    const index = (w0 >>> 16) & 0xff;
    const name = `G_MOVEWORD ${index === MW.SEGMENT ? 'segment' : index === MW.NUMLIGHT ? 'numlight' : index === MW.FOG ? 'fog' : index === MW.LIGHTCOL ? 'lightcol' : index === MW.LIGHTSCALE ? 'lightscale' : '0x' + index.toString(16)}`;
    this.stats.ignoredOps[name] = (this.stats.ignoredOps[name] ?? 0) + 1;
    if (index === MW.SEGMENT) this.warn(`display list sets segment ${(w0 & 0xffff) >> 2} itself (to ${hex(w1)})`);
  }

  private moveMem(w0: number, w1: number) {
    const index = w0 & 0xff;
    if (index === MV.NORMALS) {
      // src: src/game/Model/ModelLoad/modelload.c:model_relocateDisplayList (the address is relocated
      // like a vertex address). It points into the model's normals section: see displaylist.md.
      const d = this.data(w1, 2);
      if (d) {
        this.normals = { bytes: d.s.bytes, at: d.at };
        // The command moves ((size field >> 3) + 1) * 8 bytes: 64, the normals of 32 cache slots.
        const size = (((w0 >>> 19) & 0x1f) + 1) * 8;
        const end = Math.min(d.at + size, d.s.bytes.length);
        this.track(d.s, d.at, end);
        // Also kept apart, so that a format can tell which of its sections holds the normals.
        if (d.s.track) this.track({ ...d.s, label: d.s.label + '#normals' }, d.at, end);
      }
      else {
        this.normals = undefined;
        this.slot((w1 >>> 24) & 0xf, 'normals', false);
      }
      return;
    }
    const name = `G_MOVEMEM ${index === MV.LIGHT ? 'light' : index === MV.VIEWPORT ? 'viewport' : index}`;
    this.stats.ignoredOps[name] = (this.stats.ignoredOps[name] ?? 0) + 1;
  }

  private vtx(w0: number, w1: number) {
    // src: src/game/Debug/DlCheck/dlcheck.c:debug_isBadVtxCmd (count and v0 + count fields)
    const n = (w0 >>> 12) & 0xff;
    const v0 = ((w0 >>> 1) & 0x7f) - n;
    if (v0 < 0 || v0 + n > this.cache.length) {
      this.warn(`G_VTX with a bad range (${v0}, ${n})`);
      return;
    }
    const d = this.data(w1, n * 16);
    if (!d) {
      const s = this.seg[(w1 >>> 24) & 0xf];
      this.slot((w1 >>> 24) & 0xf, 'vertices', false);
      if (s?.kind === 'data') this.warn(`G_VTX ${hex(w1)} x${n} is outside ${s.label}`);
      for (let k = 0; k < n; k++) this.cache[v0 + k] = -1;
      return;
    }
    if ((w1 >>> 24) & 0xf) this.slot((w1 >>> 24) & 0xf, 'vertices', true);
    this.track(d.s, d.at, d.at + n * 16);
    const b = d.s.bytes;
    const m = this.mtx;
    const nrm = this.normals;
    const ss = this.texScaleS;
    const st = this.texScaleT;
    for (let k = 0; k < n; k++) {
      const o = d.at + k * 16;
      const nat = nrm ? nrm.at + (v0 + k) * 2 : -1;
      // The same bytes under the same matrix, texture scale and normals give the same vertex.
      const key = `${o}|${this.mtxKey}|${ss}|${st}|${nat}|${d.s.label}`;
      let vi = this.vkeys.get(key);
      if (vi === undefined) {
        vi = this.vcount++;
        this.vkeys.set(key, vi);
        const x = ((b[o] << 24) >> 16) | b[o + 1];
        const y = ((b[o + 2] << 24) >> 16) | b[o + 3];
        const z = ((b[o + 4] << 24) >> 16) | b[o + 5];
        const s = ((b[o + 8] << 24) >> 16) | b[o + 9];
        const t = ((b[o + 10] << 24) >> 16) | b[o + 11];
        this.pos.need(3);
        const p = this.pos.a;
        p[this.pos.n++] = x * m[0] + y * m[4] + z * m[8] + m[12];
        p[this.pos.n++] = x * m[1] + y * m[5] + z * m[9] + m[13];
        p[this.pos.n++] = x * m[2] + y * m[6] + z * m[10] + m[14];
        this.uv.need(2);
        // The RSP scales s and t (S10.5) by the G_TEXTURE scale (0.16); 32 units are one texel.
        this.uv.a[this.uv.n++] = (s * ss) / 65536 / 32;
        this.uv.a[this.uv.n++] = (t * st) / 65536 / 32;
        this.clr.need(4);
        this.clr.a.set(b.subarray(o + 12, o + 16), this.clr.n);
        this.clr.n += 4;
        this.nrm.need(3);
        let nx = 0;
        let ny = 0;
        let nz = 0;
        {
          // Rare: the normal's x and y are 2 signed bytes per vertex cache slot in the 64 bytes that
          // G_MOVEMEM 14 copied to DMEM 0x510; its z is the low byte of Vtx.flag.
          // ucode 0x13E4-0x140C (lighting overlay of microcode 0): lb 0x7($t6), lh 0x510($a0), then
          // LPV of the three bytes. The z byte is read whether or not a G_MOVEMEM 14 came first; x and
          // y are then whatever an earlier draw left at DMEM 0x510, which is shown as 0 here.
          // The microcode rotates the light directions into model space (0x1300-0x13D4) and
          // normalises those, not the normal: the same as rotating the normal by the matrix without
          // its scale.
          const has = nrm !== undefined && nat + 1 < nrm.bytes.length;
          const ax = has ? (nrm.bytes[nat] << 24) >> 24 : 0;
          const ay = has ? (nrm.bytes[nat + 1] << 24) >> 24 : 0;
          const az = (b[o + 7] << 24) >> 24;
          const l = 127 * (Math.hypot(m[0], m[1], m[2]) || 1);
          nx = (ax * m[0] + ay * m[4] + az * m[8]) / l;
          ny = (ax * m[1] + ay * m[5] + az * m[9]) / l;
          nz = (ax * m[2] + ay * m[6] + az * m[10]) / l;
          this.hasN.need(1);
          this.hasN.a[this.hasN.n++] = has ? 1 : 0;
        }
        const q = this.nrm.a;
        q[this.nrm.n++] = nx;
        q[this.nrm.n++] = ny;
        q[this.nrm.n++] = nz;
        // ucode 0x15BC-0x15DC: lb 0x6($t6) (the high byte of Vtx.flag); a negative byte puts the
        // vertex colour back over the lit one.
        this.unl.need(1);
        this.unl.a[this.unl.n++] = b[o + 6] >> 7;
        this.mid.need(1);
        this.mid.a[this.mid.n++] = this.mtxId;
        let li = this.vsegLabels.indexOf(d.s.label);
        if (li < 0) li = this.vsegLabels.push(d.s.label) - 1;
        this.vsrc.need(1);
        this.vsrc.a[this.vsrc.n++] = o;
        this.vseg.need(1);
        this.vseg.a[this.vseg.n++] = li;
      }
      this.cache[v0 + k] = vi;
    }
    if (this.trace?.vtx) {
      const vertices: number[] = [];
      const raw: { normal: [number, number, number]; flagHi: number; hasNormals: boolean }[] = [];
      for (let k = 0; k < n; k++) {
        const o = d.at + k * 16;
        const nat = nrm ? nrm.at + (v0 + k) * 2 : -1;
        const has = nrm !== undefined && nat + 1 < nrm.bytes.length;
        vertices.push(this.cache[v0 + k]);
        raw.push({
          normal: [has ? (nrm.bytes[nat] << 24) >> 24 : 0, has ? (nrm.bytes[nat + 1] << 24) >> 24 : 0, (b[o + 7] << 24) >> 24],
          flagHi: b[o + 6],
          hasNormals: has,
        });
      }
      this.trace.vtx({ v0, n, vertices, raw, matrix: m.slice(), geometryMode: this.geometryMode, texScale: [ss, st] });
    }
  }

  // ---- textures -------------------------------------------------------------------------------------

  private textureRef(addr: number, use: 'texture' | 'palette'): TextureRef {
    const segment = (addr >>> 24) & 0xf;
    // src: src/game/Texture/TextureLoad/textureload.c:texture_resolveDl. A segment 0 image address is
    // a texture id in bits 0-21; bit 22 or 23 asks for the palette at the texture's end.
    if (segment === 0 && addr >>> 28 === 0) {
      const flags = (addr >>> 22) & 3;
      const ref: TextureRef = { kind: 'pool', id: addr & 0x3fffff, offset: 0 };
      if (flags & 1) ref.palette = 256;
      else if (flags & 2) ref.palette = 16;
      return ref;
    }
    const s = this.seg[segment];
    if (s?.kind === 'texture') {
      this.slot(segment, use, s.texture !== undefined);
      return { kind: 'slot', id: segment, slot: s.slot, offset: addr & 0xffffff };
    }
    if (s?.kind === 'data') {
      // A G_SETTIMG into a segment that holds vertices at draw time is a runtime texture.
      if (!s.imageSlot) return { kind: 'data', id: segment, offset: s.base + (addr & 0xffffff) };
      this.slot(segment, use, false).name = s.imageSlot;
      return { kind: 'slot', id: segment, slot: s.imageSlot, offset: addr & 0xffffff };
    }
    this.slot(segment, use, false);
    return { kind: 'slot', id: segment, slot: s && 'slot' in s ? s.slot : `segment ${segment}`, offset: addr & 0xffffff };
  }

  private image(t: TileState): number {
    // The texels a tile samples are whatever was loaded at its TMEM address, or before it (mip levels
    // and sub-images share one load).
    let load = this.tmem.get(t.tmem);
    let delta = 0;
    if (!load) {
      let best = -1;
      for (const k of this.tmem.keys()) if (k <= t.tmem && k > best) best = k;
      if (best < 0) return -1;
      load = this.tmem.get(best)!;
      delta = (t.tmem - best) * 8;
      if (delta >= load.bytes) return -1;
    }
    const bits = SIZ_BITS[t.siz];
    // TMEM rows are t.line 64-bit words; 32-bit texels are split over two halves of TMEM, so their
    // line count is for half the texel.
    const rowBytes = t.line * 8 * (t.siz === 3 ? 2 : 1);
    if (rowBytes === 0) return -1;
    const width = (rowBytes * 8) / bits;
    const height = load.kind === 'tile' ? load.rows : Math.ceil((load.bytes - delta) / rowBytes);
    const lut = (this.otherH >>> 14) & 3;
    let tlut: DlImage['tlut'];
    if (lut >= 2) {
      // Palettes live in the upper half of TMEM (word 0x100 on); a CI4 tile picks 16 entries with its
      // palette number.
      const p = this.tlut.get(0x100) ?? [...this.tlut.values()][0];
      if (p) tlut = { ref: p.ref, count: p.count, mode: lut };
    }
    const img: DlImage = {
      ref: delta ? { ...load.ref, offset: load.ref.offset + delta } : load.ref,
      fmt: t.fmt,
      siz: t.siz,
      width,
      height,
      tlut,
      palette: t.palette,
      oddRowSwap: load.kind === 'block' && load.dxt === 0,
      load: load.kind,
    };
    if (load.kind === 'tile') {
      img.srcWidth = load.srcWidth;
      img.srcX = load.srcX;
      img.srcY = load.srcY;
    }
    const key = JSON.stringify(img);
    let i = this.imageKeys.get(key);
    if (i === undefined) {
      i = this.images.length;
      this.images.push(img);
      this.imageKeys.set(key, i);
    }
    return i;
  }

  private material(): number {
    const tile = (n: number): DlTile => {
      const { fromState, ...t } = this.tiles[n & 7];
      const out: DlTile = { ...t, image: this.texOn ? this.image(this.tiles[n & 7]) : -1 };
      if (fromState) out.sizeFromState = true;
      return out;
    };
    const m: DlMaterial = {
      combine: { ...this.combine },
      otherModeH: this.otherH,
      otherModeL: this.otherL,
      renderMode: this.renderMode,
      geometryMode: this.geometryMode,
      ucode: this.initial.ucode ?? 0,
      prim: this.prim,
      primLodFrac: this.primLodFrac,
      primMinLevel: this.primMinLevel,
      env: this.env,
      fog: this.fog,
      blend: this.blend,
      k4: this.k4,
      k5: this.k5,
      texture: { on: this.texOn, tile: this.texTile, level: this.texLevel, scaleS: this.texScaleS, scaleT: this.texScaleT },
      tiles: [tile(this.texTile), tile(this.texTile + 1)],
    };
    // src: include/2.0L/PR/gbi.h (G_MDSFT_TEXTLOD 16, G_MDSFT_TEXTDETAIL 17: G_TD_DETAIL is 2)
    if (this.texOn && (this.otherH >>> 16) & 1) {
      const last = Math.min(7, this.texTile + this.texLevel + (((this.otherH >>> 17) & 3) === 2 ? 1 : 0));
      const mips: DlTile[] = [];
      for (let n = this.texTile + 2; n <= last; n++) {
        const t = tile(n);
        if (t.image < 0) break;
        mips.push(t);
      }
      if (mips.length) m.mips = mips;
    }
    const tk = (t: DlTile) => `${t.fmt},${t.siz},${t.line},${t.tmem},${t.palette},${t.cmS},${t.cmT},${t.maskS},${t.maskT},${t.shiftS},${t.shiftT},${t.uls},${t.ult},${t.lrs},${t.lrt},${t.image},${t.sizeFromState ? 1 : 0}`;
    const key = [
      m.combine.w0, m.combine.w1, m.otherModeH, m.otherModeL, m.renderMode, m.geometryMode, m.ucode, colKey(m.prim), m.primLodFrac, m.primMinLevel,
      colKey(m.env), colKey(m.fog), colKey(m.blend), m.k4, m.k5, m.texture.on ? 1 : 0, m.texture.tile, m.texture.level, m.texture.scaleS, m.texture.scaleT,
      tk(m.tiles[0]), tk(m.tiles[1]), ...(m.mips ?? []).map(tk),
    ].join('|');
    let i = this.matKeys.get(key);
    if (i === undefined) {
      i = this.materials.length;
      this.materials.push(m);
      this.matKeys.set(key, i);
    }
    return i;
  }

  finish(): DlResult {
    const ranges: Record<string, Range[]> = {};
    for (const [k, v] of this.ranges) ranges[k] = mergeRanges(v);
    return {
      vertexCount: this.vcount,
      positions: this.pos.done(),
      normals: this.nrm.done(),
      unlit: this.unl.done(),
      hasNormals: this.hasN.done(),
      colors: this.clr.done(),
      uvs: this.uv.done(),
      matrixIds: this.mid.done(),
      vtxOffsets: this.vsrc.done(),
      vtxSegments: this.vseg.done(),
      vtxSegmentLabels: this.vsegLabels.slice(),
      groups: [...this.groups.values()].map((g) => ({ part: g.part, material: g.material, indices: Uint32Array.from(g.idx) })),
      materials: this.materials,
      images: this.images,
      slots: [...this.slots.values()],
      stats: this.stats,
      ranges,
    };
  }
}

export { GM };
