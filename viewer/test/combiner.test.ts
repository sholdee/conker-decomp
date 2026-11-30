// Unit tests for the combiner-to-shader generator and the display-list interpreter (no ROM needed).

import { describe, expect, it } from 'vitest';
import { alphaTest, buildShader, combineExpr, renderState, texelUse, tileFunction } from '../src/n64/combiner.ts';
import { DlInterpreter, type DlMaterial, type DlTile } from '../src/n64/dl.ts';
import { GM, combineText, decodeCombine, decodeOtherModeH, decodeOtherModeL } from '../src/n64/gbi.ts';
import { romTextureProvider } from '../src/n64/texprovider.ts';

/** gDPSetCombineLERP packing (PR/gbi.h), for building test inputs. */
function pack(c0: number[], a0: number[], c1: number[], a1: number[]): { w0: number; w1: number } {
  const w0 = ((c0[0] & 15) << 20) | ((c0[2] & 31) << 15) | ((a0[0] & 7) << 12) | ((a0[2] & 7) << 9) | ((c1[0] & 15) << 5) | (c1[2] & 31);
  const w1 =
    (((c0[1] & 15) << 28) | ((c1[1] & 15) << 24) | ((a1[0] & 7) << 21) | ((a1[2] & 7) << 18) | ((c0[3] & 7) << 15) | ((a0[1] & 7) << 12) | ((a0[3] & 7) << 9) | ((c1[3] & 7) << 6) | ((a1[1] & 7) << 3) | (a1[3] & 7)) >>> 0;
  return { w0, w1 };
}

const TILE: DlTile = { fmt: 0, siz: 2, line: 8, tmem: 0, palette: 0, cmS: 0, cmT: 0, maskS: 5, maskT: 5, shiftS: 0, shiftT: 0, uls: 0, ult: 0, lrs: 124, lrt: 124, image: 0 };

function material(over: Partial<DlMaterial> = {}): DlMaterial {
  const zero = { r: 0, g: 0, b: 0, a: 0 };
  return {
    combine: pack([1, 15, 4, 7], [1, 7, 4, 7], [1, 15, 4, 7], [1, 7, 4, 7]), // G_CC_MODULATERGBA twice
    otherModeH: 0x082c3f, // one cycle
    otherModeL: 0x00552078, // G_RM_AA_ZB_OPA_SURF, G_RM_AA_ZB_OPA_SURF2
    renderMode: -1,
    geometryMode: GM.ZBUFFER | GM.SHADE | GM.CULL_BACK,
    ucode: 0,
    prim: zero,
    primLodFrac: 0,
    primMinLevel: 0,
    env: zero,
    fog: zero,
    blend: zero,
    k4: 0,
    k5: 0,
    texture: { on: true, tile: 0, level: 0, scaleS: 0xffff, scaleT: 0xffff },
    tiles: [TILE, { ...TILE, image: -1 }],
    ...over,
  };
}

describe('combiner', () => {
  it('decodes G_SETCOMBINE and names the inputs', () => {
    const { w0, w1 } = pack([1, 7, 4, 7], [1, 7, 4, 7], [0, 5, 3, 3], [0, 7, 5, 7]);
    const [c0, c1] = decodeCombine(w0, w1);
    expect(c0).toEqual({ a: 1, b: 7, c: 4, d: 7, aa: 1, ab: 7, ac: 4, ad: 7 });
    expect(c1).toEqual({ a: 0, b: 5, c: 3, d: 3, aa: 0, ab: 7, ac: 5, ad: 7 });
    expect(combineText(c0)).toEqual({ rgb: '(TEXEL0 - K4) * SHADE + 0', alpha: '(TEXEL0 - 0) * SHADE + 0' });
    expect(combineText(c1).rgb).toBe('(COMBINED - ENVIRONMENT) * PRIMITIVE + PRIMITIVE');
  });

  it('decodes a combine mode found in the ROM (Conker, first material)', () => {
    // FCFFFE8F F517F8FF: cycle 2 is (SHADE - ENVIRONMENT) * ... see models.test snapshot for the mesh.
    const [c0, c1] = decodeCombine(0xfffe8f, 0xf517f8ff);
    expect(combineText(c0).alpha).toBe('(0 - 0) * 0 + SHADE');
    expect(combineText(c1).rgb.startsWith('(SHADE - ENVIRONMENT)')).toBe(true);
  });

  it('writes one GLSL expression per cycle, with every selector covered', () => {
    expect(combineExpr({ a: 1, b: 5, c: 4, d: 3, aa: 1, ab: 7, ac: 5, ad: 7 })).toEqual({
      rgb: '(t0.rgb - uEnv.rgb) * shade.rgb + uPrim.rgb',
      alpha: '(t0.a - 0.0) * uEnv.a + 0.0',
    });
    // Out-of-range selectors read as zero.
    expect(combineExpr({ a: 15, b: 15, c: 31, d: 7, aa: 7, ab: 7, ac: 7, ad: 7 }).rgb).toBe('(vec3(0.0) - vec3(0.0)) * vec3(0.0) + vec3(0.0)');
    for (let a = 0; a < 16; a++)
      for (let c = 0; c < 32; c++) {
        const e = combineExpr({ a, b: a, c, d: a & 7, aa: a & 7, ab: a & 7, ac: c & 7, ad: a & 7 });
        expect(e.rgb + e.alpha).not.toMatch(/undefined/);
      }
    // Special inputs.
    expect(combineExpr({ a: 7, b: 7, c: 13, d: 6, aa: 6, ab: 0, ac: 0, ad: 6 })).toEqual({
      rgb: '(vec3(noise) - vec3(uK.x)) * vec3(lodFrac) + vec3(1.0)',
      alpha: '(1.0 - comb.a) * lodFrac + 1.0',
    });
  });

  it('follows the cycle rules for texel use', () => {
    const t0only = pack([1, 7, 4, 7], [1, 7, 4, 7], [0, 7, 3, 7], [0, 7, 3, 7]);
    // One cycle: only the second cycle's settings count; it reads no texel here.
    expect(texelUse(t0only.w0, t0only.w1, false)).toEqual({ t0: false, t1: false });
    expect(texelUse(t0only.w0, t0only.w1, true)).toEqual({ t0: true, t1: false });
    // TEXEL0 in the second cycle of two-cycle mode is the second texture.
    const second = pack([4, 7, 4, 7], [4, 7, 4, 7], [1, 7, 0, 7], [0, 7, 3, 7]);
    expect(texelUse(second.w0, second.w1, true)).toEqual({ t0: false, t1: true });
    // TEXEL1_ALPHA as a multiplier counts as a use of the second texture.
    const alpha = pack([4, 7, 9, 7], [4, 7, 4, 7], [0, 7, 3, 7], [0, 7, 3, 7]);
    expect(texelUse(alpha.w0, alpha.w1, true)).toEqual({ t0: false, t1: true });
  });

  it('builds one-cycle and two-cycle shaders', () => {
    const one = buildShader(material());
    expect(one.twoCycle).toBe(false);
    expect(one.usesTexel0).toBe(true);
    expect(one.fragment).toContain('vec4 px = clamp(cycle1(vec4(0.0), tex0, tex0, shade, noise), 0.0, 1.0);');
    expect(one.fragment).toContain('tile0Sample(uTex0, uSize0, vUv)');
    expect(one.text).toEqual(['rgb: (t0.rgb - vec3(0.0)) * shade.rgb + vec3(0.0)', 'alpha: (t0.a - 0.0) * shade.a + 0.0']);

    const two = buildShader(material({ otherModeH: 0x182c3f, otherModeL: 0x04d12078 }));
    expect(two.twoCycle).toBe(true);
    // The second cycle sees the texels swapped.
    expect(two.fragment).toContain('px = clamp(cycle1(px, tex1, tex0, shade, noise), 0.0, 1.0);');
    // First blender cycle of the actor render modes: pixel * fog alpha + fog colour * (1 - fog alpha).
    expect(two.fragment).toContain('px.rgb = blendInv(px.rgb, uFog.a, uFog.rgb);');
    expect(two.state.blend).toBeUndefined();
  });

  it('adds lighting, texture generation and fog to the vertex shader only when asked', () => {
    const plain = buildShader(material());
    expect(plain.vertex).not.toContain('litShade');
    expect(plain.vertex).not.toContain('texgenSt');
    const lit = buildShader(material({ geometryMode: GM.LIGHTING | GM.TEXTURE_GEN | GM.FOG, texture: { on: true, tile: 0, level: 0, scaleS: 0x0800, scaleT: 0x0800 } }));
    // A vertex with the unlit flag keeps its colour. The lit colour is kept as bytes, as the microcode keeps it.
    expect(lit.vertex).toContain('vec3 lit = litShade(colour.rgb, wn, wp);');
    expect(lit.vertex).toContain('if (uRdpMath > 0.5) lit = floor(lit * 255.0 + 0.002) / 255.0;');
    expect(lit.vertex).toContain('if (unlit < 0.5) shade.rgb = mix(shade.rgb, lit, uLighting);');
    // The point lights: colour * min(1, radius * 2048 / distance squared) (uPointPos.w holds radius * 2048).
    expect(lit.vertex).toContain('min(1.0, uPointPos[i].w / max(dot(d, d), 1e-6))');
    // A scale of 0x0800 makes the generated coordinates span 32 texels.
    expect(lit.vertex).toContain('st = texgenSt(wn) * vec2(32.0, 32.0);');
    // G_FOG: the fog factor from clip z / w and the G_MW_FOG multiplier and offset.
    expect(lit.vertex).toContain('uFogParams.x + uFogParams.y');
    expect(plain.vertex).not.toContain('shade.a =');
    // The shade colour is not perspective-corrected: it goes out times w and is divided by w per pixel.
    expect(plain.vertex).toContain('vShade = shade * vW;');
    expect(plain.fragment).toContain('vec4 shade = vShade / vW;');
  });

  it('lights by the rules of the microcode that draws the material', () => {
    const tex = { on: true, tile: 0, level: 0, scaleS: 0x0800, scaleT: 0x0800 };
    const main = buildShader(material({ geometryMode: GM.LIGHTING, ucode: 0 })).vertex;
    // The main microcode: colour * (ambient + directional + point lights); no N.L on the point lights
    // without geometry mode bit 0x400000.
    expect(main).toContain('float nl = nDotL(n, quantise(uLightDir * mat3(viewMatrix)));');
    expect(main).toContain('return colour * min(vec3(1.0), uAmbient + added) * (255.0 / 256.0);');
    expect(main).not.toContain('strength *=');
    expect(buildShader(material({ geometryMode: GM.LIGHTING | GM.RARE_400000, ucode: 0 })).vertex).toContain('strength *= clamp(nDotL(n, quantise(uPointDir[i])), 0.0, 1.0);');
    // The level meshes' microcode has no normal: no directional light, and generated texture
    // coordinates come from the colour bytes.
    const bg = buildShader(material({ geometryMode: GM.LIGHTING | GM.TEXTURE_GEN | GM.RARE_400000, ucode: 4, texture: tex })).vertex;
    expect(bg).not.toContain('uLightColor * nl');
    expect(bg).not.toContain('strength *=');
    expect(bg).toContain('st = texgenSt(colourNormal(colour.rgb))');
    // The "BS" microcodes add the lights to colour * ambient: the main one only with the bit clear.
    const additive = 'return min(vec3(1.0), colour * uAmbient * (255.0 / 256.0) + added);';
    expect(buildShader(material({ geometryMode: GM.LIGHTING, ucode: 1 })).vertex).toContain(additive);
    expect(buildShader(material({ geometryMode: GM.LIGHTING | GM.RARE_400000, ucode: 1 })).vertex).not.toContain(additive);
    expect(buildShader(material({ geometryMode: GM.LIGHTING | GM.RARE_400000, ucode: 5 })).vertex).toContain(additive);
  });

  it('computes the combiner, the filter and the blender on bytes, as the RDP does', () => {
    const one = buildShader(material());
    // (A - B) * C + D with the factor in 256ths, rounded: ((A - B) * C + D * 256 + 128) >> 8 on bytes.
    expect(one.fragment).toContain('return floor(((a - b) * c * 65025.0 + d * 65280.0 + 128.5) / 256.0) / 255.0;');
    expect(one.fragment).toContain('return vec4(cc(t0.rgb, vec3(0.0), shade.rgb, vec3(0.0)), cc(t0.a, 0.0, shade.a, 0.0));');
    // The shade colour of a pixel is a whole byte; the three-point filter has 5 bits of each fraction.
    expect(one.fragment).toContain('shade = floor(shade * 255.0 + 0.5) / 255.0;');
    expect(one.fragment).toContain('vec2 f5 = floor(fr * 32.0);');
    // The input "1" is the RDP's 0x100.
    const ones = buildShader(material({ combine: { w0: (6 << 20) | (31 << 15), w1: (6 << 28) | (15 << 24) | (7 << 6) | 1 } }));
    expect(ones.fragment).toContain('vec3(ONE)');
    // uRdpMath 0 gives the arithmetic with real numbers, for comparison.
    expect(one.fragment).toContain('if (uRdpMath < 0.5) return (a - b) * c + d;');
  });

  it('has a second vertex shader for the corners of clipped triangles, and drops flagged triangles in the first', () => {
    const s = buildShader(material({ geometryMode: GM.LIGHTING, ucode: 4 }));
    // The plain shader marks a vertex that sends its triangles to the microcode's clipper; the fragment shader drops them.
    expect(s.vertex).toContain('vClipped = uN64Clip > 0.0 && n64Flagged(clip) ? 1.0 : 0.0;');
    expect(s.vertex).toContain('return c.z >= c.w || max(abs(c.x), abs(c.y)) >= uN64Clip * c.w;');
    expect(s.fragment).toContain('if (vClipped > 0.0) discard;');
    // The clipped pass lights the triangle's three vertices and mixes them with the corner's weights.
    expect(s.vertexClipped).toContain('n64Vertex(aP0.xyz, aN0.xyz, aC0, aUv0, aP0.w, s0, t0, c0);');
    expect(s.vertexClipped).toContain('vec3 k = vec3(aN0.w, aN1.w, aN2.w);');
    expect(s.vertexClipped).toContain('if (uN64Clip > 0.0 && (n64Flagged(c0) || n64Flagged(c1) || n64Flagged(c2))) n64Out(shade, c0 * k.x + c1 * k.y + c2 * k.z);');
    // No near plane: a vertex nearer than the near plane keeps the depth of the plane.
    expect(s.vertex).toContain('gl_Position.z = max(clip.z, -clip.w);');
    // 12 attributes of its own, so that the program stays within 16 with the three three.js declares.
    expect((s.vertexClipped.match(/^in /gm) ?? []).length).toBe(12);
  });

  it('samples the mip levels after the second by the level of detail', () => {
    const lod = { otherModeH: 0x192c3f, otherModeL: 0x04d12078, texture: { on: true, tile: 0, level: 3, scaleS: 0xffff, scaleT: 0xffff } };
    // Two-cycle, (TEXEL1 - TEXEL0) * LOD_FRACTION + TEXEL0, then modulate.
    const combine = pack([2, 1, 13, 1], [7, 7, 7, 1], [0, 15, 4, 7], [7, 7, 7, 0]);
    const mips = [{ ...TILE, shiftS: 2, shiftT: 2, image: 2 }, { ...TILE, shiftS: 3, shiftT: 3, image: 3 }];
    const s = buildShader(material({ ...lod, combine, tiles: [TILE, { ...TILE, shiftS: 1, shiftT: 1, image: 1 }], mips }));
    expect(s.mipTextures).toBe(2);
    // The level is the whole part of log2(lod), up to the last one (3); the fraction is the rest.
    expect(s.fragment).toContain('lodTile = lodMagnified ? 0 : min(int(floor(log2(lod))), 3);');
    expect(s.fragment).toContain('lodDistant = lod >= 8.0;');
    expect(s.fragment).toContain('lodFrac = lodMagnified ? clamp(lod - 1.0, 0.0, 1.0) : lodDistant ? 1.0 : lod / exp2(float(lodTile)) - 1.0;');
    // TEXEL0 is that level, TEXEL1 the next (the same from the last level on).
    expect(s.fragment).toContain('vec4 tex0 = mipTexel(lodTile, vUv);');
    expect(s.fragment).toContain('vec4 tex1 = mipTexel(lodDistant ? lodTile : lodTile + 1, vUv);');
    expect(s.fragment).toContain('if (i == 2) return tile2Sample(uTex2, uSize2, st);');
    expect(s.fragment).toContain('return tile3Sample(uTex3, uSize3, st);');
    // G_TD_DETAIL: the first tile is the detail texture, the pyramid starts on the second.
    const d = buildShader(material({ ...lod, otherModeH: 0x192c3f | (2 << 17), combine, tiles: [TILE, { ...TILE, image: 1 }], mips }));
    expect(d.fragment).toContain('vec4 tex0 = mipTexel(lodMagnified ? 0 : 1 + lodTile, vUv);');
    expect(d.fragment).toContain('lodTile = lodMagnified ? 0 : min(int(floor(log2(lod))), 2);');
    // Without further levels the two tiles are sampled as before.
    const two = buildShader(material({ ...lod, combine, tiles: [TILE, { ...TILE, shiftS: 1, shiftT: 1, image: 1 }] }));
    expect(two.mipTextures).toBe(0);
    expect(two.fragment).toContain('vec4 tex0 = tile0Sample(uTex0, uSize0, vUv);');
  });

  it('leaves out a texel without a loaded image', () => {
    const s = buildShader(material({ tiles: [{ ...TILE, image: -1 }, { ...TILE, image: -1 }] }));
    expect(s.usesTexel0).toBe(false);
    expect(s.fragment).toContain('vec4 tex0 = vec4(1.0);');
  });
});

describe('blender and render state', () => {
  it('decodes the other modes', () => {
    const h = decodeOtherModeH(0x18ac3f);
    expect(h.cycleType).toBe(1);
    expect(h.textLut).toBe(2);
    expect(h.textFilt).toBe(2);
    expect(h.textPersp).toBe(true);
    expect(decodeOtherModeH(0x192c3f).textLod).toBe(true);
    const l = decodeOtherModeL(0x04d12078);
    expect(l.zCmp && l.zUpd && l.aaEn).toBe(true);
    expect(l.forceBl).toBe(false);
    expect(l.blend[0]).toEqual({ p: 0, a: 1, m: 3, b: 0 });
    expect(l.blend[1]).toEqual({ p: 0, a: 0, m: 1, b: 1 });
  });

  it('maps render modes to GL state', () => {
    // G_RM_AA_ZB_OPA_SURF (one cycle)
    expect(renderState(material())).toEqual({ blend: undefined, depthTest: true, depthWrite: true, decal: false, cull: 'back', layer: 0 });
    // G_RM_AA_ZB_XLU_SURF: blended, no depth write
    const xlu = renderState(material({ otherModeL: 0x005049d8 }));
    expect(xlu.blend).toEqual({ src: 'srcAlpha', dst: 'oneMinusSrcAlpha' });
    expect(xlu.depthWrite).toBe(false);
    expect(xlu.layer).toBe(2);
    // G_RM_AA_ZB_OPA_DECAL
    const dec = renderState(material({ otherModeL: 0x00552d58 }));
    expect(dec.decal).toBe(true);
    expect(dec.layer).toBe(1);
    // Two-cycle translucent actor mode (gModelXluRenderModes entry 0): the second cycle blends.
    expect(renderState(material({ otherModeH: 0x182c3f, otherModeL: 0x04d049d8 })).blend).toEqual({ src: 'srcAlpha', dst: 'oneMinusSrcAlpha' });
    // Culling
    expect(renderState(material({ geometryMode: GM.CULL_FRONT })).cull).toBe('front');
    expect(renderState(material({ geometryMode: GM.CULL_FRONT | GM.CULL_BACK })).cull).toBe('both');
    expect(renderState(material({ geometryMode: 0 })).cull).toBe('none');
  });

  it('picks the alpha test', () => {
    expect(alphaTest(material()).mode).toBe('none');
    // G_RM_AA_ZB_TEX_EDGE: coverage times alpha
    expect(alphaTest(material({ otherModeL: 0x00553078 })).mode).toBe('coverage');
    expect(alphaTest(material({ otherModeL: 0x00552078 | 1 })).mode).toBe('blend');
    expect(alphaTest(material({ otherModeL: 0x00552078 | 3 })).mode).toBe('dither');
    expect(buildShader(material({ otherModeL: 0x00553078 })).fragment).toContain('px.a < 0.125) discard;');
  });

  it('runs the last blender cycle only with FORCE_BL; without it the cycle passes P through', () => {
    // One cycle, no FORCE_BL, P = fog colour, M = pixel: the RDP writes the fog colour.
    const fogP = material({ otherModeL: (((3 << 30) | (0 << 26) | (0 << 22) | (0 << 18)) >>> 0) | 0x0030 });
    expect(buildShader(fogP).fragment).toContain('px.rgb = uFog.rgb;');
    // The same with FORCE_BL: the equation, in the shader (no frame buffer read).
    const forced = material({ otherModeL: (((3 << 30) | (0 << 26) | (0 << 22) | (0 << 18)) >>> 0) | 0x4030 });
    expect(buildShader(forced).fragment).toContain('px.rgb = blendInv(uFog.rgb, px.a, px.rgb);');
    // Opaque actor mode (gModelOpaRenderModes entry 0): first cycle fogs, last cycle passes the pixel.
    const opa = buildShader(material({ otherModeH: 0x182c3f, otherModeL: 0x04d12078 })).fragment;
    expect(opa).toContain('px.rgb = blendInv(px.rgb, uFog.a, uFog.rgb);');
    expect(opa.match(/px\.rgb = /g)).toHaveLength(1); // the first blender cycle only
  });
});

describe('tile addressing', () => {
  it('wraps with the mask', () => {
    const g = tileFunction('tile0', TILE);
    expect(g).toContain('s &= 31;');
    expect(g).not.toContain('clamp(s, 0,');
    expect(g).not.toContain('~s');
  });
  it('clamps before masking and mirrors on the mask bit', () => {
    const g = tileFunction('tile0', { ...TILE, cmS: 2, cmT: 1, uls: 2, ult: 2, lrs: 126, lrt: 254, maskT: 6 });
    expect(g).toContain('s = clamp(s, 0, 31);');
    expect(g).toContain('if (((t >> 6) & 1) != 0) t = ~t;');
    expect(g).toContain('t &= 63;');
    expect(g).toContain('- vec2(0.5, 0.5)');
  });
  it('clamps a tile without a mask and applies the shift', () => {
    const g = tileFunction('tile1', { ...TILE, maskS: 0, shiftS: 1, shiftT: 15 });
    expect(g).toContain('s = clamp(s, 0, 31);');
    expect(g).toContain('st * vec2(0.5, 2.0)');
  });
});

describe('display-list interpreter', () => {
  const words = (...w: number[]) => {
    const b = new Uint8Array(w.length * 4);
    const dv = new DataView(b.buffer);
    w.forEach((x, i) => dv.setUint32(i * 4, x >>> 0));
    return b;
  };
  const vtx = (x: number, y: number, z: number) => [((x & 0xffff) << 16) | (y & 0xffff), (z & 0xffff) << 16, 0, 0xffffffff];

  it('draws triangles, four-triangle commands and reports unknown commands', () => {
    // 4 vertices at offset 0, the display list at 0x40.
    const data = words(
      ...vtx(0, 0, 0), ...vtx(10, 0, 0), ...vtx(0, 10, 0), ...vtx(10, 10, 0),
      0x01004008, 0x01000000, // G_VTX: 4 vertices to slot 0, segment 1
      0x05000204, 0x00000000, // G_TRI1 0 1 2
      // Four triangles: (1 2 3) (0 1 2) (3 2 1) (0 0 0: degenerate)
      (0x10000000 | (3 << 10) | (2 << 5) | 1) >>> 0, ((1 << 25) | (2 << 20) | (3 << 15) | (0 << 10) | (1 << 5) | 2) >>> 0,
      0x2a000000, 0x00000000, // not a command
      0xdf000000, 0x00000000,
    );
    const it2 = new DlInterpreter({ segments: [{ kind: 'data', bytes: data, base: 0, label: 'file', track: true }, { kind: 'data', bytes: data, base: 0, label: 'file', track: true }] });
    it2.run(0x40, 7);
    const r = it2.finish();
    expect(r.vertexCount).toBe(4);
    expect(r.stats.triangles).toBe(4);
    expect(r.stats.degenerate).toBe(1);
    expect(r.stats.unknownOps).toEqual({ 'op 0x2A': 1 });
    expect(r.groups).toHaveLength(1);
    expect(r.groups[0].part).toBe(7);
    expect(Array.from(r.groups[0].indices)).toEqual([0, 1, 2, 1, 2, 3, 0, 1, 2, 3, 2, 1]);
    expect(Array.from(r.positions.slice(3, 6))).toEqual([10, 0, 0]);
    // Coverage: the vertices and the display list, nothing else.
    expect(r.ranges.file).toEqual([{ start: 0, end: 0x40 + 5 * 8 }]);
  });

  it('applies render mode tables, texture ids and runtime slots', () => {
    const data = words(
      ...vtx(0, 0, 0), ...vtx(10, 0, 0), ...vtx(0, 10, 0), ...vtx(0, 0, 0),
      0xde000000, 0x08000040, // call render mode table entry 4
      0xd7000002, 0xffffffff, // texture on
      0xfd100000, 0x00000123, // texture id 0x123
      0xf5100000, 0x07000000,
      0xf3000000, 0x073ff000, // load 1024 16-bit texels, dxt 0
      0xfd100000, 0x00400123, // its 256-colour palette
      0xf5000100, 0x06000000,
      0xf0000000, 0x063fc000,
      0xf5080800, 0x00098250, // tile 0: 8-bit, 4 words per row
      0xf2002002, 0x0007e0fe,
      0x01003006, 0x00000000,
      0x05000204, 0x00000000,
      0xfd100000, 0x06000000, // a runtime texture
      0xf3000000, 0x073ff000,
      0x05000204, 0x00000000,
      0xdf000000, 0x00000000,
    );
    const table = RENDER_TABLE;
    const it2 = new DlInterpreter({
      segments: [
        { kind: 'data', bytes: data, base: 0, label: 'file' },
        undefined, undefined, undefined, undefined, undefined,
        { kind: 'texture', slot: 'eye texture 0' },
        undefined,
        { kind: 'rendermodes', table, label: 'table' },
      ],
    });
    it2.run(0x40);
    const r = it2.finish();
    expect(r.materials).toHaveLength(2);
    expect(r.materials[0].renderMode).toBe(4);
    expect(r.materials[0].otherModeH).toBe(0x18ac3f);
    expect(r.images[0]).toMatchObject({ ref: { kind: 'pool', id: 0x123, offset: 0 }, width: 32, height: 64, siz: 1, oddRowSwap: true });
    expect(r.images[0].tlut).toEqual({ ref: { kind: 'pool', id: 0x123, offset: 0, palette: 256 }, count: 256, mode: 2 });
    expect(r.images[1].ref).toEqual({ kind: 'slot', id: 6, slot: 'eye texture 0', offset: 0 });
    expect(r.slots.find((s) => s.segment === 6)).toMatchObject({ name: 'eye texture 0', use: 'texture', resolved: false });
    expect(r.slots.find((s) => s.segment === 8)).toMatchObject({ use: 'display list', resolved: true });
  });
});

describe('display-list interpreter: state handling', () => {
  const words = (...w: number[]) => {
    const b = new Uint8Array(w.length * 4);
    const dv = new DataView(b.buffer);
    w.forEach((x, i) => dv.setUint32(i * 4, x >>> 0));
    return b;
  };
  const vtx = (x: number, y: number, z: number) => [((x & 0xffff) << 16) | (y & 0xffff), (z & 0xffff) << 16, 0, 0xffffffff];
  const mtx = (tx: number) => {
    // An N64 Mtx: integer parts of the 16 entries (row-major), then their fractions.
    const ints = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, tx, 0, 0, 1];
    const w: number[] = [];
    for (let i = 0; i < 16; i += 2) w.push(((ints[i] & 0xffff) << 16) | (ints[i + 1] & 0xffff));
    for (let i = 0; i < 8; i++) w.push(0);
    return w;
  };

  it('keeps vertices loaded under different matrices apart', () => {
    // Vertices at 0, a matrix at 0x30, the display list at 0x70: the same 3 vertices drawn without and
    // then with a translation loaded from the file.
    const data = words(
      ...vtx(0, 0, 0), ...vtx(10, 0, 0), ...vtx(0, 10, 0),
      ...mtx(100),
      0x01003006, 0x01000000,
      0x05000204, 0x00000000,
      0xda380003, 0x00000030, // G_MTX load, no push, from the file
      0x01003006, 0x01000000,
      0x05000204, 0x00000000,
      0xdf000000, 0x00000000,
    );
    const file = { kind: 'data' as const, bytes: data, base: 0, label: 'file' };
    const it2 = new DlInterpreter({ segments: [file, file] });
    it2.run(0x70);
    const r = it2.finish();
    expect(r.vertexCount).toBe(6);
    expect(Array.from(r.positions.slice(9, 12))).toEqual([100, 0, 0]);
  });

  it('returns from a render mode entry reached by a branch', () => {
    const data = words(
      ...vtx(0, 0, 0), ...vtx(10, 0, 0), ...vtx(0, 10, 0),
      0xde000000, 0x00000048, // call the list at 0x48
      0x05000204, 0x00000000, // drawn after the return
      0xdf000000, 0x00000000,
      0x01003006, 0x01000000, // 0x48: load the vertices
      0xde010000, 0x08000040, // branch to render mode entry 4: its G_ENDDL ends this list
      0x05000204, 0x00000000, // never reached
      0xdf000000, 0x00000000,
    );
    const file = { kind: 'data' as const, bytes: data, base: 0, label: 'file' };
    const it2 = new DlInterpreter({ segments: [file, file, undefined, undefined, undefined, undefined, undefined, undefined, { kind: 'rendermodes', table: RENDER_TABLE, label: 'table' }] });
    it2.run(0x30);
    const r = it2.finish();
    expect(r.stats.triangles).toBe(1);
    expect(r.stats.commandTriangles).toEqual({ 0: 1 });
    expect(r.materials[0].renderMode).toBe(4);
  });
});

describe('texture provider', () => {
  it('undoes the odd-row exchange: 32-bit words, and texel pairs for 32-bit texels', () => {
    // 4x2 RGBA32: row 1 is stored with texels (0 1) and (2 3) exchanged.
    const src = new Uint8Array(32);
    const put = (slot: number, v: number) => src.set([v, v, v, 255], slot * 4);
    [0, 1, 2, 3].forEach((x) => put(x, x));
    [12, 13, 10, 11].forEach((v, slot) => put(4 + slot, v));
    const img = { ref: { kind: 'pool' as const, id: 1, offset: 0 }, fmt: 0, siz: 3, width: 4, height: 2, palette: 0, oddRowSwap: true, load: 'block' as const };
    const out = romTextureProvider(() => src).decode(img)!;
    expect(Array.from({ length: 8 }, (_, i) => out.rgba[i * 4])).toEqual([0, 1, 2, 3, 10, 11, 12, 13]);
    // 16x2 I8: row 1 has its two 4-byte halves of each 8 bytes exchanged.
    const i8 = new Uint8Array(32);
    for (let x = 0; x < 16; x++) i8[x] = x;
    for (let x = 0; x < 16; x++) i8[16 + (x ^ 4)] = 100 + x;
    const g = romTextureProvider(() => i8).decode({ ...img, fmt: 4, siz: 1, width: 16 })!;
    expect(Array.from({ length: 16 }, (_, i) => g.rgba[(16 + i) * 4])).toEqual(Array.from({ length: 16 }, (_, i) => 100 + i));
  });
});

const RENDER_TABLE: [number, number][] = Array.from({ length: 24 }, (_, i) => [i >= 4 && i < 8 ? 0x18ac3f : 0x182c3f, 0x04d12078] as [number, number]);
