// The 3D side of a level scene. LevelContent is the assembled level as three.js objects: the level meshes, the placed
// objects and characters (one three.js mesh per instance and material group, sharing the geometry and materials of
// their model), the characters' part sets (render/parts.ts), the sky pass, the game's draw distances and the level clock. Two hosts draw it: the level view
// (LevelViewer below: overlays, picking, a draw budget) and the cutscene stage (level/backdrop.ts). Models arrive one
// by one (the host decodes them in the worker and hands them over); every change only asks for one more frame.

import * as THREE from 'three';
import { GAME_LIGHT_DIR, pickCamera } from '../model/applyframe.ts';
import type { DecodedModel } from '../model/common.ts';
import { CameraRig } from '../../render/camera.ts';
import { installN64Clip } from '../../render/n64clip.ts';
import { buildScene, setMaterialLights, type BuiltScene, type FilterMode, type SceneLights } from '../../render/scene.ts';
import type { PickCamera } from '../../runtime/pointlights.ts';
import { levelLightFrame, type LevelLightFrame } from './lights3d.ts';
import { initialRuntimeState, runtimeFrame, stepRuntime, variantFor, withDaylight, type RuntimeState } from '../../runtime/model.ts';
import { collapseHiddenBones, mulSlots } from '../../runtime/attachments.ts';
import { PartLoader, PartRig } from '../../render/parts.ts';
import { bindMatrices } from '../../render/viewer.ts';
import type { Client } from '../../ui/client.ts';
import { PART_SETS_ASSET, type PartSetsValue } from '../partsets/index.ts';
import { buildOverlays, disposeGroup, type OverlayId } from './overlays.ts';
import { characterPose, poseMesh } from './pose.ts';
import { buildSky, type SkyPass } from './sky3d.ts';
import type { CharacterPoseMode, LevelScene, PlacedCharacter, PlacedObject } from './types.ts';
import { actorLod, actorVisibility, cameraZoneRow, objectVisibility, viewCamera, zoneViews, type ViewCamera } from './visibility.ts';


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
  /** Objects with effectFlags 0x100 and characters with objFlags 0x800000 are hidden as the zone tree hides them
   *  from the camera (zone_isPointHiddenFromView; visibility.ts). Default off. */
  zoneCulling?: boolean;
  /** The characters' pose (default 'game': after the spawn anim). */
  pose?: CharacterPoseMode;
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

/** What a host shows of the level: the three groups, and per placed object and character. */
export interface LevelVisibility {
  geometry: boolean;
  objects: boolean;
  characters: boolean;
  /** The characters' part sets, with their characters (default true). */
  parts?: boolean;
  object(o: PlacedObject): boolean;
  character(c: PlacedCharacter): boolean;
}

export interface DrawStats {
  drawn: number;
  culled: number;
  budgetCut: number;
  distanceCut: number;
  /** Meshes the zone culling hid (LevelViewOptions.zoneCulling). */
  zoneCut?: number;
}

const mtx = (m: number[]) => new THREE.Matrix4().fromArray(m);
/** CharacterType MODEL_TEDIZ: actor_selectLod never gives it LOD 0. */
const MODEL_TEDIZ = 0x5a;
const unit = (c: number[]) => c.map((x) => x / 255) as [number, number, number];

/**
 * Pushes a model's run-time frame (src/runtime/) into a built scene: slot textures, tile offsets, colours and lights
 * (`lights` instead of the frame's own, when given). Returns the frame's eyeParts (face_showEyeParts hidden-part
 * bits), if the model has them.
 */
export function applyRuntime(built: BuiltScene, v: DecodedModel, s?: RuntimeState, lights?: SceneLights): number | undefined {
  const rt = v.runtime;
  if (!rt) {
    if (lights) built.setLights(lights);
    return undefined;
  }
  const f = runtimeFrame(rt, s ?? initialRuntimeState(rt));
  for (const [i, variant] of variantFor(rt, v.mesh, f)) built.setImage(i, variant ? variant.decoded : null);
  built.setTileOffsets(f.tileOffsets);
  built.setColours(f.colours);
  // (`points`: a level file brings its point lights; LevelContent.updateLights replaces them with the camera's pick)
  built.setLights(lights ?? { ambient: f.lights.ambient, color: f.lights.directional, direction: GAME_LIGHT_DIR, points: f.lights.points });
  return f.eyeParts;
}

/**
 * The level's zone colours for its characters and world objects (light_pickLights: actors get the directional light,
 * world objects none), without point lights: what a draw gets before LevelContent.updateLights picks for a camera.
 */
export function levelLights(v: LevelScene): { actor: SceneLights; object: SceneLights } {
  const L = v.lights;
  return {
    actor: { ambient: unit(L.actorAmbient), color: unit(L.actorDirectional), direction: GAME_LIGHT_DIR },
    object: { ambient: unit(L.ambient), color: [0, 0, 0], direction: GAME_LIGHT_DIR },
  };
}

export interface ModelJob {
  id: string;
  add: (m: DecodedModel) => void;
}

/** The models a level scene names, in load order (geometry first, then the object and character models). */
export function levelModelJobs(v: LevelScene, c: LevelContent, opts: { characters?: boolean } = {}): ModelJob[] {
  const jobs: ModelJob[] = [];
  if (v.geometry) jobs.push({ id: v.geometry, add: (m) => c.setGeometry(m) });
  for (const id of new Set(v.objects.flatMap((o) => (o.model.kind === 'object' && o.model.asset && !o.skipped ? [o.model.asset] : []))))
    jobs.push({ id, add: (m) => c.addObjectModel(id, m) });
  if (opts.characters === false) return jobs;
  const types = new Map<number, string>();
  for (const ch of v.characters) if (ch.asset && !ch.skipped) types.set(ch.type, ch.asset);
  for (const [type, id] of types) jobs.push({ id, add: (m) => c.addCharacterModel(type, m, v.characters) });
  // The LOD models (actor_selectLod), drawn instead of the type's own model under the game's draw distances.
  const lods = new Map<number, string>();
  for (const ch of v.characters) for (const l of ch.lodModels ?? []) if (l && !ch.skipped && !types.has(l.type)) lods.set(l.type, l.asset);
  for (const [type, id] of lods) jobs.push({ id, add: (m) => c.addLodModel(type, m) });
  return jobs;
}

/** Decodes the jobs' models one by one in the worker and hands each over. Errors are collected, not thrown. */
export async function loadLevelModels(client: Client, jobs: ModelJob[], alive: () => boolean, progress?: (done: number, errors: string[]) => void): Promise<string[]> {
  let done = 0;
  const errors: string[] = [];
  for (const j of jobs) {
    try {
      const d = await client.decode(j.id);
      if (!alive()) return errors;
      j.add(d.value as DecodedModel);
    } catch (e) {
      errors.push(`${j.id}: ${(e as Error).message}`);
    }
    done++;
    if (alive()) progress?.(done, errors);
  }
  return errors;
}

/** The assembled level as three.js objects, without a renderer or a camera of its own. */
export class LevelContent {
  readonly v: LevelScene;
  readonly root = new THREE.Group();
  readonly sky: SkyPass | null = null;
  /** Bounds of everything placed and of the drawn level meshes. */
  readonly bounds = new THREE.Box3();
  readonly groups = {
    geometry: new THREE.Group(),
    objects: new THREE.Group(),
    characters: new THREE.Group(),
    parts: new THREE.Group(),
  };
  /** Called when something arrives on its own (a part rig whose models loaded): the host draws again. */
  onChange?: () => void;
  private render: { filter: FilterMode; lighting: boolean };
  private vis: LevelVisibility;
  private geometry?: { built: BuiltScene; model: DecodedModel; state?: RuntimeState; frame: number };
  /** light_setDaylight at level start (RuntimeState.daylight): day by default, a new game. */
  private daylight = true;
  private objectModels = new Map<string, { built: BuiltScene; model: DecodedModel }>();
  /** Posed character models by type, pose and collapsed bones (posedModel). */
  private characterModels = new Map<string, BuiltScene>();
  private poseMode: CharacterPoseMode = 'game';
  private objectInstances = new Map<number, Instance>();
  private characterInstances = new Map<number, Instance>();
  /** The parts of the characters with a part set (render/parts.ts), by character index. */
  private partRigs = new Map<number, PartRig>();
  private partLoader?: PartLoader;
  private partsPending: Promise<unknown>[] = [];
  private loadedCharacters = new Map<number, DecodedModel>();
  /** LOD models by type, and each character's LOD instances by LOD index (LevelContent.addLodModel). */
  private lodLoaded = new Map<number, DecodedModel>();
  private lodInstances = new Map<number, Map<number, THREE.Mesh[]>>();
  private disposed = false;
  private objectsByIndex: Map<number, PlacedObject>;
  private frustum = new THREE.Frustum();
  private projScreen = new THREE.Matrix4();
  private sphere = new THREE.Sphere();
  /** This frame's lights (lights3d.ts), for the camera and the clock state they were picked for. */
  private lightFrame?: LevelLightFrame;
  private lightFor?: { camera: string; state: RuntimeState | undefined };

  constructor(v: LevelScene, render: { filter: FilterMode; lighting: boolean }, vis: LevelVisibility) {
    this.v = v;
    this.render = render;
    this.vis = vis;
    this.objectsByIndex = new Map(v.objects.map((o) => [o.index, o]));
    for (const g of Object.values(this.groups)) this.root.add(g);
    if (v.sky) this.sky = buildSky(v.sky, v.level);
    if (v.bounds) this.bounds.set(new THREE.Vector3(...v.bounds.min), new THREE.Vector3(...v.bounds.max));
    if (this.bounds.isEmpty()) this.bounds.set(new THREE.Vector3(-500, -500, -500), new THREE.Vector3(500, 500, 500));
    this.addPlacements();
  }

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

  private instanceMeshes(built: BuiltScene, parts: (p: number) => boolean, matrix: number[] | null, pick: Pick | null): THREE.Mesh[] {
    const m = matrix ? mtx(matrix) : new THREE.Matrix4();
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

  private options() {
    return { filter: this.render.filter, lighting: this.render.lighting, wireframe: false };
  }

  /**
   * The level's model table (bank 0x04): meshes 0-2 are drawn (LevelScene.meshes[].drawn: not 0 and 1 in the intro
   * cutscene), 3 is collision only; 4 and up are object models.
   */
  setGeometry(model: DecodedModel) {
    const built = buildScene(model.mesh, model.images);
    built.setOptions(this.options());
    const state = model.runtime ? initialRuntimeState(model.runtime, { daylight: this.daylight }) : undefined;
    this.geometry = { built, model, state, frame: 0 };
    this.lightFor = undefined;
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
    this.applyVisibility();
  }

  /** A new instance of level model `part` (bank 0x04 entry) at the origin, sharing the level's geometry and
   *  materials, for a host that moves it itself; null before the geometry arrived or when the table has no such entry. */
  levelPart(part: number): THREE.Group | null {
    const g = this.geometry;
    if (!g || !g.built.groups.some((x) => x.part === part)) return null;
    const root = new THREE.Group();
    for (const m of this.instanceMeshes(g.built, (p) => p === part, null, null)) root.add(m);
    return root;
  }

  /** A bank 0x03 object model: every object that places it gets an instance. */
  addObjectModel(asset: string, model: DecodedModel) {
    if (this.objectModels.has(asset)) return;
    const built = buildScene(model.mesh, model.images);
    built.setOptions(this.options());
    // World objects get the level's ambient, no directional light (light_pickLights without flags & 2) and the world
    // pick's point lights (light_reemitLights; updateLights gives them those once a camera draws).
    applyRuntime(built, model, undefined, this.lightFrame?.object ?? levelLights(this.v).object);
    this.objectModels.set(asset, { built, model });
    for (const o of this.v.objects) {
      if (o.model.kind !== 'object' || o.model.asset !== asset || o.skipped) continue;
      this.fillObject(o, this.instanceMeshes(built, () => true, o.matrix, { kind: 'object', index: o.index }));
    }
    this.applyVisibility();
  }

  private fillObject(o: PlacedObject, meshes: THREE.Mesh[]) {
    const inst = this.objectInstances.get(o.index);
    if (!inst) return;
    inst.meshes = meshes;
    for (const m of meshes) {
      m.updateMatrixWorld(true);
      this.groups.objects.add(m);
    }
  }

  /** A character model (bank 0x01), posed with each character's pose (setPoseMode), for every character of that type. */
  addCharacterModel(type: number, model: DecodedModel, _chars?: PlacedCharacter[]) {
    if (this.loadedCharacters.has(type)) return;
    this.loadedCharacters.set(type, model);
    this.placeCharacters(type);
    this.addParts(type);
    this.applyVisibility();
  }

  /**
   * The bone matrices a character is drawn with: 'game' its gamePose (after its spawn anim; types.ts), 'spawn' anim 0
   * at frame 0 (collision_allocAnimState), 'bind' none. A pose without matrices falls back to the spawn pose, then bind.
   */
  poseOf(c: PlacedCharacter): { key: string; matrices: Float32Array | null } {
    const p = characterPose(c, this.poseMode);
    return p?.matrices ? { key: `${p.anim}:${p.note}`, matrices: p.matrices } : { key: 'bind', matrices: null };
  }

  /** Builds the instances of every character of `type` with its pose. */
  private placeCharacters(type: number) {
    const model = this.loadedCharacters.get(type);
    if (!model) return;
    const hiddenParts = new Set(model.parts.filter((p) => p.hidden).map((p) => p.index));
    this.v.characters.forEach((c, i) => {
      if (c.type !== type || c.skipped) return;
      const inst = this.characterInstances.get(i);
      if (!inst) return;
      // A part that hides owner bones (attach_applyOwnerEffects) needs its owner posed with them collapsed.
      const own = this.posedModel(type, model, this.poseOf(c), c.parts?.ownerHiddenBones ?? 0);
      inst.meshes = this.instanceMeshes(own, (p) => !hiddenParts.has(p), c.matrix, { kind: 'character', index: i });
      const lod = c.lodModels ? Math.max(0, c.cull?.lods.indexOf(c.type) ?? 0) : undefined;
      for (const m of inst.meshes) {
        m.updateMatrixWorld(true);
        if (lod !== undefined) m.userData.lod = lod;
        this.litAsActor(m, i);
        this.groups.characters.add(m);
      }
    });
    for (const t of this.lodLoaded.keys()) this.placeLods(t);
  }

  /**
   * The instances of a type share its materials; each actor has its own lights (light_pickLights per actor), set on
   * the shared material just before the instance's draw.
   */
  private litAsActor(m: THREE.Mesh, i: number) {
    m.onBeforeRender = (_r, _s, _c, _g, mat) => {
      // (only an N64 material: a pass that swaps in its own, such as the fidelity harness's identity pass, has none)
      if (!this.lightFrame || !(mat as THREE.ShaderMaterial).uniforms?.uAmbient) return;
      setMaterialLights(mat as THREE.ShaderMaterial, this.lightFrame.character(i));
      (mat as THREE.ShaderMaterial).uniformsNeedUpdate = true;
    };
  }

  /** A LOD model (bank 0x01) of some characters' cull.lods: their instances for that LOD, posed like them. */
  addLodModel(type: number, model: DecodedModel) {
    if (this.lodLoaded.has(type)) return;
    this.lodLoaded.set(type, model);
    this.placeLods(type);
    this.applyVisibility();
  }

  private placeLods(type: number) {
    const model = this.lodLoaded.get(type);
    if (!model) return;
    const hiddenParts = new Set(model.parts.filter((p) => p.hidden).map((p) => p.index));
    this.v.characters.forEach((c, i) => {
      if (c.skipped || !this.characterInstances.has(i)) return;
      c.lodModels?.forEach((l, k) => {
        if (!l || l.type !== type) return;
        let byLod = this.lodInstances.get(i);
        if (!byLod) this.lodInstances.set(i, (byLod = new Map()));
        if (byLod.has(k)) return;
        const p = characterPose(l, this.poseMode);
        const built = this.posedModel(type, model, p?.matrices ? { key: `${p.anim}:${p.note}`, matrices: p.matrices } : { key: 'bind', matrices: null }, c.parts?.ownerHiddenBones ?? 0);
        const meshes = this.instanceMeshes(built, (q) => !hiddenParts.has(q), l.matrix, { kind: 'character', index: i });
        for (const m of meshes) {
          m.updateMatrixWorld(true);
          m.userData.lod = k;
          this.litAsActor(m, i);
          this.groups.characters.add(m);
        }
        byLod.set(k, meshes);
      });
    });
  }

  /** The model of `type` posed with `pose` and Actor.hiddenBones `mask` collapsed (bone_collapseMaskedBones), once per key. */
  private posedModel(type: number, model: DecodedModel, pose: { key: string; matrices: Float32Array | null }, mask: number): BuiltScene {
    const key = `${type}|${pose.key}|${mask}`;
    const have = this.characterModels.get(key);
    if (have) return have;
    let mesh = model.mesh;
    if ((pose.matrices || mask) && model.bones.length) {
      const full = pose.matrices ?? bindMatrices(model.bones);
      const p = poseMesh(model.mesh, model.bones, mask ? collapseHiddenBones(full, mask) : full);
      mesh = { ...model.mesh, positions: p.positions, normals: p.normals };
    }
    const built = buildScene(mesh, model.images);
    built.setOptions(this.options());
    applyRuntime(built, model, undefined, levelLights(this.v).actor);
    this.characterModels.set(key, built);
    return built;
  }

  /** Poses every character again (types.ts:CharacterPoseMode); their parts follow. */
  setPoseMode(mode: CharacterPoseMode) {
    if (mode === this.poseMode) return;
    this.poseMode = mode;
    for (const m of [...this.groups.characters.children]) this.groups.characters.remove(m);
    for (const b of this.characterModels.values()) b.dispose();
    this.characterModels.clear();
    for (const inst of this.characterInstances.values()) inst.meshes = [];
    this.lodInstances.clear();
    for (const type of this.loadedCharacters.keys()) this.placeCharacters(type);
    for (const [i, rig] of this.partRigs) {
      const c = this.v.characters[i];
      const model = this.loadedCharacters.get(c.type);
      if (model && rig.root.parent) this.poseRig(rig, c, model);
    }
    this.applyVisibility();
  }

  get pose(): CharacterPoseMode {
    return this.poseMode;
  }

  /** A part rig on its character's current pose, in world space. */
  private poseRig(rig: PartRig, c: PlacedCharacter, model: DecodedModel) {
    const owner = mulSlots(this.poseOf(c).matrices ?? bindMatrices(model.bones), c.matrix);
    rig.pose({ owner, hiddenBones: c.parts?.ownerHiddenBones ?? 0, ownerFrame: 0, ownerScale: c.scale, age: () => 0 });
  }

  /**
   * The part sets of the characters (formats/partsets): decodes the table once; each character's parts are drawn once
   * the table and its model are in. Resolves when the table is in (or failed: the message is returned).
   */
  async loadParts(client: Client): Promise<string | null> {
    if (this.partLoader || !this.v.characters.some((c) => c.parts?.parts.some((p) => p.shown))) return null;
    try {
      const d = await client.decode(PART_SETS_ASSET);
      this.partLoader = new PartLoader(client, d.value as PartSetsValue);
    } catch (e) {
      return `part sets: ${(e as Error).message}`;
    }
    for (const type of this.loadedCharacters.keys()) this.addParts(type);
    return null;
  }

  /** Waits for the part rigs made so far to have their models; returns the parts' load problems. */
  async partsSettled(): Promise<string[]> {
    while (this.partsPending.length) {
      const p = this.partsPending;
      this.partsPending = [];
      await Promise.all(p);
    }
    return this.partLoader?.problems ?? [];
  }

  /**
   * The parts of the characters of `type`: posed once, at the spawn pose (anim 0 at frame 0), with the owner's bone
   * matrices in world space (the pose times the character's matrix), as attach_updateAll sees them.
   */
  private addParts(type: number) {
    const model = this.loadedCharacters.get(type);
    const loader = this.partLoader;
    if (!model || !loader || this.disposed) return;
    this.v.characters.forEach((c, i) => {
      if (c.type !== type || c.skipped || !c.parts || this.partRigs.has(i)) return;
      if (!c.parts.parts.some((p) => p.shown)) return;
      const rig = new PartRig(loader);
      this.partRigs.set(i, rig);
      rig.root.userData = { character: i };
      rig.setOptions(this.options());
      rig.setLights(this.lightFrame?.character(i) ?? levelLights(this.v).actor);
      const parts = c.parts;
      this.partsPending.push(
        rig.setParts(parts.parts).then(() => {
          if (this.disposed || this.partRigs.get(i) !== rig) return;
          this.poseRig(rig, c, model);
          for (const m of rig.meshes()) m.userData.pick = { kind: 'character', index: i };
          this.groups.parts.add(rig.root);
          this.applyVisibility();
          this.onChange?.();
        }),
      );
    });
  }

  /** The part rigs by character index, for the export (formats/level/glb.ts) and the tests. */
  get parts(): ReadonlyMap<number, PartRig> {
    return this.partRigs;
  }

  /** One game frame of the level's clock (texture scrolls, level texture binds; src/runtime/). */
  step() {
    const g = this.geometry;
    if (!g?.model.runtime || !g.state) return;
    g.state = stepRuntime(g.model.runtime, g.state);
    g.frame++;
    applyRuntime(g.built, g.model, g.state);
  }

  /** The level clock at game frame `frame` from the level's start state (stepped forward; back to the start to go back). */
  seek(frame: number) {
    const g = this.geometry;
    if (!g?.model.runtime || !g.state) return;
    const rt = g.model.runtime;
    if (frame < g.frame) {
      g.state = initialRuntimeState(rt, { daylight: this.daylight });
      g.frame = 0;
    }
    if (frame === g.frame) return;
    for (; g.frame < frame; g.frame++) g.state = stepRuntime(rt, g.state);
    applyRuntime(g.built, g.model, g.state);
  }

  /** Day or night (light_setDaylight): the ambient and the switched light group, on the running clock. */
  setDaylight(day: boolean) {
    this.daylight = day;
    const g = this.geometry;
    if (!g?.model.runtime || !g.state) return;
    g.state = withDaylight(g.model.runtime, g.state, day);
    applyRuntime(g.built, g.model, g.state);
  }

  get animated(): boolean {
    const rt = this.geometry?.model.runtime;
    return !!rt && (rt.scrolls.length > 0 || !!rt.level);
  }

  setRender(r: { filter: FilterMode; lighting: boolean }) {
    if (r.filter === this.render.filter && r.lighting === this.render.lighting) return;
    this.render = r;
    const so = this.options();
    this.geometry?.built.setOptions(so);
    for (const m of this.objectModels.values()) m.built.setOptions(so);
    for (const b of this.characterModels.values()) b.setOptions(so);
    for (const r of this.partRigs.values()) r.setOptions(so);
  }

  setVisibility(vis: LevelVisibility) {
    this.vis = vis;
    this.applyVisibility();
  }

  private applyVisibility() {
    const vis = this.vis;
    this.groups.geometry.visible = vis.geometry;
    this.groups.objects.visible = vis.objects;
    this.groups.characters.visible = vis.characters;
    for (const m of this.groups.objects.children) {
      const o = this.objectsByIndex.get(m.userData.pick.index);
      m.userData.wanted = !!o && vis.object(o);
    }
    for (const m of this.groups.characters.children) m.userData.wanted = vis.character(this.v.characters[m.userData.pick.index]);
    // The parts go with their characters (the Characters layer and the character's own test), and the Parts layer.
    this.groups.parts.visible = vis.characters && vis.parts !== false;
    for (const r of this.groups.parts.children) r.visible = vis.character(this.v.characters[r.userData.character]);
    for (const m of this.groups.geometry.children) m.userData.wanted = true;
  }

  /** The visible meshes of the groups (for picking and the double-click pivot). */
  pickables(): THREE.Object3D[] {
    const out: THREE.Object3D[] = [];
    // Only what is drawn: a hidden part rig (or a part the rig hides) is not hit.
    const walk = (o: THREE.Object3D) => {
      if (!o.visible) return;
      if ((o as THREE.Mesh).isMesh) out.push(o);
      for (const c of o.children) walk(c);
    };
    for (const g of Object.values(this.groups)) walk(g);
    return out;
  }

  /** The placed object or character a pick names. */
  instance(p: Pick): Instance | undefined {
    return p.kind === 'object' ? this.objectInstances.get(p.index) : p.kind === 'character' ? this.characterInstances.get(p.index) : undefined;
  }

  /** gDefaultFar: the far plane the game clips the level meshes at. */
  get farPlane(): number | undefined {
    return this.v.fog?.far ?? this.v.header?.farPlane;
  }

  /**
   * Frustum, draw distance and budget: the instance and level meshes that pass. three.js culls by the frustum too;
   * this does it first so the budget counts only what would be drawn.
   */
  cull(cam: THREE.Camera, o: { drawDistance: boolean; budget: number; zoneCulling?: boolean }): DrawStats {
    cam.updateMatrixWorld();
    this.updateLights(pickCamera(cam));
    this.projScreen.multiplyMatrices(cam.projectionMatrix, cam.matrixWorldInverse);
    this.frustum.setFromProjectionMatrix(this.projScreen);
    const eye = cam.getWorldPosition(new THREE.Vector3());
    const dd = o.drawDistance;
    const far = this.farPlane ?? Infinity;
    const cand: { m: THREE.Mesh; d: number }[] = [];
    let culled = 0;
    let distanceCut = 0;
    let zoneCut = 0;
    // The game's own rules (visibility.ts) for the objects and characters: why each instance is left out, if it is.
    const gameCut = this.gameCulling(cam, eye, { distance: dd, zone: !!o.zoneCulling });
    // actor_selectLod under the game's draw distances; otherwise every character shows its own model.
    const lodOf = new Map<number, number>();
    this.v.characters.forEach((c, i) => {
      if (!c.lodModels || !c.cull) return;
      const own = Math.max(0, c.cull.lods.indexOf(c.type));
      const lod = dd ? actorLod(eye.distanceTo(new THREE.Vector3(...c.pos)), c.cull.lods.length, c.cull.lods[0] === MODEL_TEDIZ) : own;
      // (a LOD whose model has not arrived yet: the character's own model meanwhile)
      lodOf.set(i, lod === own || this.lodInstances.get(i)?.has(lod) ? lod : own);
    });
    const visit = (group: THREE.Group, inst?: Map<number, Instance>) => {
      if (!group.visible) return;
      // Per instance (a mesh's pick index names it, LOD meshes included): out past its draw distance, or zone-culled.
      const past = new Map<Instance, boolean>();
      const pastOf = (i: Instance) => {
        let p = past.get(i);
        if (p === undefined) {
          const why = gameCut?.get(i);
          past.set(i, (p = gameCut ? why === 'distance' || why === 'frustum' : i.at.distanceTo(eye) > i.drawDistance));
        }
        return p;
      };
      for (const c of group.children) {
        const m = c as THREE.Mesh;
        if (!m.userData.wanted || (m.userData.lod !== undefined && (lodOf.get(m.userData.pick.index) ?? m.userData.lod) !== m.userData.lod)) {
          m.visible = false;
          continue;
        }
        const owner = inst?.get(m.userData.pick?.index);
        if (owner && gameCut?.get(owner) === 'zone') {
          m.visible = false;
          zoneCut++;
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
        if ((dd || gameCut) && ((owner && pastOf(owner)) || (dd && !inst && d > far))) {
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
    if (cand.length > o.budget) {
      cand.sort((a, b) => a.d - b.d);
      for (let i = o.budget; i < cand.length; i++) cand[i].m.visible = false;
      budgetCut = cand.length - o.budget;
      cand.length = o.budget;
    }
    for (const c of cand) c.m.visible = true;
    return { drawn: cand.length, culled, budgetCut, distanceCut, zoneCut };
  }

  /**
   * The game's culling of the placed objects (gfx_buildDrawLists) and characters (actor_updateCulling) from a
   * perspective camera, by instance: 'distance' past a draw distance (or the game's own frustum test with its cull
   * radii), 'zone' hidden by the zone tree. Null when neither option is on or the camera is not a perspective one.
   */
  private gameCulling(cam: THREE.Camera, eye: THREE.Vector3, o: { distance: boolean; zone: boolean }): Map<Instance, 'distance' | 'frustum' | 'zone'> | null {
    if (!o.distance && !o.zone) return null;
    const vc = this.viewCameraOf(cam);
    if (!vc) return null;
    const zt = o.zone ? this.v.zoneTree ?? null : null;
    const views = zt ? zoneViews(zt, vc, cameraZoneRow(zt, eye.x, eye.z)) : null;
    const out = new Map<Instance, 'distance' | 'frustum' | 'zone'>();
    // With the draw distances off, only the zone culling: the other reasons are not applied.
    const vis = objectVisibility(this.v.objects, vc, zt, views, { zone: o.zone, distance: o.distance });
    for (const ob of this.v.objects) {
      const r = vis[ob.index];
      const inst = this.objectInstances.get(ob.index);
      if (!inst || !r || r.drawn || r.reason === 'hidden') continue;
      if (r.reason === 'zone') out.set(inst, 'zone');
      else if (o.distance) out.set(inst, r.reason === 'frustum' || r.reason === 'group' ? 'frustum' : 'distance');
    }
    this.v.characters.forEach((c, i) => {
      const inst = this.characterInstances.get(i);
      if (!inst || !c.cull) return;
      const r = actorVisibility({ ...c.cull, pos: c.pos, scale: c.scale, player: c.player === 1 }, vc, zt, views, { zone: o.zone, distance: o.distance });
      if (r.drawn) return;
      if (r.reason === 'zone') out.set(inst, 'zone');
      else if (o.distance) out.set(inst, r.reason === 'frustum' ? 'frustum' : 'distance');
    });
    return out;
  }

  /**
   * The culling camera of a three.js camera: its view matrix (the N64 order is three.js's own array) and its fields of
   * view, from the projection matrix (the cotangents of the half angles on its diagonal). Null for an orthographic one.
   */
  viewCameraOf(cam: THREE.Camera): ViewCamera | null {
    const p = cam.projectionMatrix.elements;
    // (a projection scaled as a whole, guPerspectiveF's `scale`, has -scale where three.js has -1)
    if (!(p[11] < 0) || !p[0] || !p[5]) return null;
    const fovX = (2 * Math.atan(-p[11] / p[0]) * 180) / Math.PI;
    const fovY = (2 * Math.atan(-p[11] / p[5]) * 180) / Math.PI;
    const near = this.v.fog?.near ?? this.v.header?.nearPlane ?? 10;
    return viewCamera(cam.matrixWorldInverse.elements, fovX, fovY, near, this.farPlane ?? 10000);
  }

  /**
   * The lights for `camera` and the level clock (lights3d.ts): the world pick to the level meshes and the world
   * objects, each character's pick to its instances (onBeforeRender) and its parts. Called by cull(), every frame.
   */
  updateLights(camera: PickCamera) {
    const g = this.geometry;
    const key = camera.eye.map((x) => Math.trunc(x)).join() + '/' + camera.target.map((x) => Math.trunc(x)).join();
    if (this.lightFor && this.lightFor.camera === key && this.lightFor.state === g?.state) return;
    this.lightFor = { camera: key, state: g?.state };
    const lf = levelLightFrame(this.v, g?.model.runtime, g?.state, camera);
    this.lightFrame = lf;
    if (g) g.built.setLights(lf.object);
    for (const m of this.objectModels.values()) m.built.setLights(lf.object);
    for (const [i, r] of this.partRigs) r.setLights(lf.character(i));
  }

  /** The lights of an actor at `pos` (a cutscene's actors), from the lights of the last cull(). */
  actorLightsAt(pos: [number, number, number], maxLights: number): SceneLights {
    return this.lightFrame?.at(pos, maxLights) ?? levelLights(this.v).actor;
  }

  /** Clears the current render target (with the sky's clear colour, else `background`) and draws the sky pass. */
  drawBackground(r: THREE.WebGLRenderer, cam: THREE.Camera, sky: boolean, background: THREE.Color) {
    const skyOn = sky && this.sky;
    r.setClearColor(skyOn && this.sky!.clear ? this.sky!.clear : background, 1);
    r.clear(true, true, true);
    if (skyOn) {
      this.sky!.update(cam, cam.getWorldPosition(new THREE.Vector3()));
      r.render(this.sky!.scene, this.sky!.camera);
      r.clearDepth();
    }
  }

  dispose() {
    this.disposed = true;
    this.geometry?.built.dispose();
    for (const m of this.objectModels.values()) m.built.dispose();
    for (const b of this.characterModels.values()) b.dispose();
    for (const r of this.partRigs.values()) r.dispose();
    this.sky?.dispose();
  }
}

/** The level view's viewport: the level content with overlays, picking, a selection outline and a draw budget. */
export class LevelViewer {
  readonly rig: CameraRig;
  readonly scene = new THREE.Scene();
  /** The triangles the microcode's clipper cuts (the floor under the camera), as it draws them (render/n64clip.ts). */
  private n64clip = installN64Clip(this.scene);
  readonly content: LevelContent;
  private renderer: THREE.WebGLRenderer;
  private host: HTMLElement;
  private observer: ResizeObserver;
  private frame = 0;
  private offChange: () => void;
  private opts: LevelViewOptions;
  private overlays: Record<OverlayId, THREE.Group>;
  private selection: THREE.Box3Helper | null = null;
  /** What is selected: its outline is made again when its models arrive (a link selects before they load). */
  private selected: Pick | null = null;
  private lastStats: DrawStats = { drawn: 0, culled: 0, budgetCut: 0, distanceCut: 0 };
  private statsListeners = new Set<(s: DrawStats) => void>();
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
    this.content = new LevelContent(v, { filter: opts.filter, lighting: opts.lighting }, this.visibility(opts));
    this.scene.add(this.content.root);
    this.content.onChange = () => this.contentChanged();
    this.overlays = buildOverlays(v);
    for (const g of Object.values(this.overlays)) this.scene.add(g);
    this.rig = new CameraRig(canvas, {
      bounds: () => this.content.bounds.getBoundingSphere(new THREE.Sphere()),
      pickables: () => this.pickables(),
    });
    this.offChange = this.rig.onChange(() => this.requestRender());
    this.observer = new ResizeObserver(() => this.resize());
    this.observer.observe(host);
    this.resize();
    this.overview();
    this.setOptions(opts);
  }

  get canvas(): HTMLCanvasElement {
    return this.renderer.domElement;
  }

  onStats(f: (s: DrawStats) => void): () => void {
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

  step() {
    this.content.step();
    this.requestRender();
  }

  setDaylight(day: boolean) {
    this.content.setDaylight(day);
    this.requestRender();
  }

  /** A model (or a part rig) arrived: the selection outline follows it, then one more frame. */
  contentChanged() {
    if (this.selected) this.select(this.selected);
    else this.requestRender();
  }

  get animated(): boolean {
    return this.content.animated;
  }

  // ---- options -------------------------------------------------------------------------------------------------

  /** The layer toggles: what the game draws at load, plus the hidden objects and scripted characters on request. */
  private visibility(o: LevelViewOptions): LevelVisibility {
    return {
      geometry: o.layers.has('geometry'),
      objects: o.layers.has('objects'),
      characters: o.layers.has('characters'),
      parts: o.layers.has('parts'),
      object: (p) => p.drawn || o.layers.has('hiddenObjects'),
      character: (c) => c.atLoad || o.layers.has('scripted'),
    };
  }

  setOptions(o: LevelViewOptions) {
    this.opts = o;
    this.content.setRender({ filter: o.filter, lighting: o.lighting });
    this.content.setPoseMode(o.pose ?? 'game');
    this.content.setVisibility(this.visibility(o));
    for (const [id, g] of Object.entries(this.overlays)) g.visible = o.overlays.has(id as OverlayId);
    this.requestRender();
  }

  // ---- picking -------------------------------------------------------------------------------------------------

  private pickables(): THREE.Object3D[] {
    const out = this.content.pickables();
    for (const g of Object.values(this.overlays)) {
      if (!g.visible) continue;
      g.traverse((o) => {
        if ((o as THREE.Mesh).isMesh && o.visible) out.push(o);
      });
    }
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
    this.selected = p;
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
    const inst = this.content.instance(p);
    const box = new THREE.Box3();
    if (inst) {
      for (const m of inst.meshes) {
        if (!m.geometry.boundingBox) continue;
        box.union(m.geometry.boundingBox.clone().applyMatrix4(m.matrixWorld));
      }
      // A character's parts are part of it (their posed vertices are in world space).
      if (p.kind === 'character') for (const m of this.content.parts.get(p.index)?.meshes() ?? []) if (m.visible && m.parent?.visible) box.union(new THREE.Box3().setFromBufferAttribute(m.geometry.getAttribute('position') as THREE.BufferAttribute));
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

  /** One frame into the canvas, or into `target`. */
  private draw(target: THREE.WebGLRenderTarget | null) {
    const cam = this.rig.camera;
    const s = this.content.cull(cam, { drawDistance: this.opts.drawDistance, budget: this.opts.budget, zoneCulling: this.opts.zoneCulling });
    const l = this.lastStats;
    if (s.drawn !== l.drawn || s.culled !== l.culled || s.budgetCut !== l.budgetCut || s.distanceCut !== l.distanceCut || s.zoneCut !== l.zoneCut) {
      this.lastStats = s;
      for (const f of this.statsListeners) f(s);
    }
    const r = this.renderer;
    r.setRenderTarget(target);
    this.content.drawBackground(r, cam, this.opts.layers.has('sky'), new THREE.Color().setStyle(this.opts.background, THREE.LinearSRGBColorSpace));
    // The game's far plane (gDefaultFar), when its draw distances are on.
    const persp = cam as THREE.PerspectiveCamera;
    const far = this.content.farPlane;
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
    this.n64clip.dispose();
    this.content.dispose();
    for (const g of Object.values(this.overlays)) disposeGroup(g);
    this.renderer.dispose();
    this.renderer.forceContextLoss();
    this.renderer.domElement.remove();
  }
}
