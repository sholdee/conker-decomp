// Draws the model particles of a particle world (runtime/particles/model.ts): each one is its particle model (a bank 09
// model asset) built as a three.js scene and placed by the particle's matrix. docs/formats/runtime.md, "Particles".
//
// src: src/game/Particle/ModelParticle/modelparticle.c (particle_buildModelParticleMatrix, particle_drawModelParticle:
//      segment 8, the env colour, the geometry mode, math_emitPointLights, the matrix and the model's display list)

import * as THREE from 'three';
import type { DlMaterial } from '../n64/dl.ts';
import { GM } from '../n64/gbi.ts';
import type { DecodedModel } from '../formats/model/common.ts';
import { EFFECT_STATE } from '../formats/modelasset/index.ts';
import { withRenderModeTable } from '../runtime/rendermode.ts';
import { initialRuntimeState, runtimeFrame } from '../runtime/model.ts';
import type { ParticleWorld } from '../runtime/particles/world.ts';
import type { ModelParticle, Vec3 } from '../runtime/particles/objects.ts';
import { MODEL, modelParticleMatrix } from '../runtime/particles/model.ts';
import { buildScene, DEFAULT_LIGHTS, type BuiltScene, type SceneLights } from './scene.ts';

/**
 * The geometry mode particle_drawModelParticle sets before the model's display list: G_ZBUFFER, G_SHADE and
 * G_SHADING_SMOOTH, G_LIGHTING with flag 0x800 and 0x400000 with flag 0x1000; it clears the others of these and
 * G_CULL_BOTH, G_FOG, G_TEXTURE_GEN and G_TEXTURE_GEN_LINEAR.
 */
export function modelParticleGeometry(flags: number): { set: number; clear: number } {
  const lit = flags & MODEL.LIT;
  const dir = flags & MODEL.LIGHT_DIR;
  return {
    set: (lit ? GM.LIGHTING : 0) | (dir ? GM.RARE_400000 : 0) | GM.ZBUFFER | GM.SHADE | GM.SHADING_SMOOTH,
    clear: (lit ? 0 : GM.LIGHTING) | (dir ? 0 : GM.RARE_400000) | GM.CULL_FRONT | GM.CULL_BACK | GM.FOG | GM.TEXTURE_GEN | GM.TEXTURE_GEN_LINEAR,
  };
}

/**
 * The materials of a particle model as a particle draws them: segment 8 bound to gEffectXluRenderModes below alpha 255,
 * else gEffectOpaRenderModes, and the draw's geometry mode. The asset decoder ran the display list from the effect
 * state (formats/modelasset EFFECT_STATE): a bit that a material still has as the decoder started it is the draw's; a
 * bit the display list changed stays as the list sets it.
 */
export function modelParticleMaterials(materials: readonly DlMaterial[], alpha: number, flags: number): DlMaterial[] {
  const { set, clear } = modelParticleGeometry(flags);
  const bits = set | clear;
  const start = EFFECT_STATE.geometryMode ?? 0;
  return withRenderModeTable(materials, alpha < 0xff ? 'gEffectXluRenderModes' : 'gEffectOpaRenderModes').map((m) => {
    let g = m.geometryMode;
    for (let b = 1; b !== 0 && b <= bits; b <<= 1) {
      if (!(bits & b) || (g & b) !== (start & b)) continue;
      g = set & b ? g | b : g & ~b;
    }
    return g === m.geometryMode ? m : { ...m, geometryMode: g };
  });
}

interface Instance {
  model: number;
  key: string;
  built: BuiltScene;
}

/** The light of a lit model particle: the level's pick for an actor at `pos` with at most `maxLights` point lights. */
export type ModelLights = (pos: Vec3, maxLights: number) => SceneLights | undefined;

export class ModelParticleLayer {
  readonly root = new THREE.Group();
  private inst = new Map<number, Instance>();
  /** The particle models, by gParticleModelIds index (the stage loads the ones its effects spawn). */
  private models: Map<number, DecodedModel>;

  constructor(models: Map<number, DecodedModel>) {
    this.models = models;
    this.root.name = 'model particles';
    // Drawn with the other effects, after the actors (render/particles3d.ts).
    this.root.renderOrder = 1e6;
  }

  /** Places a built model for each live model particle of `w`. */
  update(w: ParticleWorld, lights: ModelLights): void {
    const seen = new Set<number>();
    for (const o of w.objects()) {
      if (o.kind !== 'model') continue;
      const d = this.models.get(o.model);
      const m = modelParticleMatrix(o);
      if (!d || !m) continue;
      seen.add(o.serial);
      const inst = this.instance(o, d);
      inst.built.root.matrix.fromArray(m);
      inst.built.root.matrixWorldNeedsUpdate = true;
      const base = d.runtime ? runtimeFrame(d.runtime, initialRuntimeState(d.runtime)).colours : null;
      // math_gfxSetEnvColor(0, 0, 0, alpha); prim and fog stay as the model has them.
      if (base) inst.built.setColours({ prim: base.prim, env: { r: 0, g: 0, b: 0, a: o.alpha }, fog: base.fog });
      if (o.flags & MODEL.LIT) inst.built.setLights(lights(o.pos, o.maxLights) ?? { ...DEFAULT_LIGHTS });
    }
    for (const [serial, i] of this.inst) {
      if (seen.has(serial)) continue;
      this.root.remove(i.built.root);
      i.built.dispose();
      this.inst.delete(serial);
    }
  }

  private instance(p: ModelParticle, d: DecodedModel): Instance {
    const key = `${p.alpha < 0xff ? 'xlu' : 'opa'}/${p.flags & (MODEL.LIT | MODEL.LIGHT_DIR)}`;
    const old = this.inst.get(p.serial);
    if (old && old.key === key && old.model === p.model) return old;
    if (old) {
      this.root.remove(old.built.root);
      old.built.dispose();
    }
    const built = buildScene({ ...d.mesh, materials: modelParticleMaterials(d.mesh.materials, p.alpha, p.flags) }, d.images);
    built.root.matrixAutoUpdate = false;
    for (const g of built.groups) {
      g.mesh.frustumCulled = false;
      g.mesh.renderOrder = 1e6;
    }
    this.root.add(built.root);
    const inst = { model: p.model, key, built };
    this.inst.set(p.serial, inst);
    return inst;
  }

  dispose(): void {
    for (const i of this.inst.values()) i.built.dispose();
    this.inst.clear();
  }
}
