// Compares what the microcode produced (replay.ts) with what the viewer computes for the same
// vertices: the interpreter's mesh (n64/dl.ts) put through the lighting rules of n64/vertexlight.ts,
// which the shader of n64/combiner.ts follows. Gives error statistics per vertex.

import type { DlResult } from '../n64/dl.ts';
import { GM } from '../n64/gbi.ts';
import { litShade, quantiseDirection, texgenSt, type LightingVariant, type Vec3, type VertexLights } from '../n64/vertexlight.ts';
import { replayViewSpace, type ReplayLights, type ReplayResult } from './replay.ts';

/** Counts of absolute errors: <= 0.5, <= 1, <= 2, <= 4, <= 8, <= 16, more. */
export const ERROR_BINS = [0.5, 1, 2, 4, 8, 16];

export class ErrorStats {
  n = 0;
  sum = 0;
  max = 0;
  bins = new Array<number>(ERROR_BINS.length + 1).fill(0);

  add(err: number) {
    const e = Math.abs(err);
    this.n++;
    this.sum += e;
    if (e > this.max) this.max = e;
    let b = 0;
    while (b < ERROR_BINS.length && e > ERROR_BINS[b]) b++;
    this.bins[b]++;
  }

  merge(o: ErrorStats) {
    this.n += o.n;
    this.sum += o.sum;
    if (o.max > this.max) this.max = o.max;
    o.bins.forEach((v, i) => (this.bins[i] += v));
  }

  get mean(): number {
    return this.n ? this.sum / this.n : 0;
  }

  /** Share of samples with an error of at most `limit` (one of ERROR_BINS). */
  within(limit: number): number {
    const k = ERROR_BINS.indexOf(limit);
    let c = 0;
    for (let i = 0; i <= k; i++) c += this.bins[i];
    return this.n ? c / this.n : 1;
  }

  toString(): string {
    return `n ${this.n} mean ${this.mean.toFixed(3)} max ${this.max.toFixed(2)} within 1: ${(this.within(1) * 100).toFixed(2)}% within 2: ${(this.within(2) * 100).toFixed(2)}%`;
  }
}

/**
 * The replay's lights as the lighting rules take them. 'before': unit directions, as the renderer had
 * them before the microcode was measured.
 */
export function vertexLights(l: ReplayLights, mode: PredictMode = 'rules'): VertexLights & { right: Vec3; up: Vec3 } {
  const unit = (v: number[]): Vec3 => {
    if (mode === 'rules') return quantiseDirection(v);
    const n = Math.hypot(v[0], v[1], v[2]) || 1;
    return [v[0] / n, v[1] / n, v[2] / n];
  };
  return {
    ambient: l.ambient,
    directional: { col: l.directional.col, dir: unit(l.directional.dir) },
    points: l.points.map((p) => ({ col: p.col, pos: p.pos, radius: p.radius, dir: unit(p.dir) })),
    right: unit(l.lookAt[0]),
    up: unit(l.lookAt[1]),
  };
}

export interface Predicted {
  rgba: [number, number, number, number];
  /** S10.5. */
  s: number;
  t: number;
}

/**
 * 'rules': the lighting rules of n64/vertexlight.ts on the mesh the interpreter gives.
 * 'before': what the renderer computed before the rules were measured (kept to show the difference):
 * one directional light and the ambient, normals normalised, vertices without a normal left unlit, no
 * point lights, no unlit flag, t of generated coordinates flipped, colour * light / 255.
 */
export type PredictMode = 'rules' | 'before';

/** What the viewer computes for output vertex `vi` under the given state. */
export function predictVertex(
  mesh: DlResult,
  vi: number,
  state: { geometryMode: number; scaleS: number; scaleT: number },
  variant: LightingVariant,
  lights: VertexLights & { right: Vec3; up: Vec3 },
  mode: PredictMode = 'rules',
  /** Maps a position into the space the point light distances are taken in (CompareOptions.integerView). */
  toLightSpace?: (p: Vec3) => Vec3,
  /** 'before' only: false when the vertex was loaded with no normals address (it then had no normal at all). */
  hadNormals = true,
): Predicted {
  const c = mesh.colors.subarray(vi * 4, vi * 4 + 4);
  const n: Vec3 = [mesh.normals[vi * 3] * 127, mesh.normals[vi * 3 + 1] * 127, mesh.normals[vi * 3 + 2] * 127];
  const pos: Vec3 = [mesh.positions[vi * 3], mesh.positions[vi * 3 + 1], mesh.positions[vi * 3 + 2]];
  const out: Predicted = { rgba: [c[0], c[1], c[2], c[3]], s: mesh.uvs[vi * 2] * 32, t: mesh.uvs[vi * 2 + 1] * 32 };
  if (!(state.geometryMode & GM.LIGHTING)) return out;
  const gen = (state.geometryMode & GM.TEXTURE_GEN) !== 0;
  if (mode === 'before') {
    const len = Math.hypot(n[0], n[1], n[2]);
    if (!hadNormals || len / 127 <= 0.5) return out;
    const u: Vec3 = [n[0] / len, n[1] / len, n[2] / len];
    const d = lights.directional;
    const nl = Math.max(0, u[0] * d.dir[0] + u[1] * d.dir[1] + u[2] * d.dir[2]);
    for (let i = 0; i < 3; i++) out.rgba[i] = c[i] * Math.min(1, lights.ambient[i] / 255 + (d.col[i] / 255) * nl);
    if (gen) {
      const f = (a: Vec3) => u[0] * a[0] + u[1] * a[1] + u[2] * a[2];
      out.s = (0.5 + 0.5 * f(lights.right)) * 0x8000 * (state.scaleS / 0x10000);
      out.t = (0.5 - 0.5 * f(lights.up)) * 0x8000 * (state.scaleT / 0x10000);
    }
    return out;
  }
  out.rgba = litShade(variant, state.geometryMode, c, n, mesh.unlit[vi] ? 0x80 : 0, toLightSpace ? toLightSpace(pos) : pos, lights);
  if (gen) {
    // The BG microcodes take the normal from the colour bytes, as stock F3DEX2 does.
    const gn: Vec3 = variant.background ? [(c[0] << 24) >> 24, (c[1] << 24) >> 24, (c[2] << 24) >> 24] : n;
    [out.s, out.t] = texgenSt(gn, lights.right, lights.up, state.scaleS, state.scaleT);
  }
  return out;
}

export interface CompareResult {
  /** Vertex loads compared (a vertex of the mesh can be loaded more than once). */
  vertices: number;
  /** Microcode vertex buffer against the viewer, with the state at the time of the load. */
  shade: ErrorStats;
  alpha: ErrorStats;
  st: ErrorStats;
  /** Screen position in pixels. */
  position: ErrorStats;
  /** Vertices whose alpha the microcode replaced by the fog factor (G_FOG): not compared. */
  fogVertices: number;

  /** Triangles the commands ask for, kept by the interpreter, and drawn by the microcode. */
  trianglesAsked: number;
  trianglesKept: number;
  trianglesDrawn: number;
  /** Kept by the interpreter but not drawn by the microcode (no area on screen), and the reverse. */
  keptNotDrawn: number;
  drawnNotKept: number;
  unmatchedRdp: number;
  /**
   * Draw order inside multi-triangle commands, counted over commands whose triangles were all drawn:
   * G_TRI2 and G_QUAD commands that drew their second triangle (w1) first, and four-triangle commands
   * that drew their triangles in the order the interpreter lists them.
   */
  tri2: number;
  tri2SecondFirst: number;
  tri4: number;
  tri4InOrder: number;
  /** RDP triangle corners against the microcode's own vertex buffer: the check of the RDP decoder. */
  rdpShade: ErrorStats;
  rdpSt: ErrorStats;
  rdpPosition: ErrorStats;
  /** RDP triangle corners against the viewer, with the material state at the time of the triangle. */
  triShade: ErrorStats;
  triAlpha: ErrorStats;
  triSt: ErrorStats;
  /** Corners whose lighting or texture-generation bits changed between the vertex load and the triangle. */
  stateSkew: number;
  /**
   * Drawn triangles whose RDP state, as the microcode's set commands leave it, is not the state of the
   * interpreter's material: by field (other modes, combiner, the four colours, "has texture
   * coefficients", the tile and the mip level count of the triangle command).
   */
  rdpState: Record<string, number>;
  /** Corners of triangles drawn with G_SHADING_SMOOTH clear (flat shading). */
  flatCorners: number;
  /**
   * Drawn triangles left out of the RDP statistics: less than MIN_EXTENT pixels high or wide, so their
   * coefficients do not determine the vertex values (the vertex buffer statistics still cover them).
   */
  thinTriangles: number;
  /** The largest shade errors, for a report. */
  worst: { what: string; err: number; detail: string }[];
}

export function emptyCompare(): CompareResult {
  return {
    vertices: 0,
    shade: new ErrorStats(),
    alpha: new ErrorStats(),
    st: new ErrorStats(),
    position: new ErrorStats(),
    fogVertices: 0,
    trianglesAsked: 0,
    trianglesKept: 0,
    trianglesDrawn: 0,
    keptNotDrawn: 0,
    drawnNotKept: 0,
    unmatchedRdp: 0,
    tri2: 0,
    tri2SecondFirst: 0,
    tri4: 0,
    tri4InOrder: 0,
    rdpShade: new ErrorStats(),
    rdpSt: new ErrorStats(),
    rdpPosition: new ErrorStats(),
    triShade: new ErrorStats(),
    triAlpha: new ErrorStats(),
    triSt: new ErrorStats(),
    stateSkew: 0,
    rdpState: {},
    flatCorners: 0,
    thinTriangles: 0,
    worst: [],
  };
}

export function mergeCompare(into: CompareResult, o: CompareResult) {
  for (const k of ['vertices', 'fogVertices', 'trianglesAsked', 'trianglesKept', 'trianglesDrawn', 'keptNotDrawn', 'drawnNotKept', 'unmatchedRdp', 'stateSkew', 'flatCorners', 'thinTriangles', 'tri2', 'tri2SecondFirst', 'tri4', 'tri4InOrder'] as const) into[k] += o[k];
  for (const k of ['shade', 'alpha', 'st', 'position', 'rdpShade', 'rdpSt', 'rdpPosition', 'triShade', 'triAlpha', 'triSt'] as const) into[k].merge(o[k]);
  for (const [k, n] of Object.entries(o.rdpState)) into.rdpState[k] = (into.rdpState[k] ?? 0) + n;
  into.worst = [...into.worst, ...o.worst].sort((a, b) => b.err - a.err).slice(0, 12);
}

const VIEW_W = 640;
const VIEW_H = 480;
const LIGHT_BITS = GM.LIGHTING | GM.TEXTURE_GEN | GM.RARE_400000;
/** Smallest height and width (pixels) of a triangle whose RDP coefficients are compared. */
export const MIN_EXTENT = 3;

export interface CompareOptions {
  mode?: PredictMode;
  label?: string;
  /**
   * Take point light distances the way the microcode does: between the integer parts of the
   * view-space positions (the replay's view is a rotation). Off, the viewer's exact positions are
   * used, which is what the renderer does: it has no fixed camera to round in.
   */
  integerView?: boolean;
}

export function compareReplay(r: ReplayResult, lights: ReplayLights, variant: LightingVariant, o: CompareOptions = {}): CompareResult {
  const out = emptyCompare();
  const mode = o.mode ?? 'rules';
  const label = o.label ?? '';
  let L = vertexLights(lights, mode);
  let toLightSpace: ((p: Vec3) => Vec3) | undefined;
  if (o.integerView) {
    L = { ...L, points: L.points.map((p) => ({ ...p, pos: replayViewSpace(p.pos).map(Math.trunc) as Vec3 })) };
    toLightSpace = (p) => replayViewSpace(p).map(Math.floor) as Vec3;
  }
  const mesh = r.mesh;
  const note = (what: string, err: number, detail: () => string) => {
    if (out.worst.length < 12 || err > out.worst[out.worst.length - 1].err) {
      out.worst.push({ what, err, detail: `${label} ${detail()}` });
      out.worst.sort((a, b) => b.err - a.err);
      out.worst.length = Math.min(out.worst.length, 12);
    }
  };

  for (const v of r.vertices) {
    if (v.vertex < 0) continue;
    out.vertices++;
    const p = predictVertex(mesh, v.vertex, { geometryMode: v.geometryMode, scaleS: v.texScale[0], scaleT: v.texScale[1] }, variant, L, mode, toLightSpace, v.hasNormals);
    let e = 0;
    // The microcode truncates: its byte b stands for [b, b + 1).
    for (let i = 0; i < 3; i++) e = Math.max(e, Math.abs(p.rgba[i] - (v.rgba[i] + 0.5)));
    out.shade.add(e);
    if (e > 2) note('shade', e, () => `load ${v.load} slot ${v.slot} vertex ${v.vertex}: microcode ${v.rgba.slice(0, 3)} viewer ${p.rgba.slice(0, 3).map((x) => x.toFixed(1))} gm ${v.geometryMode.toString(16)} n ${v.rawNormal} flag ${v.flagHi.toString(16)}`);
    if (v.geometryMode & GM.FOG) out.fogVertices++;
    else out.alpha.add(p.rgba[3] - v.rgba[3]);
    const est = Math.max(Math.abs(p.s - v.s), Math.abs(p.t - v.t));
    out.st.add(est);
    if (est > 2) note('st', est / 32, () => `load ${v.load} slot ${v.slot}: microcode ${v.s},${v.t} viewer ${p.s.toFixed(1)},${p.t.toFixed(1)} gm ${v.geometryMode.toString(16)}`);
    // Position: the mesh position through the projection the replay loaded, as pixels.
    const m = v.projection;
    const x = mesh.positions[v.vertex * 3];
    const y = mesh.positions[v.vertex * 3 + 1];
    const z = mesh.positions[v.vertex * 3 + 2];
    const cw = x * m[3] + y * m[7] + z * m[11] + m[15];
    const cx = x * m[0] + y * m[4] + z * m[8] + m[12];
    const cy = x * m[1] + y * m[5] + z * m[9] + m[13];
    const px = (cx / cw) * (VIEW_W / 2) + VIEW_W / 2;
    const py = (-cy / cw) * (VIEW_H / 2) + VIEW_H / 2;
    out.position.add(Math.max(Math.abs(px - v.sx), Math.abs(py - v.sy)));
  }

  // Draw order inside a command.
  for (let i = 0; i < r.triangles.length; ) {
    let j = i;
    while (j < r.triangles.length && r.triangles[j].command === r.triangles[i].command) j++;
    const group = r.triangles.slice(i, j);
    i = j;
    if (group.length < 2 || !group.every((t) => t.rdp)) continue;
    const orders = group.map((t) => t.rdp!.order);
    if (group.length === 2) {
      out.tri2++;
      if (orders[0] === 1 && orders[1] === 0) out.tri2SecondFirst++;
    } else {
      out.tri4++;
      if (orders.every((o, k) => o === k)) out.tri4InOrder++;
    }
  }

  for (const t of r.triangles) {
    out.trianglesAsked++;
    const kept = t.material >= 0;
    if (kept) out.trianglesKept++;
    if (t.rdp) out.trianglesDrawn++;
    if (kept && !t.rdp) out.keptNotDrawn++;
    if (!kept && t.rdp) out.drawnNotKept++;
    if (!t.rdp || !kept) continue;
    {
      // The set commands: what the RDP has when it draws this triangle against the material.
      const m = mesh.materials[t.material];
      const st = t.rdp.state;
      const col = (c: { r: number; g: number; b: number; a: number }) => ((c.r << 24) | (c.g << 16) | (c.b << 8) | c.a) >>> 0;
      const bad = (k: string, differs: boolean) => {
        if (differs) out.rdpState[k] = (out.rdpState[k] ?? 0) + 1;
      };
      bad('other mode', st.otherModeH !== (m.otherModeH & 0xffffff) || st.otherModeL !== m.otherModeL >>> 0);
      bad('combine', st.combineW0 !== (m.combine.w0 & 0xffffff) || st.combineW1 !== m.combine.w1 >>> 0);
      bad('prim colour', st.prim !== col(m.prim));
      bad('prim level of detail', st.primLod !== (((m.primMinLevel & 0xff) << 8) | (m.primLodFrac & 0xff)));
      bad('convert K4, K5', st.convert !== (((m.k4 & 0x1ff) << 9) | (m.k5 & 0x1ff)));
      bad('env colour', st.env !== col(m.env));
      bad('fog colour', st.fog !== col(m.fog));
      bad('blend colour', st.blend !== col(m.blend));
      bad('textured', t.rdp.tri.texture !== m.texture.on);
      if (m.texture.on) bad('tile and level', t.rdp.tri.tile !== m.texture.tile || t.rdp.tri.level !== m.texture.level);
    }
    if (t.rdp.tri.extent < MIN_EXTENT) {
      out.thinTriangles++;
      continue;
    }
    const mat = mesh.materials[t.material];
    const flat = !(mat.geometryMode & GM.SHADING_SMOOTH);
    for (let i = 0; i < 3; i++) {
      const u = t.ucode[i]!;
      const rv = t.rdp.v[i];
      if (flat) out.flatCorners++;
      // The decoder against the microcode's own vertex buffer. The microcode gives the RDP colours
      // with a fraction of a half, and flat shading takes the first vertex for all three corners.
      const src = flat ? t.ucode[0]! : u;
      if (t.rdp.tri.shade) {
        let e = 0;
        (['r', 'g', 'b', 'a'] as const).forEach((k, c) => (e = Math.max(e, Math.abs((rv[k] ?? 0) - 0.5 - src.rgba[c]))));
        out.rdpShade.add(e);
      }
      if (t.rdp.tri.texture) out.rdpSt.add(Math.max(Math.abs((rv.s ?? 0) - u.s), Math.abs((rv.t ?? 0) - u.t)));
      out.rdpPosition.add(Math.max(Math.abs(t.rdp.raw[i].x - u.sx), Math.abs(t.rdp.raw[i].y - u.sy)));
      // The viewer, as the renderer computes it: one state per material, taken at the triangle.
      if ((u.geometryMode & LIGHT_BITS) !== (mat.geometryMode & LIGHT_BITS)) out.stateSkew++;
      const p = predictVertex(mesh, t.vertices[flat ? 0 : i], { geometryMode: mat.geometryMode, scaleS: mat.texture.scaleS, scaleT: mat.texture.scaleT }, variant, L, mode, toLightSpace, src.hasNormals);
      if (t.rdp.tri.shade) {
        let e = 0;
        (['r', 'g', 'b'] as const).forEach((k, c) => (e = Math.max(e, Math.abs((rv[k] ?? 0) - p.rgba[c]))));
        out.triShade.add(e);
        if (e > 3) note('tri shade', e, () => `command ${t.command}.${t.sub} corner ${i} vertex ${t.vertices[i]}: rdp ${[rv.r, rv.g, rv.b].map((x) => (x ?? 0).toFixed(1))} viewer ${p.rgba.slice(0, 3).map((x) => x.toFixed(1))} gm ${mat.geometryMode.toString(16)} (at load ${u.geometryMode.toString(16)})`);
        if (!(mat.geometryMode & GM.FOG)) out.triAlpha.add((rv.a ?? 0) - 0.5 - p.rgba[3]);
      }
      if (t.rdp.tri.texture) {
        const pu = flat ? predictVertex(mesh, t.vertices[i], { geometryMode: mat.geometryMode, scaleS: mat.texture.scaleS, scaleT: mat.texture.scaleT }, variant, L, mode, toLightSpace, u.hasNormals) : p;
        out.triSt.add(Math.max(Math.abs((rv.s ?? 0) - pu.s), Math.abs((rv.t ?? 0) - pu.t)));
      }
    }
  }
  out.unmatchedRdp = r.unmatchedRdp;
  return out;
}
