// Runs single triangles through a graphics microcode with a given projection, to see what its clipper
// hands to the RDP, and compares that with n64/clip.ts. docs/formats/gfx-ucode.md, "The clipper".
//
// The display list is the one the game's view setup writes before a draw (viewport, perspective
// normalisation, clip ratio, projection), then per triangle a vertex load, G_TRI1 and a marker.
// src: src/game/View/Projection/projection.c:view_emitRspSetup

import { clipTriangle, CLIP_RATIO } from '../n64/clip.ts';
import type { Mat4 } from '../n64/dl.ts';
import { G, GM } from '../n64/gbi.ts';
import { DlWriter, G_MTX_LOAD, G_MTX_MODELVIEW, G_MTX_PROJECTION, mtxBytes, mtxFixed, viewportBytes } from './gbiw.ts';
import type { GfxMachine } from './machine.ts';
import { parseRdp, type RdpTriangle } from './rdp.ts';

export interface ClipVertex {
  /** Model space, whole numbers (s16). */
  pos: [number, number, number];
  rgba: [number, number, number, number];
}

export interface ClipCase {
  /** gUcodeRomTable index. */
  ucode: number;
  /** The projection (model view is the identity), N64 order: row vectors. */
  proj: Mat4;
  /** gSPPerspNormalize value. */
  perspNorm: number;
  width: number;
  height: number;
  triangles: [ClipVertex, ClipVertex, ClipVertex][];
  ratio?: number;
}

/** Per triangle of the case: the RDP triangles the microcode drew for it, in order. */
export function runClipCase(machine: GfxMachine, c: ClipCase): RdpTriangle[][] {
  machine.resetHeap();
  const ident = machine.alloc(mtxBytes([1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]));
  const proj = machine.alloc(mtxBytes(c.proj));
  const vp = machine.alloc(viewportBytes(c.width, c.height));
  const vtx = new Uint8Array(c.triangles.length * 48);
  const dv = new DataView(vtx.buffer);
  c.triangles.forEach((t, ti) =>
    t.forEach((v, k) => {
      const o = ti * 48 + k * 16;
      for (let a = 0; a < 3; a++) dv.setInt16(o + a * 2, v.pos[a]);
      vtx.set(v.rgba, o + 12);
    }),
  );
  const vtxAt = machine.alloc(vtx);
  const d = new DlWriter();
  d.viewport(vp);
  d.matrix(ident, G_MTX_MODELVIEW | G_MTX_LOAD);
  d.perspNormalize(c.perspNorm);
  d.clipRatio(c.ratio ?? CLIP_RATIO);
  d.matrix(proj, G_MTX_PROJECTION | G_MTX_LOAD);
  d.geometryMode(0xffffff, GM.SHADE | GM.SHADING_SMOOTH);
  d.texture(0xffff, 0xffff, 0, 0, false);
  c.triangles.forEach((_t, ti) => {
    // G_VTX: 3 vertices into slots 0-2. src: include/2.0L/PR/gbi.h (gSPVertex, F3DEX_GBI_2)
    d.cmd((G.VTX << 24) | (3 << 12) | (3 << 1), vtxAt + ti * 48);
    d.cmd((G.TRI1 << 24) | (0 << 16) | (2 << 8) | 4, 0);
    // The marker: a command the microcode passes on to the RDP.
    d.cmd(G.SETPRIMDEPTH << 24, ti);
  });
  d.endDisplayList();
  const bytes = d.bytes();
  const run = machine.run(machine.alloc(bytes), bytes.length, c.ucode);
  if (!run.done) throw new Error('runClipCase: the task did not end');
  const out: RdpTriangle[][] = c.triangles.map(() => []);
  let pending: RdpTriangle[] = [];
  for (const cmd of parseRdp(run.rdp)) {
    if (cmd.tri) pending.push(cmd.tri);
    else if (cmd.op === G.SETPRIMDEPTH) {
      if (cmd.w1 < out.length) out[cmd.w1] = pending;
      pending = [];
    }
  }
  return out;
}

export interface ClipCompare {
  /** Sample points inside both the microcode's triangles and the model's. */
  both: number;
  /** Sample points only one of the two covers (edges, and any real difference). */
  onlyUcode: number;
  onlyModel: number;
  /** Shade difference at the points of `both`, 0-255 scale: mean and largest of r, g, b. */
  mean: number;
  max: number;
}

const inside = (p: number[][], x: number, y: number, margin: number): number[] | null => {
  const [a, b, c] = p;
  const area = (b[0] - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (b[1] - a[1]);
  if (Math.abs(area) < 1e-9) return null;
  const w0 = ((b[0] - x) * (c[1] - y) - (c[0] - x) * (b[1] - y)) / area;
  const w1 = ((c[0] - x) * (a[1] - y) - (a[0] - x) * (c[1] - y)) / area;
  const w2 = 1 - w0 - w1;
  // `margin` pixels inside every edge
  const h = (i: number, j: number) => Math.abs(area) / Math.hypot(p[j][0] - p[i][0], p[j][1] - p[i][1]);
  if (w0 * h(1, 2) < margin || w1 * h(2, 0) < margin || w2 * h(0, 1) < margin) return null;
  return [w0, w1, w2];
};

/**
 * What the model says the RDP draws for one triangle of a case, against what the microcode drew, at the
 * points of a grid over the picture: n64/clip.ts gives the fan; a corner's screen position is its clip
 * position through the viewport, and the shade is linear on the screen within each triangle of the fan.
 * `whole`: the model without the clipper instead (one triangle, shade linear on the screen), to show what
 * the clipper changes; it needs every w above 0.
 */
export function compareClip(c: ClipCase, tri: number, drawn: RdpTriangle[], step = 3, whole = false): ClipCompare {
  const m = mtxFixed(c.proj);
  const t = c.triangles[tri];
  const clip = t.flatMap((v) => {
    const [x, y, z] = v.pos;
    return [x * m[0] + y * m[4] + z * m[8] + m[12], x * m[1] + y * m[5] + z * m[9] + m[13], x * m[2] + y * m[6] + z * m[10] + m[14], x * m[3] + y * m[7] + z * m[11] + m[15]];
  });
  const fan = whole ? null : clipTriangle(clip, 0, c.ratio ?? CLIP_RATIO);
  const corners = (fan ?? [[[1, 0, 0], [0, 1, 0], [0, 0, 1]]]).map((f) =>
    f.map((k) => {
      const at = (j: number) => k[0] * clip[j] + k[1] * clip[4 + j] + k[2] * clip[8 + j];
      const w = at(3);
      // the viewport of gbiw.ts:viewportBytes: scale and translation are half the size; y goes down
      return { x: (at(0) / w) * (c.width / 2) + c.width / 2, y: (-at(1) / w) * (c.height / 2) + c.height / 2, rgb: [0, 1, 2].map((ch) => k[0] * t[0].rgba[ch] + k[1] * t[1].rgba[ch] + k[2] * t[2].rgba[ch]) };
    }),
  );
  const out: ClipCompare = { both: 0, onlyUcode: 0, onlyModel: 0, mean: 0, max: 0 };
  let sum = 0;
  for (let y = 1; y < c.height; y += step)
    for (let x = 1; x < c.width; x += step) {
      let model: number[] | undefined;
      for (const f of corners) {
        const w = inside(f.map((p) => [p.x, p.y]), x, y, 0.75);
        if (w) model = [0, 1, 2].map((ch) => w[0] * f[0].rgb[ch] + w[1] * f[1].rgb[ch] + w[2] * f[2].rgb[ch]);
      }
      let ucode: number[] | undefined;
      for (const r of drawn) {
        if (!r.shade || !inside(r.v.map((p) => [p.x, p.y]), x, y, 0.75)) continue;
        const e = r.evalAt(x, y);
        // The microcode gives the RDP the colour with a fraction of one half (ucode: the shade coefficients).
        ucode = [e.r! - 0.5, e.g! - 0.5, e.b! - 0.5];
      }
      if (model && ucode) {
        out.both++;
        for (let ch = 0; ch < 3; ch++) {
          const dlt = Math.abs(model[ch] - ucode[ch]);
          sum += dlt / 3;
          if (dlt > out.max) out.max = dlt;
        }
      } else if (ucode) out.onlyUcode++;
      else if (model) out.onlyModel++;
    }
  out.mean = out.both ? sum / out.both : 0;
  return out;
}

/** guPerspectiveF's matrix (row vectors) and its perspective normalisation. src: src/libultra/gu/perspective.c */
export function perspective(fovy: number, aspect: number, near: number, far: number): { proj: Mat4; perspNorm: number } {
  const cot = 1 / Math.tan((fovy * Math.PI) / 360);
  const proj: Mat4 = [cot / aspect, 0, 0, 0, 0, cot, 0, 0, 0, 0, (near + far) / (near - far), -1, 0, 0, (2 * near * far) / (near - far), 0];
  const perspNorm = near + far <= 2 ? 65535 : Math.max(1, Math.trunc((2 * 65536) / (near + far)));
  return { proj, perspNorm };
}
