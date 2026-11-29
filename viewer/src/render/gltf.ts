// glTF 2.0 binary (.glb) export of a decoded model. Pure (gltfwriter.ts and core/png.ts: no canvas,
// no three.js), so it runs in the worker, on the main thread and in Node for tests.
//
// What goes in: one mesh per material and display list, with positions, normals, vertex colours
// (COLOR_0) and UVs normalized to the base texture (tile 0, cropped to the tile's size); a
// base-colour texture with the tile's wrap modes; the bind-pose skeleton as joint nodes and ONE skin
// that every skinned mesh shares (every vertex follows one bone); and the raw N64 state of each
// material in its `extras.n64`. Optional: animations (per-bone translation, rotation and scale
// samples, and a translation of the model's root node for root motion) and morph targets.
//
// Node layout: node 0 is the model root ("actor": the run-time state in its extras, the joints
// below it). Skinned meshes are scene roots (a skinned mesh ignores its node transform; glTF
// validators warn when one has a parent). Meshes that are not skinned are children of the root.

import type { ExportFile } from '../core/asset.ts';
import { encodePng } from '../core/png.ts';
import type { DecodedModel } from '../formats/model/common.ts';
import { buildShader } from '../n64/combiner.ts';
import type { DlMaterial, DlTile } from '../n64/dl.ts';
import { combineText, decodeCombine } from '../n64/gbi.ts';
import type { DecodedImage } from '../n64/texprovider.ts';
import { ARRAY_BUFFER, ELEMENT_ARRAY_BUFFER, GltfWriter } from './gltfwriter.ts';

function tileSize(t: DlTile, img: DecodedImage): [number, number] {
  const tw = ((t.lrs - t.uls) >> 2) + 1;
  const th = ((t.lrt - t.ult) >> 2) + 1;
  const w = Math.min(img.width, t.maskS ? Math.min(1 << t.maskS, Math.max(tw, 1)) : Math.max(tw, 1));
  const h = Math.min(img.height, t.maskT ? Math.min(1 << t.maskT, Math.max(th, 1)) : Math.max(th, 1));
  return [Math.max(1, w), Math.max(1, h)];
}

/** The top-left w x h texels of the image. */
function crop(img: DecodedImage, w: number, h: number): Uint8Array {
  const out = new Uint8Array(w * h * 4);
  for (let y = 0; y < h; y++) out.set(img.rgba.subarray(y * img.width * 4, (y * img.width + w) * 4), y * w * 4);
  return out;
}

// glTF sampler wrap modes for the tile's cm bits: clamp, mirror or repeat. LINEAR mag, trilinear min.
const wrap = (cm: number) => (cm & 2 ? 33071 : cm & 1 ? 33648 : 10497);

/** The raw N64 state of a material, for `extras`. */
function n64Extras(m: DlMaterial, v: DecodedModel) {
  const [c0, c1] = decodeCombine(m.combine.w0, m.combine.w1);
  return {
    // The G_SETCOMBINE words, and both cycles as gDPSetCombineLERP names them.
    combine: { w0: m.combine.w0, w1: m.combine.w1, cycle1: combineText(c0), cycle2: combineText(c1) },
    otherModeH: m.otherModeH,
    otherModeL: m.otherModeL,
    renderModeEntry: m.renderMode,
    geometryMode: m.geometryMode,
    primColor: m.prim,
    primLodFrac: m.primLodFrac,
    envColor: m.env,
    fogColor: m.fog,
    blendColor: m.blend,
    texture: m.texture,
    tiles: m.tiles.map((t) => ({ ...t, source: t.image >= 0 ? v.mesh.images[t.image] : null })),
  };
}

/** Local translation, rotation (quaternion x, y, z, w) and scale per sample. */
export interface GltfTrs {
  t: Float32Array;
  r: Float32Array;
  s: Float32Array;
}

export interface GltfClip {
  name: string;
  /** Seconds per sample. */
  times: Float32Array;
  /** One TRS track set per bone record (DecodedModel.bones order). */
  bones: GltfTrs[];
  /** xyz translation of the model root node per sample (root motion), or none. */
  root?: Float32Array;
  extras?: Record<string, unknown>;
}

export interface GltfMorph {
  name: string;
  /** xyz offset per mesh vertex (DlResult vertex order). */
  deltas: Float32Array;
}

/**
 * A model drawn with another: a part (bank 09 attachment or bank 01 child object, formats/partsets) written as
 * unskinned meshes under the node of one of the owner's joints. Its positions and normals must be in that joint's
 * space (the bind pose: the part's posed vertices minus the joint's bind position).
 */
export interface GltfAttachment {
  name: string;
  /** Index in the owner's DecodedModel.bones of the joint it hangs from. */
  bone: number;
  model: DecodedModel;
  extras?: Record<string, unknown>;
}

export interface GlbOptions {
  animations?: GltfClip[];
  morphs?: GltfMorph[];
  /** Parts drawn with the model, as child nodes of their joints. */
  attachments?: GltfAttachment[];
  /** Extras for the root node, next to the run-time state. */
  extras?: Record<string, unknown>;
}

/** True when every sample of the track equals the first (component by component). */
function constant(a: Float32Array, n: number): boolean {
  for (let i = n; i < a.length; i++) if (a[i] !== a[i % n]) return false;
  return true;
}

export function modelGlb(v: DecodedModel, name: string, opts: GlbOptions = {}): Uint8Array {
  const w = new GltfWriter('Conker Explorer');
  const json = w.json;

  // The model root. The run-time state the export shows is the default state of src/runtime/ (the
  // decoded images are the slots' default textures).
  const rootExtras: Record<string, unknown> = { ...(opts.extras ?? {}) };
  if (v.runtime)
    rootExtras.runtime = {
      state: 'default',
      slots: v.runtime.slots.map((s) => ({ segment: s.segment, name: s.name, texture: s.texture ?? null, source: s.source, note: s.note })),
      renderModeTable: v.runtime.renderModes.initial || null,
    };
  const root = w.node({ name, children: [] as number[] });
  if (Object.keys(rootExtras).length) json.nodes[root].extras = rootExtras;
  json.scenes[0].nodes.push(root);

  // Skeleton: one joint per bone record, at its bind-pose offset from its parent. The first record
  // hangs from the root transform (anim_buildBoneMatrices never reads its parent byte), the others
  // from the record that writes their parent matrix.
  const slotToJoint = new Map<number, number>();
  v.bones.forEach((b, i) => slotToJoint.set(b.matrix, i));
  const jointNode: number[] = [];
  for (const b of v.bones) {
    jointNode.push(w.node({ name: `bone_${b.index}`, translation: [...b.offset], extras: { matrix: b.matrix, channel: b.channel, flags: b.flags } }));
  }
  const parentOf = (i: number): number | undefined => {
    if (i === 0) return undefined;
    const p = slotToJoint.get(v.bones[i].parent);
    return p === undefined || p === i ? undefined : p;
  };
  // A parent chain that loops (no model has one) is cut where it meets itself.
  const parents = v.bones.map((_, i) => {
    let p = parentOf(i);
    for (let k = 0, q = p; q !== undefined; k++, q = parentOf(q)) if (q === i || k > v.bones.length) return undefined;
    return p;
  });
  parents.forEach((p, i) => {
    const pn = p === undefined ? json.nodes[root] : json.nodes[jointNode[p]];
    (pn.children ??= []).push(jointNode[i]);
  });
  // Bind pose world positions (translations only, as readBones gives them).
  const world = v.bones.map((b) => b.world);
  let skin = -1;
  const useSkin = () => {
    if (skin >= 0 || !v.bones.length) return skin;
    const ibm = new Float32Array(v.bones.length * 16);
    world.forEach((p, i) => ibm.set([1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, -p[0], -p[1], -p[2], 1], i * 16));
    skin = json.skins.push({ name: `${name} skeleton`, joints: jointNode.slice(), skeleton: jointNode[0], inverseBindMatrices: w.accessor(ibm, 'MAT4') }) - 1;
    return skin;
  };

  // Materials and textures, made on first use (per model: the parts bring their own).
  const textures = new Map<string, number>();
  const texture = (mk: string, img: DecodedImage, imgIndex: number, t: DlTile): number => {
    const [tw, th] = tileSize(t, img);
    const key = `${mk}|${imgIndex}|${tw}x${th}|${t.cmS}|${t.cmT}`;
    let ti = textures.get(key);
    if (ti !== undefined) return ti;
    const image = w.image(encodePng(crop(img, tw, th), tw, th), `${mk ? `${mk}_` : ''}image_${imgIndex}`);
    const sampler = json.samplers.push({ magFilter: 9729, minFilter: 9987, wrapS: wrap(t.cmS), wrapT: wrap(t.cmT) }) - 1;
    ti = json.textures.push({ sampler, source: image }) - 1;
    textures.set(key, ti);
    return ti;
  };
  const materials = new Map<string, number>();
  const material = (vm: DecodedModel, mk: string, i: number): { index: number; textured: boolean } => {
    const m = vm.mesh.materials[i];
    const shader = buildShader(m);
    const img = m.texture.on && shader.usesTexel0 && m.tiles[0].image >= 0 ? vm.images[m.tiles[0].image] : null;
    let index = materials.get(`${mk}|${i}`);
    if (index === undefined) {
      const s = shader.state;
      const pbr: Record<string, unknown> = { metallicFactor: 0, roughnessFactor: 1 };
      if (img) pbr.baseColorTexture = { index: texture(mk, img, m.tiles[0].image, m.tiles[0]) };
      const mat: Record<string, unknown> = { name: `${mk ? `${mk}_` : ''}material_${i}`, pbrMetallicRoughness: pbr, extras: { n64: n64Extras(m, vm) } };
      if (s.blend) mat.alphaMode = 'BLEND';
      else if ((m.otherModeL & 0x1003) !== 0) {
        mat.alphaMode = 'MASK';
        mat.alphaCutoff = 0.5;
      }
      // glTF has no front-face culling: a material that culls front faces is written single-sided, as before.
      if (s.cull !== 'back' && s.cull !== 'front') mat.doubleSided = true;
      index = json.materials.push(mat) - 1;
      materials.set(`${mk}|${i}`, index);
    }
    return { index, textured: !!img };
  };

  /**
   * One mesh per material group of `vm`. The owner's meshes (`parent` undefined) are skinned when every vertex has a
   * joint; a part's meshes hang unskinned from `parent`.
   */
  const emit = (vm: DecodedModel, mk: string, parent: number | undefined, morphs: GltfMorph[]) => {
    const mesh = vm.mesh;
    const partNames = new Map(vm.parts.map((p) => [p.index, p.label]));
    for (const g of mesh.groups) {
      if (parent !== undefined && vm.parts.find((p) => p.index === g.part)?.hidden) continue;
      const m = mesh.materials[g.material];
      const mat = material(vm, mk, g.material);
      const img = mat.textured ? vm.images[m.tiles[0].image] : null;
      const [tw, th] = img ? tileSize(m.tiles[0], img) : [1, 1];
      const shift = (s: number) => (s === 0 ? 1 : s <= 10 ? 1 / (1 << s) : 1 << (16 - s));
      // Compact the vertices this group uses.
      const remap = new Map<number, number>();
      const index = new Uint32Array(g.indices.length);
      for (let i = 0; i < g.indices.length; i++) {
        let n = remap.get(g.indices[i]);
        if (n === undefined) remap.set(g.indices[i], (n = remap.size));
        index[i] = n;
      }
      const n = remap.size;
      if (!n) continue;
      const pos = new Float32Array(n * 3);
      const nrm = new Float32Array(n * 3);
      const col = new Float32Array(n * 4);
      const uv = new Float32Array(n * 2);
      const joints = v.bones.length > 255 ? new Uint16Array(n * 4) : new Uint8Array(n * 4);
      const weights = new Float32Array(n * 4);
      let hasNormals = false;
      let skinned = parent === undefined && v.bones.length > 0;
      for (const [src, dst] of remap) {
        pos.set(mesh.positions.subarray(src * 3, src * 3 + 3), dst * 3);
        // The mesh keeps the normal at the length its bytes have (the microcode lights with that); glTF wants
        // unit normals. A vertex with no normals address has only a z byte: not a normal. The same rule is in
        // gltfthree.ts (the level export's builder); keep the two in step.
        const nx = mesh.normals[src * 3];
        const ny = mesh.normals[src * 3 + 1];
        const nz = mesh.normals[src * 3 + 2];
        const nl = Math.hypot(nx, ny, nz);
        if (mesh.hasNormals[src] && nl > 0) {
          nrm[dst * 3] = nx / nl;
          nrm[dst * 3 + 1] = ny / nl;
          nrm[dst * 3 + 2] = nz / nl;
          hasNormals = true;
        } else nrm[dst * 3 + 1] = 1;
        for (let k = 0; k < 4; k++) col[dst * 4 + k] = mesh.colors[src * 4 + k] / 255;
        uv[dst * 2] = (mesh.uvs[src * 2] * shift(m.tiles[0].shiftS) - m.tiles[0].uls / 4 + 0.5) / tw;
        uv[dst * 2 + 1] = (mesh.uvs[src * 2 + 1] * shift(m.tiles[0].shiftT) - m.tiles[0].ult / 4 + 0.5) / th;
        if (skinned) {
          const j = slotToJoint.get(mesh.matrixIds[src]);
          if (j === undefined) skinned = false;
          else joints[dst * 4] = j;
        }
        weights[dst * 4] = 1;
      }
      const attributes: Record<string, number> = { POSITION: w.accessor(pos, 'VEC3', { target: ARRAY_BUFFER, minMax: true }) };
      if (hasNormals) attributes.NORMAL = w.accessor(nrm, 'VEC3', { target: ARRAY_BUFFER });
      attributes.COLOR_0 = w.accessor(col, 'VEC4', { target: ARRAY_BUFFER });
      if (mat.textured) attributes.TEXCOORD_0 = w.accessor(uv, 'VEC2', { target: ARRAY_BUFFER });
      if (skinned) {
        attributes.JOINTS_0 = w.accessor(joints, 'VEC4', { target: ARRAY_BUFFER });
        attributes.WEIGHTS_0 = w.accessor(weights, 'VEC4', { target: ARRAY_BUFFER });
      }
      const idx = n <= 0x10000 ? Uint16Array.from(index) : index;
      const prim: Record<string, unknown> = { attributes, indices: w.accessor(idx, 'SCALAR', { target: ELEMENT_ARRAY_BUFFER }), material: mat.index, mode: 4 };
      const meshJson: Record<string, unknown> = { name: `${mk ? `${mk} / ` : ''}${partNames.get(g.part) ?? 'part ' + g.part} / material ${g.material}`, primitives: [prim] };
      // Morph targets, on the meshes that hold a vertex they move.
      if (morphs.length) {
        const sub = morphs.map((mo) => {
          const d = new Float32Array(n * 3);
          let any = false;
          for (const [src, dst] of remap) {
            for (let k = 0; k < 3; k++) {
              const x = mo.deltas[src * 3 + k];
              if (x) {
                d[dst * 3 + k] = x;
                any = true;
              }
            }
          }
          return { d, any };
        });
        if (sub.some((s) => s.any)) {
          prim.targets = sub.map((s) => ({ POSITION: w.accessor(s.d, 'VEC3', { target: ARRAY_BUFFER, minMax: true }) }));
          meshJson.weights = morphs.map(() => 0);
          meshJson.extras = { targetNames: morphs.map((mo) => mo.name) };
        }
      }
      const mi = json.meshes.push(meshJson) - 1;
      const node: Record<string, unknown> = { name: meshJson.name, mesh: mi, extras: { part: g.part, hiddenByDefault: !!vm.parts.find((p) => p.index === g.part)?.hidden } };
      if (skinned) {
        node.skin = useSkin();
        json.scenes[0].nodes.push(w.node(node));
      } else (json.nodes[parent ?? root].children ??= []).push(w.node(node));
    }
  };
  emit(v, '', undefined, opts.morphs ?? []);
  // The parts: a node per part under its joint, holding the part's meshes.
  for (const a of opts.attachments ?? []) {
    const joint = jointNode[a.bone];
    if (joint === undefined) continue;
    const holder = w.node({ name: a.name, children: [] as number[], extras: a.extras });
    (json.nodes[joint].children ??= []).push(holder);
    emit(a.model, a.name.replace(/[^A-Za-z0-9_]+/g, '_'), holder, []);
    if (!json.nodes[holder].children.length) delete json.nodes[holder].children;
  }
  if (!json.nodes[root].children.length) delete json.nodes[root].children;

  // Animations. A track whose samples are all equal is written as one key at time 0; equal one-key outputs and
  // equal time lists are shared between the clips.
  const anims = opts.animations ?? [];
  if (anims.length) {
    const shared = new Map<string, number>();
    const once = (data: Float32Array, type: 'SCALAR' | 'VEC3' | 'VEC4', minMax = false) => {
      const key = `${type}:${data.join(',')}`;
      let a = shared.get(key);
      if (a === undefined) shared.set(key, (a = w.pack([{ data, type, minMax }])[0]));
      return a;
    };
    const t0 = once(new Float32Array([0]), 'SCALAR', true);
    const inputs = new Map<string, number>();
    const anyRoot = anims.some((a) => a.root);
    for (const a of anims) {
      if (a.bones.length !== v.bones.length) throw new Error(`clip ${a.name} has ${a.bones.length} bone tracks, the model ${v.bones.length} bones`);
      const tkey = `${a.times.length}:${a.times[1] ?? 0}:${a.times[a.times.length - 1]}`;
      let input = inputs.get(tkey);
      if (input === undefined) inputs.set(tkey, (input = w.pack([{ data: a.times, type: 'SCALAR', minMax: true }])[0]));
      const tracks: { node: number; path: 'translation' | 'rotation' | 'scale'; one: boolean; data: Float32Array; size: 3 | 4 }[] = [];
      const track = (node: number, path: 'translation' | 'rotation' | 'scale', data: Float32Array, size: 3 | 4, full = false) => {
        if (data.length !== a.times.length * size) throw new Error(`clip ${a.name}: ${path} track of ${data.length} values for ${a.times.length} samples`);
        const one = !full && constant(data, size);
        tracks.push({ node, path, one, data: one ? data.slice(0, size) : data, size });
      };
      a.bones.forEach((b, i) => {
        track(jointNode[i], 'translation', b.t, 3);
        // Bone 0's rotation keeps every sample, so that the clip keeps its length.
        track(jointNode[i], 'rotation', b.r, 4, i === 0);
        track(jointNode[i], 'scale', b.s, 3);
      });
      // Root motion moves the model root; with any such clip in the file, every clip sets it (to 0
      // when it has none), so that a player does not keep the offset of the clip before.
      if (anyRoot) track(root, 'translation', a.root ?? new Float32Array(a.times.length * 3), 3);
      const full = tracks.filter((t) => !t.one);
      const packed = w.pack(full.map((t) => ({ data: t.data, type: t.size === 3 ? ('VEC3' as const) : ('VEC4' as const) })));
      const outputOf = new Map(full.map((t, i) => [t, packed[i]]));
      const samplers = tracks.map((t) => ({ input: t.one ? t0 : input, output: t.one ? once(t.data, t.size === 3 ? 'VEC3' : 'VEC4') : outputOf.get(t)!, interpolation: 'LINEAR' }));
      const channels = tracks.map((t, i) => ({ sampler: i, target: { node: t.node, path: t.path } }));
      const anim: Record<string, unknown> = { name: a.name, samplers, channels };
      if (a.extras) anim.extras = a.extras;
      json.animations.push(anim);
    }
  }
  return w.glb();
}

/** Kept for callers of the old three.js exporter. */
export async function exportGlb(v: DecodedModel, name: string, opts?: GlbOptions): Promise<Uint8Array> {
  return modelGlb(v, name, opts);
}

export async function glbFile(v: DecodedModel, name: string): Promise<ExportFile[]> {
  return [{ name: `${name}.glb`, mime: 'model/gltf-binary', data: modelGlb(v, name) }];
}
