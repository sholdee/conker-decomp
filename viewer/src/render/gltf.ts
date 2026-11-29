// glTF 2.0 binary (.glb) export of a decoded model, through three's GLTFExporter. It needs a canvas
// for the textures, so it runs in the UI (see src/ui/exporters.ts), not in the worker.
//
// What goes in: one mesh per material and display list, with positions, normals, vertex colours
// (COLOR_0) and UVs normalized to the base texture (tile 0, cropped to the tile's size); a
// base-colour texture with the tile's wrap modes; the bind-pose skeleton as joint nodes, with the
// meshes skinned to it (every vertex follows one bone); and the raw N64 state of each material in
// its `extras.n64`.

import * as THREE from 'three';
import { GLTFExporter } from 'three/examples/jsm/exporters/GLTFExporter.js';
import type { ExportFile } from '../core/asset.ts';
import type { DecodedModel } from '../formats/model/common.ts';
import { buildShader } from '../n64/combiner.ts';
import type { DlMaterial, DlTile } from '../n64/dl.ts';
import { combineText, decodeCombine } from '../n64/gbi.ts';
import type { DecodedImage } from '../n64/texprovider.ts';

function tileSize(t: DlTile, img: DecodedImage): [number, number] {
  const tw = ((t.lrs - t.uls) >> 2) + 1;
  const th = ((t.lrt - t.ult) >> 2) + 1;
  const w = Math.min(img.width, t.maskS ? Math.min(1 << t.maskS, Math.max(tw, 1)) : Math.max(tw, 1));
  const h = Math.min(img.height, t.maskT ? Math.min(1 << t.maskT, Math.max(th, 1)) : Math.max(th, 1));
  return [Math.max(1, w), Math.max(1, h)];
}

function canvasTexture(img: DecodedImage, t: DlTile): THREE.CanvasTexture {
  const [w, h] = tileSize(t, img);
  const c = document.createElement('canvas');
  c.width = w;
  c.height = h;
  const data = new ImageData(w, h);
  for (let y = 0; y < h; y++) data.data.set(img.rgba.subarray(y * img.width * 4, (y * img.width + w) * 4), y * w * 4);
  c.getContext('2d')!.putImageData(data, 0, 0);
  const tex = new THREE.CanvasTexture(c);
  const wrap = (cm: number) => (cm & 2 ? THREE.ClampToEdgeWrapping : cm & 1 ? THREE.MirroredRepeatWrapping : THREE.RepeatWrapping);
  tex.wrapS = wrap(t.cmS);
  tex.wrapT = wrap(t.cmT);
  tex.flipY = false;
  tex.colorSpace = THREE.SRGBColorSpace;
  tex.magFilter = THREE.LinearFilter;
  tex.minFilter = THREE.LinearMipmapLinearFilter;
  return tex;
}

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

/**
 * The glTF node tree of one decoded model (what exportGlb writes), for exports that place several models: the level
 * scene export clones it per placement. `keepPart` drops the display lists it rejects; `dispose` frees the textures,
 * materials and geometries once the export is written.
 */
export function gltfModelRoot(v: DecodedModel, name: string, keepPart: (part: number) => boolean = () => true): { root: THREE.Group; dispose(): void } {
  const mesh = v.mesh;
  const root = new THREE.Group();
  root.name = name;
  // The run-time state the export shows: the default state of src/runtime/ (the decoded images are
  // the slots' default textures). userData becomes the node's glTF extras.
  if (v.runtime)
    root.userData = {
      runtime: {
        state: 'default',
        slots: v.runtime.slots.map((s) => ({ segment: s.segment, name: s.name, texture: s.texture ?? null, source: s.source, note: s.note })),
        renderModeTable: v.runtime.renderModes.initial || null,
      },
    };

  // Skeleton: one joint per bone record, at its bind-pose offset from its parent.
  const joints: THREE.Bone[] = [];
  const slotToJoint = new Map<number, number>();
  for (const b of v.bones) {
    const j = new THREE.Bone();
    j.name = `bone_${b.index}`;
    j.position.set(b.offset[0], b.offset[1], b.offset[2]);
    j.userData = { matrix: b.matrix, channel: b.channel, flags: b.flags };
    slotToJoint.set(b.matrix, joints.length);
    joints.push(j);
  }
  v.bones.forEach((b, i) => {
    const p = b.parent === 0xff ? undefined : slotToJoint.get(b.parent);
    if (p !== undefined && p !== i) joints[p].add(joints[i]);
    else root.add(joints[i]);
  });
  root.updateMatrixWorld(true);
  const skeleton = joints.length ? new THREE.Skeleton(joints) : undefined;

  const materials = new Map<number, THREE.MeshStandardMaterial>();
  const textures: THREE.Texture[] = [];
  const material = (i: number) => {
    let mat = materials.get(i);
    if (mat) return mat;
    const m = mesh.materials[i];
    const shader = buildShader(m);
    const img = m.texture.on && shader.usesTexel0 && m.tiles[0].image >= 0 ? v.images[m.tiles[0].image] : null;
    const map = img ? canvasTexture(img, m.tiles[0]) : null;
    if (map) textures.push(map);
    const s = shader.state;
    mat = new THREE.MeshStandardMaterial({
      name: `material_${i}`,
      map,
      vertexColors: true,
      metalness: 0,
      roughness: 1,
      transparent: !!s.blend,
      alphaTest: !s.blend && (m.otherModeL & 0x1003) !== 0 ? 0.5 : 0,
      side: s.cull === 'back' ? THREE.FrontSide : s.cull === 'front' ? THREE.BackSide : THREE.DoubleSide,
    });
    mat.userData = { n64: n64Extras(m, v) };
    materials.set(i, mat);
    return mat;
  };

  const partNames = new Map(v.parts.map((p) => [p.index, p.label]));
  for (const g of mesh.groups) {
    if (!keepPart(g.part)) continue;
    const m = mesh.materials[g.material];
    const mat = material(g.material);
    const img = mat.map ? v.images[m.tiles[0].image] : null;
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
    const pos = new Float32Array(n * 3);
    const nrm = new Float32Array(n * 3);
    const col = new Float32Array(n * 4);
    const uv = new Float32Array(n * 2);
    const skinIndex = new Uint16Array(n * 4);
    const skinWeight = new Float32Array(n * 4);
    let hasNormals = false;
    let skinned = !!skeleton;
    for (const [src, dst] of remap) {
      pos.set(mesh.positions.subarray(src * 3, src * 3 + 3), dst * 3);
      // The mesh keeps the normal at the length its bytes have (the microcode lights with that);
      // glTF wants unit normals. A vertex with no normals address has only a z byte: not a normal.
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
      const j = slotToJoint.get(mesh.matrixIds[src]);
      if (j === undefined) skinned = false;
      else skinIndex[dst * 4] = j;
      skinWeight[dst * 4] = 1;
    }
    const geo = new THREE.BufferGeometry();
    geo.setAttribute('position', new THREE.BufferAttribute(pos, 3));
    if (hasNormals) geo.setAttribute('normal', new THREE.BufferAttribute(nrm, 3));
    geo.setAttribute('color', new THREE.BufferAttribute(col, 4));
    if (mat.map) geo.setAttribute('uv', new THREE.BufferAttribute(uv, 2));
    geo.setIndex(new THREE.BufferAttribute(index, 1));
    let obj: THREE.Mesh;
    if (skinned && skeleton) {
      geo.setAttribute('skinIndex', new THREE.BufferAttribute(skinIndex, 4));
      geo.setAttribute('skinWeight', new THREE.BufferAttribute(skinWeight, 4));
      const sk = new THREE.SkinnedMesh(geo, mat);
      sk.bind(skeleton, new THREE.Matrix4());
      obj = sk;
    } else obj = new THREE.Mesh(geo, mat);
    obj.name = `${partNames.get(g.part) ?? 'part ' + g.part} / material ${g.material}`;
    obj.userData = { part: g.part, hiddenByDefault: !!v.parts.find((p) => p.index === g.part)?.hidden };
    root.add(obj);
  }

  return {
    root,
    dispose() {
      for (const t of textures) t.dispose();
      for (const m of materials.values()) m.dispose();
      root.traverse((o) => (o as THREE.Mesh).geometry?.dispose());
    },
  };
}

export async function exportGlb(v: DecodedModel, name: string): Promise<Uint8Array> {
  const { root, dispose } = gltfModelRoot(v, name);
  const scene = new THREE.Scene();
  scene.add(root);
  try {
    const out = (await new GLTFExporter().parseAsync(scene, { binary: true })) as ArrayBuffer;
    return new Uint8Array(out);
  } finally {
    dispose();
  }
}

export async function glbFile(v: DecodedModel, name: string): Promise<ExportFile[]> {
  return [{ name: `${name}.glb`, mime: 'model/gltf-binary', data: await exportGlb(v, name) }];
}
