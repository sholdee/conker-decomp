// The 3D viewport of a level scene: the level meshes, the placed objects and characters (one three.js mesh per
// instance and material group, sharing the geometry and materials of their model), the sky pass, the overlays, picking,
// a draw budget and the game's draw distances. Models arrive one by one (the view decodes them in the worker and hands
// them over); every change only asks for one more frame.

import * as THREE from 'three';
import type { DecodedModel } from '../model/common.ts';
import { CameraRig } from '../../render/camera.ts';
import { buildScene, type BuiltScene, type FilterMode, type SceneLights } from '../../render/scene.ts';
import { initialRuntimeState, runtimeFrame, stepRuntime, variantFor, type RuntimeState } from '../../runtime/model.ts';
import { collapseHiddenBones, mulSlots } from '../../runtime/attachments.ts';
import { PartRig, type PartLoader } from '../../render/parts.ts';
import { bindMatrices } from '../../render/viewer.ts';
import { buildOverlays, disposeGroup, type OverlayId } from './overlays.ts';
import { poseMesh } from './pose.ts';
import { buildSky, type SkyPass } from './sky3d.ts';
import type { LevelScene, PlacedCharacter, PlacedObject } from './types.ts';

/** The game's directional light follows the camera (light_easePlayerLight): from the viewer, a little above. */
const GAME_LIGHT_DIR: [number, number, number] = [0, 0.35, 1];

export type LayerId = 'geometry' | 'objects' | 'hiddenObjects' | 'characters' | 'scripted' | 'sky' | 'parts';

export interface Pick {
  kind: string;
  index: number;
  /** The world point that was hit. */
  point?: THREE.Vector3;
}

export interface LevelViewOptions {
  layers: Set<LayerId>;
  overlays: Set<OverlayId>;
  filter: FilterMode;
  lighting: boolean;
  /** Objects beyond their draw distance and geometry beyond the far plane are not drawn (gfx_buildDrawLists, gDefaultFar). */
  drawDistance: boolean;
  /** Most meshes drawn per frame; the farthest go first. */
  budget: number;
  /** CSS colour behind everything when the sky is off. */
  background: string;
}

interface Instance {
  meshes: THREE.Mesh[];
  pick: Pick;
  /** World position for distance tests. */
  at: THREE.Vector3;
  drawDistance: number;
}

const mtx = (m: number[]) => new THREE.Matrix4().fromArray(m);

/** Applies a model's default run-time state (src/runtime/): slot textures, tile offsets, colours and lights. */
function applyRuntime(built: BuiltScene, v: DecodedModel, s: RuntimeState | undefined, lights?: SceneLights) {
  const rt = v.runtime;
  if (!rt) {
    if (lights) built.setLights(lights);
    return;
  }
  const f = runtimeFrame(rt, s ?? initialRuntimeState(rt));
  for (const [i, variant] of variantFor(rt, v.mesh, f)) built.setImage(i, variant ? variant.decoded : null);
  built.setTileOffsets(f.tileOffsets);
  built.setColours(f.colours);
  built.setLights(lights ?? { ambient: f.lights.ambient, color: f.lights.directional, direction: GAME_LIGHT_DIR });
}

export class LevelViewer {
  readonly rig: CameraRig;
  readonly scene = new THREE.Scene();
  private renderer: THREE.WebGLRenderer;
  private host: HTMLElement;
  private observer: ResizeObserver;
  private frame = 0;
  private offChange: () => void;
  private opts: LevelViewOptions;
  private sky: SkyPass | null = null;
  private groups = {
    geometry: new THREE.Group(),
    objects: new THREE.Group(),
    characters: new THREE.Group(),
    parts: new THREE.Group(),
  };
  private overlays: Record<OverlayId, THREE.Group>;
  private geometry?: { built: BuiltScene; model: DecodedModel; state?: RuntimeState };
  private objectModels = new Map<string, { built: BuiltScene; model: DecodedModel }>();
  private characterModels = new Map<number, BuiltScene>();
  private objectInstances = new Map<number, Instance>();
  private characterInstances = new Map<number, Instance>();
  /** The parts of the characters with a part set (render/parts.ts), by character index. */
  private partRigs = new Map<number, PartRig>();
  private partLoader?: PartLoader;
  private loadedCharacters = new Map<number, DecodedModel>();
  private selection: THREE.Box3Helper | null = null;
  private bounds = new THREE.Box3();
  private lastStats = { drawn: 0, culled: 0, budgetCut: 0, distanceCut: 0 };
  private statsListeners = new Set<(s: LevelViewer['lastStats']) => void>();
  private frustum = new THREE.Frustum();
  private projScreen = new THREE.Matrix4();
  private sphere = new THREE.Sphere();
  readonly v: LevelScene;

  constructor(host: HTMLElement, v: LevelScene, opts: LevelViewOptions) {
    this.host = host;
    this.v = v;
    this.opts = opts;
    this.renderer = new THREE.WebGLRenderer({ antialias: true, preserveDrawingBuffer: true });
    this.renderer.setPixelRatio(Math.min(devicePixelRatio, 2));
    this.renderer.outputColorSpace = THREE.LinearSRGBColorSpace;
    this.renderer.autoClear = false;
    const canvas = this.renderer.domElement;
    host.appendChild(canvas);
    canvas.style.display = 'block';
    canvas.tabIndex = 0;
    canvas.setAttribute('role', 'img');
    canvas.setAttribute('aria-label', `3D view of ${v.levelName}. Drag to rotate, right-drag to pan, wheel to zoom, F to fly. Press ? for the keys.`);
    for (const g of Object.values(this.groups)) this.scene.add(g);
    this.overlays = buildOverlays(v);
    for (const g of Object.values(this.overlays)) this.scene.add(g);
    if (v.sky) this.sky = buildSky(v.sky, v.level);
    if (v.bounds) this.bounds.set(new THREE.Vector3(...v.bounds.min), new THREE.Vector3(...v.bounds.max));
    if (this.bounds.isEmpty()) this.bounds.set(new THREE.Vector3(-500, -500, -500), new THREE.Vector3(500, 500, 500));
    this.rig = new CameraRig(canvas, {
      bounds: () => this.bounds.getBoundingSphere(new THREE.Sphere()),
      pickables: () => this.pickables(),
    });
    this.offChange = this.rig.onChange(() => this.requestRender());
    this.observer = new ResizeObserver(() => this.resize());
    this.observer.observe(host);
    this.resize();
    this.overview();
    this.addPlacements();
    this.setOptions(opts);
  }

  get canvas(): HTMLCanvasElement {
    return this.renderer.domElement;
  }

  onStats(f: (s: LevelViewer['lastStats']) => void): () => void {
    this.statsListeners.add(f);
    return () => this.statsListeners.delete(f);
  }

  /**
   * A view from above at an angle that frames what the game places and collides with (map 0 and the placements). The
   * whole-mesh bounds (Fit) also hold the distant backdrops some outdoor levels draw around their play area.
   */
  overview() {
    const b = this.v.bounds;
    if (!b) return this.rig.reset();
    const box = new THREE.Box3(new THREE.Vector3(...b.min), new THREE.Vector3(...b.max));
    const c = box.getCenter(new THREE.Vector3());
    const r = Math.max(100, box.getSize(new THREE.Vector3()).length() / 2);
    const dir = new THREE.Vector3(0.45, 0.75, 1).normalize();
    const p = c.clone().addScaledVector(dir, r * 2.3);
    this.rig.setState({ pos: [p.x, p.y, p.z], target: [c.x, c.y, c.z], ortho: false });
  }

  /** The camera of spawn point 0, as the game places it at level start. */
  startCamera(): boolean {
    const c = this.v.startCamera;
    if (!c) return false;
    this.rig.setState({ pos: c.eye, target: c.target, ortho: false });
    return true;
  }

  // ---- content -------------------------------------------------------------------------------------------------

  /** Empty placeholders per placed object and character: filled as their models arrive. */
  private addPlacements() {
    for (const o of this.v.objects) {
      if (o.skipped) continue;
      this.objectInstances.set(o.index, { meshes: [], pick: { kind: 'object', index: o.index }, at: new THREE.Vector3(...o.pos), drawDistance: o.drawDistance });
    }
    for (const [i, c] of this.v.characters.entries()) {
      if (c.skipped) continue;
      this.characterInstances.set(i, { meshes: [], pick: { kind: 'character', index: i }, at: new THREE.Vector3(...c.pos), drawDistance: Infinity });
    }
  }

  private instanceMeshes(built: BuiltScene, parts: (p: number) => boolean, matrix: number[], pick: Pick): THREE.Mesh[] {
    const m = mtx(matrix);
    const out: THREE.Mesh[] = [];
    for (const g of built.groups) {
      if (!parts(g.part)) continue;
      const inst = new THREE.Mesh(g.mesh.geometry, g.mesh.material);
      inst.matrixAutoUpdate = false;
      inst.matrix.copy(m);
      inst.renderOrder = g.mesh.renderOrder;
      inst.userData = { pick, part: g.part, material: g.material };
      out.push(inst);
    }
    return out;
  }

  /**
   * The level's model table (bank 0x04): meshes 0-2 are drawn (LevelScene.meshes[].drawn: not 0 and 1 in the intro
   * cutscene), 3 is collision only; 4 and up are object models.
   */
  setGeometry(model: DecodedModel) {
    const built = buildScene(model.mesh, model.images);
    built.setOptions({ filter: this.opts.filter, lighting: this.opts.lighting, wireframe: false });
    const state = model.runtime ? initialRuntimeState(model.runtime) : undefined;
    this.geometry = { built, model, state };
    applyRuntime(built, model, state);
    for (const g of built.groups) {
      if (g.part > 2 || !this.v.meshes[g.part]?.drawn) continue;
      g.mesh.userData = { pick: { kind: 'mesh', index: g.part }, part: g.part, material: g.material };
      this.groups.geometry.add(g.mesh);
    }
    if (!built.bounds.isEmpty()) {
      // Meshes 0-2 only: the object models (4 and up) are at the origin in the file.
      const b = new THREE.Box3();
      for (const g of built.groups) if (g.part <= 2 && this.v.meshes[g.part]?.drawn && g.mesh.geometry.boundingBox) b.union(g.mesh.geometry.boundingBox);
      if (!b.isEmpty()) this.bounds.union(b);
    }
    // Objects of displayList 1 and 2 draw level model `part` with their own matrix.
    for (const o of this.v.objects) {
      if (o.model.kind !== 'level' || o.skipped) continue;
      const part = o.model.part;
      this.fillObject(o, this.instanceMeshes(built, (p) => p === part, o.matrix, { kind: 'object', index: o.index }));
    }
    this.applyOptions();
    this.requestRender();
  }

  /** A bank 0x03 object model: every object that places it gets an instance. */
  addObjectModel(asset: string, model: DecodedModel) {
    if (this.objectModels.has(asset)) return;
    const built = buildScene(model.mesh, model.images);
    built.setOptions({ filter: this.opts.filter, lighting: this.opts.lighting, wireframe: false });
    // World objects get the level's ambient and no directional light (light_pickLights without flags & 2).
    applyRuntime(built, model, undefined, { ambient: this.v.lights.ambient.map((x) => x / 255) as [number, number, number], color: [0, 0, 0], direction: GAME_LIGHT_DIR });
    this.objectModels.set(asset, { built, model });
    for (const o of this.v.objects) {
      if (o.model.kind !== 'object' || o.model.asset !== asset || o.skipped) continue;
      this.fillObject(o, this.instanceMeshes(built, () => true, o.matrix, { kind: 'object', index: o.index }));
    }
    this.applyOptions();
    this.requestRender();
  }

  private fillObject(o: PlacedObject, meshes: THREE.Mesh[]) {
    const inst = this.objectInstances.get(o.index);
    if (!inst) return;
    inst.meshes = meshes;
    for (const m of meshes) {
      m.userData.hiddenAtLoad = !o.drawn;
      m.updateMatrixWorld(true);
      this.groups.objects.add(m);
    }
  }

  /** A character model (bank 0x01), posed with its spawn pose, for every character of that type. */
  addCharacterModel(type: number, model: DecodedModel, chars: PlacedCharacter[]) {
    if (this.characterModels.has(type)) return;
    const pose = chars.find((c) => c.type === type && c.pose.matrices)?.pose;
    let mesh = model.mesh;
    if (pose?.matrices && model.bones.length) {
      const p = poseMesh(model.mesh, model.bones, pose.matrices);
      mesh = { ...model.mesh, positions: p.positions, normals: p.normals };
    }
    const built = buildScene(mesh, model.images);
    built.setOptions({ filter: this.opts.filter, lighting: this.opts.lighting, wireframe: false });
    const L = this.v.lights;
    applyRuntime(built, model, undefined, {
      ambient: L.actorAmbient.map((x) => x / 255) as [number, number, number],
      color: L.actorDirectional.map((x) => x / 255) as [number, number, number],
      direction: GAME_LIGHT_DIR,
    });
    this.characterModels.set(type, built);
    this.loadedCharacters.set(type, model);
    const hiddenParts = new Set(model.parts.filter((p) => p.hidden).map((p) => p.index));
    this.v.characters.forEach((c, i) => {
      if (c.type !== type || c.skipped) return;
      const inst = this.characterInstances.get(i);
      if (!inst) return;
      // A part that hides owner bones (attach_applyOwnerEffects) needs its owner posed with them collapsed.
      const hb = c.parts?.ownerHiddenBones ?? 0;
      const own = hb ? this.collapsedModel(type, model, c, hb) : built;
      inst.meshes = this.instanceMeshes(own, (p) => !hiddenParts.has(p), c.matrix, { kind: 'character', index: i });
      for (const m of inst.meshes) {
        m.userData.scripted = !c.atLoad;
        m.updateMatrixWorld(true);
        this.groups.characters.add(m);
      }
    });
    this.addParts(type);
    this.applyOptions();
    this.requestRender();
  }

  /** The model of `type` posed with Actor.hiddenBones `mask` collapsed (bone_collapseMaskedBones). */
  private collapsedModel(type: number, model: DecodedModel, c: PlacedCharacter, mask: number): BuiltScene {
    const key = type * 0x100000000 + mask;
    const have = this.characterModels.get(key);
    if (have) return have;
    const full = c.pose.matrices ?? bindMatrices(model.bones);
    const p = poseMesh(model.mesh, model.bones, collapseHiddenBones(full, mask));
    const built = buildScene({ ...model.mesh, positions: p.positions, normals: p.normals }, model.images);
    built.setOptions({ filter: this.opts.filter, lighting: this.opts.lighting, wireframe: false });
    applyRuntime(built, model, undefined, this.actorLights());
    this.characterModels.set(key, built);
    return built;
  }

  private actorLights(): SceneLights {
    const L = this.v.lights;
    return {
      ambient: L.actorAmbient.map((x) => x / 255) as [number, number, number],
      color: L.actorDirectional.map((x) => x / 255) as [number, number, number],
      direction: GAME_LIGHT_DIR,
    };
  }

  /** The part set table: the characters' parts are drawn once it and their models are in. */
  setPartLoader(loader: PartLoader) {
    this.partLoader = loader;
    for (const type of this.loadedCharacters.keys()) this.addParts(type);
  }

  /**
   * The parts of the characters of `type`: posed once, at the spawn pose (anim 0 at frame 0), with the owner's bone
   * matrices in world space (the pose times the character's matrix), as attach_updateAll sees them.
   */
  private addParts(type: number) {
    const model = this.loadedCharacters.get(type);
    const loader = this.partLoader;
    if (!model || !loader) return;
    this.v.characters.forEach((c, i) => {
      if (c.type !== type || c.skipped || !c.parts || this.partRigs.has(i)) return;
      const shown = c.parts.parts.filter((p) => p.shown);
      if (!shown.length) return;
      const rig = new PartRig(loader);
      this.partRigs.set(i, rig);
      rig.root.userData = { scripted: !c.atLoad, character: i };
      rig.setOptions({ filter: this.opts.filter, lighting: this.opts.lighting, wireframe: false });
      rig.setLights(this.actorLights());
      const owner = mulSlots(c.pose.matrices ?? bindMatrices(model.bones), c.matrix);
      const parts = c.parts;
      rig.setParts(parts.parts).then(() => {
        if (this.partRigs.get(i) !== rig) return;
        rig.pose({ owner, hiddenBones: parts.ownerHiddenBones, ownerFrame: 0, ownerScale: c.scale, age: () => 0 });
        for (const m of rig.meshes()) m.userData.pick = { kind: 'character', index: i };
        this.groups.parts.add(rig.root);
        this.applyOptions();
        this.requestRender();
      });
    });
  }

  /** The part rigs, for the export (formats/level/glb.ts) and the tests. */
  get parts(): ReadonlyMap<number, PartRig> {
    return this.partRigs;
  }

  /** One game frame of the level's clock (texture scrolls, level texture binds; src/runtime/). */
  step() {
    const g = this.geometry;
    if (!g?.model.runtime || !g.state) return;
    g.state = stepRuntime(g.model.runtime, g.state);
    applyRuntime(g.built, g.model, g.state);
    this.requestRender();
  }

  get animated(): boolean {
    const rt = this.geometry?.model.runtime;
    return !!rt && (rt.scrolls.length > 0 || !!rt.level);
  }

  // ---- options -------------------------------------------------------------------------------------------------

  setOptions(o: LevelViewOptions) {
    const refilter = !this.opts || o.filter !== this.opts.filter || o.lighting !== this.opts.lighting;
    this.opts = o;
    if (refilter) {
      const so = { filter: o.filter, lighting: o.lighting, wireframe: false };
      this.geometry?.built.setOptions(so);
      for (const m of this.objectModels.values()) m.built.setOptions(so);
      for (const b of this.characterModels.values()) b.setOptions(so);
      for (const r of this.partRigs.values()) r.setOptions(so);
    }
    this.applyOptions();
    this.requestRender();
  }

  private applyOptions() {
    const o = this.opts;
    this.groups.geometry.visible = o.layers.has('geometry');
    this.groups.objects.visible = o.layers.has('objects');
    this.groups.characters.visible = o.layers.has('characters');
    for (const m of this.groups.objects.children) m.userData.wanted = !m.userData.hiddenAtLoad || o.layers.has('hiddenObjects');
    for (const m of this.groups.characters.children) m.userData.wanted = !m.userData.scripted || o.layers.has('scripted');
    // The parts go with their characters: the Characters layer (and Scripted characters for theirs), and Parts.
    this.groups.parts.visible = o.layers.has('characters') && o.layers.has('parts');
    for (const r of this.groups.parts.children) r.visible = !r.userData.scripted || o.layers.has('scripted');
    for (const m of this.groups.geometry.children) m.userData.wanted = true;
    for (const [id, g] of Object.entries(this.overlays)) g.visible = o.overlays.has(id as OverlayId);
  }

  // ---- picking -------------------------------------------------------------------------------------------------

  private pickables(): THREE.Object3D[] {
    const out: THREE.Object3D[] = [];
    const add = (g: THREE.Object3D) => {
      if (!g.visible) return;
      g.traverse((o) => {
        if ((o as THREE.Mesh).isMesh && o.visible) out.push(o);
      });
    };
    add(this.groups.geometry);
    add(this.groups.objects);
    add(this.groups.characters);
    add(this.groups.parts);
    for (const g of Object.values(this.overlays)) add(g);
    return out;
  }

  /** What is under a client point: the nearest overlay, object or character hit, else the level mesh. */
  pick(clientX: number, clientY: number): Pick | null {
    const r = this.canvas.getBoundingClientRect();
    const ndc = new THREE.Vector2(((clientX - r.left) / r.width) * 2 - 1, -((clientY - r.top) / r.height) * 2 + 1);
    const ray = new THREE.Raycaster();
    ray.params.Line = { threshold: 4 };
    ray.setFromCamera(ndc, this.rig.camera);
    const hits = ray.intersectObjects(this.pickables(), false);
    // Overlays are drawn over the level, so they win at any depth; then the nearest object or character; then the mesh.
    const best = hits.find((h) => h.object.userData.pick && !['object', 'character', 'mesh', 'collision', 'map1', 'map2'].includes(h.object.userData.pick.kind))
      ?? hits.find((h) => h.object.userData.pick && ['object', 'character'].includes(h.object.userData.pick.kind))
      ?? hits.find((h) => h.object.userData.pick);
    if (!best) return null;
    const p = best.object.userData.pick as Pick;
    const out: Pick = { ...p, point: best.point.clone() };
    if ((p.kind === 'collision' || p.kind === 'map2') && best.faceIndex !== undefined && best.faceIndex !== null) out.index = best.faceIndex;
    if (p.kind === 'mesh') out.index = best.object.userData.part;
    return out;
  }

  /** Outlines the picked object or character (null clears it). */
  select(p: Pick | null) {
    if (this.selection) {
      this.scene.remove(this.selection);
      this.selection.geometry.dispose();
      (this.selection.material as THREE.Material).dispose();
      this.selection = null;
    }
    const box = p ? this.boxOf(p) : null;
    if (box && !box.isEmpty()) {
      this.selection = new THREE.Box3Helper(box, 0xff7a1a);
      this.selection.renderOrder = 3e6;
      (this.selection.material as THREE.LineBasicMaterial).depthTest = false;
      this.scene.add(this.selection);
    }
    this.requestRender();
  }

  /** World bounds of a picked thing (for the outline and Go to). */
  boxOf(p: Pick): THREE.Box3 | null {
    const inst = p.kind === 'object' ? this.objectInstances.get(p.index) : p.kind === 'character' ? this.characterInstances.get(p.index) : undefined;
    const box = new THREE.Box3();
    if (inst) {
      for (const m of inst.meshes) {
        if (!m.geometry.boundingBox) continue;
        box.union(m.geometry.boundingBox.clone().applyMatrix4(m.matrixWorld));
      }
      if (box.isEmpty()) box.setFromCenterAndSize(inst.at, new THREE.Vector3(60, 60, 60));
      return box;
    }
    let found: THREE.Object3D | null = null;
    for (const g of Object.values(this.overlays))
      g.traverse((o) => {
        if (!found && o.userData.pick?.kind === p.kind && o.userData.pick.index === p.index) found = o;
      });
    if (found) return new THREE.Box3().setFromObject(found);
    return null;
  }

  /** Moves the orbit camera to look at a picked thing. */
  focus(p: Pick) {
    const box = this.boxOf(p);
    if (!box || box.isEmpty()) return;
    const c = box.getCenter(new THREE.Vector3());
    const r = Math.max(80, box.getSize(new THREE.Vector3()).length());
    const cam = this.rig.camera;
    const dir = cam.position.clone().sub(this.rig.controls.target).normalize();
    if (!Number.isFinite(dir.x) || dir.lengthSq() < 0.5) dir.set(0.45, 0.4, 1).normalize();
    const pos = c.clone().addScaledVector(dir, r * 1.6);
    this.rig.setState({ pos: [pos.x, pos.y, pos.z], target: [c.x, c.y, c.z], ortho: this.rig.ortho });
  }

  // ---- rendering -----------------------------------------------------------------------------------------------

  requestRender() {
    if (this.frame) return;
    this.frame = requestAnimationFrame(() => {
      this.frame = 0;
      this.draw(null);
    });
  }

  /**
   * Frustum, draw distance and budget: the instance and level meshes that pass. three.js culls by the frustum too;
   * this does it first so the budget counts only what would be drawn.
   */
  private cull(cam: THREE.Camera) {
    cam.updateMatrixWorld();
    this.projScreen.multiplyMatrices(cam.projectionMatrix, cam.matrixWorldInverse);
    this.frustum.setFromProjectionMatrix(this.projScreen);
    const eye = cam.getWorldPosition(new THREE.Vector3());
    const dd = this.opts.drawDistance;
    const far = this.v.fog?.far ?? this.v.header?.farPlane ?? Infinity;
    const cand: { m: THREE.Mesh; d: number }[] = [];
    let culled = 0;
    let distanceCut = 0;
    const visit = (group: THREE.Group, inst?: Map<number, Instance>) => {
      if (!group.visible) return;
      const distOf = new Map<THREE.Mesh, number>();
      if (inst) for (const i of inst.values()) for (const m of i.meshes) distOf.set(m, i.at.distanceTo(eye) > i.drawDistance ? Infinity : 0);
      for (const o of group.children) {
        const m = o as THREE.Mesh;
        if (!m.userData.wanted) {
          m.visible = false;
          continue;
        }
        const bs = m.geometry.boundingSphere;
        if (!bs) {
          m.visible = true;
          continue;
        }
        this.sphere.copy(bs).applyMatrix4(m.matrixWorld);
        if (!this.frustum.intersectsSphere(this.sphere)) {
          m.visible = false;
          culled++;
          continue;
        }
        const d = Math.max(0, this.sphere.center.distanceTo(eye) - this.sphere.radius);
        // gfx_buildDrawLists: an object past its draw distance is not drawn; the far plane clips the level meshes.
        if (dd && ((inst && distOf.get(m) === Infinity) || (!inst && d > far))) {
          m.visible = false;
          distanceCut++;
          continue;
        }
        cand.push({ m, d });
      }
    };
    visit(this.groups.geometry);
    visit(this.groups.objects, this.objectInstances);
    visit(this.groups.characters, this.characterInstances);
    let budgetCut = 0;
    if (cand.length > this.opts.budget) {
      cand.sort((a, b) => a.d - b.d);
      for (let i = this.opts.budget; i < cand.length; i++) cand[i].m.visible = false;
      budgetCut = cand.length - this.opts.budget;
      cand.length = this.opts.budget;
    }
    for (const c of cand) c.m.visible = true;
    const s = { drawn: cand.length, culled, budgetCut, distanceCut };
    const l = this.lastStats;
    if (s.drawn !== l.drawn || s.culled !== l.culled || s.budgetCut !== l.budgetCut || s.distanceCut !== l.distanceCut) {
      this.lastStats = s;
      for (const f of this.statsListeners) f(s);
    }
  }

  /** One frame into the canvas, or into `target`. */
  private draw(target: THREE.WebGLRenderTarget | null) {
    const cam = this.rig.camera;
    this.cull(cam);
    const r = this.renderer;
    r.setRenderTarget(target);
    const skyOn = this.opts.layers.has('sky') && this.sky;
    const bg = new THREE.Color().setStyle(this.opts.background, THREE.LinearSRGBColorSpace);
    r.setClearColor(skyOn && this.sky!.clear ? this.sky!.clear : bg, 1);
    r.clear(true, true, true);
    if (skyOn) {
      this.sky!.update(cam, cam.getWorldPosition(new THREE.Vector3()));
      r.render(this.sky!.scene, this.sky!.camera);
      r.clearDepth();
    }
    // The game's far plane (gDefaultFar), when its draw distances are on.
    const persp = cam as THREE.PerspectiveCamera;
    const far = this.v.fog?.far ?? this.v.header?.farPlane;
    const saved = persp.isPerspectiveCamera ? persp.far : 0;
    if (this.opts.drawDistance && persp.isPerspectiveCamera && far && far < persp.far) {
      persp.far = far;
      persp.updateProjectionMatrix();
    }
    r.render(this.scene, cam);
    if (persp.isPerspectiveCamera && persp.far !== saved) {
      persp.far = saved;
      persp.updateProjectionMatrix();
    }
  }

  /** The view as a PNG at `scale` times the on-screen size (rendered again, not upscaled). */
  async screenshot(scale: number): Promise<Blob> {
    const w0 = Math.max(1, this.host.clientWidth);
    const h0 = Math.max(1, this.host.clientHeight);
    const max = Math.min(this.renderer.capabilities.maxTextureSize, 8192);
    const k = Math.min(scale * (devicePixelRatio || 1), max / w0, max / h0);
    const w = Math.round(w0 * k);
    const h = Math.round(h0 * k);
    const rt = new THREE.WebGLRenderTarget(w, h, { samples: 4, colorSpace: THREE.NoColorSpace });
    try {
      this.draw(rt);
      const px = new Uint8Array(w * h * 4);
      this.renderer.readRenderTargetPixels(rt, 0, 0, w, h, px);
      const flipped = new Uint8ClampedArray(w * h * 4);
      for (let y = 0; y < h; y++) flipped.set(px.subarray((h - 1 - y) * w * 4, (h - y) * w * 4), y * w * 4);
      const c = new OffscreenCanvas(w, h);
      c.getContext('2d')!.putImageData(new ImageData(flipped, w, h), 0, 0);
      return await c.convertToBlob({ type: 'image/png' });
    } finally {
      this.renderer.setRenderTarget(null);
      rt.dispose();
      this.requestRender();
    }
  }

  private resize() {
    const w = Math.max(1, this.host.clientWidth);
    const h = Math.max(1, this.host.clientHeight);
    this.renderer.setSize(w, h, false);
    this.renderer.domElement.style.width = `${w}px`;
    this.renderer.domElement.style.height = `${h}px`;
    this.rig.resize(w, h);
    this.requestRender();
  }

  dispose() {
    cancelAnimationFrame(this.frame);
    this.observer.disconnect();
    this.offChange();
    this.rig.dispose();
    this.select(null);
    this.geometry?.built.dispose();
    for (const m of this.objectModels.values()) m.built.dispose();
    for (const b of this.characterModels.values()) b.dispose();
    for (const r of this.partRigs.values()) r.dispose();
    for (const g of Object.values(this.overlays)) disposeGroup(g);
    this.sky?.dispose();
    this.renderer.dispose();
    this.renderer.forceContextLoss();
    this.renderer.domElement.remove();
  }
}
