// Runs the same draw twice: through the TypeScript display-list interpreter (n64/dl.ts) and through
// the game's own microcode on the RSP interpreter (machine.ts), and lines the two outputs up vertex by
// vertex and triangle by triangle. docs/formats/gfx-ucode.md describes the method and its limits.
//
// The input is what a decoder hands to runDisplayLists (formats/model/common.ts): a segment table,
// the state the game's draw code sets up, and the display lists. The same segments go into RDRAM, and
// the commands the draw code emits around the lists are rebuilt from the C:
// src: src/game/View/Projection/projection.c:view_emitRspSetup, view_buildWorldDisplayList
// src: src/game/Lighting/PointLight/pointlight.c:light_beginView, light_pickLights
// src: src/game/Actor/ObjectUpdate/objectupdate.c:actor_emitModel

import { DlInterpreter, type DlInitialState, type DlResult, type Mat4, type Segment } from '../n64/dl.ts';
import { G, GM, MV, MW } from '../n64/gbi.ts';
import type { GfxMachine } from './machine.ts';
import { DlWriter, G_MTX_LOAD, G_MTX_MODELVIEW, G_MTX_PROJECTION, lightBytes, mtxBytes, mtxFixed, viewportBytes, type GfxLight } from './gbiw.ts';
import { parseRdp, type RdpTriangle, type RdpVertex } from './rdp.ts';

export interface ReplayList {
  address: number;
  index: number;
  reset?: boolean;
  matrix?: Mat4;
  segments?: Record<number, Segment | undefined>;
  initial?: DlInitialState;
}

/** The lights of the draw, in the game's own terms (bytes). */
export interface ReplayLights {
  ambient: [number, number, number];
  /** The directional light: colour and a signed-byte direction in world space (gPlayerLightDirs). */
  directional: { col: [number, number, number]; dir: [number, number, number] };
  /**
   * Point lights: colour, radius byte, the signed-byte direction the game computed for the object,
   * and the world position. The game pads an odd count with a zero light; so does the replay.
   */
  points: { col: [number, number, number]; dir: [number, number, number]; radius: number; pos: [number, number, number] }[];
  /** gLookAts: the camera's right and up vectors as signed bytes. */
  lookAt: [[number, number, number], [number, number, number]];
}

export interface ReplayOptions {
  segments: (Segment | undefined)[];
  initial: DlInitialState;
  lists: ReplayList[];
  /**
   * gUcodeRomTable index of the microcode that runs each list. When it changes from one list to the
   * next, the replay switches with G_LOAD_UCODE as the main loop does (mainloop.c:DL_LOAD_UCODE); that
   * list must start from the initial state (`reset`).
   */
  ucode: number | ((list: ReplayList, index: number) => number);
  /** The lights, or a function that makes them from the interpreter's mesh (to place point lights near it). */
  lights: ReplayLights | ((mesh: DlResult) => ReplayLights);
  /**
   * Changes the initial state on the interpreter's side only. The microcode still gets the state the
   * decoder gave. Used to measure an older state of the viewer against the game.
   */
  viewerInitial?: (initial: DlInitialState) => DlInitialState;
  /**
   * Keep the cull bits of the geometry mode. The default clears them (in the initial state and in the
   * lists' own G_GEOMETRYMODE commands), so that the microcode draws both faces and every triangle
   * can be compared.
   */
  cull?: boolean;
  /**
   * 'batch' (default without point lights): before each G_VTX the projection is replaced by one that fits the vertices of
   * that load into the viewport, so that no triangle is clipped or too small to set up. It cannot be
   * used with point lights, whose distances the microcode gets from the projection.
   * 'global' (default with point lights): one projection for the whole draw (as in the game), fitted
   * to all vertices.
   */
  fit?: 'batch' | 'global';
}

/** What the microcode left in its vertex buffer for one loaded vertex (0x28 bytes per cache slot). */
export interface UcodeVertex {
  /** Index of the G_VTX command (in command order) and the cache slot. */
  load: number;
  slot: number;
  /** The interpreter's output vertex for the same slot. */
  vertex: number;
  /** Clip coordinates: x, y, z, w. */
  clip: [number, number, number, number];
  rgba: [number, number, number, number];
  /** S10.5, after the G_TEXTURE scale. */
  s: number;
  t: number;
  /** Screen position in pixels (13.2 fixed point in the buffer) and depth. */
  sx: number;
  sy: number;
  sz: number;
  /** State of the interpreter when the vertex was loaded. */
  geometryMode: number;
  texScale: [number, number];
  matrix: number[];
  rawNormal: [number, number, number];
  /** False when no G_MOVEMEM 14 came before the load: x and y of the normal are then not from the file. */
  hasNormals: boolean;
  flagHi: number;
  /** The projection the replay had loaded: clip = world * projection. */
  projection: number[];
}

/** What the set commands the microcode sent to the RDP add up to at a triangle. */
export interface RdpState {
  /** G_RDPSETOTHERMODE: the low 24 bits of the first word, and the second word. */
  otherModeH: number;
  otherModeL: number;
  /** G_SETCOMBINE: the low 24 bits of the first word, and the second word. */
  combineW0: number;
  combineW1: number;
  /** The second words of G_SETPRIMCOLOR, G_SETENVCOLOR, G_SETFOGCOLOR and G_SETBLENDCOLOR (rgba). */
  prim: number;
  /** G_SETPRIMCOLOR: the low 16 bits of the first word (the minimum level of detail and the LOD fraction). */
  primLod: number;
  /** G_SETCONVERT: the low 18 bits of the second word (K4 and K5). */
  convert: number;
  env: number;
  fog: number;
  blend: number;
}

/** One triangle a command asked for. */
export interface ReplayTriangle {
  /** Index of the triangle command (in command order) and of the triangle inside it (0-3). */
  command: number;
  sub: number;
  slots: [number, number, number];
  /** The interpreter's vertices, or -1. */
  vertices: [number, number, number];
  /** The interpreter's material, or -1 when it dropped the triangle. */
  material: number;
  /** The microcode's vertices of the three slots at that moment. */
  ucode: [UcodeVertex | undefined, UcodeVertex | undefined, UcodeVertex | undefined];
  /**
   * The RDP triangle the microcode produced. `v`: its attributes at the three vertices, in the order
   * of `slots`, evaluated at the screen positions the microcode has in its vertex buffer. `raw`: the
   * same from the triangle's own edge coefficients alone.
   */
  rdp?: { tri: RdpTriangle; v: [RdpVertex, RdpVertex, RdpVertex]; raw: [RdpVertex, RdpVertex, RdpVertex]; order: number; state: RdpState };
  /** The command byte (G_TRI1, G_TRI2, G_QUAD or 0x10-0x1F). */
  op: number;
}

export interface ReplayResult {
  mesh: DlResult;
  /** The lights the replay used. */
  lights: ReplayLights;
  vertices: UcodeVertex[];
  triangles: ReplayTriangle[];
  /** RDP triangles that fit no triangle of their command (a clipped triangle would be one). */
  unmatchedRdp: number;
  /** The set commands the microcode passed on to the RDP, in order (command byte, w0, w1). */
  rdpCommands: { op: number; w0: number; w1: number }[];
  instructions: number;
  rdpBytes: number;
}

const VIEW_W = 640;
const VIEW_H = 480;
/** Address of `lw $t9, 0xC60($k1)` in the command loop: the RSP is there once before each command. */
const DISPATCH_PC = 0x1198;
const DISPATCH_INSN = 0x8f790c60;
/** DMEM address of vertex cache slot 0 and the size of a slot (the table at DMEM 0x618 lists them). */
const VTX_BUFFER = 0x6b8;
const VTX_SIZE = 0x28;
/** An oblique view direction, so that few triangles are edge-on. Rows are the camera's right, up and back vectors. */
const VIEW_ROT = (() => {
  const norm = (v: number[]) => {
    const l = Math.hypot(v[0], v[1], v[2]);
    return v.map((x) => x / l);
  };
  const cross = (a: number[], b: number[]) => [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]];
  const back = norm([0.37, 0.53, 0.76]);
  const right = norm(cross([0, 1, 0], back));
  const up = cross(back, right);
  return [right, up, back];
})();

/** The replay's look-at vectors for a camera along VIEW_ROT, as guLookAtReflectF would store them. */
export const REPLAY_LOOKAT: [[number, number, number], [number, number, number]] = [
  VIEW_ROT[0].map((x) => Math.trunc(x * 127)) as [number, number, number],
  VIEW_ROT[1].map((x) => Math.trunc(x * 127)) as [number, number, number],
];

/** World position to view space (the replay's camera has no translation of its own). */
export const replayViewSpace = (p: ArrayLike<number>): [number, number, number] => [
  p[0] * VIEW_ROT[0][0] + p[1] * VIEW_ROT[0][1] + p[2] * VIEW_ROT[0][2],
  p[0] * VIEW_ROT[1][0] + p[1] * VIEW_ROT[1][1] + p[2] * VIEW_ROT[1][2],
  p[0] * VIEW_ROT[2][0] + p[1] * VIEW_ROT[2][1] + p[2] * VIEW_ROT[2][2],
];

interface Fit {
  /** clip = world * m (row vectors), w is `k`. */
  m: number[];
  k: number;
  /** Per axis: view-space centre and scale (clip = (view - centre) * scale). */
  centre: [number, number, number];
  scale: [number, number, number];
}

/**
 * A projection that maps the box around `points` (xyz triples, world space) into the view volume.
 * `origins`: world positions of the model matrices' origins. The microcode multiplies the model matrix
 * and the projection into one 16.16 matrix, whose translation is where the model's origin lands in
 * clip space; it must stay below 32768.
 */
function fitProjection(points: number[], centred: boolean, origins: number[] = [], vary = 0): Fit {
  const lo = [Infinity, Infinity, Infinity];
  const hi = [-Infinity, -Infinity, -Infinity];
  for (let i = 0; i + 2 < points.length; i += 3) {
    const q = replayViewSpace([points[i], points[i + 1], points[i + 2]]);
    for (let a = 0; a < 3; a++) {
      if (q[a] < lo[a]) lo[a] = q[a];
      if (q[a] > hi[a]) hi[a] = q[a];
    }
  }
  if (!Number.isFinite(lo[0])) lo.fill(-1), hi.fill(1);
  // `centred`: no translation in the matrix, so that the microcode can undo it with a scale alone
  // (the point lights need that). The box then reaches from the origin.
  // `vary` (the number of the vertex load) changes the margin and the centre a little from one load
  // to the next. Without that, the corner vertices of two loads would land on the same pixel, and a
  // triangle that joins them would have no area on screen.
  const jitter = (n: number) => (((vary + 1) * n * 0.6180339887) % 1) - 0.5;
  const margin = 1.25 + 0.2 * jitter(1);
  const half = [0, 1, 2].map((a) => Math.max(centred ? Math.max(Math.abs(lo[a]), Math.abs(hi[a])) : (hi[a] - lo[a]) / 2, 0.5) * margin);
  const centre = [0, 1, 2].map((a) => (centred ? 0 : (lo[a] + hi[a]) / 2 + 0.16 * half[a] * jitter(2 + a))) as [number, number, number];
  // w = k. A larger k keeps more bits of the scale in the 16.16 matrix; the translation must stay below 32768.
  let k = 256;
  const far = [0, 1, 2].map((a) => Math.abs(centre[a]));
  for (let i = 0; i + 2 < origins.length; i += 3) {
    const q = replayViewSpace([origins[i], origins[i + 1], origins[i + 2]]);
    for (let a = 0; a < 3; a++) far[a] = Math.max(far[a], Math.abs(q[a] - centre[a]));
  }
  for (let a = 0; a < 3; a++) {
    const limit = (30000 * half[a]) / Math.max(far[a], 1e-6);
    if (limit < k) k = limit;
    if (k / half[a] > 30000) k = 30000 * half[a];
  }
  const scale = half.map((h) => k / h) as [number, number, number];
  const m = new Array<number>(16).fill(0);
  for (let r = 0; r < 3; r++) for (let c = 0; c < 3; c++) m[r * 4 + c] = VIEW_ROT[c][r] * scale[c];
  for (let c = 0; c < 3; c++) m[12 + c] = -centre[c] * scale[c];
  m[15] = k;
  return { m, k, centre, scale };
}

interface TraceEvent {
  kind: 'vtx' | 'tri';
  v0: number;
  n: number;
  vertices: number[];
  raw: { normal: [number, number, number]; flagHi: number; hasNormals: boolean }[];
  matrix: number[];
  geometryMode: number;
  texScale: [number, number];
  slots: [number, number, number];
  material: number;
}

const be32 = (b: Uint8Array, o: number) => ((b[o] << 24) | (b[o + 1] << 16) | (b[o + 2] << 8) | b[o + 3]) >>> 0;
const s16 = (b: Uint8Array, o: number) => ((b[o] << 24) >> 16) | b[o + 1];

/** Runs the draw on both sides. Throws when the two command walks do not line up. */
export function replay(machine: GfxMachine, opts: ReplayOptions): ReplayResult {
  const cullMask = opts.cull ? 0 : GM.CULL_FRONT | GM.CULL_BACK;

  // ---- 1. the interpreter, with a trace of its vertex loads and triangles ------------------------------
  const events: TraceEvent[][] = [];
  let cur: TraceEvent[] = [];
  const blank = { v0: 0, n: 0, vertices: [], raw: [], matrix: [], geometryMode: 0, texScale: [0, 0] as [number, number], slots: [0, 0, 0] as [number, number, number], material: -1 };
  const viewerInitial = opts.viewerInitial ?? ((i: DlInitialState) => i);
  const it = new DlInterpreter({
    segments: opts.segments,
    initial: viewerInitial(opts.initial),
    trace: {
      vtx: (e) => cur.push({ ...blank, kind: 'vtx', ...e }),
      tri: (e) => cur.push({ ...blank, kind: 'tri', slots: e.slots, vertices: e.vertices, material: e.material }),
    },
  });
  const segs = opts.segments.slice();
  /** The segment table and initial state in effect for each list, for the RDRAM side. */
  const perList: { segs: (Segment | undefined)[]; initial: DlInitialState }[] = [];
  let initial = opts.initial;
  for (const l of opts.lists) {
    for (const [n, s] of Object.entries(l.segments ?? {})) {
      it.setSegment(Number(n), s);
      segs[Number(n)] = s;
    }
    if (l.initial) {
      it.setInitial(viewerInitial(l.initial));
      initial = l.initial;
    }
    if (l.reset) it.reset();
    if (l.matrix) it.setMatrix(l.matrix);
    cur = [];
    it.run(l.address, l.index);
    events.push(cur);
    perList.push({ segs: segs.slice(), initial });
  }
  const mesh = it.finish();
  const L = typeof opts.lights === 'function' ? opts.lights(mesh) : opts.lights;
  const fitMode = opts.fit ?? (L.points.length ? 'global' : 'batch');
  if (fitMode === 'batch' && L.points.length) throw new Error("replay: point lights need fit 'global'");

  // ---- 2. RDRAM ---------------------------------------------------------------------------------------
  machine.resetHeap();
  const placed = new Map<unknown, number>();
  const place = (key: unknown, make: () => Uint8Array): number => {
    let a = placed.get(key);
    if (a === undefined) placed.set(key, (a = machine.alloc(make(), 16)));
    return a;
  };
  // The replay's own addresses (matrices, lights, the viewport) go through a segment that the draw
  // does not use, kept at 0. Segment 0 cannot serve: for a model file it is bound to the file, as the
  // interpreter has it (the game relocates such addresses when it loads the file).
  const usedSegs = new Set(mesh.slots.map((sl) => sl.segment));
  let ownSegment = -1;
  for (let n = 15; n > 0 && ownSegment < 0; n--) {
    const free = perList.every((p) => {
      const k = p.segs[n]?.kind;
      return k !== 'data' && k !== 'matrices' && k !== 'rendermodes';
    });
    if (free && !usedSegs.has(n)) ownSegment = n;
  }
  if (ownSegment < 0) throw new Error('replay: the draw uses all 15 segments');
  const own = (addr: number) => ((ownSegment << 24) | addr) >>> 0;
  const IDENT = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1];
  const identAddr = own(machine.alloc(mtxBytes(IDENT)));
  const zeroNormals = own(machine.alloc(64));
  /** Puts a structure of the replay's own into RDRAM. */
  const put = (b: Uint8Array) => own(machine.alloc(b));
  const segBase = (s: Segment | undefined): number => {
    if (!s) return 0;
    if (s.kind === 'data') return (place(s.bytes, () => s.bytes) + s.base) >>> 0;
    if (s.kind === 'matrices')
      return place(s.matrices, () => {
        const b = new Uint8Array(Math.max(1, s.matrices.length) * 64);
        s.matrices.forEach((m, i) => b.set(mtxBytes(m ?? IDENT), i * 64));
        return b;
      });
    if (s.kind === 'rendermodes')
      return place(s.table, () => {
        // src: src/game/View/Views/views.c (RENDER_MODE: gsDPSetOtherMode, gsSPEndDisplayList)
        const w = new DlWriter();
        for (const [h, l] of s.table) w.cmd((G.RDPSETOTHERMODE << 24) | (h & 0xffffff), l).endDisplayList();
        return w.bytes();
      });
    return 0;
  };

  // The projection of each G_VTX load.
  const worldOf = (e: TraceEvent): number[] => {
    const out: number[] = [];
    for (const vi of e.vertices) if (vi >= 0) out.push(mesh.positions[vi * 3], mesh.positions[vi * 3 + 1], mesh.positions[vi * 3 + 2]);
    return out;
  };
  const allLoads = events.flat().filter((e) => e.kind === 'vtx');
  const originOf = (e: TraceEvent) => [e.matrix[12], e.matrix[13], e.matrix[14]];
  const globalFit = fitProjection(allLoads.flatMap(worldOf), true, allLoads.flatMap(originOf));
  const fits = allLoads.map((e, i) => (fitMode === 'batch' ? fitProjection(worldOf(e), false, originOf(e), i) : globalFit));

  // ---- 3. the task's display list ---------------------------------------------------------------------
  const d = new DlWriter();
  const ucodeOf = (li: number) => (typeof opts.ucode === 'number' ? opts.ucode : opts.ucode(opts.lists[li], li));
  const perspNorm = (k: number) => Math.max(1, Math.min(0xffff, Math.round(65536 / k)));
  // The game's projection matrix is a pure projection and its view matrix is multiplied in after it
  // (view_emitRspSetup). The replay loads the product, a view rotation times diag(scale), and gives the
  // microcode the scale that light_computeLightSpaceScale would read from such a projection.
  const lightScale = (f: Fit) => {
    const g = f.scale.map((sc) => {
      const inv = Math.max(-32768, Math.min(32767, 1 / (Math.trunc(sc * 65536) / 65536)));
      return Math.trunc(inv * 65536) | 0;
    });
    const hi = (v: number) => (v >> 16) & 0xffff;
    const lo = (v: number) => v & 0xffff;
    for (const o of [0x00, 0x08]) d.moveWord(MW.LIGHTSCALE, o, ((hi(g[0]) << 16) | hi(g[1])) >>> 0);
    for (const o of [0x04, 0x0c]) d.moveWord(MW.LIGHTSCALE, o, (hi(g[2]) << 16) >>> 0);
    for (const o of [0x10, 0x18]) d.moveWord(MW.LIGHTSCALE, o, ((lo(g[0]) << 16) | lo(g[1])) >>> 0);
    for (const o of [0x14, 0x1c]) d.moveWord(MW.LIGHTSCALE, o, (lo(g[2]) << 16) >>> 0);
    for (const o of [0x20, 0x24, 0x28, 0x2c]) d.moveWord(MW.LIGHTSCALE, o, 0);
  };
  const points: GfxLight[] = L.points.map((p) => {
    const v = replayViewSpace(p.pos);
    return { col: p.col, dir: p.dir, radius: p.radius, pos: [Math.trunc(v[0]), Math.trunc(v[1]), Math.trunc(v[2])] };
  });
  // light_pickLights pads an odd number of point lights with gPadLight, a zero light.
  if (points.length & 1) points.push({ col: [0, 0, 0] });
  const A = {
    viewport: put(viewportBytes(VIEW_W, VIEW_H)),
    projection: put(mtxBytes(globalFit.m)),
    lookAt: [put(lightBytes({ col: [0, 0, 0], dir: L.lookAt[0] }).subarray(0, 16)), put(lightBytes({ col: [0, 0x80, 0], dir: L.lookAt[1] }).subarray(0, 16))],
    points: points.map((p) => put(lightBytes(p))),
    directional: put(lightBytes({ col: L.directional.col, dir: L.directional.dir })),
    ambient: put(lightBytes({ col: L.ambient })),
  };
  /** What the game's code sets up per view. A microcode switch loses all of it but the matrices. */
  const emitSetup = () => {
    d.segment(ownSegment, 0);
    d.viewport(A.viewport);
    // view_emitRspSetup
    d.matrix(identAddr, G_MTX_MODELVIEW | G_MTX_LOAD);
    d.perspNormalize(perspNorm(globalFit.k));
    d.clipRatio(3);
    d.matrix(A.projection, G_MTX_PROJECTION | G_MTX_LOAD);
    // view_buildWorldDisplayList: gSPLookAtX, gSPLight(l[1], 1)
    d.lookAt(0, A.lookAt[0]).lookAt(1, A.lookAt[1]);
    // light_beginView
    d.moveWord(MW.NUMLIGHT, 0, 0);
    lightScale(globalFit);
    // light_pickLights: the point lights, the directional light, the ambient.
    d.moveWord(MW.NUMLIGHT, 0, points.length * 0x30 + 0x30);
    A.points.forEach((a, i) => d.pointLight(a, (i + 2) * 0x30));
    d.pointLight(A.directional, (points.length + 2) * 0x30);
    d.pointLight(A.ambient, (points.length + 3) * 0x30);
  };
  emitSetup();

  let loadNo = 0;
  let triNo = 0;
  /** Per triangle command: the list and the index of its first trace event. */
  const triCommands: { list: number; first: number; count: number; op: number }[] = [];
  const emitReset = (init: DlInitialState) => {
    // What DlInterpreter.reset() stands for: the state the game's draw code sets before the call.
    d.matrix(identAddr, G_MTX_MODELVIEW | G_MTX_LOAD);
    d.geometryMode(0xffffff, (init.geometryMode ?? 0) & ~cullMask);
    d.texture(0xffff, 0xffff, 0, 0, false);
    // No normals address yet: the interpreter gives such vertices no normal.
    d.cmd((G.MOVEMEM << 24) | (7 << 19) | MV.NORMALS, zeroNormals);
    // The RDP state the draw code sets: other modes, combiner and the four colours.
    const rgba = (c: { r: number; g: number; b: number; a: number } | undefined) => (c ? ((c.r << 24) | (c.g << 16) | (c.b << 8) | c.a) >>> 0 : 0);
    d.cmd((G.RDPSETOTHERMODE << 24) | ((init.otherModeH ?? 0) & 0xffffff), init.otherModeL ?? 0);
    d.cmd((G.SETCOMBINE << 24) | ((init.combine?.w0 ?? 0) & 0xffffff), init.combine?.w1 ?? 0);
    d.cmd(((G.SETPRIMCOLOR << 24) | (((init.primMinLevel ?? 0) & 0xff) << 8)) >>> 0, rgba(init.prim));
    d.cmd(G.SETCONVERT << 24, ((((init.k4 ?? 0) & 0x1ff) << 9) | ((init.k5 ?? 0) & 0x1ff)) >>> 0);
    d.cmd(G.SETENVCOLOR << 24, rgba(init.env));
    d.cmd(G.SETFOGCOLOR << 24, rgba(init.fog));
    d.cmd(G.SETBLENDCOLOR << 24, rgba(init.blend));
  };

  opts.lists.forEach((l, li) => {
    const state = perList[li];
    const switched = li > 0 && ucodeOf(li) !== ucodeOf(li - 1);
    if (switched) {
      if (!l.reset) throw new Error(`replay: list ${li} changes the microcode without a reset`);
      d.loadUcode(machine.ucodeText(ucodeOf(li)), machine.ucodeData(ucodeOf(li)));
      emitSetup();
    }
    for (let n = 0; n < 16; n++) if (n !== ownSegment) d.segment(n, segBase(state.segs[n]));
    if (l.reset || li === 0) emitReset(state.initial);
    if (l.matrix) d.matrix(put(mtxBytes(l.matrix)), G_MTX_MODELVIEW | G_MTX_LOAD);
    // Walk the list as the interpreter does and copy it, with a projection before each vertex load
    // and a marker (a G_SETPRIMDEPTH, which the microcode passes to the RDP as it is) after each
    // triangle command.
    const ev = events[li];
    let ei = 0;
    const walk = (addr: number, depth: number) => {
      const s = state.segs[(addr >>> 24) & 0xf];
      if (!s || s.kind !== 'data') return;
      let at = s.base + (addr & 0xffffff);
      for (;;) {
        if (at < 0 || at + 8 > s.bytes.length) return;
        let w0 = be32(s.bytes, at);
        let w1 = be32(s.bytes, at + 4);
        at += 8;
        const op = w0 >>> 24;
        if (op === G.ENDDL) return;
        if (op === G.DL) {
          const target = state.segs[(w1 >>> 24) & 0xf];
          const noPush = ((w0 >>> 16) & 0xff) === 1;
          if (target?.kind === 'rendermodes') {
            // The entry is a set-other-mode and an end: run it as a call either way.
            d.displayList(w1);
            if (noPush) return;
            continue;
          }
          if (target?.kind === 'data' && depth < 18) walk(w1, depth + 1);
          if (noPush) return;
          continue;
        }
        if (op === G.VTX) {
          const n = (w0 >>> 12) & 0xff;
          const v0 = ((w0 >>> 1) & 0x7f) - n;
          const e = ev[ei];
          if (!e || e.kind !== 'vtx' || e.v0 !== v0 || e.n !== n) throw new Error(`replay: G_VTX ${loadNo} does not line up with the interpreter`);
          ei++;
          if (fitMode === 'batch') {
            const f = fits[loadNo];
            d.perspNormalize(perspNorm(f.k));
            d.matrix(put(mtxBytes(f.m)), G_MTX_PROJECTION | G_MTX_LOAD);
          }
          d.cmd(w0, w1);
          loadNo++;
          continue;
        }
        const tris = op === G.TRI1 ? 1 : op === G.TRI2 || op === G.QUAD ? 2 : op >= G.TRI4_FIRST && op <= G.TRI4_LAST ? 4 : 0;
        if (tris) {
          for (let k = 0; k < tris; k++) if (ev[ei + k]?.kind !== 'tri') throw new Error(`replay: triangle command ${triNo} does not line up with the interpreter`);
          triCommands.push({ list: li, first: ei, count: tris, op });
          ei += tris;
          d.cmd(w0, w1);
          d.cmd(G.SETPRIMDEPTH << 24, triNo++);
          continue;
        }
        if (op === G.GEOMETRYMODE) {
          w0 = (w0 & ~cullMask) >>> 0;
          w1 = (w1 & ~cullMask) >>> 0;
        }
        d.cmd(w0, w1);
      }
    };
    walk(l.address, 0);
    if (ei !== ev.length) throw new Error(`replay: list ${li} has ${ev.length} trace events, the walk used ${ei}`);
  });
  d.cmd(G.RDPFULLSYNC << 24, 0).endDisplayList();

  // ---- 4. run, with a stop before each command to read the vertex buffer after a G_VTX ------------------
  const bytes = d.bytes();
  const dlAddr = machine.alloc(bytes);
  machine.start(dlAddr, bytes.length, ucodeOf(0));
  const vertices: UcodeVertex[] = [];
  /** Latest vertex in each cache slot. */
  const slotNow: (UcodeVertex | undefined)[] = new Array(64).fill(undefined);
  /** Per triangle command, the slots' vertices when it ran. */
  const triSlots: (UcodeVertex | undefined)[][] = [];
  let instructions = 0;
  let pendingVtx: { v0: number; n: number } | undefined;
  let pendingTri = false;
  let load = 0;
  let checked = false;
  const gpr = () => new Uint32Array(machine.x.memory.buffer, machine.x.gx_gpr() >>> 0, 32);
  for (;;) {
    const r = machine.runUntil(DISPATCH_PC);
    instructions += r.instructions;
    if (pendingVtx) {
      const dm = machine.dmem;
      const e = allLoads[load];
      for (let k = 0; k < pendingVtx.n; k++) {
        const slot = pendingVtx.v0 + k;
        const o = VTX_BUFFER + slot * VTX_SIZE;
        const fx = (i: number) => s16(dm, o + i * 2) + (((dm[o + 8 + i * 2] << 8) | dm[o + 9 + i * 2]) >>> 0) / 65536;
        const v: UcodeVertex = {
          load,
          slot,
          vertex: e.vertices[k],
          clip: [fx(0), fx(1), fx(2), fx(3)],
          rgba: [dm[o + 0x10], dm[o + 0x11], dm[o + 0x12], dm[o + 0x13]],
          s: s16(dm, o + 0x14),
          t: s16(dm, o + 0x16),
          sx: s16(dm, o + 0x18) / 4,
          sy: s16(dm, o + 0x1a) / 4,
          sz: s16(dm, o + 0x1c),
          geometryMode: e.geometryMode,
          texScale: e.texScale,
          matrix: e.matrix,
          rawNormal: e.raw[k].normal,
          hasNormals: e.raw[k].hasNormals,
          flagHi: e.raw[k].flagHi,
          projection: mtxFixed(fits[load].m),
        };
        vertices.push(v);
        slotNow[slot] = v;
      }
      load++;
      pendingVtx = undefined;
    }
    if (pendingTri) {
      triSlots.push(slotNow.slice());
      pendingTri = false;
    }
    if (!r.hit) break;
    if (!checked) {
      // The stop address is the same in all eight microcodes; make sure this one has the command loop there.
      const im = new Uint8Array(machine.x.memory.buffer, (machine.x.gx_spMem() >>> 0) + 0x1000 + DISPATCH_PC - 0x1000, 4);
      if (be32(im, 0) !== DISPATCH_INSN) throw new Error('replay: the command loop is not where it is expected');
      checked = true;
    }
    const k1 = gpr()[27] | 0;
    if (k1 === 0) continue; // the input buffer is empty: the microcode refills it and comes back
    const dm = machine.dmem;
    const w0 = be32(dm, (0xc60 + k1) & 0xfff);
    const op = w0 >>> 24;
    if (op === G.VTX) {
      const n = (w0 >>> 12) & 0xff;
      pendingVtx = { v0: ((w0 >>> 1) & 0x7f) - n, n };
    } else if (op === G.TRI1 || op === G.TRI2 || op === G.QUAD || (op >= G.TRI4_FIRST && op <= G.TRI4_LAST)) pendingTri = true;
  }
  const run = machine.result(instructions);
  if (!run.done) throw new Error('replay: the task did not finish');
  if (load !== allLoads.length) throw new Error(`replay: the microcode ran ${load} vertex loads, the interpreter ${allLoads.length}`);
  if (triSlots.length !== triCommands.length) throw new Error(`replay: the microcode ran ${triSlots.length} triangle commands, the interpreter ${triCommands.length}`);

  // ---- 5. the RDP stream: triangles between two markers belong to one triangle command ----------------
  const triangles: ReplayTriangle[] = [];
  const rdpCommands: { op: number; w0: number; w1: number }[] = [];
  let unmatchedRdp = 0;
  let pending: RdpTriangle[] = [];
  let pendingState: RdpState[] = [];
  const PERMS = [[0, 1, 2], [0, 2, 1], [1, 0, 2], [1, 2, 0], [2, 0, 1], [2, 1, 0]];
  const closeCommand = (c: number) => {
    const tc = triCommands[c];
    const ev = events[tc.list];
    const slots = triSlots[c];
    const out: ReplayTriangle[] = [];
    for (let k = 0; k < tc.count; k++) {
      const e = ev[tc.first + k];
      out.push({
        command: c,
        op: tc.op,
        sub: k,
        slots: e.slots,
        vertices: e.vertices as [number, number, number],
        material: e.material,
        ucode: [slots[e.slots[0]], slots[e.slots[1]], slots[e.slots[2]]],
      });
    }
    // The y of a vertex goes into the RDP command as it is (s11.2), so the three y values identify the
    // triangle among those of its command; x decides between vertices on one scanline. Two triangles
    // of one command can cover the same pixels (a decal over its base); the draw order then decides:
    // G_TRI2 and G_QUAD draw their second triangle first (ucode 0x1A68: jal with w1, then w0), the
    // four-triangle commands draw in the order of their fields (ucode 0x1994-0x1A64).
    const tryOrder = out.length === 2 ? [1, 0] : out.map((_, k) => k);
    let order = 0;
    for (const tri of pending) {
      let found = false;
      for (const k of tryOrder) {
        if (found) break;
        const u = out[k].ucode;
        if (out[k].rdp || !u[0] || !u[1] || !u[2]) continue;
        let best = -1;
        let bestErr = Infinity;
        PERMS.forEach((p, pi) => {
          let err = 0;
          for (let i = 0; i < 3; i++) {
            if (tri.v[p[i]].y !== u[i]!.sy) return;
            err = Math.max(err, Math.abs(tri.v[p[i]].x - u[i]!.sx));
          }
          // x from the edge coefficients is good to a fraction of a pixel unless the major edge is
          // nearly level; 2 pixels still tell two triangles of one command apart.
          if (err > 2 && tri.yl - tri.yh >= 1) return;
          if (err < bestErr) {
            bestErr = err;
            best = pi;
          }
        });
        if (best >= 0) {
          const p = PERMS[best];
          out[k].rdp = {
            tri,
            v: [tri.evalAt(u[0].sx, u[0].sy), tri.evalAt(u[1].sx, u[1].sy), tri.evalAt(u[2].sx, u[2].sy)],
            raw: [tri.v[p[0]], tri.v[p[1]], tri.v[p[2]]],
            order: order++,
            state: pendingState[pending.indexOf(tri)],
          };
          found = true;
        }
      }
      if (!found) unmatchedRdp++;
    }
    triangles.push(...out);
    pending = [];
    pendingState = [];
  };
  let closed = 0;
  let state: RdpState = { otherModeH: 0, otherModeL: 0, combineW0: 0, combineW1: 0, prim: 0, primLod: 0, convert: 0, env: 0, fog: 0, blend: 0 };
  for (const c of parseRdp(run.rdp)) {
    if (c.tri) {
      pending.push(c.tri);
      pendingState.push(state);
    } else if (c.op === G.SETPRIMDEPTH) {
      if (c.w1 !== closed) throw new Error(`replay: marker ${c.w1} where ${closed} was expected`);
      closeCommand(closed++);
    } else {
      rdpCommands.push({ op: c.op, w0: c.w0, w1: c.w1 });
      // A new object per change: the triangles before it keep the state they were drawn with.
      if (c.op === G.RDPSETOTHERMODE) state = { ...state, otherModeH: c.w0 & 0xffffff, otherModeL: c.w1 };
      else if (c.op === G.SETCOMBINE) state = { ...state, combineW0: c.w0 & 0xffffff, combineW1: c.w1 };
      else if (c.op === G.SETPRIMCOLOR) state = { ...state, prim: c.w1, primLod: c.w0 & 0xffff };
      else if (c.op === G.SETCONVERT) state = { ...state, convert: c.w1 & 0x3ffff };
      else if (c.op === G.SETENVCOLOR) state = { ...state, env: c.w1 };
      else if (c.op === G.SETFOGCOLOR) state = { ...state, fog: c.w1 };
      else if (c.op === G.SETBLENDCOLOR) state = { ...state, blend: c.w1 };
    }
  }
  if (closed !== triCommands.length) throw new Error(`replay: ${closed} markers for ${triCommands.length} triangle commands`);
  unmatchedRdp += pending.length;

  return { mesh, lights: L, vertices, triangles, unmatchedRdp, rdpCommands, instructions, rdpBytes: run.rdp.length };
}
