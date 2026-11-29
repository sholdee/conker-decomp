// What Rare's graphics microcodes compute for a vertex when G_LIGHTING is set: the shade colour and,
// with G_TEXTURE_GEN, the texture coordinates. This is the reference form of the rules. The shader in
// combiner.ts computes the same thing on the GPU, and test/gfxucode.test.ts checks this file against
// the microcodes themselves, run from the ROM on the RSP interpreter (docs/formats/gfx-ucode.md).
//
// Addresses are IMEM addresses of the lighting overlay (text offset 0x1188, loaded at 0x12D8) of
// microcode 0, "F3DEX.NoN", unless another microcode is named. gUcodeRomTable has eight microcodes:
//   index 0, 2  F3DEX[.NoN]      actors, objects, effects (gUcodeText)
//   index 1, 3  F3DEXBS[.NoN]    the same for levels with LevelHeader.ucode 1 or 3
//   index 4, 6  F3DEXBG[.NoN]    level meshes (gAltUcodeText)
//   index 5, 7  F3DEXBGBS[.NoN]  level meshes for LevelHeader.ucode 1
// src: src/game/Cutscene/Sequence/sequence.c:cutscene_loadMicrocodes

import { GM } from './gbi.ts';

export type Vec3 = [number, number, number];
export type Rgb = [number, number, number];

export interface LightingVariant {
  /**
   * A "BG" microcode. It reads no normals: there is no directional term and a point light has no
   * N.L factor. Texture generation takes the normal from Vtx.cn, as stock F3DEX2 does.
   */
  background: boolean;
  /** A "BS" microcode: see litShade. */
  bs: boolean;
}

/** The lighting variant of gUcodeRomTable entry `index`. */
export const lightingVariant = (index: number): LightingVariant => ({ background: index >= 4, bs: (index & 1) === 1 });

export interface PointLight {
  /** 0-255. */
  col: Rgb;
  /** Position in the space the vertex position is given in. */
  pos: Vec3;
  /** PointLightGfx.radius (a byte). The light is at full strength within sqrt(radius * 2048) units. */
  radius: number;
  /** PointLightGfx.dir through quantiseDirection: the direction the game computed for the whole object (light_fillGfxLight). */
  dir: Vec3;
}

/** The light table of one draw. src: src/game/Lighting/PointLight/pointlight.c:light_pickLights */
export interface VertexLights {
  /** 0-255. */
  ambient: Rgb;
  /** The directional light: colour 0-255, direction towards the light (from quantiseDirection). */
  directional: { col: Rgb; dir: Vec3 };
  points: PointLight[];
}

/**
 * A light or look-at direction as the microcode holds it. For each light it rotates the direction
 * bytes into model space, normalises the result and keeps three signed bytes (ucode 0x1300-0x13D4:
 * VRSQ, times 0x100, then SPV). Measured on the microcode: the bytes are floor(128 * unit vector),
 * limited to 127. The result here is those bytes divided by 128, so its length is a little under 1.
 */
export function quantiseDirection(v: ArrayLike<number>): Vec3 {
  const n = Math.hypot(v[0], v[1], v[2]) || 1;
  const q = (x: number) => Math.max(-128, Math.min(127, Math.floor((x / n) * 128))) / 128;
  return [q(v[0]), q(v[1]), q(v[2])];
}

/**
 * Factor of N.L for a raw normal (three signed bytes, about 127 long) and a direction from
 * quantiseDirection: (normal bytes . direction bytes) / 16384.
 * ucode 0x1434-0x144C: VMULU/VMACU of the normal bytes (as s8 << 8) with the direction bytes
 * (s8 << 8). The normal is not normalised.
 */
export const NL_SCALE = 1 / 128;

const dot = (a: Vec3, b: Vec3) => a[0] * b[0] + a[1] * b[1] + a[2] * b[2];

/**
 * The N.L factor of the directional light. A normal longer than 127 that points straight at the light
 * gives a product of 1 or more; VMULU/VMACU then saturate to 0xFFFF, and the VMACF that follows
 * (ucode 0x1468) reads that as -1/32768: the light adds nothing. So the factor is 0 from 1 upwards.
 */
export function directionalFactor(normal: Vec3, dir: Vec3): number {
  const f = dot(normal, dir) * NL_SCALE;
  return f <= 0 || f >= 1 ? 0 : f;
}

/**
 * The N.L factor of a point light under geometry mode bit 0x400000. Here the microcode masks the
 * saturated value with 0x7FFF (ucode 0x157C: VAND with $v31[7]), so the factor stops at 1.
 */
export function pointFactor(normal: Vec3, dir: Vec3): number {
  return Math.max(0, Math.min(1, dot(normal, dir) * NL_SCALE));
}

/**
 * A point light's strength at a vertex: min(1, radius * 2048 / d^2).
 * ucode 0x1474-0x1538: d = vertex - light in view space (integers), 1/d^2 by VRCPH/VRCPL, times
 * radius << 12, times the colour, then VLT against the colour itself (the clamp to 1).
 * The game's CPU copy of this is light_getLitColourAt (radius * 2048.0f / distSq, clamped to 1).
 */
export function pointLightStrength(l: PointLight, pos: Vec3): number {
  // The microcode works on whole numbers in view space: it gets the vertex back from its clip
  // coordinates (ucode 0x1450-0x1460, with the scale light_beginView loads) and keeps the integer
  // part, and the light's position is an s16. Near a light the strength therefore moves in steps.
  const d: Vec3 = [pos[0] - l.pos[0], pos[1] - l.pos[1], pos[2] - l.pos[2]];
  const d2 = dot(d, d);
  return d2 <= 0 ? 1 : Math.min(1, (l.radius * 2048) / d2);
}

/**
 * The shade colour of a lit vertex, 0-255 (not rounded; the microcode truncates).
 *
 * `normal`: the raw normal bytes, rotated into the space of the light directions (the microcode
 * rotates the light directions into model space instead, 0x1300-0x13D4, which is the same thing).
 * `flagHi`: the high byte of Vtx.flag.
 *
 * Main microcode (F3DEX):
 *   light = ambient + dir.col * N.L + sum(point.col * strength * (0x400000 ? N.Lp : 1))
 *   (N.L and N.Lp: directionalFactor and pointFactor above)
 *   shade = colour * min(255, light) / 256                                    ucode 0x15A4: VMULF
 * - Geometry mode bit 0x400000 (ucode 0x154C: andi $v0, $a1, 0x40) gives the point lights their N.L
 *   factor. Without it a point light adds its colour times its strength whatever the normal is.
 * - Bit 7 of the high byte of Vtx.flag (ucode 0x15BC-0x15DC: lb / bgez / slv) keeps the vertex colour
 *   as it is: the vertex is not lit.
 * - Alpha is always the vertex alpha (ucode 0x15B0: VMRG after VNE on element 3).
 * "BS" microcodes, bit 0x400000 clear (ucode 1, 0x140C-0x1418 and 0x15B4-0x15C0):
 *   shade = min(255, colour * ambient / 256 + dir.col * N.L + sum(point.col * strength))
 * "BG" microcodes (ucode 4, 0x13E4-0x1554): no normal, so no directional term and no N.L:
 *   shade = colour * min(255, ambient + sum(point.col * strength)) / 256
 * "BGBS" (ucode 5, 0x13E8): shade = min(255, colour * ambient / 256 + sum(point.col * strength))
 */
export function litShade(
  variant: LightingVariant,
  geometryMode: number,
  colour: ArrayLike<number>,
  normal: Vec3,
  flagHi: number,
  pos: Vec3,
  lights: VertexLights,
): [number, number, number, number] {
  const out: [number, number, number, number] = [colour[0], colour[1], colour[2], colour[3]];
  if (flagHi & 0x80) return out;
  const pointNl = !variant.background && (geometryMode & GM.RARE_400000) !== 0;
  // The BS microcodes add the lights to colour * ambient: the main one when the bit is clear, the
  // background one always.
  const additive = variant.bs && (variant.background || !pointNl);
  const nl = variant.background ? 0 : directionalFactor(normal, lights.directional.dir);
  const strengths = lights.points.map((p) => {
    const f = pointLightStrength(p, pos);
    return pointNl ? f * pointFactor(normal, p.dir) : f;
  });
  for (let i = 0; i < 3; i++) {
    let added = lights.directional.col[i] * nl;
    lights.points.forEach((p, k) => (added += p.col[i] * strengths[k]));
    out[i] = additive
      ? Math.min(255, (colour[i] * lights.ambient[i]) / 256 + added)
      : (colour[i] * Math.min(255, lights.ambient[i] + added)) / 256;
  }
  return out;
}

/**
 * G_TEXTURE_GEN: s and t from the normal and the two look-at vectors, in S10.5 units (32 per texel).
 *   s = (0.5 + 0.5 * N.lookAt[0]) * 0x8000 * scaleS / 0x10000
 *   t = (0.5 + 0.5 * N.lookAt[1]) * 0x8000 * scaleT / 0x10000
 * ucode 0x15E4-0x161C (VMULF/VMACF with the look-at directions, then 0x4000 + 0x4000 * dot), and the
 * G_TEXTURE scale as for any vertex (0x18D8: VMUDM). The game's look-at vectors are the camera's right
 * and up vectors (guLookAtReflectF: l[0] = right, l[1] = up), so t grows towards the top of the
 * screen: a normal that points up reads the last row of the texture.
 * src: src/game/Collision/Probe/probe.c:guLookAtReflectF
 * `normal`: raw normal bytes in the space of the look-at vectors; `right`, `up`: from quantiseDirection.
 */
export function texgenSt(normal: Vec3, right: Vec3, up: Vec3, scaleS: number, scaleT: number): [number, number] {
  // VMULF/VMACF saturate: the dot product stays within -1 .. 1.
  const f = (d: Vec3) => 0.5 + 0.5 * Math.max(-1, Math.min(1, dot(normal, d) * NL_SCALE));
  return [(f(right) * 0x8000 * scaleS) / 0x10000, (f(up) * 0x8000 * scaleT) / 0x10000];
}
