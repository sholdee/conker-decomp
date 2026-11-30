// The animated glTF export of the character models (src/formats/anim/character.ts, src/render/gltf.ts):
// - every character model exports with ONE skin that all its skinned meshes share;
// - every animation of every character samples to finite values, and the sampled TRS, composed down the bone
//   hierarchy as glTF does, gives the evaluator's matrices (which match the game bit for bit, test/anim.test.ts);
// - Conker and the fire imp (the two vertex-morph models) export every clip and every morph keyframe, and the .glb
//   round-trips through three's GLTFLoader: counts, names, durations, and an AnimationMixer pose equal to the game's.

import { describe, expect, it } from 'vitest';
import * as THREE from 'three';
import { GLTFLoader, type GLTF } from 'three/examples/jsm/loaders/GLTFLoader.js';
import type { Explorer } from '../src/core/explorer.ts';
import { characterAnims, clipSource, evalBones, morphGroupOf } from '../src/formats/anim/character.ts';
import { buildBoneMatrices } from '../src/formats/anim/eval.ts';
import { ANIM_FPS, sampleClipTRS } from '../src/formats/anim/export.ts';
import { VTX_MORPH_GROUPS } from '../src/formats/anim/morph.ts';
import type { DecodedModel } from '../src/formats/model/common.ts';
import { modelGlb } from '../src/render/gltf.ts';
import { readGlbJson, type GltfJson } from '../src/render/gltfwriter.ts';
import { ALL, explorer, hasRom } from './roms.ts';

const models = (ex: Explorer) => [...ex.assets.values()].filter((a) => a.format === 'model');

/** Every float of every accessor of the .glb is finite. */
function finite(glb: Uint8Array, j: GltfJson): boolean {
  const jsonLen = new DataView(glb.buffer, glb.byteOffset).getUint32(12, true);
  const bin = glb.byteOffset + 20 + jsonLen + 8;
  const n = { SCALAR: 1, VEC2: 2, VEC3: 3, VEC4: 4, MAT4: 16 } as Record<string, number>;
  for (const a of j.accessors ?? []) {
    if (a.componentType !== 5126) continue;
    const v = j.bufferViews[a.bufferView];
    const f = new Float32Array(glb.buffer.slice(bin + v.byteOffset + (a.byteOffset ?? 0), bin + v.byteOffset + (a.byteOffset ?? 0) + a.count * n[a.type] * 4));
    for (const x of f) if (!Number.isFinite(x)) return false;
  }
  return true;
}

/** Every NORMAL accessor of the file holds unit vectors (glTF 2.0 requires it; the Khronos validator
 *  reports ACCESSOR_VECTOR3_NON_UNIT). Returns the worst length error. */
function normalError(glb: Uint8Array, j: GltfJson): number {
  const jsonLen = new DataView(glb.buffer, glb.byteOffset).getUint32(12, true);
  const bin = glb.byteOffset + 20 + jsonLen + 8;
  let worst = 0;
  for (const m of j.meshes ?? [])
    for (const p of m.primitives ?? []) {
      const i = p.attributes?.NORMAL;
      if (i === undefined) continue;
      const a = j.accessors[i];
      const v = j.bufferViews[a.bufferView];
      const start = bin + v.byteOffset + (a.byteOffset ?? 0);
      const f = new Float32Array(glb.buffer.slice(start, start + a.count * 12));
      for (let k = 0; k < f.length; k += 3) worst = Math.max(worst, Math.abs(Math.hypot(f[k], f[k + 1], f[k + 2]) - 1));
    }
  return worst;
}

function load(glb: Uint8Array): Promise<GLTF> {
  const buf = glb.buffer.slice(glb.byteOffset, glb.byteOffset + glb.byteLength) as ArrayBuffer;
  // Node has no image decoder: drop the images (the loader then binds no texture), keep everything else.
  const j = readGlbJson(glb);
  return new Promise((resolve, reject) => {
    const loader = new GLTFLoader();
    loader.register(() => ({ name: 'no-images', loadTexture: () => Promise.resolve(null) }) as never);
    loader.parse(buf, '', resolve, reject);
  }).then((g) => {
    (g as GLTF & { json?: GltfJson }).json ??= j;
    return g as GLTF;
  });
}

/** Composes local TRS (glTF order: T * R * S, parent * child) down the parent chain; column-major like three. */
function composeWorld(trs: ReturnType<typeof sampleClipTRS>, parents: (number | undefined)[], s: number): THREE.Matrix4[] {
  const local = trs.bones.map((b) =>
    new THREE.Matrix4().compose(
      new THREE.Vector3(b.t[s * 3], b.t[s * 3 + 1], b.t[s * 3 + 2]),
      new THREE.Quaternion(b.r[s * 4], b.r[s * 4 + 1], b.r[s * 4 + 2], b.r[s * 4 + 3]),
      new THREE.Vector3(b.s[s * 3], b.s[s * 3 + 1], b.s[s * 3 + 2]),
    ),
  );
  const world: THREE.Matrix4[] = [];
  const get = (i: number): THREE.Matrix4 => {
    if (world[i]) return world[i];
    const p = parents[i];
    return (world[i] = p === undefined ? local[i].clone() : get(p).clone().multiply(local[i]));
  };
  return trs.bones.map((_, i) => get(i));
}

/**
 * Matrix element k of a sample against the evaluator's: the rotation/scale elements (0-10) to 2e-5 absolute, the
 * translations (12-14) to 2e-5 of the pose's size (`size`: the largest |translation| of the pose, at least 1). Measured
 * on every US frame: at most 7.4e-6 and 3.6e-6 (float32 TRS composed in float64 against the game's f32 matrices; the
 * translation error grows with the distance from the root, up to 5.2e-4 at 0.48 in a pose 507 units across).
 */
const close = (k: number, a: number, b: number, size: number) => Math.abs(a - b) <= 2e-5 * (k < 12 ? 1 : size);

/** The largest |translation| of a pose (`m`: 16 floats per matrix slot), at least 1. */
function poseSize(m: ArrayLike<number>, bones: { matrix: number }[]): number {
  let s = 1;
  for (const b of bones) for (const k of [12, 13, 14]) s = Math.max(s, Math.abs(m[b.matrix * 16 + k]));
  return s;
}

/** Skip reasons that are the model's, not a lookup's: a clip of another skeleton in a shared bank. */
const OK_SKIP = /^the clip animates \d+ bones, the model has \d+$/;

/**
 * Models with an anim table and clips that cannot play any: one-bone props (the beehive, the aerial bomb, model 131)
 * whose clips animate 4, 8 and 6 bones. The evaluator needs a bone record per animated bone, and these have one.
 */
const ONE_BONE = new Set(['t/1/19', 't/1/77', 't/1/131']);

/** Models whose anim table is in the ROM but whose clip bank is not: the debug ROM's model 104 (0F [104], no 02 [104]). */
const NO_CLIPS: Partial<Record<string, string[]>> = { debug: ['t/1/104'] };

/** The structure of an animated .glb: one skin, one animation per anim, channels on real nodes, bounded inputs. */
function checkAnimatedGlb(id: string, glb: Uint8Array, anims: number): void {
  const j = readGlbJson(glb);
  expect(j.skins?.length ?? 0, id).toBe(1);
  expect(j.animations?.length ?? 0, id).toBe(anims);
  for (const an of j.animations ?? []) {
    expect(an.channels.length, `${id} ${an.name}`).toBeGreaterThan(0);
    for (const c of an.channels) {
      expect(c.target.node, `${id} ${an.name}`).toBeLessThan(j.nodes.length);
      expect(an.samplers[c.sampler], `${id} ${an.name}`).toBeDefined();
    }
    for (const sm of an.samplers) {
      const inp = j.accessors[sm.input];
      expect(inp.min?.length === 1 && inp.max?.length === 1, `${id} ${an.name}: sampler input min/max`).toBe(true);
      expect(j.accessors[sm.output].count, `${id} ${an.name}`).toBe(inp.count);
    }
  }
  expect(finite(glb, j), id).toBe(true);
  expect(normalError(glb, j), `${id}: NORMAL accessors must be unit length`).toBeLessThan(0.01);
}

const skeletonKey = (v: DecodedModel) => `${v.anims!.leader}:${v.anims!.clipBank}:${JSON.stringify(v.bones.map((b) => [b.parent, b.matrix, b.channel, b.offset]))}`;

function parentsOf(v: DecodedModel): (number | undefined)[] {
  const slot = new Map(v.bones.map((b, i) => [b.matrix, i]));
  return v.bones.map((b, i) => (i === 0 ? undefined : slot.get(b.parent)));
}

for (const ver of ALL) {
  describe.skipIf(!hasRom(ver))(`anim export ${ver}`, () => {
    it('every character model exports one shared skin', { timeout: 240_000 }, async () => {
      const ex = await explorer(ver);
      const list = models(ex);
      expect(list.length).toBeGreaterThan(100);
      let skinned = 0;
      let animated = 0;
      const done = new Set<string>();
      for (const a of list) {
        const v = (await ex.decode(a)).value as DecodedModel;
        const glb = modelGlb(v, a.id);
        const j = readGlbJson(glb);
        const users = j.nodes.filter((n) => n.skin !== undefined);
        expect(j.skins?.length ?? 0, a.id).toBe(users.length ? 1 : 0);
        expect(users.every((n) => n.skin === 0)).toBe(true);
        if (users.length) skinned++;
        expect(finite(glb, j), a.id).toBe(true);
        expect(normalError(glb, j), `${a.id}: NORMAL accessors must be unit length`).toBeLessThan(0.01);
        // The animated export, once per distinct skeleton (anim table, clip bank and bone table).
        if (!users.length || !v.anims) continue;
        const key = skeletonKey(v);
        if (done.has(key)) continue;
        done.add(key);
        const files = await ex.export(a.id, 'glb-anim');
        checkAnimatedGlb(a.id, files[0].data as Uint8Array, v.anims.anims.length);
        animated++;
      }
      console.log(`${ver}: ${list.length} character models, ${skinned} skinned (one skin each), ${animated} distinct skeletons exported with their animations`);
    });

    it.skipIf(ver === 'ects')('samples every animation of every character to the evaluator matrices', { timeout: 600_000 }, async () => {
      const ex = await explorer(ver);
      const t0 = performance.now();
      let anims = 0;
      let frames = 0;
      let modelsWith = 0;
      let skipped = 0;
      const done = new Set<string>();
      for (const a of models(ex)) {
        const v = (await ex.decode(a)).value as DecodedModel;
        if (!v.anims) continue;
        skipped += v.anims.skipped.length;
        // Only a clip of another skeleton may be skipped: every lookup the game makes finds its entries.
        for (const sk of v.anims.skipped) if (!OK_SKIP.test(sk.reason) && !NO_CLIPS[ver]?.includes(a.id)) throw new Error(`${a.id} ${sk.name}: ${sk.reason}`);
        // A model with an anim table and a non-empty clip bank plays at least one anim.
        const clipBank = ex.retailNode([0x02, v.anims.clipBank])?.children?.length ?? 0;
        if (v.anims.table && clipBank && !v.anims.anims.length && !ONE_BONE.has(a.id) && !NO_CLIPS[ver]?.includes(a.id)) throw new Error(`${a.id}: table ${v.anims.table} and bank 02 [${v.anims.clipBank}], but no anim plays`);
        if (!v.anims.anims.length) continue;
        modelsWith++;
        // Models with the same table, clip bank and bone table sample the same.
        const key = skeletonKey(v);
        if (done.has(key)) continue;
        done.add(key);
        const bones = evalBones(v.bones);
        const parents = parentsOf(v);
        for (const an of v.anims.anims) {
          const src = clipSource(ex, an);
          const trs = sampleClipTRS(src, bones, { closeLoop: true });
          expect(trs.times.length).toBe(an.numFrames + 1);
          let bad = 0;
          for (const b of trs.bones) for (const arr of [b.t, b.r, b.s]) for (const x of arr) if (!Number.isFinite(x)) bad++;
          if (bad) throw new Error(`${a.id} ${an.name}: ${bad} values are not finite`);
          // Every frame: the glTF composition of the samples is the game's pose.
          for (let fr = 0; fr < an.numFrames; fr++) {
            const want = buildBoneMatrices({ h: src.header, frames: src.frames, numFrames: src.numFrames, frame: fr }, bones, { sine: src.sine ?? undefined }).matrices;
            const got = composeWorld(trs, parents, fr);
            const size = poseSize(want, bones);
            for (let i = 0; i < bones.length; i++) {
              const o = bones[i].matrix * 16;
              const e = got[i].elements;
              for (const k of [0, 1, 2, 4, 5, 6, 8, 9, 10, 12, 13, 14]) {
                if (!close(k, e[k], want[o + k], size)) throw new Error(`${a.id} ${an.name} frame ${fr} bone ${i} [${k}]: ${e[k]} != ${want[o + k]}`);
              }
            }
            frames++;
          }
          anims++;
        }
      }
      console.log(`${ver}: ${modelsWith} characters with animations, ${done.size} distinct skeletons, ${anims} anims sampled, ${frames} frames composed and compared, ${skipped} entries skipped, ${((performance.now() - t0) / 1000).toFixed(1)} s`);
      expect(anims).toBeGreaterThan(5000);
    });

    for (const model of [0, 0x3a]) {
      it.skipIf(ver === 'ects')(`t/1/${model}: every clip and morph keyframe, through GLTFLoader`, { timeout: 240_000 }, async () => {
        const ex = await explorer(ver);
        const id = `t/1/${model}`;
        const v = (await ex.decode(ex.asset(id)!)).value as DecodedModel;
        const files = await ex.export(id, 'glb-anim');
        const glb = files[0].data as Uint8Array;
        const j = readGlbJson(glb);
        const list = characterAnims(ex, model, v.bones.length);
        expect(j.skins.length).toBe(1);
        expect(j.animations.length).toBe(list.anims.length);
        expect(list.anims.length).toBeGreaterThan(10);
        expect(finite(glb, j)).toBe(true);
        const gltf = await load(glb);
        expect(gltf.animations.map((c) => c.name)).toEqual(list.anims.map((x) => x.name));
        gltf.animations.forEach((c, i) => expect(c.duration).toBeCloseTo(list.anims[i].numFrames / ANIM_FPS, 4));
        const skinnedMeshes: THREE.SkinnedMesh[] = [];
        gltf.scene.traverse((o) => (o as THREE.SkinnedMesh).isSkinnedMesh && skinnedMeshes.push(o as THREE.SkinnedMesh));
        expect(skinnedMeshes.length).toBeGreaterThan(0);
        // One skin: every mesh binds the same joint objects.
        const joints = skinnedMeshes[0].skeleton.bones;
        expect(joints.length).toBe(v.bones.length);
        for (const m of skinnedMeshes) m.skeleton.bones.forEach((b, i) => expect(b).toBe(joints[i]));
        // Morph targets: every keyframe of the group, on the meshes whose vertices move.
        const g = morphGroupOf(model);
        const morphed = skinnedMeshes.filter((m) => m.morphTargetDictionary);
        expect(morphed.length).toBeGreaterThan(0);
        for (const m of morphed) expect(Object.keys(m.morphTargetDictionary!).length).toBe(VTX_MORPH_GROUPS[g].frameCount);
        // An AnimationMixer pose equals the game's matrices, with the root motion moving the root along +Z.
        const mixer = new THREE.AnimationMixer(gltf.scene);
        const bones = evalBones(v.bones);
        const picks = [0, 1, Math.floor(list.anims.length / 2), list.anims.findIndex((x) => x.flags & 0x40)].filter((i, k, a) => i >= 0 && a.indexOf(i) === k);
        for (const ai of picks) {
          const an = list.anims[ai];
          const src = clipSource(ex, an);
          mixer.stopAllAction();
          const action = mixer.clipAction(gltf.animations[ai]);
          action.play();
          for (const fr of [0, Math.floor(an.numFrames / 2), an.numFrames - 1]) {
            mixer.setTime(fr / ANIM_FPS);
            gltf.scene.updateMatrixWorld(true);
            const r = buildBoneMatrices({ h: src.header, frames: src.frames, numFrames: src.numFrames, frame: fr }, bones, { sine: src.sine ?? undefined });
            const dz = r.rootMotion && src.header.rootMotionEnd ? r.rootMotion.value / 32768 : 0;
            const size = poseSize(r.matrices, bones) + Math.abs(dz);
            for (let i = 0; i < bones.length; i++) {
              const o = bones[i].matrix * 16;
              const e = joints[i].matrixWorld.elements;
              for (const k of [0, 1, 2, 4, 5, 6, 8, 9, 10, 12, 13, 14]) {
                const want = r.matrices[o + k] + (k === 14 ? dz : 0);
                if (!close(k, e[k], want, size)) throw new Error(`${an.name} frame ${fr} bone ${i} [${k}]: ${e[k]} != ${want}`);
              }
            }
          }
        }
        console.log(`${ver} ${id}: ${(glb.length / 1e6).toFixed(1)} MB, ${j.animations.length} animations, ${j.meshes.length} meshes, ${morphed.length} with ${VTX_MORPH_GROUPS[g].frameCount} morph targets`);
      });
    }
  });
}

describe.skipIf(!hasRom('us'))('glTF normals (US)', () => {
  it('level geometry and attachment exports write unit normals', async () => {
    const ex = await explorer('us');
    for (const id of ['t/4/0', 't/4/1', 't/9/25']) {
      const a = ex.asset(id);
      expect(a, id).toBeDefined();
      if (!a) continue;
      const v = (await ex.decode(a)).value as DecodedModel;
      const glb = modelGlb(v, id);
      expect(normalError(glb, readGlbJson(glb)), id).toBeLessThan(0.01);
    }
  });
});
