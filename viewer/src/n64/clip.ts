// The clipper of the game's graphics microcodes, as a pure function: which triangles it cuts, at which
// planes, in which order, and the triangles it hands to the RDP. docs/formats/gfx-ucode.md ("The
// clipper") has the measurements; viewer/test/gfxucode.test.ts runs the microcode against this file.
//
// Why the renderer needs it: the RDP steps the shade colour across the screen in equal steps, one plane
// per triangle. The microcode cuts a triangle that leaves its clip volume into a fan, and gives each new
// corner the shade (and texture coordinates) mixed along the cut edge in clip space. So such a triangle
// gets a shade that is linear on the screen within each triangle of the fan, not over the whole triangle.
// A GPU clips at other planes and mixes other things. render/n64clip.ts draws the fan instead.
//
// The game runs the ".NoN" builds: they have no near plane. In its place they cut at w = 0, and then at
// the guard band, |x| <= ratio * w and |y| <= ratio * w, which leaves only w > 0.
// src: ucode 0x12E4-0x16D0 (the clipper; the same bytes in all eight microcodes), 0x1828-0x18E0 (the flags
//      of a vertex), 0x1AC4-0x1B34 (reject and the test that calls the clipper), DMEM 0x180 (the planes),
//      0x664 and 0x690 (the masks)

/**
 * The game's clip ratio: the guard band is three times the viewport.
 * src: src/game/View/Projection/projection.c:view_emitRspSetup (gSPClipRatio(gfx++, FRUSTRATIO_3))
 */
export const CLIP_RATIO = 3;

/**
 * The planes in the order the microcode cuts at them (it walks its table from the end: DMEM 0x690 + 0x14
 * down to 0x690). `d` is the plane's dot product with a clip-space position (DMEM 0x180 + 8 * plane): 0 on
 * the plane. A vertex is outside when its flag is set; the flags are the microcode's own comparisons
 * (VCH / VCL against w, and against ratio * w for the guard band).
 */
const PLANES: { name: string; outside: (x: number, y: number, z: number, w: number, r: number) => boolean; d: (x: number, y: number, z: number, w: number, r: number) => number }[] = [
  // mask 0x00000080, plane (0, 0, 0, 1): w below 0. The builds with near clipping have z <= -w here.
  { name: 'w', outside: (_x, _y, _z, w) => w <= 0, d: (_x, _y, _z, w) => w },
  // mask 0x00004000, plane (0, 0, 1, -1): the far plane
  { name: 'far', outside: (_x, _y, z, w) => z >= w, d: (_x, _y, z, w) => z - w },
  // mask 0x20000000, plane (0, 1, 0, -ratio)
  { name: '+y', outside: (_x, y, _z, w, r) => y >= r * w, d: (_x, y, _z, w, r) => y - r * w },
  // mask 0x10000000, plane (1, 0, 0, -ratio)
  { name: '+x', outside: (x, _y, _z, w, r) => x >= r * w, d: (x, _y, _z, w, r) => x - r * w },
  // mask 0x00200000, plane (0, 1, 0, ratio)
  { name: '-y', outside: (_x, y, _z, w, r) => y <= -r * w, d: (_x, y, _z, w, r) => y + r * w },
  // mask 0x00100000, plane (1, 0, 0, ratio)
  { name: '-x', outside: (x, _y, _z, w, r) => x <= -r * w, d: (x, _y, _z, w, r) => x + r * w },
];

/**
 * True when the microcode sends a triangle with this vertex to its clipper (any of the six flags of DMEM
 * 0x664, 0x30304080). The vertex shader of n64/combiner.ts has the same test.
 */
export function clipFlagged(x: number, y: number, z: number, w: number, ratio = CLIP_RATIO): boolean {
  return z >= w || Math.max(Math.abs(x), Math.abs(y)) >= ratio * w;
}

/** A corner of the clipped polygon: how much of each of the triangle's three vertices it has (they add up to 1). */
export type ClipWeights = [number, number, number];

interface Corner {
  k: ClipWeights;
  x: number;
  y: number;
  z: number;
  w: number;
}

/**
 * What the microcode draws for a triangle with the clip-space positions `c` (x, y, z, w of the three
 * vertices, 12 numbers from `at`):
 *
 * - `null`: no vertex has a clip flag. The triangle goes to the RDP as it is.
 * - an empty list: nothing is drawn (every vertex is outside the same plane of the view, or nothing is left).
 * - otherwise the triangles of the fan, three corners each, every corner as weights of the three vertices.
 *   Positions, shade colours and texture coordinates are all mixed with these weights (the microcode mixes
 *   them along each cut edge, in clip space, which is the same thing).
 *
 * The fan turns around the **last** corner of the polygon: corners p0 .. pn-1 give (p0, p1, pn-1),
 * (p1, p2, pn-1), ... (ucode 0x16A4-0x16C8).
 */
export function clipTriangle(c: ArrayLike<number>, at = 0, ratio = CLIP_RATIO): ClipWeights[][] | null {
  let any = false;
  for (let i = 0; i < 3; i++) if (clipFlagged(c[at + i * 4], c[at + i * 4 + 1], c[at + i * 4 + 2], c[at + i * 4 + 3], ratio)) any = true;
  if (!any) return null;
  // Reject: all three outside the same plane of the view itself (mask 0x70B0: x and y against w, w and far).
  // ucode 0x1ADC-0x1AF8
  const out = (f: (x: number, y: number, z: number, w: number) => boolean) => [0, 1, 2].every((i) => f(c[at + i * 4], c[at + i * 4 + 1], c[at + i * 4 + 2], c[at + i * 4 + 3]));
  if (out((x, _y, _z, w) => x <= -w) || out((_x, y, _z, w) => y <= -w) || out((_x, _y, _z, w) => w <= 0) || out((x, _y, _z, w) => x >= w) || out((_x, y, _z, w) => y >= w) || out((_x, _y, z, w) => z >= w)) return [];

  let poly: Corner[] = [0, 1, 2].map((i) => ({ k: [i === 0 ? 1 : 0, i === 1 ? 1 : 0, i === 2 ? 1 : 0], x: c[at + i * 4], y: c[at + i * 4 + 1], z: c[at + i * 4 + 2], w: c[at + i * 4 + 3] }));
  for (const p of PLANES) {
    // One pass over the polygon, each corner against the one before it, starting with the last (ucode
    // 0x1308-0x1684): where the two are on different sides the cut point goes out, then the corner if it is inside.
    const next: Corner[] = [];
    let prev = poly[poly.length - 1];
    let prevOut = p.outside(prev.x, prev.y, prev.z, prev.w, ratio);
    for (const cur of poly) {
      const curOut = p.outside(cur.x, cur.y, cur.z, cur.w, ratio);
      if (curOut !== prevOut) {
        const inside = curOut ? prev : cur;
        const outside = curOut ? cur : prev;
        // t = d(inside) / (d(inside) - d(outside)), kept in 0..1; the new corner is outside * t + inside * (1 - t)
        // (ucode 0x1350-0x1460).
        const di = p.d(inside.x, inside.y, inside.z, inside.w, ratio);
        const dOut = p.d(outside.x, outside.y, outside.z, outside.w, ratio);
        const den = di - dOut;
        const t = den !== 0 ? Math.min(1, Math.max(0, di / den)) : 0;
        const mix = (a: number, b: number) => b * t + a * (1 - t);
        next.push({
          k: [mix(inside.k[0], outside.k[0]), mix(inside.k[1], outside.k[1]), mix(inside.k[2], outside.k[2])],
          x: mix(inside.x, outside.x),
          y: mix(inside.y, outside.y),
          z: mix(inside.z, outside.z),
          w: mix(inside.w, outside.w),
        });
      }
      if (!curOut) next.push(cur);
      prev = cur;
      prevOut = curOut;
    }
    poly = next;
    if (poly.length < 3) return [];
  }
  const fan: ClipWeights[][] = [];
  const last = poly[poly.length - 1];
  for (let j = 0; j + 2 < poly.length; j++) fan.push([poly[j].k, poly[j + 1].k, last.k]);
  return fan;
}
