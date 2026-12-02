// The three.js side of cutscene playback: the level backdrop (the assembled level scene, level/backdrop.ts), one
// skinned model per actor, the world objects the tracks move, and two cameras (the game's camera shot, or the shared
// free CameraRig). The per-frame values come from playback.ts; this file only turns them into objects and draws.

import * as THREE from 'three';
import { installN64Clip } from '../../render/n64clip.ts';
import { buildScene, DEFAULT_LIGHTS, type BuiltScene, type SceneLights } from '../../render/scene.ts';
import { CameraRig } from '../../render/camera.ts';
import { initialRuntimeState, runtimeFrame, withExpression, type RuntimeState } from '../../runtime/model.ts';
import { morphOffsets } from '../../runtime/morph.ts';
import type { Client } from '../../ui/client.ts';
import type { Bone as AnimBone } from '../anim/eval.ts';
import type { AnimClipValue } from '../anim/index.ts';
import type { DecodedModel } from '../model/common.ts';
import { SHADOW_PART } from '../model/index.ts';
import { GAME_LIGHT_DIR } from '../model/applyframe.ts';
import { applyRuntime as applyModelRuntime } from '../level/scene3d.ts';
// Registers the assembled level as the backdrop provider.
import '../level/backdrop.ts';
import { levelBackdropProvider, type LevelBackdrop } from './backdrop.ts';
import type { CutsceneValue } from './index.ts';
import { actorPose, actorRoot, attachedRoot, clockOf, objectMatrix, projection, sampleFrame, shotAt, type ActorFrame, type CameraShot, type ClipData, type ShotSource, type StageFrame, type Vec3 } from './playback.ts';
import { bindPose, bindTranslations, skin, type SkinSource } from './skin.ts';
import { activePartSets, type StageActor } from './stage.ts';
import { collapseHiddenBones, resolveParts, type ResolvedParts } from '../../runtime/attachments.ts';
import { PartLoader, PartRig } from '../../render/parts.ts';
import { PART_SETS_ASSET, type PartSetsValue } from '../partsets/index.ts';
import { ParticleLayer } from '../../render/particles3d.ts';
import { ModelParticleLayer } from '../../render/modelparticles3d.ts';
import { EFFECT_TEXTURES_ASSET, type EffectTexturesValue } from '../effecttextures/index.ts';
import { CutsceneParticles, PORTED_SPAWNS } from './particles.ts';
import type { ParticleWorld } from '../../runtime/particles/world.ts';
import { afterimageAlpha, afterimageDraws } from '../../runtime/particles/afterimage.ts';
import { withRenderModeTable } from '../../runtime/rendermode.ts';

/** A model's run-time frame at game frame `frame` (state: its start state, else the model's default) pushed into a
 *  built scene, lit by `lights` (the level's) when given (level/scene3d.ts:applyRuntime). Returns the eyeParts. */
export function applyRuntime(built: BuiltScene, d: DecodedModel, frame: number, state?: RuntimeState, lights?: SceneLights): number | undefined {
  const rt = d.runtime;
  return applyModelRuntime(built, d, rt ? { ...(state ?? initialRuntimeState(rt)), frame } : undefined, lights);
}

/** The parts a model shows: its decoder's defaults (shadow parts and others marked hidden), then the lady
 *  cogs' eye-state parts 1-6 by face_showEyeParts (a set bit hides the part), as the model view does. */
export function partShown(d: DecodedModel, part: number, eyeParts?: number): boolean {
  if (eyeParts !== undefined && part >= 1 && part <= 6) return !(eyeParts & (1 << part));
  if (part >= SHADOW_PART) return false;
  return !d.parts.some((p) => p.index === part && p.hidden);
}

/** One actor: its model, skinned on the CPU by the bone matrices of each frame. */
class ActorModel {
  readonly built: BuiltScene;
  private src: SkinSource;
  private pos: THREE.BufferAttribute;
  private nrm: THREE.BufferAttribute;
  private bones: AnimBone[];
  private faceKey = '';
  /** The model's own positions, and the morphed copy skinning reads while a vertex morph shows (morphKey). */
  private basePositions: Float32Array;
  private morphed?: Float32Array;
  private morphKey = '';
  private rs?: RuntimeState;
  private lights?: SceneLights;
  /** Actor.hiddenBones from its parts (attach_applyOwnerEffects): collapsed in its own mesh only. */
  hiddenBones = 0;
  /** The lights of its parts (attach_draw lights the attachments with the owner's): the level's, else its own. */
  partLights: SceneLights;
  /** Its afterimage draws (trail_drawActorAfterimage), built on first use. */
  readonly ghostRoot = new THREE.Group();
  private ghosts: { built: BuiltScene; pos: THREE.BufferAttribute; nrm: THREE.BufferAttribute; alpha: number }[] = [];
  /** The root matrix of the last frame posed (vertices without a matrix slot). */
  private root: ArrayLike<number> = new Float32Array([1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]);

  readonly model: DecodedModel;

  /** `lights`: the level's actor lights (the backdrop's), else the model's own run-time lights. */
  constructor(model: DecodedModel, lights?: SceneLights) {
    this.lights = lights;
    this.model = model;
    // Own copies of the vertex arrays: the attributes are rewritten every frame.
    const mesh = { ...model.mesh, positions: model.mesh.positions.slice(), normals: model.mesh.normals.slice() };
    this.built = buildScene(mesh, model.images);
    for (const g of this.built.groups) g.mesh.frustumCulled = false;
    this.showParts(undefined);
    const geo = this.built.groups[0]?.mesh.geometry;
    this.pos = geo?.getAttribute('position') as THREE.BufferAttribute;
    this.nrm = geo?.getAttribute('normal') as THREE.BufferAttribute;
    this.basePositions = model.mesh.positions;
    this.src = { positions: model.mesh.positions, normals: model.mesh.normals, matrixIds: model.mesh.matrixIds, bind: bindTranslations(model.bones) };
    this.bones = model.bones.map((b) => ({ parent: b.parent, matrix: b.matrix, channel: b.channel, pos: b.offset }));
    const lf = model.runtime ? runtimeFrame(model.runtime, initialRuntimeState(model.runtime)).lights : undefined;
    this.partLights = lights ?? (lf ? { ambient: lf.ambient, color: lf.directional, direction: GAME_LIGHT_DIR } : { ...DEFAULT_LIGHTS });
    if (model.runtime) {
      this.rs = initialRuntimeState(model.runtime);
      this.showParts(applyRuntime(this.built, model, 0, this.rs, lights));
    } else if (lights) this.built.setLights(lights);
  }

  /** The lights of the actor where it stands (the backdrop's light_pickLights for it), for the actor and its parts. */
  setLights(l: SceneLights) {
    this.lights = l;
    this.partLights = l;
    this.built.setLights(l);
  }

  private showParts(eyeParts: number | undefined) {
    for (const g of this.built.groups) g.mesh.visible = partShown(this.model, g.part, eyeParts);
  }

  get boneCount() {
    return this.bones.length;
  }

  /** The bone matrices of a frame, without posing the mesh (the particle playback's emitters read them). */
  poseAt(a: ActorFrame, clip: (id: string) => ClipData | undefined, sine: ArrayLike<number> | undefined, root: Float32Array = actorRoot(a)): Float32Array {
    return actorPose(a, this.bones, clip, sine, root) ?? bindPose(this.src.bind, root);
  }

  /** Poses the mesh for one frame. Returns the matrices used (for the skeleton export and the tests). */
  update(a: ActorFrame, clip: (id: string) => ClipData | undefined, sine: ArrayLike<number> | undefined, gameFrame: number, root: Float32Array = actorRoot(a)) {
    const pose = actorPose(a, this.bones, clip, sine, root) ?? bindPose(this.src.bind, root);
    this.root = root;
    this.applyMorph(a.morph);
    if (this.pos) {
      skin(this.src, collapseHiddenBones(pose, this.hiddenBones), root, this.pos.array as Float32Array, this.nrm.array as Float32Array);
      this.pos.needsUpdate = true;
      this.nrm.needsUpdate = true;
    }
    this.built.root.visible = a.alpha > 0;
    // Face: the expression the events request, the eye codes they set, the head turn for the eye tiles.
    const rt = this.model.runtime;
    if (rt && this.rs) {
      const key = `${a.face.expression}/${a.face.defaultExpression}/${a.face.eyeCode.join()}/${Math.round(a.head.yaw)}/${Math.round(a.head.pitch)}/${gameFrame >> 3}`;
      if (key !== this.faceKey) {
        this.faceKey = key;
        let s = initialRuntimeState(rt);
        if (s.face) s = { ...s, face: { ...s.face, defaultExpression: a.face.defaultExpression } };
        if (a.face.expression || a.face.defaultExpression) s = withExpression(rt, s, a.face.expression || a.face.defaultExpression);
        if (s.face) {
          const ec: [number, number] = [...s.face.eyeCode] as [number, number];
          for (const e of [0, 1]) if (a.face.eyeCode[e] !== undefined && a.face.eyeTime[e] >= a.face.expressionTime) ec[e] = a.face.eyeCode[e]!;
          s = { ...s, face: { ...s.face, eyeCode: ec } };
        }
        s = { ...s, look: { yaw: a.head.yaw, pitch: a.head.pitch } };
        this.rs = s;
        this.showParts(applyRuntime(this.built, this.model, gameFrame, s, this.lights));
      }
    }
    return pose;
  }

  /**
   * The afterimage draws of this frame (actor_drawModel mode 4): the model again at each history frame's matrices, with
   * segment 8 bound to gModelXluRenderModes (the alpha is below 255) and the env alpha at `alpha`. The owner's hiddenParts
   * is the trail's (0: every part but the shadow parts). The history frames are already collapsed by the hidden bones
   * of the frame each was captured in (afterimage.ts); the rest is the actor's own draw state of this frame (its morphed
   * vertices, its colours, textures and lights: syncGhosts). `order`: the draw's place after the effects.
   */
  showGhosts(draws: { matrices: Float32Array; alpha: number; order: number }[]) {
    draws.forEach((d, k) => {
      let g = this.ghosts[k];
      if (!g) {
        const mesh = { ...this.model.mesh, positions: this.model.mesh.positions.slice(), normals: this.model.mesh.normals.slice(), materials: withRenderModeTable(this.model.mesh.materials, 'gModelXluRenderModes') };
        const built = buildScene(mesh, this.model.images);
        for (const gr of built.groups) {
          gr.mesh.frustumCulled = false;
          gr.mesh.visible = partShown(this.model, gr.part, 0);
        }
        const geo = built.groups[0]?.mesh.geometry;
        g = { built, pos: geo?.getAttribute('position') as THREE.BufferAttribute, nrm: geo?.getAttribute('normal') as THREE.BufferAttribute, alpha: 0 };
        this.ghosts[k] = g;
        this.ghostRoot.add(built.root);
      }
      if (g.pos) {
        skin(this.src, d.matrices, this.root, g.pos.array as Float32Array, g.nrm.array as Float32Array);
        g.pos.needsUpdate = true;
        g.nrm.needsUpdate = true;
      }
      for (const gr of g.built.groups) gr.mesh.renderOrder = d.order;
      g.alpha = d.alpha;
      g.built.root.visible = true;
    });
    for (let k = draws.length; k < this.ghosts.length; k++) this.ghosts[k].built.root.visible = false;
  }

  /** The afterimages draw with the actor's state: its uniforms (textures, colours, lights), the env alpha their own. */
  syncGhosts() {
    for (const g of this.ghosts) {
      if (!g.built.root.visible) continue;
      g.built.materials.forEach((m, i) => {
        const own = this.built.materials[i];
        if (!own) return;
        for (const [name, u] of Object.entries(own.uniforms)) if (name !== 'uEnv' && name !== 'uN64Clip' && m.uniforms[name]) m.uniforms[name].value = u.value;
        m.uniforms.uEnv.value = (own.uniforms.uEnv.value as THREE.Vector4).clone().setW(g.alpha / 255);
      });
    }
  }

  /**
   * The vertex morph (anim_morphVertices writes the model's own vertices, before the bones move them): skinning reads
   * the model's positions plus keyframe prev + (cur - prev) * blend. Keyframe 0 is the model's own vertices.
   */
  private applyMorph(m: ActorFrame['morph']) {
    const targets = this.model.morph?.targets;
    const key = m && targets ? `${m.prev}/${m.cur}/${m.blend}` : '';
    if (key === this.morphKey) return;
    this.morphKey = key;
    const off = m && targets ? morphOffsets(targets, m.prev, m.cur, m.blend) : null;
    if (!off) {
      this.src.positions = this.basePositions;
      return;
    }
    const base = this.basePositions;
    const out = this.morphed && this.morphed.length === base.length ? this.morphed : (this.morphed = new Float32Array(base.length));
    for (let i = 0; i < base.length; i++) out[i] = base[i] + off[i];
    this.src.positions = out;
  }

  dispose() {
    this.built.dispose();
    for (const g of this.ghosts) g.built.dispose();
  }
}

/** A world object moved by a type-3 track: a model placed by its WorldObject matrix. */
class ObjectModel {
  readonly root: THREE.Object3D;
  private dispose_: () => void;

  constructor(root: THREE.Object3D, dispose: () => void) {
    this.root = root;
    this.dispose_ = dispose;
    root.matrixAutoUpdate = false;
  }
  update(m: Float32Array, alpha: number) {
    // Row-vector MtxF -> three's column-major Matrix4 is the same array.
    this.root.matrix.fromArray(m);
    this.root.matrixWorldNeedsUpdate = true;
    this.root.visible = alpha > 0;
  }
  dispose() {
    this.dispose_();
  }
}

export interface StageLoadProgress {
  done: number;
  total: number;
  what: string;
}

export type CameraMode = 'cutscene' | 'free';

export class CutsceneStage3D {
  readonly renderer: THREE.WebGLRenderer;
  readonly scene = new THREE.Scene();
  /** The triangles the microcode's clipper cuts, as it draws them (render/n64clip.ts). */
  private n64clip = installN64Clip(this.scene);
  readonly gameCam = new THREE.PerspectiveCamera(50, 4 / 3, 10, 10000);
  readonly rig: CameraRig;
  mode: CameraMode = 'cutscene';
  backdrop: LevelBackdrop | null = null;
  /** The theme's background colour (behind the sky, or behind everything without a backdrop). */
  private background = new THREE.Color(0x141311);
  readonly actors = new Map<number, ActorModel>();
  readonly objects = new Map<number, ObjectModel>();
  /** The actors' parts (render/parts.ts), by actor id, and what each was last resolved for. */
  readonly parts = new Map<number, { rig: PartRig; key: string; resolved: ResolvedParts | null }>();
  private partData: PartSetsValue | null = null;
  readonly clips = new Map<string, AnimClipValue>();
  sine: ArrayLike<number> | undefined;
  readonly problems: string[] = [];
  private observer: ResizeObserver;
  private raf = 0;
  private lastShot: CameraShot | null = null;
  /** Where the shown shot comes from (shotAt): 'first' and 'none' mean no cutscene camera yet. */
  shotSource: ShotSource = 'none';
  /** The actors' positions (ActorFrame.pos) of the last frame set, for the free camera's bounds. */
  private actorPos: Vec3[] = [];
  /** The same by actor id, for their lights (draw). */
  private actorAt = new Map<number, Vec3>();
  private onModeChange = new Set<(m: CameraMode) => void>();
  /** The particle playback (formats/cutscene/particles.ts) and its layer, when the scene spawns a ported effect. */
  private particles: CutsceneParticles | null = null;
  private particleLayer: ParticleLayer | null = null;
  /** The model particles' layer (render/modelparticles3d.ts), when the effects spawn particle models. */
  private modelLayer: ModelParticleLayer | null = null;
  private particleWorld: ParticleWorld | null = null;
  /** Spawn calls the particle playback does not port, by function (for the problems list). */
  unportedEffects: { fn: string; count: number }[] = [];

  private host: HTMLElement;
  private v: CutsceneValue;

  constructor(host: HTMLElement, v: CutsceneValue) {
    this.host = host;
    this.v = v;
    this.renderer = new THREE.WebGLRenderer({ antialias: true, preserveDrawingBuffer: true });
    this.renderer.setPixelRatio(Math.min(devicePixelRatio, 2));
    this.renderer.outputColorSpace = THREE.LinearSRGBColorSpace;
    const canvas = this.renderer.domElement;
    canvas.style.display = 'block';
    canvas.tabIndex = 0;
    canvas.setAttribute('role', 'img');
    canvas.setAttribute('aria-label', 'Cutscene stage. Drag to look around with the free camera; press C for the cutscene camera, Space to play.');
    host.appendChild(canvas);
    this.gameCam.matrixAutoUpdate = true;
    this.rig = new CameraRig(canvas, {
      bounds: () => this.bounds().getBoundingSphere(new THREE.Sphere()),
      pickables: () => this.backdrop?.pickables() ?? [],
    });
    // Taking hold of the view leaves the cutscene camera, starting from where it was.
    this.rig.controls.addEventListener('start', () => {
      if (this.mode === 'cutscene') this.setMode('free');
    });
    this.rig.onChange(() => this.requestRender());
    this.observer = new ResizeObserver(() => this.resize());
    this.observer.observe(host);
    this.resize();
  }

  bounds(): THREE.Box3 {
    const b = new THREE.Box3();
    if (this.backdrop && !this.backdrop.bounds.isEmpty()) b.copy(this.backdrop.bounds);
    // The actors by their frame positions: the geometry's own boxes are bind-pose, model-space (CPU skinning
    // does not update them), so they would pull the bounds to the origin.
    const half = new THREE.Vector3(100, 100, 100);
    for (const p of this.actorPos) b.union(new THREE.Box3().setFromCenterAndSize(new THREE.Vector3(...p), half.clone().multiplyScalar(2)));
    if (b.isEmpty()) b.set(new THREE.Vector3(-500, -500, -500), new THREE.Vector3(500, 500, 500));
    return b;
  }

  /** Loads the backdrop, the actor and object models and the clips. Missing pieces become problems, not errors. */
  async load(client: Client, progress: (p: StageLoadProgress) => void): Promise<void> {
    const st = this.v.stage;
    const models = new Map<string, Promise<DecodedModel | null>>();
    const decodeModel = (id: string) => {
      let p = models.get(id);
      if (!p) {
        p = client.decode(id).then((d) => d.value as DecodedModel).catch((e) => {
          this.problems.push(`${id}: ${(e as Error).message}`);
          return null;
        });
        models.set(id, p);
      }
      return p;
    };
    // The level goes first: the actors and objects take its lights, and level-model objects its model table.
    let levelJob: Promise<void> = Promise.resolve();
    const clipIds = [...new Set(st.actors.flatMap((a) => a.anims.map((s) => s.clip).filter((c): c is string => !!c)))];
    const jobs: { what: string; run: () => Promise<void> }[] = [];
    jobs.push({
      what: 'level',
      run: async () => {
        try {
          const provider = levelBackdropProvider();
          this.backdrop = provider ? await provider.load(client, { level: st.level, assetId: st.backdrop, stage: st }) : null;
          if (this.backdrop) {
            this.scene.add(this.backdrop.root);
            this.problems.push(...this.backdrop.problems.map((p) => `level: ${p}`));
          } else this.problems.push(provider ? 'no level scene for this level' : 'no level backdrop provider');
        } catch (e) {
          this.problems.push(`level: ${(e as Error).message}`);
        }
      },
    });
    for (const a of st.actors) {
      if (!a.model) continue;
      jobs.push({
        what: a.model,
        run: async () => {
          const d = await decodeModel(a.model!);
          if (!d) return;
          await levelJob;
          const m = new ActorModel(d, this.backdrop?.lights?.actor);
          this.actors.set(a.id, m);
          this.scene.add(m.built.root);
          this.scene.add(m.ghostRoot);
        },
      });
    }
    // The part sets (formats/partsets): the table, then one rig per actor that gets a set; its models load as needed.
    if (st.actors.some((a) => a.model && (a.partSets.initial.length || a.partSets.events.length))) {
      jobs.push({
        what: PART_SETS_ASSET,
        run: async () => {
          try {
            this.partData = (await client.decode(PART_SETS_ASSET)).value as PartSetsValue;
          } catch (e) {
            this.problems.push(`part sets: ${(e as Error).message}`);
            return;
          }
          const loader = new PartLoader(client, this.partData);
          for (const a of st.actors) {
            if (!a.model || !(a.partSets.initial.length || a.partSets.events.length)) continue;
            const rig = new PartRig(loader);
            this.parts.set(a.id, { rig, key: '', resolved: null });
            this.scene.add(rig.root);
            // Load every model the actor's sets name, so that a set appears on its frame.
            const all = [...new Set([...a.partSets.initial, ...a.partSets.events.filter((e) => e.action === 0).map((e) => e.set)])];
            const type = a.type ?? 0;
            const r = resolveParts(this.partData.table, all, { type, drawtype: this.partData.drawTypes[type] ?? 0, anim: 0, cutscene: true }, { usModel: (m) => this.partData!.usIds[m], version: this.partData!.version });
            await Promise.all(r.parts.map((p) => loader.clip(p)));
            await rig.setParts(r.parts);
          }
        },
      });
    }
    for (const o of st.objects) {
      if (!o.model) continue;
      jobs.push({
        what: o.model,
        run: async () => {
          if (o.part !== undefined) {
            // A level model: the backdrop owns the level model table.
            await levelJob;
            const r = this.backdrop?.levelModel(o.part);
            if (!r) return void this.problems.push(`object ${o.id}: level model ${o.part} not in the backdrop`);
            this.scene.add(r);
            this.objects.set(o.track, new ObjectModel(r, () => {}));
            return;
          }
          const d = await decodeModel(o.model!);
          if (!d) return;
          await levelJob;
          const b = buildScene(d.mesh, d.images);
          const eyes = applyRuntime(b, d, 0, undefined, this.backdrop?.lights?.object);
          for (const g of b.groups) g.mesh.visible = partShown(d, g.part, eyes);
          const g = new THREE.Group();
          g.add(b.root);
          this.scene.add(g);
          this.objects.set(o.track, new ObjectModel(g, () => b.dispose()));
        },
      });
    }
    if (st.effects.some((e) => PORTED_SPAWNS.has(e.spawn))) {
      jobs.push({
        what: EFFECT_TEXTURES_ASSET,
        run: async () => {
          try {
            const t = (await client.decode(EFFECT_TEXTURES_ASSET)).value as EffectTexturesValue;
            this.particleLayer = new ParticleLayer(t);
            this.scene.add(this.particleLayer.mesh);
            this.scene.add(this.particleLayer.screen);
            // The seed and gCosTable default to the stage's (the ROM's .data values).
            this.particles = new CutsceneParticles(this.v, (tick) => this.particleHost(tick), { frameCounts: t.entries.map((e) => e.frameCount), animFrameCounts: t.anims.map((e) => e?.frameCount ?? 0) });
          } catch (e) {
            this.problems.push(`particles: ${(e as Error).message}`);
          }
        },
      });
    }
    if (st.particleModels) {
      // particle_loadModel: the bank 09 models of the particle models the effects spawn.
      const models = new Map<number, DecodedModel>();
      for (const [m, id] of Object.entries(st.particleModels))
        jobs.push({
          what: id,
          run: async () => {
            const d = await decodeModel(id);
            if (d) models.set(Number(m), d);
          },
        });
      this.modelLayer = new ModelParticleLayer(models);
      this.scene.add(this.modelLayer.root);
    }
    for (const id of clipIds) {
      jobs.push({
        what: id,
        run: async () => {
          try {
            const c = (await client.decode(id)).value as AnimClipValue;
            this.clips.set(id, c);
            this.sine ??= c.sine ?? undefined;
          } catch (e) {
            this.problems.push(`${id}: ${(e as Error).message}`);
          }
        },
      });
    }
    let done = 0;
    const total = jobs.length;
    progress({ done, total, what: '' });
    // A few at a time: the worker decodes one by one anyway, and the level goes first.
    const queue = jobs.slice();
    levelJob = queue.shift()!.run().then(() => progress({ done: ++done, total, what: 'level' }));
    const worker = async () => {
      for (let j = queue.shift(); j; j = queue.shift()) {
        await j.run();
        progress({ done: ++done, total, what: j.what });
      }
    };
    await Promise.all([levelJob, worker(), worker(), worker()]);
    this.actorPos = st.actors.flatMap((a) => (a.spawn ? [[a.spawn.x, a.spawn.y, a.spawn.z] as Vec3] : []));
    const b = this.bounds();
    const sphere = b.getBoundingSphere(new THREE.Sphere());
    this.rig.setState({ pos: [sphere.center.x + sphere.radius, sphere.center.y + sphere.radius * 0.6, sphere.center.z + sphere.radius], target: [sphere.center.x, sphere.center.y, sphere.center.z], ortho: false });
    this.applyTheme();
  }

  clip = (id: string): ClipData | undefined => this.clips.get(id);

  /**
   * The scene the particles see at `tick`: the actors' bone matrices of that frame (playback.ts:sampleFrame and the
   * port of the bone builder, the parents of attached actors first) and the level floor. Worked out only when an
   * emitter asks.
   */
  private particleHost(tick: number) {
    let frame: StageFrame | null = null;
    const poses = new Map<number, Float32Array | null>();
    const st = this.v.stage;
    const bones = (id: number, depth = 0): Float32Array | null | undefined => {
      if (poses.has(id)) return poses.get(id);
      const i = st.actors.findIndex((a) => a.id === id);
      if (i < 0) return undefined;
      frame ??= sampleFrame(this.v, tick);
      const a = frame.actors[i];
      if (a.removed) return undefined;
      const m = this.actors.get(id);
      let pose: Float32Array | null = null;
      if (m) {
        let root: Float32Array | undefined;
        if (a.attach && depth < 8) {
          const pp = bones(a.attach.parent, depth + 1);
          root = (pp && attachedRoot(pp, a.attach.bone, a.scaleXZ, a.scaleY)) || undefined;
        }
        pose = m.poseAt(a, this.clip, this.sine, root);
      }
      poses.set(id, pose);
      return pose;
    };
    return {
      actorBones: (id: number) => bones(id),
      floorUnder: (pos: Vec3) => this.backdrop?.floorUnder?.(pos) ?? null,
      hiddenBones: (id: number) => {
        const i = st.actors.findIndex((a) => a.id === id);
        if (i < 0) return 0;
        frame ??= sampleFrame(this.v, tick);
        return this.hiddenBonesAt(i, frame.actors[i], tick);
      },
    };
  }

  /** Resolved Actor.hiddenBones by actor and part-set key (hiddenBonesAt). */
  private hiddenCache = new Map<string, number>();

  /** Actor.hiddenBones of actor `i` at `tick`: the owner bones its parts hide (as poseParts resolves them), 0 without parts. */
  private hiddenBonesAt(i: number, a: ActorFrame, tick: number): number {
    const data = this.partData;
    const sa = this.v.stage.actors[i];
    if (!data || !this.parts.has(sa.id)) return 0;
    const act = activePartSets(sa.partSets, tick, this.v.timeline.startTime);
    const anim = a.anim && !a.anim.seg.stops ? a.anim.seg.anim : undefined;
    const type = sa.type ?? 0;
    const key = `${sa.id}|${act.sets.join(',')}|${anim}`;
    let h = this.hiddenCache.get(key);
    if (h === undefined) {
      h = resolveParts(data.table, act.sets, { type, drawtype: data.drawTypes[type] ?? 0, anim, frame: a.anim?.frame ?? 0, cutscene: true }, { usModel: (mm) => data.usIds[mm], version: data.version }).ownerHiddenBones;
      this.hiddenCache.set(key, h);
    }
    return h;
  }

  /**
   * The light of a lit particle draw (render/particles3d.ts LitColour): the ambient and at most `maxLights` point lights
   * that the level picks for an actor at `pick`, each point light counted at the point it lights. The game picks the
   * lights of a sprite particle nowhere (light_getLitColourAt reads gPickedLights, the last pick) and those of a quad
   * sprite or a trail at its position (math_emitPointLights, light_pickLights): the level's actor pick is an
   * approximation of both.
   */
  private litColour = (pick: Vec3, maxLights: number) => {
    const l = this.backdrop?.actorLights?.(pick, maxLights);
    return (pos: Vec3): [number, number, number] => {
      if (!l) return [255, 255, 255];
      const sum = l.ambient.map((x) => x * 255);
      for (const p of l.points ?? []) {
        // src: src/game/Lighting/PointLight/pointlight.c:light_getLitColourAt (radius * 2048 / distSq, at most 1)
        const d2 = (p.pos[0] - pos[0]) ** 2 + (p.pos[1] - pos[1]) ** 2 + (p.pos[2] - pos[2]) ** 2;
        const k = Math.min(1, (p.radius * 2048) / d2);
        for (let c = 0; c < 3; c++) sum[c] += k * p.color[c] * 255;
      }
      return sum.map((x) => Math.min(255, Math.trunc(x))) as [number, number, number];
    };
  };

  /** Poses everything for one frame and moves the game camera to its shot. */
  setFrame(fr: StageFrame, gameFrame: number) {
    const st = this.v.stage;
    this.actorPos = fr.actors.map((a) => a.pos);
    fr.actors.forEach((a, i) => this.actorAt.set(st.actors[i].id, a.pos));
    // Command 0x3D: an attached actor stands on a bone of its parent this frame, so the parents are posed first.
    const poses = new Map<number, Float32Array>();
    const done = new Set<number>();
    const one = (i: number, depth = 0) => {
      const a = fr.actors[i];
      const id = st.actors[i].id;
      if (done.has(id)) return;
      done.add(id);
      let root: Float32Array | undefined;
      if (a.attach) {
        const pi = st.actors.findIndex((x) => x.id === a.attach!.parent);
        if (pi >= 0 && pi !== i && depth < 8) one(pi, depth + 1);
        const pp = poses.get(a.attach.parent);
        root = (pp && attachedRoot(pp, a.attach.bone, a.scaleXZ, a.scaleY)) || undefined;
      }
      const m = this.actors.get(id);
      const pose = m?.update(a, this.clip, this.sine, gameFrame, root);
      if (pose) poses.set(id, pose);
      if (root) this.actorAt.set(id, [root[12], root[13], root[14]]);
      const pr = this.parts.get(id);
      if (m && pr && pose) this.poseParts(st.actors[i], m, pr, a, pose, fr.tick);
    };
    fr.actors.forEach((_, i) => one(i));
    for (const o of fr.objects) this.objects.get(o.track)?.update(objectMatrix(o), o.alpha);
    this.backdrop?.setFrame?.(gameFrame, fr.world);
    if (this.particles) {
      this.particleWorld = this.particles.at(fr.tick);
      this.unportedEffects = this.particleWorld.unportedSpawns();
      this.showAfterimages(this.particleWorld, fr);
    }
    // cutscene_applyTracks skips a camera track it cannot apply: the camera keeps the last shot of the game
    // frames before this one (shotAt), whatever was viewed before a seek.
    const at = fr.camera ? { shot: fr.camera, source: 'frame' as const } : shotAt(this.v, fr.tick, clockOf(this.v));
    this.shotSource = at.source;
    const shot = at.shot;
    this.lastShot = shot;
    if (!shot) {
      // No cutscene camera in the whole scene: the free camera's fit.
      const sp = this.bounds().getBoundingSphere(new THREE.Sphere());
      const c = this.gameCam;
      c.position.set(sp.center.x + sp.radius, sp.center.y + sp.radius * 0.6, sp.center.z + sp.radius);
      c.up.set(0, 1, 0);
      c.lookAt(sp.center);
      c.updateMatrixWorld(true);
      c.fov = 50;
      c.aspect = 4 / 3;
      c.near = Math.max(1, sp.radius / 1000);
      c.far = sp.radius * 10;
      c.updateProjectionMatrix();
    }
    if (shot) {
      const c = this.gameCam;
      c.position.set(...shot.eye);
      c.up.set(0, 1, 0);
      c.lookAt(new THREE.Vector3(...shot.focus));
      // guLookAtReflect, then math_mtxRotateRPY(0, 0, Roll) multiplied after it: the view turns by Roll.
      c.rotateZ((-shot.roll * Math.PI) / 180);
      c.updateMatrixWorld(true);
      // The shot's FOVs on the camera too (the sky pass copies fov and aspect): aspect = tan(fovX / 2) / tan(fovY / 2).
      c.fov = shot.fovY;
      c.aspect = Math.tan((shot.fovX * Math.PI) / 360) / Math.tan((shot.fovY * Math.PI) / 360);
      c.near = fr.world.near;
      c.far = fr.world.far;
      c.projectionMatrix.fromArray(projection(shot, fr.world.near, fr.world.far));
      c.projectionMatrixInverse.copy(c.projectionMatrix).invert();
    }
    this.requestRender();
  }

  /**
   * The afterimages (trail_drawBoneTrails(0)): drawn after the effects of groups 0 and 1, in list order, each trail's
   * oldest frame first. actor_drawModel skips an actor drawn at alpha 0 and multiplies the trail's alpha with the actor's.
   */
  private showAfterimages(w: ParticleWorld, fr: StageFrame) {
    const st = this.v.stage;
    const by = new Map<number, { matrices: Float32Array; alpha: number; order: number }[]>();
    afterimageDraws(w).forEach((d, k) => {
      const i = st.actors.findIndex((a) => a.id === d.actor);
      const a = fr.actors[i];
      if (!a || a.removed) return;
      const alpha = afterimageAlpha(d.alpha, a.alpha);
      if (alpha === 0) return;
      const list = by.get(d.actor) ?? [];
      list.push({ matrices: d.matrices, alpha, order: 1e6 + 1 + k });
      by.set(d.actor, list);
    });
    for (const [id, m] of this.actors) m.showGhosts(by.get(id) ?? []);
  }

  /**
   * The parts of one actor this frame: the sets it has at this tick (stage.ts:activePartSets), resolved for the anim
   * it plays (attach_hookHeldProp picks the prop's anim from it; gCutsceneStates[0] is 1), posed on its bone matrices.
   */
  private poseParts(sa: StageActor, m: ActorModel, pr: { rig: PartRig; key: string; resolved: ResolvedParts | null }, a: ActorFrame, pose: Float32Array, tick: number) {
    const data = this.partData;
    if (!data) return;
    const act = activePartSets(sa.partSets, tick, this.v.timeline.startTime);
    const anim = a.anim && !a.anim.seg.stops ? a.anim.seg.anim : undefined;
    const frame = a.anim?.frame ?? 0;
    const type = sa.type ?? 0;
    const key = `${act.sets.join(',')}|${anim}|${[...act.seg6].join()}|${[...act.seg7].join()}`;
    if (key !== pr.key) {
      pr.key = key;
      const r = resolveParts(data.table, act.sets, { type, drawtype: data.drawTypes[type] ?? 0, anim, frame, cutscene: true }, { usModel: (mm) => data.usIds[mm], version: data.version });
      // Actions 2 and 3 set the textures of the set's first attachment (attach_find(obj, set, 0)).
      for (const [set, i] of act.seg6) {
        const p = [...r.parts].reverse().find((q) => q.set === set && q.kind === 'attachment');
        if (p) p.seg6 = `gCutsceneAttachTexIds[${i}]`;
      }
      for (const [set, i] of act.seg7) {
        const p = [...r.parts].reverse().find((q) => q.set === set && q.kind === 'attachment');
        if (p) p.seg7 = `gCutsceneAttachTexIds[${i}]`;
      }
      pr.resolved = r;
      m.hiddenBones = r.ownerHiddenBones;
      void pr.rig.setParts(r.parts).then(() => this.requestRender());
    }
    const r = pr.resolved;
    if (!r) return;
    pr.rig.root.visible = a.alpha > 0;
    pr.rig.setLights(m.partLights);
    pr.rig.pose({ owner: pose, hiddenBones: r.ownerHiddenBones, ownerFrame: frame, ownerScale: [a.scaleXZ, a.scaleY], age: (p) => Math.max(0, tick - (act.created.get(p.set) ?? tick)) / clockOf(this.v).ticksPerFrame });
  }

  get shot() {
    return this.lastShot;
  }

  setMode(m: CameraMode) {
    if (m === this.mode) return;
    if (m === 'free' && this.lastShot) {
      // Start the free camera where the cutscene camera is.
      const s = this.lastShot;
      this.rig.setState({ pos: s.eye, target: s.focus, ortho: false });
    }
    this.mode = m;
    for (const f of this.onModeChange) f(m);
    this.requestRender();
  }

  onMode(f: (m: CameraMode) => void): () => void {
    this.onModeChange.add(f);
    return () => this.onModeChange.delete(f);
  }

  get camera(): THREE.Camera {
    return this.mode === 'cutscene' ? this.gameCam : this.rig.camera;
  }

  applyTheme() {
    const bg = getComputedStyle(document.documentElement).getPropertyValue('--bg').trim() || '#141311';
    this.background.setStyle(bg, THREE.LinearSRGBColorSpace);
    this.requestRender();
  }

  requestRender() {
    if (this.raf) return;
    this.raf = requestAnimationFrame(() => {
      this.raf = 0;
      this.draw();
    });
  }

  /** One frame into the current target: the backdrop's clear and sky first, then the stage. The game's draw
   *  distances apply to the cutscene camera only (the free camera sees the whole level). */
  private draw() {
    const r = this.renderer;
    const b = this.backdrop;
    if (b?.drawBackground) {
      r.autoClear = false;
      this.scene.background = null;
      b.drawBackground(r, this.camera, this.background, this.mode === 'cutscene');
      // Each actor's own lights where it stands, from the world pick the backdrop just made for this camera.
      // Actor.maxLights of a cutscene actor: 3, the spawn default for an actor that is not player 0 (labelled).
      if (b.actorLights)
        for (const [id, m] of this.actors) {
          const p = this.actorAt.get(id);
          if (!p) continue;
          m.setLights(b.actorLights(p, 3));
          this.parts.get(id)?.rig.setLights(m.partLights);
        }
    } else {
      r.autoClear = true;
      this.scene.background = this.background;
    }
    for (const m of this.actors.values()) m.syncGhosts();
    if (this.particleLayer && this.particleWorld) this.particleLayer.update(this.particleWorld, this.camera, this.litColour);
    // particle_drawModelParticle lights a lit particle with math_emitPointLights at its position: the level's actor pick.
    if (this.modelLayer && this.particleWorld) this.modelLayer.update(this.particleWorld, (pos, n) => this.backdrop?.actorLights?.(pos, n));
    r.render(this.scene, this.camera);
  }

  /** The view as a PNG at `scale` times the on-screen size (rendered again offscreen). */
  async screenshot(scale: number): Promise<Blob> {
    const w0 = Math.max(1, this.host.clientWidth);
    const h0 = Math.max(1, this.host.clientHeight);
    const k = Math.min(scale * (devicePixelRatio || 1), 4096 / w0, 4096 / h0);
    const w = Math.round(w0 * k);
    const h = Math.round(h0 * k);
    const rt = new THREE.WebGLRenderTarget(w, h, { samples: 4, colorSpace: THREE.NoColorSpace });
    try {
      this.renderer.setRenderTarget(rt);
      this.draw();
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
    cancelAnimationFrame(this.raf);
    this.observer.disconnect();
    this.rig.dispose();
    this.n64clip.dispose();
    this.backdrop?.dispose();
    for (const a of this.actors.values()) a.dispose();
    for (const o of this.objects.values()) o.dispose();
    for (const p of this.parts.values()) p.rig.dispose();
    this.particleLayer?.dispose();
    this.modelLayer?.dispose();
    this.renderer.dispose();
    this.renderer.forceContextLoss();
    this.renderer.domElement.remove();
  }
}

