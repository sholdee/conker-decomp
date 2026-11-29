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
import { buildScene, type FilterMode } from '../../src/render/scene.ts';
import { levelLightFrame } from '../../src/formats/level/lights3d.ts';
import type { LevelScene } from '../../src/formats/level/types.ts';
import { initialRuntimeState, runtimeFrame, stepRuntime } from '../../src/runtime/model.ts';
import { withRenderModeTable } from '../../src/runtime/rendermode.ts';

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
   * The view's clock: game frames since the level start (the capture's frame count). The run-time state is stepped
   * that far before the render (light effects, texture scrolls, level texture binds). Default 0.
   */
  clock?: number;
  /**
   * A character model lit as the assembled level lights it (formats/level/lights3d.ts): the level's actor ambient and
   * directional colour and the point lights light_pickLights gives the level's placement of this character type that
   * is nearest to `pos` (the captured actor), with the level clock at `clock` and the capture's camera.
   */
  placement?: { level: number; type: number; pos: number[]; player: boolean };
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
}

export interface SceneResult {
  /** RGBA rows, top row first, (width * ss) x (height * ss), base64. */
  color: string;
  /** The same size: material index + 1 in R and G (low, high), part + 1 in B; 0 where nothing was drawn. */
  ids: string;
  materials: { combine: [number, number]; otherModeH: number; otherModeL: number; geometryMode: number; renderMode: number; textures: number; triangles: number }[];
  warnings: string[];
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
  let materials = v.mesh.materials;
  const rt0 = v.runtime;
  let s0 = rt0 ? initialRuntimeState(rt0) : undefined;
  if (rt0 && s0) for (let k = 0; k < (spec.clock ?? 0); k++) s0 = stepRuntime(rt0, s0);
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
  if (frame) applyRuntimeFrame(built, v, frame, 'game');
  if (spec.placement) {
    const pl = spec.placement;
    const scene = (await ex!.decode(ex!.asset(`lvl/${pl.level}`)!)).value as LevelScene;
    const geo = (await ex!.decode(ex!.asset(`t/4/${pl.level}`)!)).value as DecodedModel;
    let gs = geo.runtime ? initialRuntimeState(geo.runtime) : undefined;
    if (geo.runtime && gs) for (let k = 0; k < (spec.clock ?? 0); k++) gs = stepRuntime(geo.runtime, gs);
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
      const l = levelLightFrame(scene, geo.runtime, gs, camera).character(best);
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
  r.render(scene, cam);
  r.autoClear = true;
  const ids = readPixels(r, target, W, H);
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
  };
}

const api = { load, render };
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
