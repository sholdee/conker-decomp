// The graphics binary interface of Conker's microcode: F3DEX2 command numbering (PR/gbi.h with
// F3DEX_GBI_2) plus Rare's changes. docs/formats/displaylist.md lists every difference and its evidence.
//
// src: include/2.0L/PR/gbi.h (the stock commands)
// src: src/game/Debug/DlCheck/dlcheck.c:gDlCmdHandlers (the full opcode table the game itself checks
//      display lists against: stock F3DEX2 plus 0x10-0x1F)

export const G = {
  NOOP: 0x00,
  VTX: 0x01,
  MODIFYVTX: 0x02,
  CULLDL: 0x03,
  BRANCH_Z: 0x04,
  TRI1: 0x05,
  TRI2: 0x06,
  QUAD: 0x07,
  LINE3D: 0x08,
  /** Rare: 0x10-0x1F draw four triangles with 5-bit vertex indices (debug_cmdTri4). */
  TRI4_FIRST: 0x10,
  TRI4_LAST: 0x1f,
  SPECIAL_3: 0xd3,
  SPECIAL_2: 0xd4,
  SPECIAL_1: 0xd5,
  DMA_IO: 0xd6,
  TEXTURE: 0xd7,
  POPMTX: 0xd8,
  GEOMETRYMODE: 0xd9,
  MTX: 0xda,
  MOVEWORD: 0xdb,
  MOVEMEM: 0xdc,
  LOAD_UCODE: 0xdd,
  DL: 0xde,
  ENDDL: 0xdf,
  SPNOOP: 0xe0,
  RDPHALF_1: 0xe1,
  SETOTHERMODE_L: 0xe2,
  SETOTHERMODE_H: 0xe3,
  TEXRECT: 0xe4,
  TEXRECTFLIP: 0xe5,
  RDPLOADSYNC: 0xe6,
  RDPPIPESYNC: 0xe7,
  RDPTILESYNC: 0xe8,
  RDPFULLSYNC: 0xe9,
  SETKEYGB: 0xea,
  SETKEYR: 0xeb,
  SETCONVERT: 0xec,
  SETSCISSOR: 0xed,
  SETPRIMDEPTH: 0xee,
  RDPSETOTHERMODE: 0xef,
  LOADTLUT: 0xf0,
  RDPHALF_2: 0xf1,
  SETTILESIZE: 0xf2,
  LOADBLOCK: 0xf3,
  LOADTILE: 0xf4,
  SETTILE: 0xf5,
  FILLRECT: 0xf6,
  SETFILLCOLOR: 0xf7,
  SETFOGCOLOR: 0xf8,
  SETBLENDCOLOR: 0xf9,
  SETPRIMCOLOR: 0xfa,
  SETENVCOLOR: 0xfb,
  SETCOMBINE: 0xfc,
  SETTIMG: 0xfd,
  SETZIMG: 0xfe,
  SETCIMG: 0xff,
} as const;

const NAMES: Record<number, string> = {};
for (const [k, v] of Object.entries(G)) if (!k.startsWith('TRI4')) NAMES[v] = 'G_' + k;
for (let i = G.TRI4_FIRST; i <= G.TRI4_LAST; i++) NAMES[i] = 'G_TRI4';

/** 'G_VTX', 'G_TRI4', ... or 'op 0x2A' for a byte that is no command of this microcode. */
export const opName = (op: number): string => NAMES[op] ?? `op 0x${op.toString(16).toUpperCase().padStart(2, '0')}`;
export const isKnownOp = (op: number): boolean => op in NAMES;

/** Geometry mode bits (F3DEX2 values). */
export const GM = {
  ZBUFFER: 0x000001,
  SHADE: 0x000004,
  CULL_FRONT: 0x000200,
  CULL_BACK: 0x000400,
  FOG: 0x010000,
  LIGHTING: 0x020000,
  TEXTURE_GEN: 0x040000,
  TEXTURE_GEN_LINEAR: 0x080000,
  LOD: 0x100000,
  SHADING_SMOOTH: 0x200000,
  /**
   * Rare: not a stock F3DEX2 bit. The game sets it with G_LIGHTING for actors whose light mode is 8
   * and clears it for light mode 0xC (actor_emitModel); see displaylist.md.
   */
  RARE_400000: 0x400000,
  CLIPPING: 0x800000,
} as const;

/** G_MOVEWORD indices. */
export const MW = {
  MATRIX: 0x00,
  NUMLIGHT: 0x02,
  CLIP: 0x04,
  SEGMENT: 0x06,
  FOG: 0x08,
  LIGHTCOL: 0x0a,
  FORCEMTX: 0x0c,
  PERSPNORM: 0x0e,
  /** Rare: the light-space scale matrix. src: src/game/Lighting/PointLight/pointlight.c:light_beginView */
  LIGHTSCALE: 0x10,
} as const;

/** G_MOVEMEM indices. */
export const MV = {
  VIEWPORT: 8,
  LIGHT: 10,
  POINT: 12,
  /**
   * Stock F3DEX2: G_MV_MATRIX. In this microcode the model display lists use it to set the address of
   * the vertex normals of the next G_VTX loads (2 bytes per vertex); the game's relocators still call
   * it G_MV_MATRIX. src: src/game/Model/ModelLoad/modelload.c:model_relocateDisplayList
   */
  NORMALS: 14,
} as const;

export const G_MTX_PUSH = 1;
export const G_MTX_LOAD = 2;
export const G_MTX_PROJECTION = 4;

/** Image formats and texel sizes (G_IM_FMT_*, G_IM_SIZ_*). */
export const FMT = { RGBA: 0, YUV: 1, CI: 2, IA: 3, I: 4 } as const;
export const SIZ = { B4: 0, B8: 1, B16: 2, B32: 3 } as const;
export const FMT_NAMES = ['RGBA', 'YUV', 'CI', 'IA', 'I', 'fmt5', 'fmt6', 'fmt7'];
export const SIZ_BITS = [4, 8, 16, 32];

// ---- other mode -----------------------------------------------------------------------------------

/** Fields of the high other-mode word (G_SETOTHERMODE_H shifts). */
export interface OtherModeH {
  alphaDither: number;
  rgbDither: number;
  combKey: boolean;
  textConv: number;
  /** 0 point, 2 bilinear (the N64's 3-point filter), 3 average. */
  textFilt: number;
  /** 0 none, 2 RGBA16 palette, 3 IA16 palette. */
  textLut: number;
  textLod: boolean;
  textDetail: number;
  textPersp: boolean;
  /** 0 one cycle, 1 two cycles, 2 copy, 3 fill. */
  cycleType: number;
  pipeline: number;
}

export function decodeOtherModeH(h: number): OtherModeH {
  return {
    alphaDither: (h >>> 4) & 3,
    rgbDither: (h >>> 6) & 3,
    combKey: ((h >>> 8) & 1) === 1,
    textConv: (h >>> 9) & 7,
    textFilt: (h >>> 12) & 3,
    textLut: (h >>> 14) & 3,
    textLod: ((h >>> 16) & 1) === 1,
    textDetail: (h >>> 17) & 3,
    textPersp: ((h >>> 19) & 1) === 1,
    cycleType: (h >>> 20) & 3,
    pipeline: (h >>> 23) & 1,
  };
}

/** Fields of the low other-mode word: alpha compare, depth source and the render mode (blender). */
export interface OtherModeL {
  /** 0 none, 1 threshold (blend colour alpha), 3 dither. */
  alphaCompare: number;
  zSrcPrim: boolean;
  aaEn: boolean;
  zCmp: boolean;
  zUpd: boolean;
  imRd: boolean;
  clrOnCvg: boolean;
  /** 0 clamp, 1 wrap, 2 full, 3 save. */
  cvgDst: number;
  /** 0 opaque, 1 interpenetrating, 2 translucent, 3 decal. */
  zMode: number;
  cvgXAlpha: boolean;
  alphaCvgSel: boolean;
  forceBl: boolean;
  /** Blender inputs per cycle: (P * A + M * B) / (A + B). */
  blend: [BlendCycle, BlendCycle];
}

export interface BlendCycle {
  /** 0 pixel (combiner output; cycle 2: the first cycle's result), 1 memory, 2 blend colour, 3 fog colour. */
  p: number;
  /** 0 pixel alpha, 1 fog alpha, 2 shade alpha, 3 zero. */
  a: number;
  m: number;
  /** 0 one minus A, 1 memory coverage, 2 one, 3 zero. */
  b: number;
}

export function decodeOtherModeL(l: number): OtherModeL {
  const cyc = (i: number): BlendCycle => ({
    p: (l >>> (30 - i * 2)) & 3,
    a: (l >>> (26 - i * 2)) & 3,
    m: (l >>> (22 - i * 2)) & 3,
    b: (l >>> (18 - i * 2)) & 3,
  });
  return {
    alphaCompare: l & 3,
    zSrcPrim: ((l >>> 2) & 1) === 1,
    aaEn: ((l >>> 3) & 1) === 1,
    zCmp: ((l >>> 4) & 1) === 1,
    zUpd: ((l >>> 5) & 1) === 1,
    imRd: ((l >>> 6) & 1) === 1,
    clrOnCvg: ((l >>> 7) & 1) === 1,
    cvgDst: (l >>> 8) & 3,
    zMode: (l >>> 10) & 3,
    cvgXAlpha: ((l >>> 12) & 1) === 1,
    alphaCvgSel: ((l >>> 13) & 1) === 1,
    forceBl: ((l >>> 14) & 1) === 1,
    blend: [cyc(0), cyc(1)],
  };
}

// ---- colour combiner ------------------------------------------------------------------------------

/** One cycle of the colour combiner: (a - b) * c + d, for RGB and for alpha. Values are mux selectors. */
export interface CombineCycle {
  a: number;
  b: number;
  c: number;
  d: number;
  aa: number;
  ab: number;
  ac: number;
  ad: number;
}

/** Decodes G_SETCOMBINE (gDPSetCombineLERP packing). `w0` is the low 24 bits of the first word. */
export function decodeCombine(w0: number, w1: number): [CombineCycle, CombineCycle] {
  return [
    {
      a: (w0 >>> 20) & 0xf,
      c: (w0 >>> 15) & 0x1f,
      aa: (w0 >>> 12) & 7,
      ac: (w0 >>> 9) & 7,
      b: (w1 >>> 28) & 0xf,
      d: (w1 >>> 15) & 7,
      ab: (w1 >>> 12) & 7,
      ad: (w1 >>> 9) & 7,
    },
    {
      a: (w0 >>> 5) & 0xf,
      c: w0 & 0x1f,
      aa: (w1 >>> 21) & 7,
      ac: (w1 >>> 18) & 7,
      b: (w1 >>> 24) & 0xf,
      d: (w1 >>> 6) & 7,
      ab: (w1 >>> 3) & 7,
      ad: w1 & 7,
    },
  ];
}

const CC_A = ['COMBINED', 'TEXEL0', 'TEXEL1', 'PRIMITIVE', 'SHADE', 'ENVIRONMENT', '1', 'NOISE'];
const CC_B = ['COMBINED', 'TEXEL0', 'TEXEL1', 'PRIMITIVE', 'SHADE', 'ENVIRONMENT', 'CENTER', 'K4'];
const CC_C = [
  'COMBINED', 'TEXEL0', 'TEXEL1', 'PRIMITIVE', 'SHADE', 'ENVIRONMENT', 'SCALE', 'COMBINED_ALPHA',
  'TEXEL0_ALPHA', 'TEXEL1_ALPHA', 'PRIMITIVE_ALPHA', 'SHADE_ALPHA', 'ENV_ALPHA', 'LOD_FRACTION', 'PRIM_LOD_FRAC', 'K5',
];
const CC_D = ['COMBINED', 'TEXEL0', 'TEXEL1', 'PRIMITIVE', 'SHADE', 'ENVIRONMENT', '1', '0'];
const AC_ABD = ['COMBINED', 'TEXEL0', 'TEXEL1', 'PRIMITIVE', 'SHADE', 'ENVIRONMENT', '1', '0'];
const AC_C = ['LOD_FRACTION', 'TEXEL0', 'TEXEL1', 'PRIMITIVE', 'SHADE', 'ENVIRONMENT', 'PRIM_LOD_FRAC', '0'];

/** '(TEXEL0 - 0) * SHADE + 0' style text for one cycle, as gDPSetCombineLERP names its inputs. */
export function combineText(c: CombineCycle): { rgb: string; alpha: string } {
  const pick = (t: string[], i: number) => t[i] ?? '0';
  return {
    rgb: `(${pick(CC_A, c.a)} - ${pick(CC_B, c.b)}) * ${pick(CC_C, c.c)} + ${pick(CC_D, c.d)}`,
    alpha: `(${AC_ABD[c.aa]} - ${AC_ABD[c.ab]}) * ${AC_C[c.ac]} + ${AC_ABD[c.ad]}`,
  };
}
