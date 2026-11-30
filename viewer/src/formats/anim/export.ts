// Clip exporters: JSON (channels and bone matrices per frame) and a glTF animation of the bare skeleton.
//
// Hook for the merge with the skinned models: sampleClipTRS() gives each bone's local translation, rotation and scale
// per frame, and gltfAnimation() turns them into glTF samplers and channels for any node indices. The model exporter
// can call gltfAnimation() with the joint nodes of its skin to put the clip on the mesh.

import type { Asset, ExportFile } from '../../core/asset.ts';
import { buildBoneMatrices, type Bone } from './eval.ts';
import { ANIM_FLAG_ROOT_MOTION, type AnimHeader } from './header.ts';
import type { AnimClipValue } from './index.ts';

/** Animation frames per second: anim_advance steps frame by speed * gFrameDelta, gFrameDelta = ticks * 0.5 (60 Hz). */
export const ANIM_FPS = 30;

export interface ClipTRS {
  /** Seconds per sample. */
  times: Float32Array;
  /** Per bone (record order): translation xyz, rotation quaternion xyzw (glTF order) and scale xyz, per sample. */
  bones: { t: Float32Array; r: Float32Array; s: Float32Array }[];
  /**
   * ANIM_FLAG_ROOT_MOTION clips: the root Z the actor has moved by at each sample, in model units (gAnimRootMotion /
   * 32768, as actor_computeBones turns it into Actor.rootMotionPos). The pose itself leaves the root Z out.
   */
  rootMotion?: Float32Array;
}

/** What the sampler reads of a clip (an AnimClipValue is one). */
export interface ClipSource {
  header: AnimHeader;
  frames: Uint8Array;
  numFrames: number;
  sine?: Float32Array | null;
}

const channel = (v: ClipSource, frame: number) => ({ h: v.header, frames: v.frames, numFrames: v.numFrames, frame });

/** Column-major rotation (from the row-vector matrix rows) to a unit quaternion (x, y, z, w). */
export function quatFromRows(r: number[][]): [number, number, number, number] {
  // The game's rows are the images of the axes (v' = v * M); the column-vector rotation is the transpose.
  const m00 = r[0][0], m01 = r[1][0], m02 = r[2][0];
  const m10 = r[0][1], m11 = r[1][1], m12 = r[2][1];
  const m20 = r[0][2], m21 = r[1][2], m22 = r[2][2];
  const tr = m00 + m11 + m22;
  let x, y, z, w;
  if (tr > 0) {
    const s = Math.sqrt(tr + 1) * 2;
    w = 0.25 * s;
    x = (m21 - m12) / s;
    y = (m02 - m20) / s;
    z = (m10 - m01) / s;
  } else if (m00 > m11 && m00 > m22) {
    const s = Math.sqrt(1 + m00 - m11 - m22) * 2;
    w = (m21 - m12) / s;
    x = 0.25 * s;
    y = (m01 + m10) / s;
    z = (m02 + m20) / s;
  } else if (m11 > m22) {
    const s = Math.sqrt(1 + m11 - m00 - m22) * 2;
    w = (m02 - m20) / s;
    x = (m01 + m10) / s;
    y = 0.25 * s;
    z = (m12 + m21) / s;
  } else {
    const s = Math.sqrt(1 + m22 - m00 - m11) * 2;
    w = (m10 - m01) / s;
    x = (m02 + m20) / s;
    y = (m12 + m21) / s;
    z = 0.25 * s;
  }
  const n = Math.hypot(x, y, z, w) || 1;
  return [x / n, y / n, z / n, w / n];
}

/**
 * Samples every whole frame of the clip into local TRS per bone (the root translation goes into the first bone).
 * With `closeLoop`, one more sample at numFrames / 30 s holds the pose the clip blends to after its last frame:
 * frame 0 (actor_loadAnimFrames loads frame 0 as the next frame there), and the root motion's end (gAnimRootMotionEnd).
 */
export function sampleClipTRS(v: ClipSource, bones: Bone[], opts: { closeLoop?: boolean } = {}): ClipTRS {
  const frames = Math.max(1, Math.trunc(v.numFrames));
  const n = frames + (opts.closeLoop ? 1 : 0);
  const times = new Float32Array(n);
  const out = bones.map(() => ({ t: new Float32Array(n * 3), r: new Float32Array(n * 4), s: new Float32Array(n * 3) }));
  // actor_computeBones moves the actor only when gAnimRootMotionEnd (the end) is not 0.
  const rm = v.header.flags & ANIM_FLAG_ROOT_MOTION && v.header.rootMotionEnd ? new Float32Array(n) : undefined;
  for (let fr = 0; fr < frames; fr++) {
    times[fr] = fr / ANIM_FPS;
    const res = buildBoneMatrices(channel(v, fr), bones, { sine: v.sine ?? undefined });
    // src: src/game/Actor/ObjectUpdate/objectupdate.c:actor_computeBones (value = gAnimRootMotion / 32768.0f)
    if (rm && res.rootMotion) rm[fr] = res.rootMotion.value / 32768;
    bones.forEach((b, i) => {
      const o = b.matrix * 16;
      const L = res.locals;
      const rows = [0, 1, 2].map((r) => [L[o + r * 4], L[o + r * 4 + 1], L[o + r * 4 + 2]]);
      // A row without a scale channel has the length of a rotation row from the sine table: 1 within 1e-6. The
      // scale channels step by 2^-14 (6e-5), so lengths this close to 1 are 1.
      const sc = rows.map((r) => {
        const l = Math.hypot(r[0], r[1], r[2]) || 1;
        return Math.abs(l - 1) < 1e-5 ? 1 : l;
      });
      const rot = quatFromRows(rows.map((r, k) => r.map((x) => x / sc[k])));
      const tx = [L[o + 12], L[o + 13], L[o + 14]];
      if (i === 0) for (let k = 0; k < 3; k++) tx[k] += res.rootTranslation[k];
      out[i].t.set(tx, fr * 3);
      out[i].r.set(rot, fr * 4);
      out[i].s.set(sc, fr * 3);
    });
  }
  if (opts.closeLoop) {
    times[frames] = frames / ANIM_FPS;
    for (const b of out) {
      b.t.copyWithin(frames * 3, 0, 3);
      b.r.copyWithin(frames * 4, 0, 4);
      b.s.copyWithin(frames * 3, 0, 3);
    }
    // src: objectupdate.c:actor_computeBones (moved * 0.03125f: the root Z at the end, header 0xA)
    if (rm) rm[frames] = (v.header.rootMotionEnd ?? 0) / 32;
  }
  // Keep the quaternions on one side (no flips between samples).
  for (const b of out) {
    for (let fr = 1; fr < n; fr++) {
      let dot = 0;
      for (let k = 0; k < 4; k++) dot += b.r[fr * 4 + k] * b.r[(fr - 1) * 4 + k];
      if (dot < 0) for (let k = 0; k < 4; k++) b.r[fr * 4 + k] = -b.r[fr * 4 + k];
    }
  }
  return { times, bones: out, rootMotion: rm };
}

/** glTF pieces of an animation: binary data plus accessors, samplers and channels that index from `base`. */
export interface GltfAnimationParts {
  data: Uint8Array;
  bufferViews: { byteOffset: number; byteLength: number }[];
  accessors: { bufferView: number; componentType: 5126; count: number; type: 'SCALAR' | 'VEC3' | 'VEC4'; min?: number[]; max?: number[] }[];
  animation: { name: string; samplers: { input: number; output: number; interpolation: 'LINEAR' }[]; channels: { sampler: number; target: { node: number; path: 'translation' | 'rotation' | 'scale' } }[] };
}

/** The hook: builds glTF animation parts for `trs`, targeting nodeOf(bone index). Indices start at the given bases. */
export function gltfAnimation(trs: ClipTRS, name: string, nodeOf: (bone: number) => number, base = { bufferView: 0, accessor: 0 }): GltfAnimationParts {
  const chunks: Float32Array[] = [];
  const bufferViews: GltfAnimationParts['bufferViews'] = [];
  const accessors: GltfAnimationParts['accessors'] = [];
  let off = 0;
  const add = (a: Float32Array, type: 'SCALAR' | 'VEC3' | 'VEC4', count: number, minmax = false) => {
    bufferViews.push({ byteOffset: off, byteLength: a.byteLength });
    const acc: GltfAnimationParts['accessors'][number] = { bufferView: base.bufferView + bufferViews.length - 1, componentType: 5126, count, type };
    if (minmax) {
      acc.min = [Math.min(...a)];
      acc.max = [Math.max(...a)];
    }
    accessors.push(acc);
    chunks.push(a);
    off += a.byteLength;
    return base.accessor + accessors.length - 1;
  };
  const n = trs.times.length;
  const input = add(trs.times, 'SCALAR', n, true);
  const samplers: GltfAnimationParts['animation']['samplers'] = [];
  const channels: GltfAnimationParts['animation']['channels'] = [];
  trs.bones.forEach((b, i) => {
    for (const [path, arr, type] of [['translation', b.t, 'VEC3'], ['rotation', b.r, 'VEC4'], ['scale', b.s, 'VEC3']] as const) {
      samplers.push({ input, output: add(arr, type, n), interpolation: 'LINEAR' });
      channels.push({ sampler: samplers.length - 1, target: { node: nodeOf(i), path } });
    }
  });
  const data = new Uint8Array(off);
  let p = 0;
  for (const c of chunks) {
    data.set(new Uint8Array(c.buffer, c.byteOffset, c.byteLength), p);
    p += c.byteLength;
  }
  return { data, bufferViews, accessors, animation: { name, samplers, channels } };
}

const fileBase = (a: Asset) => a.id.replace(/\//g, '_');

function b64(u: Uint8Array): string {
  let s = '';
  for (let i = 0; i < u.length; i += 0x8000) s += String.fromCharCode(...u.subarray(i, i + 0x8000));
  return btoa(s);
}

/** A .gltf of the bare skeleton (one node per bone, no mesh) with the clip as its animation. */
export function clipGltf(v: AnimClipValue, a: Asset): ExportFile[] {
  if (!v.skeleton) throw new Error('no skeleton for this clip');
  const bones = v.skeleton.bones;
  const trs = sampleClipTRS(v, bones);
  const nodeOfMatrix = new Map(bones.map((b, i) => [b.matrix, i]));
  const nodes = bones.map((b, i) => ({
    name: `bone${b.matrix}`,
    translation: [trs.bones[i].t[0], trs.bones[i].t[1], trs.bones[i].t[2]],
    rotation: [...trs.bones[i].r.subarray(0, 4)],
    scale: [...trs.bones[i].s.subarray(0, 3)],
    children: [] as number[],
  }));
  const roots: number[] = [];
  bones.forEach((b, i) => {
    const p = i === 0 ? undefined : nodeOfMatrix.get(b.parent);
    if (p === undefined) roots.push(i);
    else nodes[p].children.push(i);
  });
  const parts = gltfAnimation(trs, `${v.ownerName} clip ${v.clip}`, (i) => i);
  const gltf = {
    asset: { version: '2.0', generator: 'Conker Explorer (anim)' },
    scene: 0,
    scenes: [{ nodes: roots }],
    nodes: nodes.map((n) => (n.children.length ? n : { ...n, children: undefined })),
    buffers: [{ byteLength: parts.data.length, uri: `data:application/octet-stream;base64,${b64(parts.data)}` }],
    bufferViews: parts.bufferViews.map((b) => ({ buffer: 0, ...b })),
    accessors: parts.accessors,
    animations: [parts.animation],
  };
  return [{ name: `${fileBase(a)}.gltf`, mime: 'model/gltf+json', data: JSON.stringify(gltf) }];
}

const deg = (u: number) => Number(((u / 65536) * 360).toFixed(3));

/** The clip as JSON: header fields, the skeleton, and per frame the decoded root, angles, scales and bone matrices. */
export function clipJson(v: AnimClipValue, a: Asset): ExportFile[] {
  const bones = v.skeleton?.bones;
  const frames: unknown[] = [];
  const n = Math.max(1, Math.trunc(v.numFrames));
  for (let fr = 0; fr < n && bones; fr++) {
    const r = buildBoneMatrices(channel(v, fr), bones, { sine: v.sine ?? undefined });
    frames.push({
      frame: fr,
      rootTranslation: r.rootTranslation,
      rootMotion: r.rootMotion,
      matrices: bones.map((b) => [...r.matrices.subarray(b.matrix * 16, b.matrix * 16 + 16)].map((x) => Number(x.toPrecision(7)))),
    });
  }
  const h = v.header;
  const json = {
    source: a.id,
    owner: v.ownerName,
    clip: v.clip,
    fps: ANIM_FPS,
    numFrames: v.numFrames,
    storedFrames: v.storedFrames,
    step: h.step,
    flags: h.flags,
    numBones: h.numBones,
    uses: v.uses,
    skeleton: v.skeleton && { source: v.skeleton.source, bones: v.skeleton.bones },
    channels: {
      root: h.root,
      rotations: h.rotations.map((c, i) => ({ bone: Math.floor(i / 3), axis: 'XYZ'[i % 3], baseDegrees: deg(c.base), bits: c.bits, scale: c.scale })),
      translated: h.translated.flatMap((t, i) => (t ? [i] : [])),
    },
    matrixLayout: 'row-major MtxF (v\' = v * M), world space with an identity root transform',
    frames,
  };
  return [{ name: `${fileBase(a)}.json`, mime: 'application/json', data: JSON.stringify(json) }];
}
