// The sprite particles of a ParticleWorld (runtime/particles/) on the three.js side: each one a texture rectangle facing
// the camera at its centre's depth, with the game's combiner, blender and colours. docs/formats/runtime.md, "Particles".
//
// src: src/game/Particle/SpriteParticle/spriteparticle.c:particle_drawSpriteParticle (the rectangle, its size,
//      gDPSetPrimDepth, the flips, PARTICLE_LIT)
// src: src/game/Particle/QuadParticle/quadparticle.c:particle_setCombineMode, gEffectRenderModes
// src: src/game/Effects/ObjectList/objectlist.c:effect_drawObjectGroup, effect_getDrawGroupTypes;
//      src/game/Game/MainLoop/mainloop.c:game_drawMainPass (the draw order)

import * as THREE from 'three';
import { COMBINE_MODES, EFFECT_RENDER_MODES } from '../gen/particles.ts';
import { combineExpr, renderState, type BlendFactor } from '../n64/combiner.ts';
import { decodeCombine, decodeOtherModeH } from '../n64/gbi.ts';
import type { DlMaterial } from '../n64/dl.ts';
import type { EffectTextureEntry } from '../formats/effecttextures/index.ts';
import type { ParticleWorld } from '../runtime/particles/world.ts';
import type { SpriteParticle, Vec3 } from '../runtime/particles/objects.ts';
import { PARTICLE, spriteEnvColor, spritePrimColor } from '../runtime/particles/sprite.ts';

/**
 * World units per unit of ParticleDesc.size, across and up. particle_drawSpriteParticle makes a rectangle of half size
 * size * (1 / w) * projScaleX * 16.949 pixels; the projection puts a world length L at depth w at
 * L * (halfWidth + 5) * cot(fovX / 2) / w pixels, and projScaleX is tan(60.6 / 2) / tan(fovX / 2) (view_widenFov,
 * scaleX 1 and perspScale 1 in a one-player view). So the half size in world units is size * 16.949 * tan(30.3 deg) /
 * 165, whatever the shot's FOV; up, with fovY 50 and halfHeight 120, size * 16.949 * tan(25 deg) / 125.
 */
export const SPRITE_WORLD_X = (16.94900131 * Math.tan((30.3 * Math.PI) / 180)) / 165;
export const SPRITE_WORLD_Y = (16.94900131 * Math.tan((25 * Math.PI) / 180)) / 125;

/** math_projectToScreen draws nothing at a depth of 6000 or more. */
const FAR_LIMIT = 6000;

/** effect_getDrawGroupTypes: the type ranges of draw groups 0, 1 and 2 (US numbering; the debug build numbers the types differently). */
const GROUPS: Record<number, [number, number]> = { 0: [0x01, 0x41], 1: [0x42, 0x4f], 2: [0x50, 0x58] };
/** game_drawMainPass without Camera.SpecialFlags bit 0: group 1, then group 0, then (after the second actor pass) group 2. */
const GROUP_ORDER = [1, 0, 2];

/** The sprite particles of `w` in the order the game draws them: by group, then list, then type, each list from its head. */
export function drawOrder(w: ParticleWorld): SpriteParticle[] {
  const out: SpriteParticle[] = [];
  for (const g of GROUP_ORDER) {
    const [first, last] = GROUPS[g];
    for (let list = 0; list < 2; list++)
      for (let type = first; type < last; type++) for (const o of w.lists[list][type] ?? []) if (!o.dead && o.kind === 'sprite') out.push(o);
  }
  return out;
}

/** The G_SETCOMBINE words of particle_setCombineMode(combiner) (the GCCc0w0 .. GCCc1w1 packing of gCombineModes). */
export function combineWords(combiner: number): { w0: number; w1: number } {
  const m = COMBINE_MODES[combiner] ?? COMBINE_MODES[0];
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

const VERTEX = /* glsl */ `
attribute vec4 prim;
attribute vec4 env;
varying vec2 vUv;
varying vec4 vPrim;
varying vec4 vEnv;
void main() {
  vUv = uv;
  vPrim = prim;
  vEnv = env;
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
void main() {
  vec4 t0 = texture2D(uTex, vUv);
  vec4 t1 = t0;
  vec4 uPrim = vPrim;
  vec4 uEnv = vEnv;
  vec4 shade = vec4(1.0);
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

/** The lit colour light_getLitColourAt gives a point (0-255 each). */
export type LitColour = (pos: Vec3) => [number, number, number];

export class ParticleLayer {
  readonly mesh: THREE.Mesh;
  private geometry = new THREE.BufferGeometry();
  private textures = new Map<string, THREE.DataTexture>();
  private materials = new Map<string, THREE.ShaderMaterial>();
  private list: THREE.ShaderMaterial[] = [];
  private entries: EffectTextureEntry[];

  constructor(entries: EffectTextureEntry[]) {
    this.entries = entries;
    this.mesh = new THREE.Mesh(this.geometry, this.list);
    this.mesh.frustumCulled = false;
    // Drawn after all the actors. The game draws groups 0 and 1 before the second (translucent) actor pass and group 2
    // after it (game_drawMainPass); the dust particles (type 0x52) are in group 2.
    this.mesh.renderOrder = 1e6;
  }

  private texture(index: number, frame: number): THREE.DataTexture | null {
    const key = `${index}/${frame}`;
    let t = this.textures.get(key);
    if (t) return t;
    const img = this.entries[index]?.images[frame] ?? null;
    if (!img) return null;
    t = new THREE.DataTexture(img.rgba, img.w, img.h, THREE.RGBAFormat);
    t.magFilter = THREE.LinearFilter;
    t.minFilter = THREE.LinearFilter;
    t.wrapS = t.wrapT = THREE.ClampToEdgeWrapping;
    t.colorSpace = THREE.NoColorSpace;
    t.needsUpdate = true;
    this.textures.set(key, t);
    return t;
  }

  private material(texture: number, frame: number, renderMode: number, flags: number): THREE.ShaderMaterial | null {
    const tex = this.texture(texture, frame);
    if (!tex) return null;
    const key = `${texture}/${frame}/${renderMode}/${flags & 0x100}`;
    let m = this.materials.get(key);
    if (m) return m;
    const { w0, w1 } = combineWords(renderMode >> 8);
    const om = spriteOtherModes(renderMode, flags);
    const twoCycle = decodeOtherModeH(om.h).cycleType === 1;
    const st = renderState({ otherModeH: om.h, otherModeL: om.l, geometryMode: 0 } as DlMaterial);
    m = new THREE.ShaderMaterial({
      uniforms: { uTex: { value: tex } },
      vertexShader: VERTEX,
      fragmentShader: fragment(w0, w1, twoCycle),
      transparent: true,
      depthTest: st.depthTest,
      depthWrite: st.depthWrite,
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

  /** Rebuilds the rectangles of `w` for `camera` (each facing it, at its centre's depth). `lit` gives PARTICLE_LIT's colour. */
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
    const index: number[] = [];
    this.geometry.clearGroups();
    this.list.length = 0;
    let run: { m: THREE.ShaderMaterial; start: number } | null = null;
    const c = new THREE.Vector3();
    for (const p of drawOrder(w)) {
      const d = p.desc;
      const at: Vec3 = d.flags & PARTICLE.USE_OFFSET ? [d.pos[0] + d.offset[0], d.pos[1] + d.offset[1], d.pos[2] + d.offset[2]] : d.pos;
      c.set(at[0], at[1], at[2]);
      const depth = -c.clone().sub(eye).dot(back);
      if (depth >= FAR_LIMIT || depth <= near) continue;
      const entry = this.entries[d.texture];
      if (!entry || !entry.frameCount) continue;
      const frame = Math.min(entry.frameCount - 1, Math.max(0, d.frame >> 16));
      const m = this.material(d.texture, frame, d.renderMode, d.flags);
      if (!m) continue;
      const hx = d.width * SPRITE_WORLD_X;
      const hy = d.height * SPRITE_WORLD_Y;
      const base = pos.length / 3;
      for (const [sx, sy] of [
        [-1, 1],
        [1, 1],
        [1, -1],
        [-1, -1],
      ]) {
        pos.push(c.x + right.x * hx * sx + up.x * hy * sy, c.y + right.y * hx * sx + up.y * hy * sy, c.z + right.z * hx * sx + up.z * hy * sy);
        // s runs left to right and t top to bottom; PARTICLE_FLIP_S / FLIP_T start them at the far edge.
        let u = sx < 0 ? 0 : 1;
        let v = sy > 0 ? 0 : 1;
        if (d.flags & PARTICLE.FLIP_S) u = 1 - u;
        if (d.flags & PARTICLE.FLIP_T) v = 1 - v;
        uv.push(u, v);
      }
      let pc = spritePrimColor(d);
      let ec = spriteEnvColor(d);
      if (d.flags & PARTICLE.LIT) ec = [...lit(at), d.alpha];
      pc = pc.map((x) => x / 255) as typeof pc;
      ec = ec.map((x) => x / 255) as typeof ec;
      for (let k = 0; k < 4; k++) {
        prim.push(...pc);
        env.push(...ec);
      }
      if (!run || run.m !== m) {
        if (run) this.geometry.addGroup(run.start, index.length - run.start, this.list.length - 1);
        this.list.push(m);
        run = { m, start: index.length };
      }
      index.push(base, base + 1, base + 2, base, base + 2, base + 3);
    }
    if (run) this.geometry.addGroup(run.start, index.length - run.start, this.list.length - 1);
    this.geometry.setAttribute('position', new THREE.Float32BufferAttribute(pos, 3));
    this.geometry.setAttribute('uv', new THREE.Float32BufferAttribute(uv, 2));
    this.geometry.setAttribute('prim', new THREE.Float32BufferAttribute(prim, 4));
    this.geometry.setAttribute('env', new THREE.Float32BufferAttribute(env, 4));
    this.geometry.setIndex(index);
    this.mesh.visible = index.length > 0;
  }

  dispose() {
    this.geometry.dispose();
    for (const t of this.textures.values()) t.dispose();
    for (const m of this.materials.values()) m.dispose();
  }
}
