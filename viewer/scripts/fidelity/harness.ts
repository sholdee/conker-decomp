// Browser side of the fidelity check: renders one explorer asset the way its view does (the same decoder,
// buildScene and applyRuntimeFrame), but with the camera, viewport and frame size of a game capture, into
// an offscreen target. scripts/fidelity/render.ts drives it through window.fidelity.
//
// A scene can also inject state that the capture's display list gave (lights, colours, geometry mode,
// bone matrices). The comparison then shows how much of a difference comes from run-time state that the
// view does not have, and how much from the renderer.

import * as THREE from 'three';
import { Explorer } from '../../src/core/explorer.ts';
import { loadRom } from '../../src/core/rom.ts';
import { FORMATS } from '../../src/formats/index.ts';
import { applyRuntimeFrame } from '../../src/formats/model/applyframe.ts';
import type { DecodedModel } from '../../src/formats/model/common.ts';
import { decodeCharacterModel } from '../../src/formats/model/index.ts';
import type { DlColor } from '../../src/n64/dl.ts';
import { installN64Clip } from '../../src/render/n64clip.ts';
import { buildScene, type FilterMode } from '../../src/render/scene.ts';
import { levelLightFrame } from '../../src/formats/level/lights3d.ts';
import type { LevelScene } from '../../src/formats/level/types.ts';
import { initialRuntimeState, runtimeFrame, stepRuntime } from '../../src/runtime/model.ts';
import { withRenderModeTable } from '../../src/runtime/rendermode.ts';
import { texScrollClock } from '../../src/runtime/scroll.ts';
import { LevelContent, levelModelJobs } from '../../src/formats/level/scene3d.ts';

export interface SceneSpec {
  /** Explorer asset id: t/4/<level> (level geometry) or t/1/<character type> (character model). */
  asset: string;
  /** Frame size in pixels and the supersampling factor. */
  width: number;
  height: number;
  ss: number;
  /** The game's projection and view matrices, N64 order (row vectors). */
  proj: number[];
  view: number[];
  /** The game's viewport (G_MV_VIEWPORT: scale and translation, 10.2 fixed point). */
  viewport: { scale: number[]; trans: number[] };
  scissor?: { ulx: number; uly: number; lrx: number; lry: number };
  /** Character models: the bone matrices of the capture, by matrix slot (model to world). */
  pose?: (number[] | null)[];
  /**
   * The level clock of the capture. `frames`: game frames since the level start (the capture's frame count); the
   * run-time state is stepped that far before the render (light effects, texture scrolls, level texture binds), two
   * ticks a frame. `tileSizes`: the frame's G_SETTILESIZE commands (uls, ult, lrs, lrt); with them the texture
   * scrolls take the tick count nearest to `frames * 2` at which they give these tile sizes
   * (runtime/scroll.ts:texScrollClock). Default: frame 0.
   */
  clock?: { frames: number; tileSizes?: number[][] };
  /**
   * A character model lit as the assembled level lights it (formats/level/lights3d.ts): the level's actor ambient and
   * directional colour and the point lights light_pickLights gives the level's placement of this character type that
   * is nearest to `pos` (the captured actor), with the level clock at `clock.frames` and the capture's camera.
   * `lightDir`: the directional light's direction in world space (towards the light), as light_easePlayerLight
   * puts it at rest for the game's own camera (src/game/Lighting/PlayerLight/playerlight.c); without it the light
   * comes from the capture's camera (formats/model/applyframe.ts:GAME_LIGHT_DIR).
   */
  placement?: { level: number; type: number; pos: number[]; player: boolean; lightDir?: number[] };
  /** Parts to show. Default: the parts the view shows when it opens. */
  parts?: number[];
  /** Injected state. Absent fields keep what the view shows by default. */
  lights?: {
    ambient: number[];
    directional: number[];
    /** Towards the light, in world space (the space of the model view matrix). */
    direction: number[];
    /**
     * Point lights as the game's light table has them (src: pointlight.c:light_fillGfxLight): colour 0-1,
     * position in view space, radius byte, and PointLightGfx.dir, a direction in world space (the microcode
     * uses it only under geometry mode bit 0x400000).
     */
    points?: { color: number[]; position: number[]; radius: number; direction: number[] }[];
  };
  /** G_MW_FOG. */
  fog?: { multiplier: number; offset: number };
  colours?: { prim?: DlColor; env?: DlColor; fog?: DlColor };
  /**
   * Geometry mode bits that the game's draw code sets before the display lists (G_LIGHTING and bit 0x400000 of
   * an actor: src/game/Actor/ObjectUpdate/objectupdate.c:actor_emitModel), as the capture has them: every
   * material gets `value` in the bits of `mask`.
   */
  geometryModeSet?: { mask: number; value: number };
  renderModeTable?: string;
  filter?: FilterMode;
  lighting?: boolean;
  /** Experiments: a minimum level of detail (0-1) instead of the materials' own. */
  minLevel?: number;
  /** Moves the image by a part of a pixel (x to the right, y down), to test the pixel grid. */
  pixelOffset?: [number, number];
  /** False: without the clipped pass (render/n64clip.ts), as the renderer was before it. Default: with it, as the views. */
  clip?: boolean;
  /** False: the combiner, the texture filter and the blender with real numbers instead of the RDP's bytes. */
  rdpMath?: boolean;
}

export interface SceneResult {
  /** RGBA rows, top row first, (width * ss) x (height * ss), base64. */
  color: string;
  /** The same size: material index + 1 in R and G (low, high), part + 1 in B; 0 where nothing was drawn. */
  ids: string;
  materials: { combine: [number, number]; otherModeH: number; otherModeL: number; geometryMode: number; renderMode: number; textures: number; triangles: number }[];
  warnings: string[];
  /** The tick count the texture scrolls took (SceneSpec.clock.tileSizes). */
  clockTicks?: number;
}

let ex: Explorer | undefined;
let renderer: THREE.WebGLRenderer | undefined;

async function load(bytes: Uint8Array): Promise<string> {
  ex = new Explorer(await loadRom(bytes), FORMATS);
  return ex.version.id;
}

function b64(a: Uint8Array): string {
  let s = '';
  for (let i = 0; i < a.length; i += 0x8000) s += String.fromCharCode(...a.subarray(i, i + 0x8000));
  return btoa(s);
}

/** Reads a render target as rows from the top. */
function readPixels(r: THREE.WebGLRenderer, rt: THREE.WebGLRenderTarget, w: number, h: number): Uint8Array {
  const px = new Uint8Array(w * h * 4);
  r.readRenderTargetPixels(rt, 0, 0, w, h, px);
  const out = new Uint8Array(w * h * 4);
  for (let y = 0; y < h; y++) out.set(px.subarray((h - 1 - y) * w * 4, (h - y) * w * 4), y * w * 4);
  return out;
}

async function decode(spec: SceneSpec): Promise<DecodedModel> {
  if (!ex) throw new Error('no ROM loaded');
  const a = ex.asset(spec.asset);
  if (!a) throw new Error(`no asset ${spec.asset}`);
  if (spec.pose) {
    if (a.path?.[0] !== 1) throw new Error('a pose needs a character model (t/1/<type>)');
    return decodeCharacterModel(ex.unpacked(a), a.path[1], ex, spec.pose.map((m) => m ?? undefined)).value;
  }
  return (await ex.decode(a)).value as DecodedModel;
}

async function render(spec: SceneSpec): Promise<SceneResult> {
  const v = await decode(spec);
  const warnings: string[] = [];
  let clockTicks: number | undefined;
  let materials = v.mesh.materials;
  const rt0 = v.runtime;
  // The level clock: the run-time state stepped `frames` game frames (light effects, level texture binds, the face).
  let s0 = rt0 ? initialRuntimeState(rt0) : undefined;
  if (rt0 && s0) for (let k = 0; k < (spec.clock?.frames ?? 0); k++) s0 = stepRuntime(rt0, s0);
  // The texture scrolls: with the frame's tile sizes, the tick count nearest to two ticks a frame at which they give
  // these tile sizes (the game's ticks per frame vary; the scrolls show the ticks it really counted).
  if (rt0 && s0 && spec.clock?.tileSizes) {
    const rect = (r: number[]) => ({ uls: r[0], ult: r[1], lrs: r[2], lrt: r[3] });
    const scrolled = rt0.scrolls.filter((t) => t.kind === 'texScroll');
    const fileRects = v.mesh.materials.flatMap((m) => m.tiles.map((t) => ({ uls: t.uls, ult: t.ult, lrs: t.lrs, lrt: t.lrt })));
    const ticks = texScrollClock(scrolled, fileRects, spec.clock.tileSizes.map(rect), spec.clock.frames * 2);
    clockTicks = ticks;
    // (runtimeFrame takes the scroll phase from scrollTicks when it is set. The frame stays the frame count: the level
    // tint counts frames, texturetint.c:texture_updateTint)
    if (ticks !== undefined) s0 = { ...s0, scrollTicks: ticks };
    else if (scrolled.length) warnings.push('clock: no tick count gives the tile sizes of the frame');
  }
  // The camera as light_pickLights reads it: the eye and a point ahead of it, from the game's view matrix (an N64
  // matrix is the column-major array of its transpose: the inverse's translation is the eye, its third row the
  // direction behind the camera).
  const viewInv = new THREE.Matrix4().fromArray(spec.view).invert().elements;
  const eye: [number, number, number] = [viewInv[12], viewInv[13], viewInv[14]];
  const camera = { eye, target: [eye[0] - viewInv[8] * 1000, eye[1] - viewInv[9] * 1000, eye[2] - viewInv[10] * 1000] as [number, number, number] };
  const frame = rt0 && s0 ? runtimeFrame(rt0, s0, { camera }) : undefined;
  const table = spec.renderModeTable ?? frame?.renderModeTable;
  if (table && table !== rt0?.renderModes.initial) materials = withRenderModeTable(materials, table);
  const gm = spec.geometryModeSet;
  if (gm) materials = materials.map((m) => ({ ...m, geometryMode: ((m.geometryMode & ~gm.mask) | (gm.value & gm.mask)) >>> 0 }));
  const mesh = materials === v.mesh.materials ? v.mesh : { ...v.mesh, materials };
  const built = buildScene(mesh, v.images);
  built.setOptions({ filter: spec.filter ?? 'n64', lighting: spec.lighting ?? true, wireframe: false });
  // (optional calls: the baseline of results-baseline.tsv is the renderer before it had them)
  built.setLodScale?.(spec.ss);
  if (spec.minLevel !== undefined) for (const m of built.materials) m.uniforms.uMinLevel.value = spec.minLevel;
  if (spec.rdpMath === false) for (const m of built.materials) m.uniforms.uRdpMath.value = 0;
  if (frame) applyRuntimeFrame(built, v, frame, 'game');
  if (spec.placement) {
    const pl = spec.placement;
    const scene = (await ex!.decode(ex!.asset(`lvl/${pl.level}`)!)).value as LevelScene;
    const geo = (await ex!.decode(ex!.asset(`t/4/${pl.level}`)!)).value as DecodedModel;
    let gs = geo.runtime ? initialRuntimeState(geo.runtime) : undefined;
    if (geo.runtime && gs) for (let k = 0; k < (spec.clock?.frames ?? 0); k++) gs = stepRuntime(geo.runtime, gs);
    const d2 = (c: LevelScene['characters'][number]) => (c.pos[0] - pl.pos[0]) ** 2 + (c.pos[1] - pl.pos[1]) ** 2 + (c.pos[2] - pl.pos[2]) ** 2;
    let best = -1;
    scene.characters.forEach((c, i) => {
      if (c.type === pl.type && !c.skipped && (best < 0 || d2(c) < d2(scene.characters[best]))) best = i;
    });
    // The player: the scene places player 1 with the level's player type; the game may draw it with another model
    // of the same character (Conker's model 1).
    if (best < 0 && pl.player) best = scene.characters.findIndex((c) => c.player === 1);
    if (best < 0) warnings.push(`no placement of type ${pl.type} in level ${pl.level}`);
    else {
      warnings.push(`placement ${best} (record ${scene.characters[best].record}), ${Math.sqrt(d2(scene.characters[best])).toFixed(0)} units from the captured actor`);
      let l = levelLightFrame(scene, geo.runtime, gs, camera).character(best);
      if (pl.lightDir) {
        // (world space to the view space that SceneLights.direction is in)
        const d = new THREE.Vector3(...(pl.lightDir as [number, number, number])).transformDirection(new THREE.Matrix4().fromArray(spec.view));
        l = { ...l, direction: d.toArray() as [number, number, number] };
      }
      const c255 = (c: number[]) => c.map((x) => Math.round(x * 255)).join(',');
      warnings.push(`ambient ${c255(l.ambient)} directional ${c255(l.color)} points ${(l.points ?? []).map((p) => `r${p.radius} ${c255(p.color)}`).join(' ')}`);
      built.setLights(l);
    }
  }

  // The camera: the game's matrices as they are. An N64 matrix (row vectors, row-major) has the same 16
  // numbers in the same order as the column-major array of its transpose, which is what three.js takes.
  const cam = new THREE.Camera();
  cam.matrixAutoUpdate = false;
  cam.matrixWorldAutoUpdate = false;
  cam.projectionMatrix.fromArray(spec.proj);
  cam.projectionMatrixInverse.copy(cam.projectionMatrix).invert();
  cam.matrixWorldInverse.fromArray(spec.view);
  cam.matrixWorld.copy(cam.matrixWorldInverse).invert();

  if (spec.colours) {
    const c = frame?.colours ?? { prim: { r: 0, g: 0, b: 0, a: 255 }, env: { r: 0, g: 0, b: 0, a: 255 }, fog: { r: 0, g: 0, b: 0, a: 255 } };
    built.setColours({ prim: spec.colours.prim ?? c.prim, env: spec.colours.env ?? c.env, fog: spec.colours.fog ?? c.fog });
  }
  if (spec.lights) {
    type V3 = [number, number, number];
    const toView = (v: number[]): V3 => {
      const d = new THREE.Vector3(...(v as V3));
      return d.lengthSq() > 0 ? (d.transformDirection(cam.matrixWorldInverse).toArray() as V3) : [0, 0, 0];
    };
    const d = toView(spec.lights.direction);
    built.setLights({
      ambient: spec.lights.ambient as V3,
      color: spec.lights.directional as V3,
      direction: d[0] || d[1] || d[2] ? d : [0, 0, 1],
      // The renderer takes point lights in the mesh's world space (render/scene.ts:ScenePointLight); the game's
      // table has the positions in view space.
      points: spec.lights.points?.map((p) => ({
        pos: new THREE.Vector3(...(p.position as V3)).applyMatrix4(cam.matrixWorld).toArray() as V3,
        radius: p.radius,
        color: p.color as V3,
        dir: p.direction as V3,
      })),
    });
  }
  if (spec.fog) built.setFog?.(spec.fog);

  const shown = new Set(spec.parts ?? v.parts.filter((p) => !p.hidden).map((p) => p.index));
  for (const g of built.groups) {
    g.mesh.visible = shown.has(g.part) && g.mesh.material !== undefined && (g.mesh.material as THREE.Material).visible;
    g.mesh.frustumCulled = false;
  }

  const W = spec.width * spec.ss;
  const H = spec.height * spec.ss;
  renderer ??= new THREE.WebGLRenderer({ antialias: false, preserveDrawingBuffer: true });
  const r = renderer;
  r.setPixelRatio(1);
  r.outputColorSpace = THREE.LinearSRGBColorSpace;
  const target = new THREE.WebGLRenderTarget(W, H, { samples: 0, colorSpace: THREE.NoColorSpace, depthBuffer: true });
  // The N64 viewport: x = trans.x + ndc.x * scale.x, y = trans.y - ndc.y * scale.y (y down), in quarter pixels.
  const vs = spec.viewport.scale;
  const vt = spec.viewport.trans;
  const left = (vt[0] - vs[0]) / 4 + (spec.pixelOffset?.[0] ?? 0);
  const top = (vt[1] - vs[1]) / 4 + (spec.pixelOffset?.[1] ?? 0);
  const vw = (vs[0] * 2) / 4;
  const vh = (vs[1] * 2) / 4;
  target.viewport.set(left * spec.ss, (spec.height - top - vh) * spec.ss, vw * spec.ss, vh * spec.ss);
  const sc = spec.scissor ?? { ulx: 0, uly: 0, lrx: spec.width, lry: spec.height };
  target.scissor.set(sc.ulx * spec.ss, (spec.height - sc.lry) * spec.ss, (sc.lrx - sc.ulx) * spec.ss, (sc.lry - sc.uly) * spec.ss);
  target.scissorTest = true;

  const scene = new THREE.Scene();
  scene.add(built.root);
  // as the views do: the triangles that the microcode's clipper cuts are drawn as its fans
  const clip = installN64Clip(scene);
  clip.enabled = spec.clip ?? true;
  r.setClearColor(0x000000, 0);
  const clearAll = () => {
    // clear the whole target, then draw inside the game's scissor rectangle only
    target.scissorTest = false;
    r.setRenderTarget(target);
    r.clear();
    target.scissorTest = true;
    r.setRenderTarget(null);
    r.setRenderTarget(target);
  };
  clearAll();
  r.autoClear = false;
  r.render(scene, cam);
  const color = readPixels(r, target, W, H);

  // The identity pass: the same geometry and depth state, each material drawn in a flat colour that encodes it.
  const idMaterials: THREE.Material[] = [];
  const saved = built.groups.map((g) => g.mesh.material);
  for (const g of built.groups) {
    const m = g.mesh.material as THREE.ShaderMaterial;
    const id = g.material + 1;
    const im = new THREE.ShaderMaterial({
      glslVersion: THREE.GLSL3,
      vertexShader: 'void main() { gl_Position = projectionMatrix * modelViewMatrix * vec4(position, 1.0); }',
      fragmentShader: 'precision highp float; uniform vec3 uId; out vec4 fragColor; void main() { fragColor = vec4(uId, 1.0); }',
      uniforms: { uId: { value: new THREE.Vector3((id & 0xff) / 255, (id >> 8) / 255, Math.min(255, g.part + 1) / 255) } },
      side: m.side,
      depthTest: m.depthTest,
      depthWrite: m.depthWrite,
      polygonOffset: m.polygonOffset,
      polygonOffsetFactor: m.polygonOffsetFactor,
      polygonOffsetUnits: m.polygonOffsetUnits,
      blending: THREE.NoBlending,
    });
    idMaterials.push(im);
    g.mesh.material = im;
  }
  clearAll();
  // (the identity materials draw every triangle whole)
  clip.enabled = false;
  r.render(scene, cam);
  r.autoClear = true;
  const ids = readPixels(r, target, W, H);
  clip.dispose();
  built.groups.forEach((g, i) => (g.mesh.material = saved[i]));
  for (const m of idMaterials) m.dispose();
  r.setRenderTarget(null);
  target.dispose();
  built.dispose();

  const tris = new Map<number, number>();
  for (const g of mesh.groups) if (shown.has(g.part)) tris.set(g.material, (tris.get(g.material) ?? 0) + g.indices.length / 3);
  return {
    color: b64(color),
    ids: b64(ids),
    materials: mesh.materials.map((m, i) => ({
      combine: [m.combine.w0, m.combine.w1],
      otherModeH: m.otherModeH,
      otherModeL: m.otherModeL,
      geometryMode: m.geometryMode,
      renderMode: m.renderMode,
      textures: (m.tiles[0].image >= 0 ? 1 : 0) + (m.tiles[1].image >= 0 ? 2 : 0),
      triangles: tris.get(i) ?? 0,
    })),
    warnings,
    clockTicks,
  };
}

/** An assembled level scene (lvl/<level>) drawn through LevelContent, the level view's own content and culling. */
export interface LevelSpec extends Omit<SceneSpec, 'asset' | 'pose' | 'parts'> {
  level: number;
  /** LevelContent.cull's options: the game's draw distances and frustum test, and the zone culling. */
  drawDistance: boolean;
  zoneCulling: boolean;
  /** Draw the characters spawned at load too (in the level view's pose). */
  characters: boolean;
}

export interface LevelResult {
  /** (width * ss) x (height * ss): B = 1 level mesh, 2 object, 3 character; R, G = its index + 1 (low, high). */
  ids: string;
  /** db_Object_array indices of the objects left visible by the culling. */
  objects: number[];
  /** The fields of view the culling took from the projection (degrees). */
  fov: [number, number] | null;
}

// The level view's content (scene3d.ts: LevelContent) with its own culling (visibility.ts), from the capture's
// camera. Only the identity pass is drawn: which level mesh, object or character is nearest at each sample.
async function renderLevel(spec: LevelSpec): Promise<LevelResult> {
  if (!ex) throw new Error('no ROM loaded');
  const a = ex.asset(`lvl/${spec.level}`);
  if (!a) throw new Error(`no asset lvl/${spec.level}`);
  const v = (await ex.decode(a)).value as LevelScene;
  const content = new LevelContent(v, { filter: 'n64', lighting: true }, {
    geometry: true, objects: true, characters: spec.characters, parts: false, object: (o) => o.drawn, character: (c) => c.atLoad,
  });
  for (const j of levelModelJobs(v, content, { characters: spec.characters })) {
    const m = ex.asset(j.id);
    if (m) j.add((await ex.decode(m)).value as DecodedModel);
  }
  const cam = new THREE.Camera();
  cam.matrixAutoUpdate = false;
  cam.matrixWorldAutoUpdate = false;
  cam.projectionMatrix.fromArray(spec.proj);
  cam.projectionMatrixInverse.copy(cam.projectionMatrix).invert();
  cam.matrixWorldInverse.fromArray(spec.view);
  cam.matrixWorld.copy(cam.matrixWorldInverse).invert();
  content.cull(cam, { drawDistance: spec.drawDistance, budget: Infinity, zoneCulling: spec.zoneCulling });
  const p = cam.projectionMatrix.elements;
  const fov: [number, number] | null = content.viewCameraOf(cam) ? [(Math.atan(-p[11] / p[0]) * 360) / Math.PI, (Math.atan(-p[11] / p[5]) * 360) / Math.PI] : null;

  const W = spec.width * spec.ss;
  const H = spec.height * spec.ss;
  renderer ??= new THREE.WebGLRenderer({ antialias: false, preserveDrawingBuffer: true });
  const r = renderer;
  r.setPixelRatio(1);
  r.outputColorSpace = THREE.LinearSRGBColorSpace;
  const target = new THREE.WebGLRenderTarget(W, H, { samples: 0, colorSpace: THREE.NoColorSpace, depthBuffer: true });
  const vs = spec.viewport.scale;
  const vt = spec.viewport.trans;
  const left = (vt[0] - vs[0]) / 4 + (spec.pixelOffset?.[0] ?? 0);
  const top = (vt[1] - vs[1]) / 4 + (spec.pixelOffset?.[1] ?? 0);
  target.viewport.set(left * spec.ss, (spec.height - top - (vs[1] * 2) / 4) * spec.ss, ((vs[0] * 2) / 4) * spec.ss, ((vs[1] * 2) / 4) * spec.ss);
  const sc = spec.scissor ?? { ulx: 0, uly: 0, lrx: spec.width, lry: spec.height };
  target.scissor.set(sc.ulx * spec.ss, (spec.height - sc.lry) * spec.ss, (sc.lrx - sc.ulx) * spec.ss, (sc.lry - sc.uly) * spec.ss);

  // The identity materials. Surfaces that write no depth are left out: the game's mask is its Z buffer.
  const objects = new Set<number>();
  const made: THREE.Material[] = [];
  const restore: [THREE.Mesh, THREE.Material | THREE.Material[], boolean][] = [];
  content.root.traverse((o) => {
    const m = o as THREE.Mesh;
    if (!m.isMesh) return;
    const pick = m.userData.pick as { kind: string; index: number } | undefined;
    const mat = m.material as THREE.Material;
    restore.push([m, m.material, m.visible]);
    if (!pick || !mat || !mat.depthWrite || !(mat as THREE.Material).visible) {
      m.visible = false;
      return;
    }
    const kind = pick.kind === 'mesh' ? 1 : pick.kind === 'object' ? 2 : 3;
    const id = pick.kind === 'mesh' ? 1 : pick.index + 1;
    if (kind === 2 && m.visible) objects.add(pick.index);
    const im = new THREE.ShaderMaterial({
      glslVersion: THREE.GLSL3,
      vertexShader: 'void main() { gl_Position = projectionMatrix * modelViewMatrix * vec4(position, 1.0); }',
      fragmentShader: 'precision highp float; uniform vec3 uId; out vec4 fragColor; void main() { fragColor = vec4(uId, 1.0); }',
      uniforms: { uId: { value: new THREE.Vector3((id & 0xff) / 255, (id >> 8) / 255, kind / 255) } },
      side: mat.side,
      depthTest: true,
      depthWrite: true,
      polygonOffset: mat.polygonOffset,
      polygonOffsetFactor: mat.polygonOffsetFactor,
      polygonOffsetUnits: mat.polygonOffsetUnits,
      blending: THREE.NoBlending,
    });
    made.push(im);
    m.material = im;
    m.frustumCulled = false;
  });
  const scene = new THREE.Scene();
  scene.add(content.root);
  r.setClearColor(0x000000, 0);
  target.scissorTest = false;
  r.setRenderTarget(target);
  r.clear();
  target.scissorTest = true;
  r.setRenderTarget(null);
  r.setRenderTarget(target);
  r.autoClear = false;
  r.render(scene, cam);
  r.autoClear = true;
  const ids = readPixels(r, target, W, H);
  r.setRenderTarget(null);
  target.dispose();
  for (const [m, mat, vis] of restore) {
    m.material = mat;
    m.visible = vis;
  }
  for (const m of made) m.dispose();
  content.dispose();
  return { ids: b64(ids), objects: [...objects].sort((x, y) => x - y), fov };
}

const api = { load, render, renderLevel };
declare global {
  interface Window {
    fidelity: typeof api;
  }
}
window.fidelity = api;

const input = document.getElementById('rom') as HTMLInputElement;
const status = document.getElementById('status')!;
input.addEventListener('change', async () => {
  const f = input.files?.[0];
  if (!f) return;
  try {
    status.textContent = `loaded ${await load(new Uint8Array(await f.arrayBuffer()))}`;
  } catch (e) {
    status.textContent = `error: ${(e as Error).message}`;
  }
});
