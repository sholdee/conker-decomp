// The effect objects of a ParticleWorld (runtime/particles/) on the three.js side, with the game's combiner, blender and
// colours: the sprite particles (each a texture rectangle facing the camera at its centre's depth), the quad sprites
// (four vertices in the world), the motion trails and the falling trails (ribbons that face the camera).
// docs/formats/runtime.md, "Particles".
//
// src: src/game/Particle/SpriteParticle/spriteparticle.c:particle_drawSpriteParticle (the rectangle, its size,
//      gDPSetPrimDepth, the flips, PARTICLE_LIT)
// src: src/game/Particle/QuadParticle/quadparticle.c:particle_setCombineMode, gEffectRenderModes, particle_drawQuadSprite,
//      particle_setQuadTexCoords
// src: src/game/Effects/Trail/MotionTrail/motiontrail.c:trail_drawMotionTrail
// src: src/game/Effects/Trail/FallingTrail/fallingtrail.c:trail_drawFallingTrail
// src: src/game/Particle/QuadParticle/quadparticle.c:particle_drawQuadParticle; steam.c:particle_buildSquashQuad
// src: src/game/Math/MathUtil/mathutil.c:math_pickPrimColour, math_pickEnvColour
// src: src/game/Effects/ObjectList/objectlist.c:effect_drawBillboard
// src: src/game/Particle/StyleParticle/styleparticle.c:particle_drawStyleParticle; spritedraw.c (sprite_drawWorld,
//      sprite_project, sprite_place)
// src: src/game/Beam/Tracer/tracer.c:beam_drawTracer, gTracerRenderSetupDl
// src: src/game/Sprite/ScreenSprite/screensprite.c:sprite_drawScreenSprite; mainloop.c:game_drawViewOverlays (group 4);
//      src/game/View/Views/views.c (the viewport: vscale (width + 10) / 2 pixels, vtrans the view's centre)
// src: src/game/Effects/ObjectList/objectlist.c:effect_drawObjectGroup, effect_getDrawGroupTypes;
//      src/game/Game/MainLoop/mainloop.c:game_drawMainPass (the draw order)

import * as THREE from 'three';
import { COMBINE_MODES, EFFECT_ANIM_TEXTURES, EFFECT_RENDER_MODES } from '../gen/particles.ts';
import { combineExpr, renderState, type BlendFactor } from '../n64/combiner.ts';
import { decodeCombine, decodeOtherModeH } from '../n64/gbi.ts';
import type { DlMaterial } from '../n64/dl.ts';
import type { EffectTextureEntry } from '../formats/effecttextures/index.ts';
import type { ParticleWorld } from '../runtime/particles/world.ts';
import type { Billboard, EffectObject, FallingTrail, FlashData, LevelStream, StreamParticle, MotionTrail, QuadParticle, QuadSprite, ScreenSprite, SpriteParticle, StyleParticle, TimedEffect, Tracer, Vec3 } from '../runtime/particles/objects.ts';
import { SCREEN_SPRITE } from '../runtime/particles/screensprite.ts';
import { isScreenFlash } from '../runtime/particles/coloremitter.ts';
import { STREAM_FLAG, STREAM_TEXTURES } from '../runtime/particles/stream.ts';
import { DRIP, dripQuad } from '../runtime/particles/drips.ts';
import { tracerQuad } from '../runtime/particles/tracer.ts';
import { BILLBOARD } from '../runtime/particles/billboard.ts';
import { TRAIL_BURST } from '../runtime/particles/fallingtrail.ts';
import { PARTICLE, spriteEnvColor, spritePrimColor } from '../runtime/particles/sprite.ts';
import { QUAD_PARTICLE, SPRITE, quadTexCoords } from '../runtime/particles/quad.ts';
import { SQUASH, squashQuad } from '../runtime/particles/splash.ts';
import type { Image } from '../formats/texture/decode.ts';

/**
 * The one-player view (boot_initScreen: gScreenWidth 292, gScreenHeight 216; view_initLayouts and view_setupView give
 * layout 0 the whole screen): halfWidth 146 and halfHeight 108. The projection (sprite_project, math_projectToScreen,
 * the viewport's vscale of width + 10) puts a world length L at depth w at L * (halfWidth + 5) * cot(fovX / 2) / w pixels
 * across, and at L * (halfHeight + 5) * cot(fovY / 2) / w up. projScaleX is scaleX * dist * pixelTanX (view_widenFov,
 * view_setupView: dist = halfWidth * cot(frustumFovX / 2), pixelTanX = tan(60.6 / 2) / halfWidth), that is
 * tan(30.3 deg) / tan(fovX / 2) with scaleX 1 and perspScale 1; projScaleY is tan(25 deg) / tan(fovY / 2). So a size in
 * pixels times projScale / w is size * tan(30.3 deg) / (halfWidth + 5) world units across, whatever the shot's FOV.
 */
export const SCREEN_WIDTH = 292;
export const SCREEN_HEIGHT = 216;
/** World units per pixel of projScale / w, across and up: tan(fovX / 2) / (halfWidth + 5) of the default view. */
const WORLD_PER_PIXEL_X = Math.tan(((60.6 / 2) * Math.PI) / 180) / (SCREEN_WIDTH / 2 + 5);
const WORLD_PER_PIXEL_Y = Math.tan(((50 / 2) * Math.PI) / 180) / (SCREEN_HEIGHT / 2 + 5);

/**
 * World units per unit of ParticleDesc.size, across and up: particle_drawSpriteParticle makes a rectangle of half size
 * size * (1 / w) * projScaleX * 16.949 pixels (16.949 * tan(30.3 deg) / 151 across, 16.949 * tan(25 deg) / 113 up).
 */
export const SPRITE_WORLD_X = 16.94900131 * WORLD_PER_PIXEL_X;
export const SPRITE_WORLD_Y = 16.94900131 * WORLD_PER_PIXEL_Y;

/** math_projectToScreen draws nothing at a depth of 6000 or more. */
const FAR_LIMIT = 6000;

/**
 * World units per texel of a style particle at scale 1, across and up. sprite_place makes the rectangle
 * `tex.width * scaleX * gScreenScaleX * projScaleX / w` pixels wide (gScreenScaleX = 292 / 292 = 1), centred on the
 * projected point (sprite_project): `tex.width * scaleX * tan(30.3 deg) / 151` world units wide and
 * `tex.height * scaleY * tan(25 deg) / 113` high (gScreenScaleY = 216 / 216).
 */
export const STYLE_WORLD_X = WORLD_PER_PIXEL_X;
export const STYLE_WORLD_Y = WORLD_PER_PIXEL_Y;
/** sprite_drawWorld draws nothing at a depth of 4000 or more (sprite_project's maxW). */
const STYLE_FAR_LIMIT = 4000;

/**
 * particle_drawStyleParticle's combiner: (PRIMITIVE - ENVIRONMENT) * TEXEL0 + ENVIRONMENT, alpha PRIMITIVE * TEXEL0, in
 * both cycles; for a texture of format 5 two cycles, the alpha from TEXEL1 (the 4-bit tile), then COMBINED.
 */
export function styleCombine(twoCycle: boolean): { w0: number; w1: number } {
  // gCombineModes order: a, b, c, d of cycle 0 colour, cycle 0 alpha, cycle 1 colour, cycle 1 alpha (G_CCMUX / G_ACMUX)
  const one = [3, 5, 1, 5, 3, 7, 1, 7];
  return packCombine(twoCycle ? [3, 5, 1, 5, 3, 7, 2, 7, 15, 15, 31, 0, 7, 7, 7, 0] : [...one, ...one]);
}

/**
 * effect_drawBillboard's modes: with BILLBOARD_CUSTOM_MODE the combiner `unk4 >> 16` and render mode `unk4 & 0xFF` (two
 * cycles with BILLBOARD_2CYCLE); else for a texture not of format 5 combiner 0xD and render mode 3; for format 5 with
 * flag 0x10 combiner 0xD and render mode 0x12; else combiner 0xF and render mode 0x11 in two cycles. H: the cycle type,
 * bilerp, G_TC_FILT and the noise dithers; L: the render mode | G_ZS_PRIM.
 */
export function billboardModes(flags: number, fmt: number, unk4: number): { combiner: number; renderMode: number; h: number } {
  const h = (two: boolean) => ((two ? 0x100000 : 0) | 0x2000 | 0xc00 | 0x80 | 0x20) >>> 0;
  if (flags & BILLBOARD.CUSTOM_MODE) return { combiner: (unk4 >>> 16) & 0xffff, renderMode: unk4 & 0xff, h: h(!!(flags & BILLBOARD.TWO_CYCLE)) };
  if (fmt !== 5) return { combiner: 0xd, renderMode: 3, h: h(false) };
  if (flags & 0x10) return { combiner: 0xd, renderMode: 0x12, h: h(false) };
  return { combiner: 0xf, renderMode: 0x11, h: h(true) };
}

/** particle_drawStyleParticle's other modes: H (2-cycle for format 5, bilerp, G_TC_FILT) and L 0x5049DC
 *  (G_RM_AA_ZB_XLU_SURF in both cycles with G_ZS_PRIM). */
export function styleOtherModes(twoCycle: boolean): { h: number; l: number } {
  return { h: ((twoCycle ? 0x100000 : 0) | 0x2000 | 0xc00) >>> 0, l: 0x5049dc };
}

/** effect_getDrawGroupTypes: the type ranges of draw groups 0, 1 and 2 (US numbering; the debug build numbers the types differently). */
const GROUPS: Record<number, [number, number]> = { 0: [0x01, 0x41], 1: [0x42, 0x4f], 2: [0x50, 0x58] };
/** game_drawMainPass without Camera.SpecialFlags bit 0: group 1, then group 0, then (after the second actor pass) group 2. */
const GROUP_ORDER = [1, 0, 2];

type Drawn = SpriteParticle | QuadSprite | MotionTrail | QuadParticle | FallingTrail | StyleParticle | Billboard | Tracer | TimedEffect | LevelStream;

/** The camera of a draw: its eye, its right, up and back axes, and the near plane. */
interface Cam {
  eye: THREE.Vector3;
  right: THREE.Vector3;
  up: THREE.Vector3;
  back: THREE.Vector3;
  near: number;
}

/** trail_drawFallingTrail's texture: gEffectTextures[66]. */
const FALLING_TRAIL_TEXTURE = 66;

/** The objects of `w` that this layer draws, in the order the game draws them: by group, then list, then type, each list
 *  from its head. (The model particles have their own layer, render/modelparticles3d.ts. The light effects, the blood
 *  trails, the sprite emitters and the falling emitters draw nothing.) */
export function drawOrder(w: ParticleWorld): Drawn[] {
  const out: Drawn[] = [];
  // A timed effect draws through gTimedEffectDrawFuncs; the playback ports draw 3 (screen_drawFlash) of view 0.
  const drawn = (o: EffectObject): o is Drawn =>
    (o.kind !== 'timed' || isScreenFlash(o)) && o.kind !== 'model' && o.kind !== 'light' && o.kind !== 'bloodTrail' && o.kind !== 'spriteEmitter' && o.kind !== 'fallingEmitter' && o.kind !== 'screenSprite' && o.kind !== 'drip';
  for (const g of GROUP_ORDER) {
    const [first, last] = GROUPS[g];
    for (let list = 0; list < 2; list++) for (let type = first; type < last; type++) for (const o of w.lists[list][type] ?? []) if (!o.dead && drawn(o)) out.push(o);
  }
  return out;
}

/** math_pickPrimColour: [r, g, b, a] (0-255) of colour 0, colour 1 and the weight by mode. */
export function pickPrimColour(c0: readonly number[], c1: readonly number[], weight: number, mode: number): [number, number, number, number] {
  switch (mode) {
    case 2:
      return [c1[0], c1[1], c1[2], c1[3]];
    case 0:
      return [0, 0, 0, 0];
    case 1:
      return [0, 0, 0, c1[3]];
    default:
      return [(c0[0] * weight) >> 8, (c0[1] * weight) >> 8, (c0[2] * weight) >> 8, 0];
  }
}

/** math_pickEnvColour: [r, g, b, a] (0-255) of colour 0, colour 1 and the weight by mode. */
export function pickEnvColour(c0: readonly number[], c1: readonly number[], weight: number, mode: number): [number, number, number, number] {
  const w = weight;
  switch (mode) {
    case 2:
    case 3:
      return [c0[0], c0[1], c0[2], c0[3]];
    case 13:
      return [c0[0], c0[1], c0[2], 0];
    case 0:
      return [0, 0, 0, 0];
    case 1:
      return [w, w, w, 0];
    case 7:
    case 12:
      return [0, 0, 0, c1[3]];
    case 8:
      return [0, 0, 0, c0[3]];
    case 6:
      return [c0[0], c0[1], c0[2], c1[3]];
    case 10:
      return [c1[0], c1[1], c1[2], c1[3]];
    case 11:
      return [c1[0], c1[1], c1[2], c0[3]];
    case 9:
      return [w, w, w, c1[3]];
    default:
      return [w, w, w, (c0[3] * c1[3]) >> 8];
  }
}

/** The G_SETCOMBINE words of particle_setCombineMode(combiner) (the GCCc0w0 .. GCCc1w1 packing of gCombineModes). */
export function combineWords(combiner: number): { w0: number; w1: number } {
  return packCombine(COMBINE_MODES[combiner] ?? COMBINE_MODES[0]);
}

/** gDPSetCombine's words from the 16 inputs in gCombineModes order. */
function packCombine(m: readonly number[]): { w0: number; w1: number } {
  const w0 = (((m[0] & 0xf) << 20) | ((m[2] & 0x1f) << 15) | ((m[4] & 7) << 12) | ((m[6] & 7) << 9) | ((m[8] & 0xf) << 5) | (m[10] & 0x1f)) >>> 0;
  const w1 =
    (((m[1] & 0xf) << 28) | ((m[9] & 0xf) << 24) | ((m[12] & 7) << 21) | ((m[14] & 7) << 18) | ((m[3] & 7) << 15) | ((m[5] & 7) << 12) | ((m[7] & 7) << 9) | ((m[11] & 7) << 6) | ((m[13] & 7) << 3) | (m[15] & 7)) >>> 0;
  return { w0, w1 };
}

/** The other modes of particle_drawSpriteParticle: H (2-cycle with flag 0x100, bilerp) and L (the render mode | G_ZS_PRIM). */
export function spriteOtherModes(renderMode: number, flags: number): { h: number; l: number } {
  const r = EFFECT_RENDER_MODES[renderMode & 0xff] ?? EFFECT_RENDER_MODES[0];
  return { h: ((flags & 0x100 ? 0x100000 : 0) | 0x2000 | 0xc00 | 0x80 | 0x20) >>> 0, l: (r[0] | r[1] | 4) >>> 0 };
}

const BLEND: Record<BlendFactor, THREE.BlendingDstFactor> = {
  zero: THREE.ZeroFactor,
  one: THREE.OneFactor,
  srcAlpha: THREE.SrcAlphaFactor,
  oneMinusSrcAlpha: THREE.OneMinusSrcAlphaFactor,
};

/** The screen sprites' vertex shader: the positions are already in clip space (the overlay pass, no camera). */
const SCREEN_VERTEX = /* glsl */ `
attribute vec4 prim;
attribute vec4 env;
attribute vec4 shade;
varying vec2 vUv;
varying vec4 vPrim;
varying vec4 vEnv;
varying vec4 vShade;
void main() {
  vUv = uv;
  vPrim = prim;
  vEnv = env;
  vShade = shade;
  gl_Position = vec4(position.xy, 0.0, 1.0);
}`;

/** The screen sprites of `w` in the order the game draws them: type 0x57 in group 2 of the main pass, then group 4
 *  (type 0x5D) in game_drawViewOverlays; each list 0 then 1, from its head. */
export function screenDrawOrder(w: ParticleWorld): ScreenSprite[] {
  const out: ScreenSprite[] = [];
  for (const type of [0x57, 0x5d]) for (let list = 0; list < 2; list++) for (const o of w.lists[list][type] ?? []) if (!o.dead && o.kind === 'screenSprite') out.push(o);
  return out;
}

/** screen_fillView's combiner, G_CC_PRIMITIVE in both cycles (gCombineModes order), and its other modes. */
const FILL_COMBINE = packCombine([15, 15, 31, 3, 7, 7, 7, 3, 15, 15, 31, 3, 7, 7, 7, 3]);
const FILL_OTHER_H = 0x002cff;
const FILL_OTHER_L = 0x504344;
/** A texture for the untextured fill (its combiner does not read it). */
const WHITE: Image = { w: 1, h: 1, rgba: new Uint8Array([255, 255, 255, 255]) };

/** One-player view, half the viewport's vscale: clip x 1 is (292 + 10) / 2 pixels right of the centre, y 1 (216 + 10) / 2 up. */
const SCREEN_CLIP_X = 1 / (SCREEN_WIDTH / 2 + 5);
const SCREEN_CLIP_Y = 1 / (SCREEN_HEIGHT / 2 + 5);

const VERTEX = /* glsl */ `
attribute vec4 prim;
attribute vec4 env;
attribute vec4 shade;
varying vec2 vUv;
varying vec4 vPrim;
varying vec4 vEnv;
varying vec4 vShade;
void main() {
  vUv = uv;
  vPrim = prim;
  vEnv = env;
  vShade = shade;
  gl_Position = projectionMatrix * modelViewMatrix * vec4(position, 1.0);
}`;

function fragment(w0: number, w1: number, twoCycle: boolean): string {
  const [c0, c1] = decodeCombine(w0, w1);
  const e0 = combineExpr(c0);
  const e1 = combineExpr(c1);
  // In 1-cycle mode the RDP runs the second cycle's settings (combiner.ts texelUse); in 2-cycle mode the first feeds it.
  const body = twoCycle
    ? `comb = clamp(vec4(${e0.rgb}, ${e0.alpha}), 0.0, 1.0);\n  comb = clamp(vec4(${e1.rgb}, ${e1.alpha}), 0.0, 1.0);`
    : `comb = clamp(vec4(${e1.rgb}, ${e1.alpha}), 0.0, 1.0);`;
  return /* glsl */ `
uniform sampler2D uTex;
varying vec2 vUv;
varying vec4 vPrim;
varying vec4 vEnv;
varying vec4 vShade;
void main() {
  vec4 t0 = texture2D(uTex, vUv);
  vec4 t1 = t0;
  vec4 uPrim = vPrim;
  vec4 uEnv = vEnv;
  vec4 shade = vShade;
  vec4 comb = vec4(0.0);
  float noise = 0.5;
  vec3 uKeyCenter = vec3(0.0);
  vec3 uKeyScale = vec3(0.0);
  vec2 uK = vec2(0.0);
  float lodFrac = 0.0;
  vec2 uLod = vec2(0.0);
  ${body}
  if (comb.a <= 0.0) discard;
  gl_FragColor = comb;
}`;
}

/**
 * The light of a lit draw: `pick` is where the lights are picked (with at most `maxLights` point lights), and the
 * returned function gives the light at a point, 0-255 each: min(255, ambient + each point light times
 * min(1, radius * 2048 / distance squared)) (light_getLitColourAt; the microcode's sum without N.L).
 */
export type LitColour = (pick: Vec3, maxLights: number) => (at: Vec3) => [number, number, number];

/** The textures a layer draws from: gEffectTextures (by entry, then frame) and the trail textures (gTrailTexIds). */
export interface ParticleTextures {
  entries: EffectTextureEntry[];
  trails: (Image | null)[];
  /** gEffectAnimTextures (the style particles' table). */
  anims?: (EffectTextureEntry | null)[];
}

/** A Vtx coordinate (s16) from a float: truncated, then wrapped. */
const s16 = (x: number) => (Math.trunc(x) << 16) >> 16;

/**
 * The shade of a vertex lit by the microcode (G_LIGHTING), 0-1: the vertex colour (Vtx.cn 0xFF) times
 * min(255, light) / 256. The normal bytes 0xFF (-1, -1, -1) give the directional light at most 1/74 of its colour:
 * it is left out.
 */
const litShade = (light: [number, number, number]): [number, number, number, number] => [light[0] / 256, light[1] / 256, light[2] / 256, 1];

interface Batch {
  m: THREE.ShaderMaterial;
  start: number;
}

export class ParticleLayer {
  readonly mesh: THREE.Mesh;
  /** The screen sprites, over everything (game_drawViewOverlays). */
  readonly screen: THREE.Mesh;
  private screenGeometry = new THREE.BufferGeometry();
  private screenList: THREE.ShaderMaterial[] = [];
  private geometry = new THREE.BufferGeometry();
  private textures = new Map<string, THREE.DataTexture>();
  private materials = new Map<string, THREE.ShaderMaterial>();
  private list: THREE.ShaderMaterial[] = [];
  private tex: ParticleTextures;

  constructor(tex: ParticleTextures) {
    this.tex = tex;
    this.mesh = new THREE.Mesh(this.geometry, this.list);
    this.mesh.frustumCulled = false;
    // Drawn after all the actors. The game draws groups 0 and 1 before the second (translucent) actor pass and group 2
    // after it (game_drawMainPass); the dust particles (type 0x52) are in group 2.
    this.mesh.renderOrder = 1e6;
    this.screen = new THREE.Mesh(this.screenGeometry, this.screenList);
    this.screen.frustumCulled = false;
    this.screen.renderOrder = 3e6;
  }

  private texture(key: string, img: Image | null | undefined): THREE.DataTexture | null {
    let t = this.textures.get(key);
    if (t) return t;
    if (!img) return null;
    t = new THREE.DataTexture(img.rgba, img.w, img.h, THREE.RGBAFormat);
    t.magFilter = THREE.LinearFilter;
    t.minFilter = THREE.LinearFilter;
    // A key ending in '/wrap' repeats the texture (a tile loaded with G_TX_WRAP over its whole size).
    t.wrapS = t.wrapT = key.endsWith('/wrap') ? THREE.RepeatWrapping : THREE.ClampToEdgeWrapping;
    t.colorSpace = THREE.NoColorSpace;
    t.needsUpdate = true;
    this.textures.set(key, t);
    return t;
  }

  /** A material: the texture, the combiner (a gCombineModes index or the words), and the blender and z modes of
   *  otherModeH / otherModeL. */
  private material(texKey: string, img: Image | null | undefined, combiner: number | { w0: number; w1: number }, h: number, l: number, screen = false): THREE.ShaderMaterial | null {
    const tex = this.texture(texKey, img);
    if (!tex) return null;
    const { w0, w1 } = typeof combiner === 'number' ? combineWords(combiner) : combiner;
    const key = `${texKey}/${w0}/${w1}/${h}/${l}${screen ? '/screen' : ''}`;
    let m = this.materials.get(key);
    if (m) return m;
    const twoCycle = decodeOtherModeH(h).cycleType === 1;
    const st = renderState({ otherModeH: h, otherModeL: l, geometryMode: 0 } as DlMaterial);
    m = new THREE.ShaderMaterial({
      uniforms: { uTex: { value: tex } },
      vertexShader: screen ? SCREEN_VERTEX : VERTEX,
      fragmentShader: fragment(w0, w1, twoCycle),
      transparent: true,
      // A texture rectangle on the screen has no depth of its own (the overlays come after the scene).
      depthTest: screen ? false : st.depthTest,
      depthWrite: screen ? false : st.depthWrite,
      side: THREE.DoubleSide,
    });
    if (st.blend) {
      m.blending = THREE.CustomBlending;
      m.blendSrc = BLEND[st.blend.src] as THREE.BlendingSrcFactor;
      m.blendDst = BLEND[st.blend.dst];
    } else m.blending = THREE.NoBlending;
    this.materials.set(key, m);
    return m;
  }

  /** Rebuilds the geometry of `w` for `camera`. `lit` gives the light of the lit draws. */
  update(w: ParticleWorld, camera: THREE.Camera, lit: LitColour): void {
    camera.updateMatrixWorld();
    const e = camera.matrixWorld.elements;
    const right = new THREE.Vector3(e[0], e[1], e[2]).normalize();
    const up = new THREE.Vector3(e[4], e[5], e[6]).normalize();
    const back = new THREE.Vector3(e[8], e[9], e[10]).normalize();
    const eye = new THREE.Vector3(e[12], e[13], e[14]);
    const near = (camera as THREE.PerspectiveCamera).near ?? 1;
    const pos: number[] = [];
    const uv: number[] = [];
    const prim: number[] = [];
    const env: number[] = [];
    const shade: number[] = [];
    const index: number[] = [];
    this.geometry.clearGroups();
    this.list.length = 0;
    let run: Batch | null = null;
    const use = (m: THREE.ShaderMaterial) => {
      if (!run || run.m !== m) {
        if (run) this.geometry.addGroup(run.start, index.length - run.start, this.list.length - 1);
        this.list.push(m);
        run = { m, start: index.length };
      }
    };
    /** Adds a vertex; colours 0-255 (prim, env) and 0-1 (shade). */
    const vertex = (p: readonly number[], u: number, v: number, pc: readonly number[], ec: readonly number[], sc: readonly number[]) => {
      pos.push(p[0], p[1], p[2]);
      uv.push(u, v);
      prim.push(pc[0] / 255, pc[1] / 255, pc[2] / 255, pc[3] / 255);
      env.push(ec[0] / 255, ec[1] / 255, ec[2] / 255, ec[3] / 255);
      shade.push(sc[0], sc[1], sc[2], sc[3]);
      return pos.length / 3 - 1;
    };
    const white = [1, 1, 1, 1];
    const c = new THREE.Vector3();
    for (const o of drawOrder(w)) {
      if (o.kind === 'sprite') {
        const d = o.desc;
        const at: Vec3 = d.flags & PARTICLE.USE_OFFSET ? [d.pos[0] + d.offset[0], d.pos[1] + d.offset[1], d.pos[2] + d.offset[2]] : d.pos;
        c.set(at[0], at[1], at[2]);
        const depth = -c.clone().sub(eye).dot(back);
        if (depth >= FAR_LIMIT || depth <= near) continue;
        const entry = this.tex.entries[d.texture];
        if (!entry || !entry.frameCount) continue;
        const frame = Math.min(entry.frameCount - 1, Math.max(0, d.frame >> 16));
        const om = spriteOtherModes(d.renderMode, d.flags);
        const m = this.material(`e${d.texture}/${frame}`, entry.images[frame], d.renderMode >> 8, om.h, om.l);
        if (!m) continue;
        const hx = d.width * SPRITE_WORLD_X;
        const hy = d.height * SPRITE_WORLD_Y;
        const pc = spritePrimColor(d);
        const ec = d.flags & PARTICLE.LIT ? [...lit(at, 8)(at), d.alpha] : spriteEnvColor(d);
        use(m);
        const k: number[] = [];
        for (const [sx, sy] of [
          [-1, 1],
          [1, 1],
          [1, -1],
          [-1, -1],
        ]) {
          // s runs left to right and t top to bottom; PARTICLE_FLIP_S / FLIP_T start them at the far edge.
          let u = sx < 0 ? 0 : 1;
          let v = sy > 0 ? 0 : 1;
          if (d.flags & PARTICLE.FLIP_S) u = 1 - u;
          if (d.flags & PARTICLE.FLIP_T) v = 1 - v;
          k.push(vertex([c.x + right.x * hx * sx + up.x * hy * sy, c.y + right.y * hx * sx + up.y * hy * sy, c.z + right.z * hx * sx + up.z * hy * sy], u, v, pc, ec, white));
        }
        index.push(k[0], k[1], k[2], k[0], k[2], k[3]);
      } else if (o.kind === 'quadSprite') this.quadSprite(o, lit, use, vertex, index);
      else if (o.kind === 'trail') this.trail(o, eye, lit, use, vertex, index);
      else if (o.kind === 'fallingTrail') this.fallingTrail(o, eye, use, vertex, index);
      else if (o.kind === 'style') this.style(o, { eye, right, up, back, near }, use, vertex, index);
      else if (o.kind === 'billboard') this.billboard(o, { eye, right, up, back, near }, use, vertex, index);
      else if (o.kind === 'tracer') this.tracer(o, eye, use, vertex, index);
      else if (o.kind === 'timed') this.screenFlash(o, camera, use, vertex, index);
      else if (o.kind === 'stream') this.stream(o, back, use, vertex, index);
      else this.quadParticle(o, back, lit, use, vertex, index, w.delta);
    }
    if (run) this.geometry.addGroup((run as Batch).start, index.length - (run as Batch).start, this.list.length - 1);
    this.geometry.setAttribute('position', new THREE.Float32BufferAttribute(pos, 3));
    this.geometry.setAttribute('uv', new THREE.Float32BufferAttribute(uv, 2));
    this.geometry.setAttribute('prim', new THREE.Float32BufferAttribute(prim, 4));
    this.geometry.setAttribute('env', new THREE.Float32BufferAttribute(env, 4));
    this.geometry.setAttribute('shade', new THREE.Float32BufferAttribute(shade, 4));
    this.geometry.setIndex(index);
    this.mesh.visible = index.length > 0;
    this.updateScreen(w);
  }

  /**
   * trail_drawStream (draw kind 9): with 2 particles or more, a ribbon from the newest particle back to the oldest, one
   * quad (triangles 0 1 2 and 1 3 2) for each neighbouring pair. Each particle gives two Vtx (s16 positions) at pos
   * +- (cos * width, 0, -sin * width), where sin and cos are gCameraAngleSines and gCameraAngleCosines of the view
   * (effect_preDrawObjects: the camera's TrueCameraAngleRad, which camera_updateAngles sets in camera_updateAll to the
   * heading of target - eye after the cutscene's camera message 7 of this frame; the playback takes the heading of the
   * shot's view, (-sin, -cos) in x and z, see math_vec3Heading), s 0 and 0x7FF, t the particle's tc (s16), the vertex colour (255, 255, 255,
   * alpha). Where t wraps between the pair (the newer t is below the older), the older pair's t is 0x4000 lower in that
   * quad. Frame 0 of gEffectTextures[gStreamTextures[textureIndex]] repeated (cm 0), the effect objects' texture scale
   * 0.5, combiner 0x4E (TEXEL0 times SHADE), gEffectRenderModes[3] in one cycle with bilerp. While EMITTING (no ported
   * code sets it) the ribbon starts at the emitter.
   */
  private stream(o: LevelStream, back: THREE.Vector3, use: (m: THREE.ShaderMaterial) => void, vertex: VertexFn, index: number[]) {
    if (o.count < 2) return;
    const texture = STREAM_TEXTURES[o.data.textureIndex];
    const img = texture === undefined ? undefined : this.tex.entries[texture]?.images[0];
    if (!img) return;
    const r = EFFECT_RENDER_MODES[3];
    const m = this.material(`e${texture}/0/wrap`, img, 0x4e, TRACER_OTHER_MODE_H, (r[0] | r[1]) >>> 0);
    if (!m) return;
    const f = Math.fround;
    const len = Math.hypot(back.x, back.z);
    // the view direction is -back; its heading's sine and cosine are -dir.x and -dir.z
    const sin = len ? f(back.x / len) : 0;
    const cos = len ? f(back.z / len) : 1;
    const n = o.itemCount;
    const items = o.items;
    const u = (sv: number) => ((sv / 32) * 0.5 + 0.5) / img.w;
    const v = (tv: number) => ((tv / 32) * 0.5 + 0.5) / img.h;
    const zero = [0, 0, 0, 0];
    const pair = (p: Vec3, it: StreamParticle, t: number): [number, number] => {
      const offZ = f(sin * it.width);
      const offX = f(cos * it.width);
      const shade = [1, 1, 1, (it.alpha & 0xff) / 255];
      return [
        vertex([s16(p[0] + offX), s16(p[1]), s16(p[2] - offZ)], u(0), v(t), zero, zero, shade),
        vertex([s16(p[0] - offX), s16(p[1]), s16(p[2] + offZ)], u(0x7ff), v(t), zero, zero, shade),
      ];
    };
    let cur: number;
    let next: number;
    let curPos: Vec3;
    if (o.flags & STREAM_FLAG.EMITTING) {
      next = o.end - 1;
      if (next < 0) next = n - 1;
      curPos = o.pos;
      cur = next;
    } else {
      cur = o.end - 1;
      if (cur < 0) cur = n - 1;
      next = cur - 1;
      if (next < 0) next = n - 1;
      curPos = items[cur].pos;
    }
    use(m);
    let a = pair(curPos, items[cur], s16(items[cur].tc));
    do {
      const t = s16(items[next].tc);
      const wrapped = items[cur].tc < items[next].tc;
      const b = pair(items[next].pos, items[next], wrapped ? s16(t - 0x4000) : t);
      index.push(a[0], a[1], b[0], a[1], b[1], b[0]);
      // The next quad starts from a copy of this pair with its own t.
      a = wrapped ? pair(items[next].pos, items[next], t) : b;
      cur = next;
      next--;
      if (next < 0) next = n - 1;
    } while (cur !== o.start);
  }

  /**
   * screen_drawFlash (timed effect draw 3): screen_fillView, a fill of the view's rectangle (halfWidth 146, halfHeight 108
   * of the 292 x 216 screen) in the colour (r, g, b, alpha), G_CC_PRIMITIVE, other modes 0x002CFF / 0x504344 (blended, no
   * z). A quad over that rectangle in front of the camera; it draws in the object order of the main pass (type 0x23 of
   * group 0).
   */
  private screenFlash(o: TimedEffect, camera: THREE.Camera, use: (m: THREE.ShaderMaterial) => void, vertex: VertexFn, index: number[]) {
    const d = o.data as FlashData;
    const m = this.material('fill', WHITE, FILL_COMBINE, FILL_OTHER_H, FILL_OTHER_L);
    if (!m) return;
    use(m);
    const x = (SCREEN_WIDTH / 2) * SCREEN_CLIP_X;
    const y = (SCREEN_HEIGHT / 2) * SCREEN_CLIP_Y;
    const pc = [d.r, d.g, d.b, d.alpha];
    const k = [
      [-x, y],
      [x, y],
      [x, -y],
      [-x, -y],
    ].map(([px, py]) => {
      const p = new THREE.Vector3(px, py, 0).unproject(camera);
      return vertex([p.x, p.y, p.z], 0, 0, pc, [0, 0, 0, 0], [1, 1, 1, 1]);
    });
    index.push(k[0], k[1], k[2], k[0], k[2], k[3]);
  }

  /**
   * sprite_drawScreenSprite for each screen sprite: frame 0 of gEffectTextures[texture] over the rectangle centre +- half
   * size in pixels from the view's centre (y down), the texture across the whole rectangle (flag 2 flips s, 4 flips t),
   * the colours of math_pickPrimColour and math_pickEnvColour (color2, color1, colorLevel), gCombineModes[combiner] and
   * gEffectRenderModes[renderMode] in one cycle with bilerp. The quarter-pixel rounding of the rectangle, the scissor
   * at the screen's edge and flags 0x10, 0x40 (no draw in a cutscene: none of the ported sprites has it), 0x80, 0x100,
   * 0x200 (wrap, cm 0), 0x400 (the load's asset argument 0x3E) and the iris bits are not ported.
   */
  private updateScreen(w: ParticleWorld): void {
    const pos: number[] = [];
    const uv: number[] = [];
    const prim: number[] = [];
    const env: number[] = [];
    const shade: number[] = [];
    const index: number[] = [];
    this.screenGeometry.clearGroups();
    this.screenList.length = 0;
    let run: Batch | null = null;
    for (const s of screenDrawOrder(w)) {
      const i = s.info;
      if (i.texture === 0xff) continue;
      const entry = this.tex.entries[i.texture];
      if (!entry || !entry.frameCount) continue;
      const r = EFFECT_RENDER_MODES[i.renderMode] ?? EFFECT_RENDER_MODES[0];
      const h = (0x2000 | 0xc00 | i.colorDither | i.alphaDither) >>> 0;
      const m = this.material(`e${i.texture}/0`, entry.images[0], i.combiner & 0xff, h, (r[0] | r[1]) >>> 0, true);
      if (!m) continue;
      if (!run || run.m !== m) {
        if (run) this.screenGeometry.addGroup(run.start, index.length - run.start, this.screenList.length - 1);
        this.screenList.push(m);
        run = { m, start: index.length };
      }
      const pc = pickPrimColour(i.color2, i.color1, i.colorLevel, i.primMode);
      const ec = pickEnvColour(i.color2, i.color1, i.colorLevel, i.envMode);
      const x0 = (i.pos[0] - i.halfWidth) * SCREEN_CLIP_X;
      const x1 = (i.pos[0] + i.halfWidth) * SCREEN_CLIP_X;
      const y0 = -(i.pos[1] - i.halfHeight) * SCREEN_CLIP_Y;
      const y1 = -(i.pos[1] + i.halfHeight) * SCREEN_CLIP_Y;
      const u0 = i.flags & SCREEN_SPRITE.FLIP_S ? 1 : 0;
      const v0 = i.flags & SCREEN_SPRITE.FLIP_T ? 1 : 0;
      const base = pos.length / 3;
      for (const [x, y, u, v] of [
        [x0, y0, u0, v0],
        [x1, y0, 1 - u0, v0],
        [x1, y1, 1 - u0, 1 - v0],
        [x0, y1, u0, 1 - v0],
      ]) {
        pos.push(x, y, 0);
        uv.push(u, v);
        prim.push(pc[0] / 255, pc[1] / 255, pc[2] / 255, pc[3] / 255);
        env.push(ec[0] / 255, ec[1] / 255, ec[2] / 255, ec[3] / 255);
        shade.push(1, 1, 1, 1);
      }
      index.push(base, base + 1, base + 2, base, base + 2, base + 3);
    }
    if (run) this.screenGeometry.addGroup((run as Batch).start, index.length - (run as Batch).start, this.screenList.length - 1);
    this.screenGeometry.setAttribute('position', new THREE.Float32BufferAttribute(pos, 3));
    this.screenGeometry.setAttribute('uv', new THREE.Float32BufferAttribute(uv, 2));
    this.screenGeometry.setAttribute('prim', new THREE.Float32BufferAttribute(prim, 4));
    this.screenGeometry.setAttribute('env', new THREE.Float32BufferAttribute(env, 4));
    this.screenGeometry.setAttribute('shade', new THREE.Float32BufferAttribute(shade, 4));
    this.screenGeometry.setIndex(index);
    this.screen.visible = index.length > 0;
  }

  /**
   * particle_drawStyleParticle (sprite_drawWorld): frame `frame` of gEffectAnimTextures[texture], no flip, the prim colour
   * (r, g, b, alpha) and the env colour (envR, envG, envB), with the style combiner and other modes.
   */
  private style(o: StyleParticle, cam: Cam, use: (m: THREE.ShaderMaterial) => void, vertex: VertexFn, index: number[]) {
    const entry = this.tex.anims?.[o.texture];
    if (!entry) return;
    const twoCycle = entry.fmt === 5;
    const om = styleOtherModes(twoCycle);
    this.worldSprite([o.x, o.y, o.z], o.texture, o.frame, o.scaleX, o.scaleY, 0, styleCombine(twoCycle), om.h, om.l, [o.r, o.g, o.b, o.alpha], [o.envR, o.envG, o.envB, 0], cam, use, vertex, index);
  }

  /**
   * effect_drawBillboard (sprite_drawWorld): frame `frame >> 8` of gEffectAnimTextures[anim] with the flips of its flags,
   * the modes of billboardModes, the prim colour (primR, primG, primB, primA) and the env colour: (envR, envG, envB) with
   * BILLBOARD_ENV_COLOR, else (0x80, 0x80, 0xFF) for D_800907FC, white for D_8009053C and black for the others. A width or
   * height below 0 (scaled by the camera's angle and pitch) is not ported: such a billboard is not drawn.
   */
  private billboard(b: Billboard, cam: Cam, use: (m: THREE.ShaderMaterial) => void, vertex: VertexFn, index: number[]) {
    const t = b.tmpl;
    const entry = this.tex.anims?.[t.anim];
    if (!entry || t.width < 0 || t.height < 0) return;
    const modes = billboardModes(t.flags, entry.fmt, t.unk4);
    const r = EFFECT_RENDER_MODES[modes.renderMode] ?? EFFECT_RENDER_MODES[0];
    const vram = EFFECT_ANIM_TEXTURES[t.anim];
    const env = t.flags & BILLBOARD.ENV_COLOR ? [t.envR, t.envG, t.envB, 0] : vram === 0x800907fc ? [0x80, 0x80, 0xff, 0] : vram === 0x8009053c ? [0xff, 0xff, 0xff, 0] : [0, 0, 0, 0];
    const flip = (t.flags & BILLBOARD.FLIP_S ? 1 : 0) | (t.flags & BILLBOARD.FLIP_T ? 2 : 0);
    this.worldSprite([t.x, t.y, t.z], t.anim, t.frame >> 8, t.width, t.height, flip, modes.combiner, modes.h, (r[0] | r[1] | 4) >>> 0, [t.primR, t.primG, t.primB, t.primA], env, cam, use, vertex, index);
  }

  /**
   * sprite_drawWorld: frame `frame` of gEffectAnimTextures[anim] as a rectangle facing the camera, centred on `at` at
   * that point's depth, STYLE_WORLD_X and STYLE_WORLD_Y world units a texel times the scale; nothing at a depth of 4000 or
   * more, at or nearer than the near plane, or with a scale of 0 (sprite_place). Flip bit 0 starts s at the far edge,
   * bit 1 t.
   */
  private worldSprite(
    at: Vec3, anim: number, frame: number, scaleX: number, scaleY: number, flip: number, combine: number | { w0: number; w1: number }, h: number, l: number,
    pc: number[], ec: number[], cam: Cam, use: (m: THREE.ShaderMaterial) => void, vertex: VertexFn, index: number[],
  ) {
    if (scaleX === 0 || scaleY === 0) return;
    const entry = this.tex.anims?.[anim];
    if (!entry || !entry.frameCount) return;
    const c = new THREE.Vector3(at[0], at[1], at[2]);
    const depth = -c.clone().sub(cam.eye).dot(cam.back);
    if (depth >= STYLE_FAR_LIMIT || depth <= cam.near) return;
    const k0 = Math.min(entry.frameCount - 1, Math.max(0, frame));
    const m = this.material(`a${anim}/${k0}`, entry.images[k0], combine, h, l);
    if (!m) return;
    const hx = (entry.width * scaleX * STYLE_WORLD_X) / 2;
    const hy = (entry.height * scaleY * STYLE_WORLD_Y) / 2;
    const { right, up } = cam;
    use(m);
    const k: number[] = [];
    for (const [sx, sy] of [
      [-1, 1],
      [1, 1],
      [1, -1],
      [-1, -1],
    ]) {
      let u = sx < 0 ? 0 : 1;
      let v = sy > 0 ? 0 : 1;
      if (flip & 1) u = 1 - u;
      if (flip & 2) v = 1 - v;
      k.push(vertex([c.x + right.x * hx * sx + up.x * hy * sy, c.y + right.y * hx * sx + up.y * hy * sy, c.z + right.z * hx * sx + up.z * hy * sy], u, v, pc, ec, [1, 1, 1, 1]));
    }
    index.push(k[0], k[1], k[2], k[0], k[2], k[3]);
  }

  /**
   * beam_drawTracer: the quad of tracerQuad, frame 0 of gEffectAnimTextures[texture] (clamped, its tile at (256, 256) so
   * that the 0x2000 offset of the texture coordinates lands on texel 0; the texture scale is taken as 1: the tracer's
   * setup leaves gSPTexture as the draw before it set it), G_CC_DECALRGBA, G_RM_ZB_XLU_SURF in one cycle with bilerp.
   */
  private tracer(t: Tracer, eye: THREE.Vector3, use: (m: THREE.ShaderMaterial) => void, vertex: VertexFn, index: number[]) {
    const entry = this.tex.anims?.[t.texture];
    if (!entry || !entry.frameCount) return;
    const q = tracerQuad(t, [eye.x, eye.y, eye.z]);
    if (!q) return;
    const m = this.material(`a${t.texture}/0`, entry.images[0], TRACER_COMBINE, TRACER_OTHER_MODE_H, TRACER_OTHER_MODE_L);
    if (!m) return;
    use(m);
    const sMax = entry.width - 1;
    const tMax = entry.height - 1;
    const tc = [
      [sMax, 0],
      [sMax, tMax],
      [0, 0],
      [0, tMax],
    ];
    const white = [255, 255, 255, 255];
    const k = q.map((p, i) => vertex(p, (tc[i][0] + 0.5) / entry.width, (tc[i][1] + 0.5) / entry.height, white, white, [1, 1, 1, 1]));
    index.push(k[0], k[1], k[3], k[0], k[3], k[2]);
  }

  /**
   * particle_drawQuadSprite: the four vertices with the texture coordinates of particle_setQuadTexCoords (S10.5, at the
   * texture scale 0.5 of gQuadParticleSetupDl: texel s from 0 to width - 1), triangles 0 1 2 and 0 2 3, white vertex
   * colours, lit with flag 0x400. One cycle, the blender and z modes of gEffectRenderModes[renderModes & 0xFF].
   */
  private quadSprite(s: QuadSprite, lit: LitColour, use: (m: THREE.ShaderMaterial) => void, vertex: VertexFn, index: number[]) {
    const d = s.def;
    if (d.flags & SPRITE.VIEWPORT_MASK && !(d.viewportMask & 1)) return;
    if (d.texture === 0xff) return;
    const entry = this.tex.entries[d.texture];
    if (!entry || !entry.frameCount) return;
    const frame = Math.min(entry.frameCount - 1, Math.max(0, d.frame >> 16));
    const r = EFFECT_RENDER_MODES[d.renderModes & 0xff] ?? EFFECT_RENDER_MODES[0];
    const m = this.material(`e${d.texture}/${frame}`, entry.images[frame], (d.renderModes >>> 16) & 0xff, QUAD_OTHER_MODE_H, (r[0] | r[1]) >>> 0);
    if (!m) return;
    const c0 = [d.rgba[0], d.rgba[1], d.rgba[2], d.rgba[3]];
    const c1 = [0xff, 0xff, 0xff, d.alpha];
    const pc = pickPrimColour(c0, c1, d.colorLevel, d.flags & SPRITE.PRIM_MODE ? d.primMode : 3);
    const ec = pickEnvColour(c0, c1, d.colorLevel, d.flags & SPRITE.ENV_MODE ? d.envMode : 4);
    const light = d.flags & SPRITE.LIGHTING ? lit(s.pos ?? [s.vtx[0], s.vtx[1], s.vtx[2]], s.maxLights) : null;
    const tc = quadTexCoords(entry.width, entry.height, s.flip);
    use(m);
    const k: number[] = [];
    for (let i = 0; i < 4; i++) {
      const p: Vec3 = [s.vtx[i * 3], s.vtx[i * 3 + 1], s.vtx[i * 3 + 2]];
      // An s or t in S10.5 at scale 0.5 is tc / 64 texels; texel n has its centre at n + 0.5 in GL terms.
      k.push(vertex(p, (tc[i][0] / 64 + 0.5) / entry.width, (tc[i][1] / 64 + 0.5) / entry.height, pc, ec, light ? litShade(light(p)) : [1, 1, 1, 1]));
    }
    index.push(k[0], k[1], k[2], k[0], k[2], k[3]);
  }

  /**
   * trail_drawMotionTrail: with 2 points or more, a ribbon from the newest point to the oldest. At each point the side
   * vector is (segment x to-camera) scaled to the half width (the segment from the point to the next older one; at the
   * newest point the to-camera of that point, at the others the to-camera of the older point of the segment). The
   * vertices are the point plus and minus the side (s16), s 0x43C0 and 0x4000, t the point's phase + 0x4000: at the
   * texture scale 0.5 of gEffectObjRenderSetupDl, texels 15 and 0 across and phase / 64 along, from the tile origin
   * (256, 256). Triangles 0 1 2 and 1 3 2 per segment. Combiner and render mode of TrailRender, one cycle.
   */
  private trail(t: MotionTrail, eye: THREE.Vector3, lit: LitColour, use: (m: THREE.ShaderMaterial) => void, vertex: VertexFn, index: number[]) {
    if (t.count < 2) return;
    const img = this.tex.trails[t.motion.texture];
    if (!img) return;
    const r = EFFECT_RENDER_MODES[t.render.renderMode] ?? EFFECT_RENDER_MODES[0];
    const m = this.material(`t${t.motion.texture}`, img, t.render.combiner, QUAD_OTHER_MODE_H, (r[0] | r[1]) >>> 0);
    if (!m) return;
    const zero = [0, 0, 0, 0];
    const c1 = [0, 0, 0, t.motion.alpha];
    const pc = pickPrimColour(zero, c1, t.motion.shade, t.render.primMode);
    const ec = pickEnvColour(zero, c1, t.motion.shade, t.render.envMode);
    // G_LIGHTING is always set (TrailRender.setGeometryMode 0x220005); the lights are picked at modelPos.
    const light = lit(t.modelPos, t.maxLights);
    const n = t.tmpl.itemCount;
    let i = t.end - 1;
    if (i < 0) i = n - 1;
    let j = i - 1;
    if (j < 0) j = n - 1;
    const side = (cur: Vec3, next: Vec3, from: Vec3): Vec3 => {
      const f = Math.fround;
      const sx = f(cur[0] - next[0]), sy = f(cur[1] - next[1]), sz = f(cur[2] - next[2]);
      const tx = f(from[0] - eye.x), ty = f(from[1] - eye.y), tz = f(from[2] - eye.z);
      let x = f(f(sy * tz) - f(ty * sz));
      let y = f(f(sz * tx) - f(tz * sx));
      let z = f(f(sx * ty) - f(tx * sy));
      const len = f(Math.sqrt(f(f(f(x * x) + f(y * y)) + f(z * z))));
      if (len === 0) return [0, 0, 0];
      const k = f(t.motion.halfWidth / len);
      x = f(x * k);
      y = f(y * k);
      z = f(z * k);
      return [x, y, z];
    };
    const w = img.w;
    const h = img.h;
    const emit = (p: Vec3, sd: Vec3, phase: number): [number, number] => {
      const a: Vec3 = [s16(p[0] + sd[0]), s16(p[1] + sd[1]), s16(p[2] + sd[2])];
      const b: Vec3 = [s16(p[0] - sd[0]), s16(p[1] - sd[1]), s16(p[2] - sd[2])];
      const v = (phase / 64 + 0.5) / h;
      return [vertex(a, (15 + 0.5) / w, v, pc, ec, litShade(light(a))), vertex(b, 0.5 / w, v, pc, ec, litShade(light(b)))];
    };
    use(m);
    let cur = t.items[i].pos;
    let next = t.items[j].pos;
    let prev = emit(cur, side(cur, next, cur), t.items[i].phase);
    do {
      const at = emit(next, side(cur, next, next), t.items[j].phase);
      index.push(prev[0], prev[1], at[0], prev[1], at[1], at[0]);
      prev = at;
      i = j;
      j--;
      if (j < 0) j = n - 1;
      cur = t.items[i].pos;
      next = t.items[j].pos;
    } while (i !== t.start);
  }

  /**
   * trail_drawFallingTrail: a ribbon from the newest point to the oldest. At each point the side vector is the cross
   * product of the segment to the next older point and the vector from the camera (at the newest point that point's, at
   * the others the older point's), scaled to the width. The vertices are s16. Texture gEffectTextures[66] frame 0 from
   * the tile origin (0, 0) at the effect objects' texture scale 0.5: s runs 0 to 0x800 along the ribbon (texel 0 to 32),
   * t is 0x3FF and 0 across (texel 16 and 0). The vertex alpha runs from 0 at the newest point up to the colour's alpha
   * (alpha * k * (255 / (count - 1)) >> 8). Prim and env colours: math_pickPrimColour and math_pickEnvColour of colour 2,
   * the colour and the colour level. Not lit (the draw clears G_LIGHTING).
   */
  private fallingTrail(t: FallingTrail, eye: THREE.Vector3, use: (m: THREE.ShaderMaterial) => void, vertex: VertexFn, index: number[]) {
    if (t.count < 2) return;
    const entry = this.tex.entries[FALLING_TRAIL_TEXTURE];
    const img = entry?.images[0];
    const d = t.data;
    const r = EFFECT_RENDER_MODES[d.renderMode] ?? EFFECT_RENDER_MODES[0];
    const m = this.material(`e${FALLING_TRAIL_TEXTURE}/0`, img, d.combiner, (QUAD_OTHER_MODE_H | (d.flags & TRAIL_BURST.TWO_CYCLE ? 0x100000 : 0)) >>> 0, (r[0] | r[1]) >>> 0);
    if (!m || !img) return;
    const pc = pickPrimColour(d.color2, d.color, d.colorLevel, d.primMode);
    const ec = pickEnvColour(d.color2, d.color, d.colorLevel, d.envMode);
    const n = t.tmpl.itemCount;
    let i = t.end - 1;
    if (i < 0) i = n - 1;
    let j = i - 1;
    if (j < 0) j = n - 1;
    const f = Math.fround;
    const side = (cur: Vec3, next: Vec3, from: Vec3): Vec3 => {
      const sx = f(cur[0] - next[0]), sy = f(cur[1] - next[1]), sz = f(cur[2] - next[2]);
      const tx = f(from[0] - eye.x), ty = f(from[1] - eye.y), tz = f(from[2] - eye.z);
      let x = f(f(sy * tz) - f(ty * sz));
      let y = f(f(sz * tx) - f(tz * sx));
      let z = f(f(sx * ty) - f(tx * sy));
      const sq = f(f(f(x * x) + f(y * y)) + f(z * z));
      if (sq === 0) return [0, 0, 0];
      const k = f(d.width / f(Math.sqrt(sq)));
      x = f(x * k);
      y = f(y * k);
      z = f(z * k);
      return [x, y, z];
    };
    const texStep = Math.trunc(0x800 / (t.count - 1));
    const alphaStep = Math.trunc(0xff / (t.count - 1));
    const u = (s: number) => (s / 32) * 0.5 / img.w;
    const v = (tc: number) => (tc / 32) * 0.5 / img.h;
    const emit = (p: Vec3, sd: Vec3, s: number, alpha: number): [number, number] => {
      const a: Vec3 = [s16(p[0] + sd[0]), s16(p[1] + sd[1]), s16(p[2] + sd[2])];
      const b: Vec3 = [s16(p[0] - sd[0]), s16(p[1] - sd[1]), s16(p[2] - sd[2])];
      const shade = [1, 1, 1, alpha / 255];
      return [vertex(a, u(s), v(0x3ff), pc, ec, shade), vertex(b, u(s), v(0), pc, ec, shade)];
    };
    use(m);
    let cur = t.items[i].pos;
    let next = t.items[j].pos;
    let prev = emit(cur, side(cur, next, cur), 0, 0);
    let tex = texStep;
    let alphaScale = alphaStep;
    do {
      i = j;
      const alpha = (d.color[3] * alphaScale) >> 8;
      alphaScale += alphaStep;
      const at = emit(next, side(cur, next, next), tex, alpha);
      tex += texStep;
      // gSP1Triangle(0, 1, 2), gSP1Triangle(1, 3, 2)
      index.push(prev[0], prev[1], at[0], prev[1], at[1], at[0]);
      prev = at;
      j--;
      if (j < 0) j = n - 1;
      cur = next;
      next = t.items[j].pos;
    } while (i !== t.start);
  }

  /**
   * particle_drawQuadParticle for the squash (vertex function 14, particle_buildSquashQuad) and the drop (13,
   * particle_buildDripQuad, drips.ts): a quad facing the camera's yaw (TrueCameraAngleRad, from the camera's view direction here), the vertex template's texture coordinates
   * (particle_setQuadTexCoords with the particle's flip), triangles 0 1 2 and 0 2 3. Prim colour mode primMode with
   * flag 0x40000 (else 4), env colour mode envMode with 0x80000 (else 5), lit with 0x100000 (lights picked at pos), two
   * cycles with 0x20000000. The other vertex functions are not ported.
   */
  private quadParticle(q: QuadParticle, back: THREE.Vector3, lit: LitColour, use: (m: THREE.ShaderMaterial) => void, vertex: VertexFn, index: number[], delta: number) {
    const d = q.def;
    if (d.flags & QUAD_PARTICLE.VIEWPORT_MASK && !(d.viewportMask & 1)) return;
    if ((q.vertexFn !== SQUASH.VERTEX && q.vertexFn !== DRIP.VERTEX) || d.texture === 0xff) return;
    const entry = this.tex.entries[d.texture];
    if (!entry || !entry.frameCount) return;
    // The camera looks along -back; math_vec3Heading's angle a has that direction at (-sin a, -cos a) in x and z.
    const len = Math.hypot(back.x, back.z) || 1;
    const sinA = Math.fround(back.x / len);
    const cosA = Math.fround(back.z / len);
    // vertex function 14 particle_buildSquashQuad, 13 particle_buildDripQuad (with the frame's gFrameDelta)
    const vtx = q.vertexFn === DRIP.VERTEX ? dripQuad(q, sinA, cosA, delta) : squashQuad(q, sinA, cosA);
    const frame = Math.min(entry.frameCount - 1, Math.max(0, d.frame >> 16));
    const r = EFFECT_RENDER_MODES[d.renderModes & 0xff] ?? EFFECT_RENDER_MODES[0];
    const h = (QUAD_OTHER_MODE_H | (d.flags & QUAD_PARTICLE.TWO_CYCLE ? 0x100000 : 0)) >>> 0;
    const m = this.material(`e${d.texture}/${frame}`, entry.images[frame], (d.renderModes >> 8) & 0xff, h, (r[0] | r[1]) >>> 0);
    if (!m) return;
    const c0 = [d.rgba[0], d.rgba[1], d.rgba[2], d.rgba[3]];
    const c1 = [0xff, 0xff, 0xff, d.alpha];
    const pc = pickPrimColour(c0, c1, d.colorLevel, d.flags & QUAD_PARTICLE.PRIM_MODE ? d.primMode : 4);
    const ec = pickEnvColour(c0, c1, d.colorLevel, d.flags & QUAD_PARTICLE.ENV_MODE ? d.envMode : 5);
    const light = d.flags & QUAD_PARTICLE.LIGHTING ? lit(d.pos, q.maxLights) : null;
    const tc = quadTexCoords(entry.width, entry.height, q.flip);
    use(m);
    const k: number[] = [];
    for (let i = 0; i < 4; i++) {
      const p: Vec3 = [vtx[i * 3], vtx[i * 3 + 1], vtx[i * 3 + 2]];
      k.push(vertex(p, (tc[i][0] / 64 + 0.5) / entry.width, (tc[i][1] / 64 + 0.5) / entry.height, pc, ec, light ? litShade(light(p)) : [1, 1, 1, 1]));
    }
    index.push(k[0], k[1], k[2], k[0], k[2], k[3]);
  }

  dispose() {
    this.geometry.dispose();
    this.screenGeometry.dispose();
    for (const t of this.textures.values()) t.dispose();
    for (const m of this.materials.values()) m.dispose();
  }
}

type VertexFn = (p: readonly number[], u: number, v: number, pc: readonly number[], ec: readonly number[], sc: readonly number[]) => number;

/**
 * The otherModeH of particle_drawQuadSprite and trail_drawMotionTrail: one cycle, perspective, bilerp (the dither bits
 * do not matter here).
 */
const QUAD_OTHER_MODE_H = (0x80000 | 0x2000 | 0xc00) >>> 0;
/** gTracerRenderSetupDl's G_CC_DECALRGBA in both cycles. */
const TRACER_COMBINE = { w0: 0xffffff, w1: 0xfffcf279 };
/** beam_drawTracer's math_gfxSetOtherMode: perspective, bilerp, G_TC_FILT, noise dither (gSpriteTlutMode: the decoded
 *  images need no TLUT) and G_RM_ZB_XLU_SURF, G_RM_ZB_XLU_SURF2. */
const TRACER_OTHER_MODE_H = (0x80000 | 0x2000 | 0xc00 | 0x80 | 0x20) >>> 0;
const TRACER_OTHER_MODE_L = 0x504a50;
