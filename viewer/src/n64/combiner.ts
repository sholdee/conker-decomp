// From RDP state to a shader: the colour combiner (both cycles, every input), the blender, alpha
// compare, tile addressing (shift, origin, clamp, mirror and mask, done per texel as the RDP does) and
// the texture filters. Pure string and number work: the three.js side is src/render/scene.ts.
//
// The structure follows noclip.website (MIT, Copyright (c) 2018 Jasper St. Pierre; see
// THIRD_PARTY.md): the combiner input tables and the cycle rules come from its
// src/Common/N64/RDP.ts and src/BanjoKazooie/render.ts (F3DEX_Program), the blender-to-blend-factor
// mapping from RDP.ts:translateRenderMode, and the three-point filter from the same shader. The tile
// addressing and the in-shader first blender cycle are new here.

import type { DlMaterial, DlTile } from './dl.ts';
import { GM, decodeCombine, decodeOtherModeH, decodeOtherModeL, type BlendCycle, type CombineCycle } from './gbi.ts';
import { lightingVariant, type LightingVariant } from './vertexlight.ts';

export type BlendFactor = 'zero' | 'one' | 'srcAlpha' | 'oneMinusSrcAlpha';

/** GL state a material needs besides its shader. */
export interface RenderState {
  /** Framebuffer blending, or undefined for an opaque write. */
  blend?: { src: BlendFactor; dst: BlendFactor };
  depthTest: boolean;
  depthWrite: boolean;
  /** Decal surfaces: draw on top of coplanar geometry. */
  decal: boolean;
  /** 'back': draw front faces only; 'front': back faces only; 'none': both; 'both': draw nothing. */
  cull: 'none' | 'back' | 'front' | 'both';
  /** Draw order class: 0 opaque, 1 decal, 2 blended. */
  layer: number;
}

export interface ShaderSource {
  vertex: string;
  /** The vertex shader of the clipped pass (render/n64clip.ts): the same outputs for a corner of a clipped triangle. */
  vertexClipped: string;
  fragment: string;
  state: RenderState;
  usesTexel0: boolean;
  usesTexel1: boolean;
  /** How many of DlMaterial.mips the fragment shader samples (uTex2, uTex3, ...). */
  mipTextures: number;
  twoCycle: boolean;
  /** The combiner as text, for the material panel. */
  text: string[];
}

const RGB_A = ['comb.rgb', 't0.rgb', 't1.rgb', 'uPrim.rgb', 'shade.rgb', 'uEnv.rgb', 'vec3(1.0)', 'vec3(noise)'];
const RGB_B = ['comb.rgb', 't0.rgb', 't1.rgb', 'uPrim.rgb', 'shade.rgb', 'uEnv.rgb', 'uKeyCenter', 'vec3(uK.x)'];
const RGB_C = [
  'comb.rgb', 't0.rgb', 't1.rgb', 'uPrim.rgb', 'shade.rgb', 'uEnv.rgb', 'uKeyScale', 'vec3(comb.a)',
  'vec3(t0.a)', 'vec3(t1.a)', 'vec3(uPrim.a)', 'vec3(shade.a)', 'vec3(uEnv.a)', 'vec3(lodFrac)', 'vec3(uLod.y)', 'vec3(uK.y)',
];
const RGB_D = ['comb.rgb', 't0.rgb', 't1.rgb', 'uPrim.rgb', 'shade.rgb', 'uEnv.rgb', 'vec3(1.0)', 'vec3(0.0)'];
const A_ABD = ['comb.a', 't0.a', 't1.a', 'uPrim.a', 'shade.a', 'uEnv.a', '1.0', '0.0'];
const A_C = ['lodFrac', 't0.a', 't1.a', 'uPrim.a', 'shade.a', 'uEnv.a', 'uLod.y', '0.0'];

/** GLSL for one combiner cycle: (a - b) * c + d, for RGB and for alpha. Out-of-range selectors are 0. */
export function combineExpr(c: CombineCycle): { rgb: string; alpha: string } {
  const pick = (t: string[], i: number, zero: string) => t[i] ?? zero;
  return {
    rgb: `(${pick(RGB_A, c.a, 'vec3(0.0)')} - ${pick(RGB_B, c.b, 'vec3(0.0)')}) * ${pick(RGB_C, c.c, 'vec3(0.0)')} + ${RGB_D[c.d]}`,
    alpha: `(${A_ABD[c.aa]} - ${A_ABD[c.ab]}) * ${A_C[c.ac]} + ${A_ABD[c.ad]}`,
  };
}

/**
 * The same cycle as a call of the fragment shader's `cc`, which computes it the way the RDP does (on bytes,
 * the factor in 256ths, see there). The input "1" is the RDP's 0x100: ONE in the shader.
 */
function combineGlsl(c: CombineCycle): { rgb: string; alpha: string } {
  const one = (s: string) => (s === 'vec3(1.0)' ? 'vec3(ONE)' : s === '1.0' ? 'ONE' : s);
  const pick = (t: string[], i: number, zero: string) => one(t[i] ?? zero);
  return {
    rgb: `cc(${pick(RGB_A, c.a, 'vec3(0.0)')}, ${pick(RGB_B, c.b, 'vec3(0.0)')}, ${pick(RGB_C, c.c, 'vec3(0.0)')}, ${pick(RGB_D, c.d, 'vec3(0.0)')})`,
    alpha: `cc(${pick(A_ABD, c.aa, '0.0')}, ${pick(A_ABD, c.ab, '0.0')}, ${pick(A_C, c.ac, '0.0')}, ${pick(A_ABD, c.ad, '0.0')})`,
  };
}

const uses = (c: CombineCycle, n: number) =>
  c.a === n || c.b === n || c.c === n || c.d === n || c.c === n + 7 || c.aa === n || c.ab === n || c.ac === n || c.ad === n;

/** Which texels a combine mode reads, given the cycle rules (see the fragment shader comment). */
export function texelUse(w0: number, w1: number, twoCycle: boolean): { t0: boolean; t1: boolean } {
  const [c0, c1] = decodeCombine(w0, w1);
  if (!twoCycle) return { t0: uses(c1, 1) || uses(c1, 2), t1: false };
  return { t0: uses(c0, 1) || uses(c1, 2), t1: uses(c0, 2) || uses(c1, 1) };
}

/** Maps the blender of the last cycle to GL state. */
export function renderState(m: DlMaterial): RenderState {
  const l = decodeOtherModeL(m.otherModeL);
  const h = decodeOtherModeH(m.otherModeH);
  const last: BlendCycle = h.cycleType === 1 ? l.blend[1] : l.blend[0];
  let blend: RenderState['blend'];
  // Without FORCE_BL the blender only blends the anti-aliased edge pixels of a surface.
  if (l.forceBl && last.m === 1 && last.p === 0) {
    // With ALPHA_CVG_SEL (and no CVG_X_ALPHA) the blender's alpha is the pixel coverage: full inside a surface.
    const src: BlendFactor = last.a === 3 ? 'zero' : l.alphaCvgSel && !l.cvgXAlpha ? 'one' : 'srcAlpha';
    let dst: BlendFactor;
    if (last.b === 0) dst = src === 'srcAlpha' ? 'oneMinusSrcAlpha' : src === 'one' ? 'zero' : 'one';
    else if (last.b === 3) dst = 'zero';
    else dst = 'one'; // memory coverage (full) or one
    if (!(src === 'one' && dst === 'zero')) blend = { src, dst };
  }
  const front = (m.geometryMode & GM.CULL_FRONT) !== 0;
  const back = (m.geometryMode & GM.CULL_BACK) !== 0;
  const decal = l.zMode === 3;
  return {
    blend,
    depthTest: l.zCmp,
    depthWrite: l.zUpd,
    decal,
    cull: front && back ? 'both' : back ? 'back' : front ? 'front' : 'none',
    layer: blend ? 2 : decal ? 1 : 0,
  };
}

/** Alpha below which a pixel is dropped: 'blend' compares with the blend colour's alpha. */
export function alphaTest(m: DlMaterial): { mode: 'none' | 'blend' | 'dither' | 'coverage' } {
  const l = decodeOtherModeL(m.otherModeL);
  if (l.alphaCompare === 1) return { mode: 'blend' };
  if (l.alphaCompare === 3) return { mode: 'dither' };
  // CVG_X_ALPHA multiplies the 3-bit pixel coverage by alpha; a pixel whose coverage rounds to 0 is not written.
  if (l.cvgXAlpha) return { mode: 'coverage' };
  return { mode: 'none' };
}

const f = (n: number) => (Number.isInteger(n) ? n.toFixed(1) : String(n));

/** GLSL that maps a texel coordinate through one tile: shift, origin, clamp, mirror, mask. */
export function tileFunction(name: string, t: DlTile): string {
  // src: general RDP behaviour (tile descriptor fields of G_SETTILE and G_SETTILESIZE)
  const shift = (s: number) => (s === 0 ? 1 : s <= 10 ? 1 / (1 << s) : 1 << (16 - s));
  const axis = (v: string, cm: number, mask: number, ul: number, lr: number) => {
    let s = '';
    // Clamping happens when asked for, and always when the tile has no mask.
    if (cm & 2 || mask === 0) s += `  ${v} = clamp(${v}, 0, ${Math.max(0, (lr - ul) >> 2)});\n`;
    if (mask > 0) {
      if (cm & 1) s += `  if (((${v} >> ${mask}) & 1) != 0) ${v} = ~${v};\n`;
      s += `  ${v} &= ${(1 << mask) - 1};\n`;
    }
    return s;
  };
  // uTile0Off / uTile1Off: texels the run-time state moves the tile origin by (texture scrolling, the eye tiles):
  // the difference between the G_SETTILESIZE the game writes and the one in the file.
  const off = `u${name[0].toUpperCase()}${name.slice(1)}Off`;
  return `
uniform vec2 ${off};
vec2 ${name}Coord(vec2 st) {
  return st * vec2(${f(shift(t.shiftS))}, ${f(shift(t.shiftT))}) - vec2(${f(t.uls / 4)}, ${f(t.ult / 4)}) - ${off};
}
vec4 ${name}Texel(sampler2D tex, ivec2 size, ivec2 p) {
  int s = p.x;
  int t = p.y;
${axis('s', t.cmS, t.maskS, t.uls, t.lrs)}${axis('t', t.cmT, t.maskT, t.ult, t.lrt)}  return texelFetch(tex, clamp(ivec2(s, t), ivec2(0), size - 1), 0);
}
vec4 ${name}Sample(sampler2D tex, ivec2 size, vec2 st) {
  vec2 p = ${name}Coord(st);
  if (uFilter == 0) return ${name}Texel(tex, size, ivec2(floor(p + 0.5)));
  ivec2 i = ivec2(floor(p));
  vec2 fr = p - floor(p);
  vec4 c00 = ${name}Texel(tex, size, i);
  vec4 c10 = ${name}Texel(tex, size, i + ivec2(1, 0));
  vec4 c01 = ${name}Texel(tex, size, i + ivec2(0, 1));
  vec4 c11 = ${name}Texel(tex, size, i + ivec2(1, 1));
  if (uFilter == 1) return mix(mix(c00, c10, fr.x), mix(c01, c11, fr.x), fr.y);
  // The N64's "bilinear" filter reads three texels: the triangle of the 2x2 cell the point falls in.
  if (uRdpMath > 0.5) {
    // On bytes, with 5 bits of each fraction, rounded: c + ((fs * (ca - c) + ft * (cb - c) + 16) >> 5).
    vec2 f5 = floor(fr * 32.0);
    if (f5.x + f5.y < 32.0) return c00 + floor(((f5.x * (c10 - c00) + f5.y * (c01 - c00)) * 255.0 + 16.5) / 32.0) / 255.0;
    return c11 + floor((((32.0 - f5.x) * (c01 - c11) + (32.0 - f5.y) * (c10 - c11)) * 255.0 + 16.5) / 32.0) / 255.0;
  }
  if (fr.x + fr.y < 1.0) return c00 + fr.x * (c10 - c00) + fr.y * (c01 - c00);
  return c11 + (1.0 - fr.x) * (c01 - c11) + (1.0 - fr.y) * (c10 - c11);
}
`;
}

/** Blender inputs in GLSL. `mem` is unknown in a shader; callers avoid it. */
function blendExpr(c: BlendCycle): string | undefined {
  if (c.p === 1 || c.m === 1) return undefined;
  const P = ['px.rgb', '', 'uBlend.rgb', 'uFog.rgb'];
  const A = ['px.a', 'uFog.a', 'shade.a', '0.0'];
  const a = A[c.a];
  // B = 1 - A: the blender works with 5 bits of A and adds 1 to B. See blendInv in the fragment shader.
  if (c.b === 0) return `blendInv(${P[c.p]}, ${a}, ${P[c.m]})`;
  const b = c.b === 2 ? '1.0' : c.b === 1 ? '1.0' : '0.0';
  return `blend2(${P[c.p]}, ${a}, ${P[c.m]}, ${b})`;
}

/** How many point lights the vertex shader takes. A level of the US ROM has at most 34. */
export const MAX_POINT_LIGHTS = 48;

/**
 * The lighting of n64/vertexlight.ts as GLSL, for one microcode variant and geometry mode. Colours
 * are 0-1 here (the byte / 255), so "colour * light / 256" of the microcode is * 255 / 256.
 *
 * Uniforms: uAmbient, uLightColor (0-1); uLightDir, a direction in view space (the game's directional
 * light follows the camera: light_easePlayerLight); uPointPos (xyz in world space, w = radius * 2048),
 * uPointCol (0-1), uPointDir (world space). The normal attribute holds the normal bytes / 127.
 */
function vertexLightGlsl(variant: LightingVariant, geometryMode: number): string {
  const pointNl = !variant.background && (geometryMode & GM.RARE_400000) !== 0;
  const additive = variant.bs && (variant.background || !pointNl);
  return `// A direction as the microcode holds it: floor(128 * unit vector) / 128 (vertexlight.ts:quantiseDirection).
vec3 quantise(vec3 v) {
  return clamp(floor(normalize(v) * 128.0), -128.0, 127.0) / 128.0;
}
// (normal bytes . direction bytes) / 16384 for a normal given as bytes / 127 (vertexlight.ts:NL_SCALE).
float nDotL(vec3 n, vec3 dir) {
  return dot(n, dir) * (127.0 / 128.0);
}
vec3 colourNormal(vec3 c) {
  vec3 b = floor(c * 255.0 + 0.5);
  return (b - step(127.5, b) * 256.0) / 127.0;
}
vec2 texgenSt(vec3 n) {
  // The game's look-at vectors are the camera's right and up vectors (guLookAtReflectF).
  vec3 right = quantise(vec3(1.0, 0.0, 0.0) * mat3(viewMatrix));
  vec3 up = quantise(vec3(0.0, 1.0, 0.0) * mat3(viewMatrix));
  return 0.5 + 0.5 * clamp(vec2(nDotL(n, right), nDotL(n, up)), -1.0, 1.0);
}
vec3 litShade(vec3 colour, vec3 n, vec3 pos) {
  vec3 added = vec3(0.0);
${
  variant.background
    ? ''
    : `  // The directional light. From a factor of 1 the microcode's VMULU saturates and the light adds
  // nothing (vertexlight.ts:directionalFactor).
  float nl = nDotL(n, quantise(uLightDir * mat3(viewMatrix)));
  if (nl > 0.0 && nl < 1.0) added += uLightColor * nl;
`
}  for (int i = 0; i < ${MAX_POINT_LIGHTS}; i++) {
    if (i >= uPointCount) break;
    vec3 d = pos - uPointPos[i].xyz;
    float strength = min(1.0, uPointPos[i].w / max(dot(d, d), 1e-6));
${pointNl ? '    strength *= clamp(nDotL(n, quantise(uPointDir[i])), 0.0, 1.0);\n' : ''}    added += uPointCol[i] * strength;
  }
${
  additive
    ? '  return min(vec3(1.0), colour * uAmbient * (255.0 / 256.0) + added);'
    : '  return colour * min(vec3(1.0), uAmbient + added) * (255.0 / 256.0);'
}
}
`;
}

/**
 * Builds the shaders for a material.
 *
 * Cycle rules: in one-cycle mode the combiner runs its second-cycle settings, TEXEL1 reads the same
 * texel as TEXEL0 and COMBINED is 0. In two-cycle mode the second cycle sees TEXEL0 and TEXEL1
 * swapped and COMBINED is the first cycle's result. The blender runs its first-cycle settings in
 * one-cycle mode.
 */
export function buildShader(m: DlMaterial): ShaderSource {
  const h = decodeOtherModeH(m.otherModeH);
  const l = decodeOtherModeL(m.otherModeL);
  const twoCycle = h.cycleType === 1;
  const [c0, c1] = decodeCombine(m.combine.w0, m.combine.w1);
  const use = texelUse(m.combine.w0, m.combine.w1, twoCycle);
  const tex0Image = m.texture.on && m.tiles[0].image >= 0;
  const tex1Image = m.texture.on && m.tiles[1].image >= 0;
  const tex0 = use.t0 && tex0Image;
  const tex1 = use.t1 && tex1Image;
  const lighting = (m.geometryMode & GM.LIGHTING) !== 0;
  const texgen = lighting && (m.geometryMode & GM.TEXTURE_GEN) !== 0;
  const variant = lightingVariant(m.ucode);
  const fog = (m.geometryMode & GM.FOG) !== 0;
  const state = renderState(m);
  const test = alphaTest(m);
  const e0 = combineExpr(c0);
  const e1 = combineExpr(c1);
  const g0 = combineGlsl(c0);
  const g1 = combineGlsl(c1);

  // G_TEXTURE_GEN: 0x8000 (S10.5) spans the unit range before the texture scale, which is 1024
  // texels at a scale of 1.
  const genS = (m.texture.scaleS / 65536) * 1024;
  const genT = (m.texture.scaleT / 65536) * 1024;

  // What the microcode computes for one vertex of the display list: the shade colour, the texture coordinates
  // and the clip-space position. Both vertex shaders call it: the plain one for the vertex itself, the clipped
  // one (see below) for the three vertices of the triangle that the microcode's clipper cut.
  const vertexCommon = `
uniform vec3 uAmbient;
uniform vec3 uLightColor;
uniform vec3 uLightDir;
uniform float uLighting;
uniform int uPointCount;
uniform vec4 uPointPos[${MAX_POINT_LIGHTS}];
uniform vec3 uPointCol[${MAX_POINT_LIGHTS}];
uniform vec3 uPointDir[${MAX_POINT_LIGHTS}];
uniform vec2 uFogParams;
uniform float uN64Clip;
uniform float uRdpMath;
out vec4 vShade;
out float vW;
out vec2 vUv;
out float vClipped;
${lighting ? vertexLightGlsl(variant, m.geometryMode) : ''}void n64Vertex(vec3 pos, vec3 nrm, vec4 colour, vec2 uv, float unlit, out vec4 shade, out vec2 st, out vec4 clip) {
  shade = colour;
  st = uv;
  clip = projectionMatrix * modelViewMatrix * vec4(pos, 1.0);
${lighting ? `  // World space: the microcode lights in model space with the light directions rotated into it.
  vec3 wn = mat3(modelMatrix) * nrm;
  vec3 wp = (modelMatrix * vec4(pos, 1.0)).xyz;
  vec3 lit = litShade(colour.rgb, wn, wp);
  // The microcode keeps the lit colour as bytes and drops the fraction (ucode 0x15B0: VMULF, then the store).
  if (uRdpMath > 0.5) lit = floor(lit * 255.0 + 0.002) / 255.0;
  if (unlit < 0.5) shade.rgb = mix(shade.rgb, lit, uLighting);
${texgen ? `  st = texgenSt(${variant.background ? 'colourNormal(colour.rgb)' : 'wn'}) * vec2(${f(genS)}, ${f(genT)});\n` : ''}` : ''}${fog ? `  // G_FOG: the fog factor replaces the shade alpha. src: G_MW_FOG (gSPFogPosition): z / w * multiplier + offset
  shade.a = clamp((clip.z / max(clip.w, 1e-6) * uFogParams.x + uFogParams.y) / 255.0, 0.0, 1.0);
` : ''}}
// True for a vertex that sends its triangles to the microcode's clipper: outside the guard band (uN64Clip times
// the view), at or beyond the far plane, or with w at or below 0. src: n64/clip.ts:clipFlagged
bool n64Flagged(vec4 c) {
  return c.z >= c.w || max(abs(c.x), abs(c.y)) >= uN64Clip * c.w;
}
// The RDP steps the shade colour across the screen in equal steps: no perspective correction (only the texture
// coordinates get one). The shade times w, divided by w again in the fragment shader, gives that.
void n64Out(vec4 shade, vec4 clip) {
  gl_Position = clip;
  if (uN64Clip > 0.0) {
    // The game's microcodes have no near plane (".NoN"): what is nearer is drawn, with the depth of a vertex not
    // below 0 (ucode 0x191C: VGE with 0 on the screen z). The GPU's near plane would cut it away.
    gl_Position.z = max(clip.z, -clip.w);
    vW = max(clip.w, 1e-6);
  } else {
    // Without the clipped pass (render/n64clip.ts) a triangle that crosses the near plane is an approximation:
    // the GPU's clipper mixes shade * w at the cut. A w below the near plane's is raised to it, which keeps the
    // cut's colour between those of the two vertices.
    float nearW = projectionMatrix[2][3] != 0.0 ? projectionMatrix[3][2] / (projectionMatrix[2][2] - 1.0) : 0.0;
    vW = max(clip.w, nearW);
  }
  vShade = shade * vW;
}
`;
  const vertex = `
in vec4 aColor;
in vec2 aUv;
in float aUnlit;
${vertexCommon}void main() {
  vec4 shade;
  vec4 clip;
  n64Vertex(position, normal, aColor, aUv, aUnlit, shade, vUv, clip);
  // A triangle with a flagged vertex is not drawn here (the fragment shader drops it): the clipped pass draws
  // what the microcode's clipper makes of it.
  vClipped = uN64Clip > 0.0 && n64Flagged(clip) ? 1.0 : 0.0;
  n64Out(shade, clip);
}
`;
  // The clipped pass: one vertex is a corner of the fan that the microcode's clipper makes of a triangle
  // (n64/clip.ts). It carries the triangle's three vertices and its own weights of them (aBary). The shade,
  // the texture coordinates and the position are those of the three vertices mixed with the weights, which is
  // what the microcode computes along each cut edge. render/n64clip.ts fills the attributes for each camera.
  // A WebGL program has 16 attribute slots and three.js declares three of its own, so the values are packed:
  // aP: the position of a vertex and its "unlit" flag; aN: its normal and the corner's weight of it.
  const vertexClipped = `
in vec4 aP0;
in vec4 aP1;
in vec4 aP2;
in vec4 aN0;
in vec4 aN1;
in vec4 aN2;
in vec4 aC0;
in vec4 aC1;
in vec4 aC2;
in vec2 aUv0;
in vec2 aUv1;
in vec2 aUv2;
${vertexCommon}void main() {
  vec4 s0, s1, s2, c0, c1, c2;
  vec2 t0, t1, t2;
  n64Vertex(aP0.xyz, aN0.xyz, aC0, aUv0, aP0.w, s0, t0, c0);
  n64Vertex(aP1.xyz, aN1.xyz, aC1, aUv1, aP1.w, s1, t1, c1);
  n64Vertex(aP2.xyz, aN2.xyz, aC2, aUv2, aP2.w, s2, t2, c2);
  vec3 k = vec3(aN0.w, aN1.w, aN2.w);
  // A cut corner keeps whole bytes of the mixed colour (ucode 0x145C-0x1460, 0x1660: VMUDM / VMADM, then SUV).
  vec4 shade = floor((s0 * k.x + s1 * k.y + s2 * k.z) * 255.0 + 0.002) / 255.0;
  vUv = t0 * k.x + t1 * k.y + t2 * k.z;
  vClipped = 0.0;
  // The same test as the plain shader makes, on the same numbers: exactly the triangles it drops are drawn here.
  if (uN64Clip > 0.0 && (n64Flagged(c0) || n64Flagged(c1) || n64Flagged(c2))) n64Out(shade, c0 * k.x + c1 * k.y + c2 * k.z);
  else n64Out(shade, vec4(2.0, 2.0, 2.0, 1.0));
}
`;

  // The first of two blender cycles always runs. The last one blends only with FORCE_BL (or on an
  // anti-aliased edge); otherwise it passes its P input through.
  const first = twoCycle ? blendExpr(l.blend[0]) : undefined;
  const lastCycle = twoCycle ? l.blend[1] : l.blend[0];
  const lastP = ['', '', 'uBlend.rgb', 'uFog.rgb'][lastCycle.p];
  const lastInShader = state.blend ? undefined : l.forceBl ? blendExpr(lastCycle) : lastP || undefined;
  // Alpha the framebuffer blend multiplies by: the blender's A input of the last cycle.
  const outAlpha = !state.blend ? '1.0' : lastCycle.a === 1 ? 'uFog.a' : lastCycle.a === 2 ? 'shade.a' : 'px.a';

  // LOD_FRACTION (G_TL_LOD). The RDP takes the level of detail from the change of s and t to the next pixel:
  // `lod` is that change in texels of the unshifted tile, 1 where one texel covers one pixel. uLodScale is the
  // number of render pixels per pixel of the picture (a supersampled render).
  // - G_TD_DETAIL: the tile G_TEXTURE names is a detail texture and the next tile the texture itself. Where the
  //   texture is magnified (lod < 1) the fraction is lod, not below the prim colour's minimum level: the detail
  //   texture fades in as the surface comes closer. From lod 1 on the texture alone shows (fraction 1).
  // - G_TD_CLAMP: a magnified texture shows its first tile (fraction 0); between lod 1 and 2 the fraction blends
  //   the first two mip levels. With two tiles the second one shows from lod 2 on.
  // - G_TD_SHARPEN: as G_TD_CLAMP, but a magnified texture is extrapolated away from the second level
  //   (fraction lod - 1, below 0). No model display list of the US ROM has this mode, so no capture checked it.
  // Checked against captures of the real RDP for G_TD_DETAIL and G_TD_CLAMP (tools/fidelity).
  //
  // The mip levels after the second (DlMaterial.mips: 1,237 materials of the US models have them, up to five
  // levels). The RDP takes the level from the whole part of log2(lod) and the fraction from the rest: TEXEL0 is
  // level l, TEXEL1 level l + 1, LOD_FRACTION lod / 2^l - 1. From the last level on ("distant") both texels are
  // the last level. With G_TD_DETAIL the pyramid starts on the second tile, and a magnified pixel has the detail
  // tile and level 0.
  // src: general RDP behaviour (texture LOD); the captures agree: every scene with such materials is closer
  // with the further levels (tools/fidelity/README.md, "Mip levels").
  const detail = h.textDetail === 2;
  const mipCount = h.textLod && tex0Image && tex1Image && (use.t0 || use.t1) ? (m.mips?.length ?? 0) : 0;
  // the last level of the pyramid, counted from its first tile (the second tile with G_TD_DETAIL)
  const lastLevel = detail ? mipCount : 1 + mipCount;
  const mipFns = mipCount
    ? m.mips!.slice(0, mipCount).map((t, i) => tileFunction(`tile${i + 2}`, t)).join('') +
      `uniform sampler2D ${Array.from({ length: mipCount }, (_, i) => `uTex${i + 2}`).join(', ')};
uniform ivec2 ${Array.from({ length: mipCount }, (_, i) => `uSize${i + 2}`).join(', ')};
int lodTile = 0;
bool lodDistant = false;
bool lodMagnified = true;
// The texel of tile i of the material (0: the tile G_TEXTURE names).
vec4 mipTexel(int i, vec2 st) {
  if (i <= 0) return tile0Sample(uTex0, uSize0, st);
  if (i == 1) return tile1Sample(uTex1, uSize1, st);
${Array.from({ length: mipCount - 1 }, (_, i) => `  if (i == ${i + 2}) return tile${i + 2}Sample(uTex${i + 2}, uSize${i + 2}, st);\n`).join('')}  return tile${mipCount + 1}Sample(uTex${mipCount + 1}, uSize${mipCount + 1}, st);
}
`
    : '';
  const fracOf = h.textDetail === 2 ? 'clamp(max(lod, uMinLevel), 0.0, 1.0)' : h.textDetail === 1 ? 'clamp(max(lod, uMinLevel) - 1.0, -1.0, 1.0)' : 'clamp(lod - 1.0, 0.0, 1.0)';
  const mipLodCode = `  {
    vec2 ddx = dFdx(vUv) * uLodScale;
    vec2 ddy = dFdy(vUv) * uLodScale;
    float lod = max(max(abs(ddx.x), abs(ddx.y)), max(abs(ddy.x), abs(ddy.y)));
    lodMagnified = lod < 1.0;
    lodDistant = lod >= ${f(2 ** lastLevel)};
    lodTile = lodMagnified ? 0 : min(int(floor(log2(lod))), ${lastLevel});
    // magnified: as without further levels; then the part of lod between two levels; 1 from the last level on
    lodFrac = lodMagnified ? ${fracOf} : lodDistant ? 1.0 : lod / exp2(float(lodTile)) - 1.0;
    if (uRdpMath > 0.5) lodFrac = clamp(floor(lodFrac * 256.0), -256.0, 255.0) / 255.0;
  }
`;
  const lodCode = !h.textLod
    ? ''
    : mipCount
      ? mipLodCode
      : `  {
    vec2 ddx = dFdx(vUv) * uLodScale;
    vec2 ddy = dFdy(vUv) * uLodScale;
    float lod = max(max(abs(ddx.x), abs(ddx.y)), max(abs(ddy.x), abs(ddy.y)));
    lodFrac = ${h.textDetail === 2 ? 'clamp(max(lod, uMinLevel), 0.0, 1.0)' : h.textDetail === 1 ? 'clamp(max(lod, uMinLevel) - 1.0, -1.0, 1.0)' : 'clamp(lod - 1.0, 0.0, 1.0)'};
    // The RDP's fraction has 8 bits: 255 of 256 is the most.
    if (uRdpMath > 0.5) lodFrac = clamp(floor(lodFrac * 256.0), -256.0, 255.0) / 255.0;
  }
`;

  // Which tiles TEXEL0 and TEXEL1 read.
  const sample0 = !mipCount
    ? 'tile0Sample(uTex0, uSize0, vUv)'
    : detail
      ? 'mipTexel(lodMagnified ? 0 : 1 + lodTile, vUv)'
      : 'mipTexel(lodTile, vUv)';
  const sample1 = !mipCount
    ? 'tile1Sample(uTex1, uSize1, vUv)'
    : detail
      ? 'mipTexel(lodMagnified ? 1 : lodDistant ? 1 + lodTile : 2 + lodTile, vUv)'
      : 'mipTexel(lodDistant ? lodTile : lodTile + 1, vUv)';

  const fragment = `
precision highp float;
precision highp int;
in vec4 vShade;
in float vW;
in vec2 vUv;
in float vClipped;
uniform vec4 uPrim;
uniform vec4 uEnv;
uniform vec4 uFog;
uniform vec4 uBlend;
uniform vec2 uLod;
uniform vec2 uK;
uniform vec3 uKeyCenter;
uniform vec3 uKeyScale;
uniform int uFilter;
uniform float uWire;
uniform sampler2D uTex0;
uniform sampler2D uTex1;
uniform ivec2 uSize0;
uniform ivec2 uSize1;
uniform float uLodScale;
uniform float uMinLevel;
uniform float uRdpMath;
out vec4 fragColor;
float lodFrac = 0.0;
// The combiner's input "1": the RDP's 0x100 on its scale of bytes.
float ONE = 1.0;
${tex0 || mipCount ? tileFunction('tile0', m.tiles[0]) : ''}${tex1 || mipCount ? tileFunction('tile1', m.tiles[1]) : ''}${mipFns}
float hash(vec2 p) {
  return fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.5453);
}
// P * A + M * (1 - A) as the RDP's blender computes it: A has 5 bits (a5, 0-31), B is 31 - a5, and the sum is
// (P * a5 + M * (B + 1)) / 32. So a pixel that fades to the fog colour by the fog alpha keeps 31/32 of itself
// even at alpha 255: every actor is that much darker than its combiner output. Checked against captures of the
// real RDP (tools/fidelity: the bias of the actor scenes, and the fog scene).
vec3 blendInv(vec3 p, float a, vec3 m) {
  float a5 = floor(a * 255.0 / 8.0 + 0.001);
  vec3 v = (p * a5 + m * (32.0 - a5)) / 32.0;
  // (the RDP shifts the sum right by 5: whole bytes, the fraction dropped)
  return uRdpMath > 0.5 ? floor(v * 255.0 + 0.002) / 255.0 : v;
}
vec3 blend2(vec3 p, float a, vec3 m, float b) {
  float d = a + b;
  return d > 0.0 ? (p * a + m * b) / d : p;
}
// One cycle of the colour combiner, (A - B) * C + D, as the RDP computes it: on bytes, with
// ((A - B) * C + D * 256 + 128) >> 8. The factor C counts 256ths, so a factor of 255 (a white shade colour, K5)
// is not 1: every multiplication takes 1/256 off. All inputs here are bytes / 255. Measured on frames of the real
// RDP (tools/fidelity/README.md, "The RDP's arithmetic"): with real-number arithmetic the picture was brighter
// than the game by 0.15 plus 1/256 of the value.
vec3 cc(vec3 a, vec3 b, vec3 c, vec3 d) {
  if (uRdpMath < 0.5) return (a - b) * c + d;
  return floor(((a - b) * c * 65025.0 + d * 65280.0 + 128.5) / 256.0) / 255.0;
}
float cc(float a, float b, float c, float d) {
  if (uRdpMath < 0.5) return (a - b) * c + d;
  return floor(((a - b) * c * 65025.0 + d * 65280.0 + 128.5) / 256.0) / 255.0;
}
vec4 cycle0(vec4 comb, vec4 t0, vec4 t1, vec4 shade, float noise) {
  return vec4(${g0.rgb}, ${g0.alpha});
}
vec4 cycle1(vec4 comb, vec4 t0, vec4 t1, vec4 shade, float noise) {
  return vec4(${g1.rgb}, ${g1.alpha});
}
void main() {
  if (vClipped > 0.0) discard;
  vec4 shade = vShade / vW;
  if (uRdpMath > 0.5) {
    ONE = 256.0 / 255.0;
    // The microcode gives the RDP each vertex colour plus one half, and the RDP uses the whole part of what it
    // steps to (the shade coefficients of the triangle commands: gfxrsp/rdp.ts reads x.5 at every vertex).
    shade = floor(shade * 255.0 + 0.5) / 255.0;
  }
  float noise = hash(gl_FragCoord.xy);
${lodCode}  vec4 tex0 = ${tex0 ? sample0 : 'vec4(1.0)'};
  vec4 tex1 = ${tex1 ? sample1 : twoCycle ? 'vec4(1.0)' : 'tex0'};
${twoCycle
  ? `  vec4 px = clamp(cycle0(vec4(0.0), tex0, tex1, shade, noise), 0.0, 1.0);
  px = clamp(cycle1(px, tex1, tex0, shade, noise), 0.0, 1.0);`
  : `  vec4 px = clamp(cycle1(vec4(0.0), tex0, tex0, shade, noise), 0.0, 1.0);`}
${test.mode === 'blend' ? '  if (uWire < 0.5 && px.a < uBlend.a) discard;\n' : ''}${test.mode === 'dither' ? '  if (uWire < 0.5 && px.a < noise) discard;\n' : ''}${test.mode === 'coverage' ? '  if (uWire < 0.5 && px.a < 0.125) discard;\n' : ''}${first ? `  px.rgb = ${first};\n` : ''}${lastInShader ? `  px.rgb = ${lastInShader};\n` : ''}  fragColor = vec4(px.rgb, uWire > 0.5 ? 1.0 : ${outAlpha});
}
`;

  const text = twoCycle
    ? [`cycle 1 rgb: ${e0.rgb}`, `cycle 1 alpha: ${e0.alpha}`, `cycle 2 rgb: ${e1.rgb}`, `cycle 2 alpha: ${e1.alpha}`]
    : [`rgb: ${e1.rgb}`, `alpha: ${e1.alpha}`];
  return { vertex, vertexClipped, fragment, state, usesTexel0: tex0 || mipCount > 0, usesTexel1: tex1 || mipCount > 0, mipTextures: mipCount, twoCycle, text };
}
