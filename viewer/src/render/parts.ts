// The three.js side of part sets: one built model per resolved part (a bank 09 attachment or a bank 01 child
// object), skinned on the CPU each frame by the matrices formats/partsets/pose.ts gives it, in world space (or in
// the owner's model space, when the owner has no root). Shared by the model view, the level scene and the cutscene
// playback. docs/formats/models.md, "Part sets and attachments".
//
// src: src/game/Attach/Attachment/attachment.c:attach_draw (segment 1 = the vertices, segment 3 = the matrices,
//      segment 6 = seg6Id, hiddenDLists, the owner's lights and colours)

import * as THREE from 'three';
import type { AnimClipValue } from '../formats/anim/index.ts';
import type { Bone as EvalBone } from '../formats/anim/eval.ts';
import { evalBones } from '../formats/anim/character.ts';
import { bindTranslations, skin, type SkinSource } from '../formats/cutscene/skin.ts';
import type { DecodedModel } from '../formats/model/common.ts';
import type { PartSetsValue } from '../formats/partsets/index.ts';
import { partClipRef, poseParts, slotCount, type PartClip, type PosedPart, type PosePartsInput } from '../formats/partsets/pose.ts';
import type { ResolvedPart } from '../runtime/attachments.ts';
import { initialRuntimeState, runtimeFrame, variantFor } from '../runtime/model.ts';
import type { Client } from '../ui/client.ts';
import { buildScene, type BuiltScene, type SceneLights, type SceneOptions } from './scene.ts';

/** The asset a part draws: its bank 09 model or, for a child object, its bank 01 model. */
export function partAsset(v: Pick<PartSetsValue, 'attachAssets' | 'childAssets'>, p: ResolvedPart): string | undefined {
  return p.kind === 'child' ? v.childAssets[p.model] : v.attachAssets[p.model];
}

/** A stable key of a part within one owner. */
export const partKey = (p: ResolvedPart) => `${p.set}:${p.index}:${p.kind}:${p.model}`;

interface Instance {
  part: ResolvedPart;
  model: DecodedModel;
  built: BuiltScene;
  src: SkinSource;
  bones: EvalBone[];
  slots: number;
  pos?: THREE.BufferAttribute;
  nrm?: THREE.BufferAttribute;
  segKey?: string;
}

/** Loads what the parts need (models and clips), once per client. */
export class PartLoader {
  private models = new Map<string, Promise<DecodedModel | null>>();
  private clips = new Map<string, Promise<PartClip | null>>();
  readonly problems: string[] = [];
  readonly client: Client;
  readonly data: PartSetsValue;
  constructor(client: Client, data: PartSetsValue) {
    this.client = client;
    this.data = data;
  }

  model(id: string): Promise<DecodedModel | null> {
    let p = this.models.get(id);
    if (!p) {
      p = this.client.decode(id).then((d) => d.value as DecodedModel).catch((e) => {
        this.problems.push(`${id}: ${(e as Error).message}`);
        return null;
      });
      this.models.set(id, p);
    }
    return p;
  }

  clip(part: ResolvedPart): Promise<PartClip | null> {
    const ref = partClipRef(this.data, part);
    if (!ref) return Promise.resolve(null);
    let p = this.clips.get(ref.header);
    if (!p) {
      p = this.client.decode(ref.header).then((d) => {
        const c = d.value as AnimClipValue;
        return { header: c.header, frames: c.frames, numFrames: c.numFrames, sine: c.sine };
      }).catch((e) => {
        this.problems.push(`${ref.header}: ${(e as Error).message}`);
        return null;
      });
      this.clips.set(ref.header, p);
    }
    return p;
  }
}

/** The parts of one owner. */
export class PartRig {
  readonly root = new THREE.Group();
  private inst = new Map<string, Instance>();
  private clips = new Map<string, PartClip | null>();
  private parts: ResolvedPart[] = [];
  private opts?: SceneOptions;
  private lights?: SceneLights;
  private gen = 0;

  readonly loader: PartLoader;
  constructor(loader: PartLoader) {
    this.loader = loader;
    this.root.name = 'parts';
  }

  /** The parts to draw. Loads the models and clips it lacks; resolves once they are in. */
  async setParts(parts: ResolvedPart[]): Promise<void> {
    const gen = ++this.gen;
    this.parts = parts;
    const want = new Map(parts.map((p) => [partKey(p), p]));
    for (const [k, i] of this.inst) {
      if (want.has(k)) continue;
      this.root.remove(i.built.root);
      i.built.dispose();
      this.inst.delete(k);
    }
    await Promise.all(
      parts.map(async (p) => {
        const key = partKey(p);
        const ref = partClipRef(this.loader.data, p);
        if (ref && !this.clips.has(ref.header)) this.clips.set(ref.header, await this.loader.clip(p));
        const old = this.inst.get(key);
        if (old) {
          old.part = p;
          return;
        }
        const id = partAsset(this.loader.data, p);
        if (!id) return;
        const model = await this.loader.model(id);
        if (!model || gen !== this.gen || this.inst.has(key)) return;
        const mesh = { ...model.mesh, positions: model.mesh.positions.slice(), normals: model.mesh.normals.slice() };
        const built = buildScene(mesh, model.images);
        for (const g of built.groups) g.mesh.frustumCulled = false;
        const geo = built.groups[0]?.mesh.geometry;
        const inst: Instance = {
          part: p,
          model,
          built,
          src: { positions: model.mesh.positions, normals: model.mesh.normals, matrixIds: model.mesh.matrixIds, bind: bindTranslations(model.bones) },
          bones: evalBones(model.bones),
          slots: slotCount(model.mesh.matrixIds),
          pos: geo?.getAttribute('position') as THREE.BufferAttribute | undefined,
          nrm: geo?.getAttribute('normal') as THREE.BufferAttribute | undefined,
        };
        built.root.userData = { part: key };
        if (this.opts) built.setOptions(this.opts);
        if (this.lights) built.setLights(this.lights);
        this.inst.set(key, inst);
        this.root.add(built.root);
      }),
    );
  }

  get resolved(): readonly ResolvedPart[] {
    return this.parts;
  }

  /** Poses every part for one frame; returns what poseParts gave. */
  pose(input: Omit<PosePartsInput, 'model' | 'clip'>): PosedPart[] {
    const posed = poseParts(this.parts, {
      ...input,
      model: (p) => {
        const i = this.inst.get(partKey(p));
        return i ? { bones: i.bones, slots: i.slots } : undefined;
      },
      clip: (p) => {
        const ref = partClipRef(this.loader.data, p);
        return (ref && this.clips.get(ref.header)) || undefined;
      },
    });
    for (const pp of posed) {
      const i = this.inst.get(partKey(pp.part));
      if (!i) continue;
      const m = pp.matrices;
      i.built.root.visible = !!m;
      if (!m) continue;
      if (i.pos && i.nrm) {
        skin(i.src, m, m.subarray(0, 16), i.pos.array as Float32Array, i.nrm.array as Float32Array);
        i.pos.needsUpdate = true;
        i.nrm.needsUpdate = true;
      }
      for (const g of i.built.groups) g.mesh.visible = !(pp.part.kind === 'attachment' && (pp.part.hiddenDLists >> g.part) & 1) && !i.model.parts.some((q) => q.index === g.part && q.hidden);
      this.applySeg6(i);
    }
    return posed;
  }

  /** seg6Id and seg7Id (attach_draw binds them to segments 6 and 7 when not 0), through the model's runtime variants. */
  private applySeg6(i: Instance) {
    const rt = i.model.runtime;
    const t6 = i.part.seg6 ? this.loader.data.words[i.part.seg6] : undefined;
    const t7 = i.part.seg7 ? this.loader.data.words[i.part.seg7] : undefined;
    const key = `${t6}/${t7}`;
    if (!rt || key === i.segKey) return;
    i.segKey = key;
    const s = initialRuntimeState(rt);
    const over: Record<number, number> = { ...s.slotOverride };
    if (t6 !== undefined) over[6] = t6;
    if (t7 !== undefined) over[7] = t7;
    const f = runtimeFrame(rt, { ...s, slotOverride: over });
    for (const [img, variant] of variantFor(rt, i.model.mesh, f)) if (variant) i.built.setImage(img, variant.decoded);
  }

  setOptions(o: SceneOptions) {
    this.opts = o;
    for (const i of this.inst.values()) i.built.setOptions(o);
  }

  /** attach_draw lights the attachments with the owner's lights. */
  setLights(l: SceneLights) {
    this.lights = l;
    for (const i of this.inst.values()) i.built.setLights(l);
  }

  /** The meshes (for picking and bounds). */
  meshes(): THREE.Mesh[] {
    return [...this.inst.values()].flatMap((i) => i.built.groups.map((g) => g.mesh));
  }

  /** The posed models, for an export: each part's decoded model and the positions and normals it now shows. */
  posedModels(): { part: ResolvedPart; model: DecodedModel; positions: Float32Array; normals: Float32Array; visible: boolean }[] {
    return [...this.inst.values()].map((i) => ({
      part: i.part,
      model: i.model,
      positions: new Float32Array((i.pos?.array as Float32Array) ?? i.model.mesh.positions),
      normals: new Float32Array((i.nrm?.array as Float32Array) ?? i.model.mesh.normals),
      visible: i.built.root.visible,
    }));
  }

  dispose() {
    this.gen++;
    for (const i of this.inst.values()) i.built.dispose();
    this.inst.clear();
    this.root.clear();
  }
}
