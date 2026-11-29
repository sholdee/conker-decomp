// Turns an interpreted display list (DlResult) into three.js objects with N64-accurate materials.
// Shared by every model view; the levels view builds on the same functions.

import * as THREE from 'three';
import type { DlMaterial, DlResult } from '../n64/dl.ts';
import { buildShader, MAX_POINT_LIGHTS, type BlendFactor, type ShaderSource } from '../n64/combiner.ts';
import type { DecodedImage } from '../n64/texprovider.ts';

/** Lights used when the game's own lights are not known (they come from the level at run time). */
export const DEFAULT_LIGHTS = {
  /** Ambient colour, 0-1. */
  ambient: [0.62, 0.62, 0.62] as [number, number, number],
  /** One directional light, 0-1, and its direction in view space (from the surface to the light). */
  color: [0.5, 0.5, 0.5] as [number, number, number],
  direction: [0.35, 0.55, 0.75] as [number, number, number],
};

/** Texture filter: what the RDP does (the material's own G_TF mode), plain bilinear or nearest. */
export type FilterMode = 'n64' | 'bilinear' | 'nearest';
const FILTER: Record<Exclude<FilterMode, 'n64'>, number> = { nearest: 0, bilinear: 1 };

/**
 * The shader filter the RDP uses for a material: G_TF_POINT samples one texel; G_TF_BILERP is the
 * three-point filter. G_TF_AVERAGE (the mean of a 2x2 block) is shown as the three-point filter.
 * src: include/2.0L/PR/gbi.h (G_MDSFT_TEXTFILT)
 */
export const n64Filter = (m: DlMaterial): number => (((m.otherModeH >>> 12) & 3) === 0 ? 0 : 2);

export interface SceneOptions {
  filter: FilterMode;
  lighting: boolean;
  wireframe: boolean;
}

const FACTOR: Record<BlendFactor, THREE.BlendingDstFactor> = {
  zero: THREE.ZeroFactor,
  one: THREE.OneFactor,
  srcAlpha: THREE.SrcAlphaFactor,
  oneMinusSrcAlpha: THREE.OneMinusSrcAlphaFactor,
};

const rgba = (c: { r: number; g: number; b: number; a: number }) => new THREE.Vector4(c.r / 255, c.g / 255, c.b / 255, c.a / 255);

export interface BuiltGroup {
  mesh: THREE.Mesh;
  part: number;
  material: number;
  shader: ShaderSource;
}

/**
 * A point light of the game's light table (src: include/structs.h:PointLightGfx), in shader terms: colour
 * 0-1, position in view space, the radius byte, and for an actor's light the unit direction towards the
 * light in view space (absent or 0: none).
 */
export interface ScenePointLight {
  color: [number, number, number];
  position: [number, number, number];
  radius: number;
  direction?: [number, number, number];
}

/** Lights in shader terms: colours 0-1, direction in view space (towards the light). */
export interface SceneLights {
  ambient: [number, number, number];
  color: [number, number, number];
  direction: [number, number, number];
  /** Point lights (none by default: they depend on where the camera and the object are). */
  points?: ScenePointLight[];
  /**
   * True when these are all the lights the game uses for the draw: vertices without a normal are then lit
   * too (ambient plus point lights), as the microcode lights the level meshes. Default: such vertices keep
   * their colour.
   */
  complete?: boolean;
}

/** G_MW_FOG: the fog factor of a vertex is clip z / w * multiplier + offset, clamped to 0-255. */
export interface SceneFog {
  multiplier: number;
  offset: number;
}

export interface BuiltScene {
  root: THREE.Group;
  groups: BuiltGroup[];
  materials: THREE.ShaderMaterial[];
  textures: (THREE.DataTexture | null)[];
  bounds: THREE.Box3;
  setOptions(o: SceneOptions): void;
  /** Replaces the pixels of image `index` (a runtime slot bound to another texture). */
  setImage(index: number, img: DecodedImage | null): void;
  /** Per material, the texel offsets of its two tiles (absent: 0). */
  setTileOffsets(offsets: Map<number, [[number, number], [number, number]]>): void;
  /** Prim, env and fog colours for every material (0-255). */
  setColours(c: { prim: Rgba; env: Rgba; fog: Rgba }): void;
  setLights(l: SceneLights): void;
  /** The fog range for materials drawn with G_FOG (default: no fog). */
  setFog(f: SceneFog): void;
  /**
   * Render pixels per pixel of the picture, for the level of detail of mip-mapped and detail textures
   * (default 1: the level of detail follows the size the model has on the screen).
   */
  setLodScale(scale: number): void;
  dispose(): void;
}

type Rgba = { r: number; g: number; b: number; a: number };

/** One GPU texture per decoded image. Sampling is done with texelFetch, so no filtering or wrapping here. */
export function makeTexture(img: DecodedImage): THREE.DataTexture {
  const t = new THREE.DataTexture(img.rgba, img.width, img.height, THREE.RGBAFormat, THREE.UnsignedByteType);
  t.magFilter = t.minFilter = THREE.NearestFilter;
  t.generateMipmaps = false;
  t.colorSpace = THREE.NoColorSpace;
  t.needsUpdate = true;
  return t;
}

export function makeMaterial(m: DlMaterial, textures: (THREE.DataTexture | null)[]): { material: THREE.ShaderMaterial; shader: ShaderSource } {
  const shader = buildShader(m);
  const tex = (i: number) => (m.tiles[i].image >= 0 ? textures[m.tiles[i].image] : null);
  const t0 = shader.usesTexel0 ? tex(0) : null;
  const t1 = shader.usesTexel1 ? tex(1) : null;
  const size = (t: THREE.DataTexture | null) => (t ? new THREE.Vector2(t.image.width, t.image.height) : new THREE.Vector2(1, 1));
  const s = shader.state;
  const material = new THREE.ShaderMaterial({
    glslVersion: THREE.GLSL3,
    vertexShader: shader.vertex,
    fragmentShader: shader.fragment,
    uniforms: {
      uPrim: { value: rgba(m.prim) },
      uEnv: { value: rgba(m.env) },
      uFog: { value: rgba(m.fog) },
      uBlend: { value: rgba(m.blend) },
      uLod: { value: new THREE.Vector2(0, m.primLodFrac / 255) },
      uLodScale: { value: 1 },
      // The RDP keeps 5 bits of the minimum level (gDPSetPrimColor's m): a fraction of 32.
      uMinLevel: { value: (m.primMinLevel & 0x1f) / 32 },
      uK: { value: new THREE.Vector2(m.k4 / 255, m.k5 / 255) },
      uKeyCenter: { value: new THREE.Vector3(0, 0, 0) },
      uKeyScale: { value: new THREE.Vector3(0, 0, 0) },
      uFilter: { value: n64Filter(m) },
      uWire: { value: 0 },
      uTex0: { value: t0 },
      uTex1: { value: t1 },
      uSize0: { value: size(t0) },
      uSize1: { value: size(t1) },
      uAmbient: { value: new THREE.Vector3(...DEFAULT_LIGHTS.ambient) },
      uLightColor: { value: new THREE.Vector3(...DEFAULT_LIGHTS.color) },
      uLightDir: { value: new THREE.Vector3(...DEFAULT_LIGHTS.direction).normalize() },
      uLighting: { value: 1 },
      uLightAll: { value: 0 },
      uPointCount: { value: 0 },
      uPointPos: { value: Array.from({ length: MAX_POINT_LIGHTS }, () => new THREE.Vector3()) },
      uPointColor: { value: Array.from({ length: MAX_POINT_LIGHTS }, () => new THREE.Vector3()) },
      uPointDir: { value: Array.from({ length: MAX_POINT_LIGHTS }, () => new THREE.Vector3()) },
      uPointRange: { value: new Array<number>(MAX_POINT_LIGHTS).fill(0) },
      uFogParams: { value: new THREE.Vector2(0, 0) },
      uTile0Off: { value: new THREE.Vector2(0, 0) },
      uTile1Off: { value: new THREE.Vector2(0, 0) },
    },
    // The N64 has no notion of a missing texel: a texel input without a loaded texture reads white.
    side: s.cull === 'back' ? THREE.FrontSide : s.cull === 'front' ? THREE.BackSide : THREE.DoubleSide,
    depthTest: s.depthTest,
    depthWrite: s.depthWrite,
    transparent: !!s.blend,
    polygonOffset: s.decal,
    polygonOffsetFactor: -2,
    polygonOffsetUnits: -2,
  });
  if (s.blend) {
    material.blending = THREE.CustomBlending;
    material.blendEquation = THREE.AddEquation;
    material.blendSrc = FACTOR[s.blend.src] as THREE.BlendingSrcFactor;
    material.blendDst = FACTOR[s.blend.dst];
    material.blendSrcAlpha = THREE.OneFactor as THREE.BlendingSrcFactor;
    material.blendDstAlpha = THREE.OneFactor;
  } else {
    material.blending = THREE.NoBlending;
  }
  material.visible = s.cull !== 'both';
  return { material, shader };
}

/** Shared vertex attributes of a mesh. */
export function makeAttributes(mesh: DlResult): Record<string, THREE.BufferAttribute> {
  return {
    position: new THREE.BufferAttribute(mesh.positions, 3),
    normal: new THREE.BufferAttribute(mesh.normals, 3),
    aColor: new THREE.BufferAttribute(mesh.colors, 4, true),
    aUv: new THREE.BufferAttribute(mesh.uvs, 2),
  };
}

export function buildScene(mesh: DlResult, images: (DecodedImage | null)[]): BuiltScene {
  const root = new THREE.Group();
  const textures = images.map((i) => (i ? makeTexture(i) : null));
  const built = mesh.materials.map((m) => makeMaterial(m, textures));
  const attrs = makeAttributes(mesh);
  const groups: BuiltGroup[] = [];
  const geometries: THREE.BufferGeometry[] = [];
  const bounds = new THREE.Box3();
  mesh.groups.forEach((g, order) => {
    const geo = new THREE.BufferGeometry();
    for (const [k, a] of Object.entries(attrs)) geo.setAttribute(k, a);
    geo.setIndex(new THREE.BufferAttribute(g.indices, 1));
    // Bounds of the vertices this group uses (the attributes are shared by every group).
    const box = new THREE.Box3();
    const v = new THREE.Vector3();
    for (let i = 0; i < g.indices.length; i++) {
      const k = g.indices[i] * 3;
      box.expandByPoint(v.set(mesh.positions[k], mesh.positions[k + 1], mesh.positions[k + 2]));
    }
    geo.boundingBox = box;
    geo.boundingSphere = box.getBoundingSphere(new THREE.Sphere());
    geometries.push(geo);
    const { material, shader } = built[g.material];
    const obj = new THREE.Mesh(geo, material);
    // Opaque surfaces first, then decals, then blended surfaces, each in display list order.
    obj.renderOrder = shader.state.layer * 100000 + order;
    obj.userData = { part: g.part, material: g.material };
    root.add(obj);
    groups.push({ mesh: obj, part: g.part, material: g.material, shader });
    if (!box.isEmpty()) bounds.union(box);
  });
  const materials = built.map((b) => b.material);
  const own = mesh.materials.map(n64Filter);
  // Textures made for swapped images, cached by their pixel arrays.
  const swapped = new Map<Uint8Array, THREE.DataTexture>();
  return {
    root,
    groups,
    materials,
    textures,
    bounds,
    setOptions(o) {
      materials.forEach((m, i) => {
        m.uniforms.uFilter.value = o.filter === 'n64' ? own[i] : FILTER[o.filter];
        m.uniforms.uLighting.value = o.lighting ? 1 : 0;
        m.uniforms.uWire.value = o.wireframe ? 1 : 0;
        m.wireframe = o.wireframe;
      });
    },
    setImage(index, img) {
      let t: THREE.DataTexture | null = null;
      if (img) {
        t = swapped.get(img.rgba) ?? null;
        if (!t) swapped.set(img.rgba, (t = makeTexture(img)));
      }
      mesh.materials.forEach((m, i) => {
        const u = materials[i].uniforms;
        const sh = built[i].shader;
        for (const k of [0, 1] as const) {
          if (m.tiles[k].image !== index || !(k ? sh.usesTexel1 : sh.usesTexel0)) continue;
          u[`uTex${k}`].value = t;
          u[`uSize${k}`].value = t ? new THREE.Vector2(t.image.width, t.image.height) : new THREE.Vector2(1, 1);
        }
      });
    },
    setTileOffsets(offsets) {
      materials.forEach((m, i) => {
        const o = offsets.get(i);
        m.uniforms.uTile0Off.value.set(o?.[0][0] ?? 0, o?.[0][1] ?? 0);
        m.uniforms.uTile1Off.value.set(o?.[1][0] ?? 0, o?.[1][1] ?? 0);
      });
    },
    setColours(c) {
      for (const m of materials) {
        m.uniforms.uPrim.value = rgba(c.prim);
        m.uniforms.uEnv.value = rgba(c.env);
        m.uniforms.uFog.value = rgba(c.fog);
      }
    },
    setLights(l) {
      for (const m of materials) {
        m.uniforms.uAmbient.value.set(...l.ambient);
        m.uniforms.uLightColor.value.set(...l.color);
        m.uniforms.uLightDir.value.set(...l.direction).normalize();
        const pts = (l.points ?? []).slice(0, MAX_POINT_LIGHTS);
        m.uniforms.uLightAll.value = l.complete ? 1 : 0;
        m.uniforms.uPointCount.value = pts.length;
        pts.forEach((p, i) => {
          m.uniforms.uPointPos.value[i].set(...p.position);
          m.uniforms.uPointColor.value[i].set(...p.color);
          const d = m.uniforms.uPointDir.value[i].set(...(p.direction ?? [0, 0, 0]));
          if (d.lengthSq() > 0) d.normalize();
          // src: pointlight.c:light_getLitColourAt (range = radius * 2048)
          m.uniforms.uPointRange.value[i] = p.radius * 2048;
        });
      }
    },
    setFog(f) {
      for (const m of materials) m.uniforms.uFogParams.value.set(f.multiplier, f.offset);
    },
    setLodScale(scale) {
      for (const m of materials) m.uniforms.uLodScale.value = scale;
    },
    dispose() {
      for (const g of geometries) g.dispose();
      for (const m of materials) m.dispose();
      for (const t of textures) t?.dispose();
      for (const t of swapped.values()) t.dispose();
    },
  };
}
