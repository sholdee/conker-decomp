// .glb export of a cutscene's motion: the cutscene camera and every actor (a root node and its bone nodes),
// sampled once per game frame by the playback model (playback.ts) and the port of the bone evaluator.
// No meshes: the models export on their own (bank 01, the model view's .glb), with the same bone layout.
// Runs in the worker (pure: no DOM, no three.js).
//
// - Times are seconds from the scene's start (gCutsceneStartTime) at the clock's rate (60 ticks a second,
//   2 ticks per game frame). Every sampler is STEP: the game shows whole frames.
// - The camera node looks down -Z with +Y up (glTF's convention and guLookAt's), turned by the shot's roll.
//   Its yfov is the view's 50 degrees; the per-frame FOVs (FOV channel and tilts) are in the camera's
//   extras (`fovX`, `fovY`, one value per sample), since core glTF cannot animate a camera's FOV.
// - The camera follows shotAt: a frame whose camera track is skipped keeps the last shot, and the frames
//   before the scene's first shot (the gameplay camera) show that first shot, as the playback view does.
// - An actor node carries the actor_emitModel root transform (position with y + scale_y * rootOffsetY,
//   Rx(vtilt) Ry(theta) Rz(lean), scale), or, while command 0x3D attaches it, the parent's bone matrix
//   (actor_buildRootMatrix, playback.ts:attachedRoot); after command 0x14 removes it, scale 0;
//   its bone nodes carry anim_buildBoneMatrices' local matrices (the root translation goes into the first).

import type { Asset, ExportFile } from '../../core/asset.ts';
import type { Explorer } from '../../core/explorer.ts';
import { buildBoneMatrices, type AnimChannel, type Bone } from '../anim/eval.ts';
import { quatFromRows } from '../anim/export.ts';
import type { AnimClipValue } from '../anim/index.ts';
import { characterSkeleton } from '../anim/skeleton.ts';
import type { CutsceneValue } from './index.ts';
import { actorPose, actorRoot, attachedRoot, clockOf, rpyRows, sampleFrame, secondsAt, shotAt, type CameraShot, type ClipData, type Vec3 } from './playback.ts';

type Quat = [number, number, number, number];

function qmul(a: Quat, b: Quat): Quat {
  return [
    a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1],
    a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
    a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3],
    a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2],
  ];
}

const norm = (v: Vec3): Vec3 => {
  const l = Math.hypot(...v) || 1;
  return [v[0] / l, v[1] / l, v[2] / l];
};
const cross = (a: Vec3, b: Vec3): Vec3 => [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]];

/** The camera node's rotation: -Z towards the focus, +Y up (guLookAt), then the roll about the view axis. */
export function cameraQuat(s: CameraShot): Quat {
  const f = norm([s.focus[0] - s.eye[0], s.focus[1] - s.eye[1], s.focus[2] - s.eye[2]]);
  let r = cross(f, [0, 1, 0]);
  if (Math.hypot(...r) < 1e-6) r = [1, 0, 0];
  r = norm(r);
  const u = cross(r, f);
  // Rows of the column-vector rotation's transpose = the axes (x = r, y = u, z = -f) as rows.
  const q = quatFromRows([r, u, [-f[0], -f[1], -f[2]]]);
  const a = (-s.roll * Math.PI) / 360;
  return qmul(q, [0, 0, Math.sin(a), Math.cos(a)]);
}

class Bin {
  chunks: Uint8Array[] = [];
  length = 0;
  views: { buffer: 0; byteOffset: number; byteLength: number }[] = [];
  accessors: Record<string, unknown>[] = [];
  add(a: Float32Array, type: 'SCALAR' | 'VEC3' | 'VEC4', count: number, minmax = false): number {
    this.views.push({ buffer: 0, byteOffset: this.length, byteLength: a.byteLength });
    this.chunks.push(new Uint8Array(a.buffer, a.byteOffset, a.byteLength));
    this.length += a.byteLength;
    const acc: Record<string, unknown> = { bufferView: this.views.length - 1, componentType: 5126, count, type };
    if (minmax) {
      let lo = Infinity, hi = -Infinity;
      for (const x of a) [lo, hi] = [Math.min(lo, x), Math.max(hi, x)];
      acc.min = [lo];
      acc.max = [hi];
    }
    this.accessors.push(acc);
    return this.accessors.length - 1;
  }
  bytes(): Uint8Array {
    const out = new Uint8Array(this.length);
    let o = 0;
    for (const c of this.chunks) {
      out.set(c, o);
      o += c.length;
    }
    return out;
  }
}

/** A binary glTF from its JSON and buffer. */
export function glb(json: object, bin: Uint8Array): Uint8Array {
  const enc = new TextEncoder().encode(JSON.stringify(json));
  const jl = (enc.length + 3) & ~3;
  const bl = (bin.length + 3) & ~3;
  const out = new Uint8Array(12 + 8 + jl + 8 + bl);
  const dv = new DataView(out.buffer);
  dv.setUint32(0, 0x46546c67, true);
  dv.setUint32(4, 2, true);
  dv.setUint32(8, out.length, true);
  dv.setUint32(12, jl, true);
  dv.setUint32(16, 0x4e4f534a, true);
  out.set(enc, 20);
  out.fill(0x20, 20 + enc.length, 20 + jl);
  dv.setUint32(20 + jl, bl, true);
  dv.setUint32(24 + jl, 0x004e4942, true);
  out.set(bin, 28 + jl);
  return out;
}

interface Track {
  node: number;
  t: Float32Array;
  r: Float32Array;
  s: Float32Array;
}

/** The scene's motion as a .glb (the clips are decoded through the explorer). */
export async function cutsceneGlb(v: CutsceneValue, a: Asset, ex: Explorer): Promise<ExportFile[]> {
  const clock = clockOf(v);
  const ticks: number[] = [];
  for (let t = clock.start; t < clock.end; t += clock.ticksPerFrame) ticks.push(t);
  ticks.push(clock.end);
  const n = ticks.length;
  const times = new Float32Array(ticks.map((t) => secondsAt(clock, t)));

  const clips = new Map<string, AnimClipValue>();
  for (const id of new Set(v.stage.actors.flatMap((x) => x.anims.map((s) => s.clip).filter((c): c is string => !!c)))) {
    try {
      clips.set(id, (await ex.decode(id)).value as AnimClipValue);
    } catch {
      // a clip that does not decode: the actor keeps its bind pose there
    }
  }
  const sine = [...clips.values()][0]?.sine ?? undefined;

  const nodes: Record<string, unknown>[] = [];
  const tracks: Track[] = [];
  const newTrack = (node: number): Track => {
    const tr = { node, t: new Float32Array(n * 3), r: new Float32Array(n * 4), s: new Float32Array(n * 3) };
    tracks.push(tr);
    return tr;
  };
  // The camera.
  nodes.push({ name: 'cutscene camera', camera: 0 });
  const cam = newTrack(0);
  const fovX = new Array<number>(n), fovY = new Array<number>(n);
  // The actors.
  const actors = v.stage.actors.map((st) => {
    const node = nodes.length;
    nodes.push({ name: `actor ${st.id}${st.typeName ? ` ${st.typeName}` : ''}`, children: [] as number[], extras: { uniqueId: st.id, characterType: st.type, model: st.model } });
    const root = newTrack(node);
    const sk = st.type !== undefined ? characterSkeleton(ex, st.type) : undefined;
    const bones: Bone[] = sk?.bones ?? [];
    const boneNodes = bones.map((b, i) => {
      const k = nodes.length;
      nodes.push({ name: `bone${b.matrix}`, children: [] as number[] });
      return { k, b, i };
    });
    const byMatrix = new Map(bones.map((b, i) => [b.matrix, boneNodes[i].k]));
    for (const { k, b, i } of boneNodes) {
      const parent = i === 0 ? node : (byMatrix.get(b.parent) ?? node);
      (nodes[parent].children as number[]).push(k);
    }
    return { st, node, root, bones, boneTracks: boneNodes.map(({ k }) => newTrack(k)) };
  });

  ticks.forEach((t, i) => {
    const fr = sampleFrame(v, t);
    const shot = fr.camera ?? shotAt(v, t, clock).shot;
    if (shot) {
      cam.t.set(shot.eye, i * 3);
      cam.r.set(cameraQuat(shot), i * 4);
      fovX[i] = shot.fovX;
      fovY[i] = shot.fovY;
    } else cam.r.set([0, 0, 0, 1], i * 4);
    cam.s.set([1, 1, 1], i * 3);
    // Command 0x3D: an attached actor's root is a bone matrix of its parent's world pose (attachedRoot).
    const worlds = new Map<number, Float32Array | null>();
    const clipData = (id: string): ClipData | undefined => clips.get(id);
    const rootOf = (ai: number, depth = 0): Float32Array | null => {
      const af = fr.actors[ai];
      if (!af.attach || depth > 8) return null;
      const pi = v.stage.actors.findIndex((y) => y.id === af.attach!.parent);
      if (pi < 0 || pi === ai) return null;
      if (!worlds.has(pi)) {
        const pf = fr.actors[pi];
        const pr = rootOf(pi, depth + 1) ?? actorRoot(pf);
        worlds.set(pi, actors[pi].bones.length ? actorPose(pf, actors[pi].bones, clipData, sine, pr) : null);
      }
      const w = worlds.get(pi);
      return w ? attachedRoot(w, af.attach.bone, af.scaleXZ, af.scaleY) : null;
    };
    actors.forEach((x, ai) => {
      const af = fr.actors[ai];
      const attached = rootOf(ai);
      if (attached) {
        const rws = [0, 1, 2].map((r) => [attached[r * 4], attached[r * 4 + 1], attached[r * 4 + 2]]);
        const sc = rws.map((r) => Math.hypot(r[0], r[1], r[2]) || 1);
        x.root.t.set([attached[12], attached[13], attached[14]], i * 3);
        x.root.r.set(quatFromRows(rws.map((r, k) => r.map((c) => c / sc[k]))), i * 4);
        x.root.s.set(sc, i * 3);
      } else {
        // src: objectupdate.c:actor_emitModel (mtx[3][1] = ypos + scale_y * rootOffsetY)
        x.root.t.set([af.pos[0], Math.fround(af.pos[1] + Math.fround(af.scaleY * af.rootOffsetY)), af.pos[2]], i * 3);
        const rows = rpyRows(af.pitch, af.theta, af.lean);
        x.root.r.set(quatFromRows(rows), i * 4);
        x.root.s.set([af.scaleXZ, af.scaleY, af.scaleXZ], i * 3);
      }
      // Command 0x14 removed it: scale 0 from then on.
      if (af.removed) x.root.s.set([0, 0, 0], i * 3);
      if (!x.bones.length) return;
      const ch = (seg: { clip?: string; numFrames: number }, frame: number): AnimChannel | undefined => {
        const c = seg.clip ? clips.get(seg.clip) : undefined;
        return c && c.header.numBones === x.bones.length ? { h: c.header, frames: c.frames, numFrames: seg.numFrames || c.numFrames, frame } : undefined;
      };
      const an = af.anim;
      const c0 = an && ch(an.seg, an.frame);
      const prev = an?.prev && an.blendTimer > 0 ? ch(an.prev.seg, an.prev.frame) : undefined;
      x.bones.forEach((b, bi) => {
        const tr = x.boneTracks[bi];
        tr.r.set([0, 0, 0, 1], i * 4);
        tr.s.set([1, 1, 1], i * 3);
        tr.t.set(b.pos, i * 3);
      });
      if (!c0) return;
      // The jaw bones' commands turn the bones in the local matrices too (bone_addLevelCommands).
      const res = buildBoneMatrices(c0, x.bones, { sine, previous: prev, blendTimer: prev ? an!.blendTimer : 0, commands: af.jaw?.commands });
      x.bones.forEach((b, bi) => {
        const o = b.matrix * 16;
        const L = res.locals;
        const rws = [0, 1, 2].map((r) => [L[o + r * 4], L[o + r * 4 + 1], L[o + r * 4 + 2]]);
        const sc = rws.map((r) => Math.hypot(r[0], r[1], r[2]) || 1);
        const tx = [L[o + 12], L[o + 13], L[o + 14]];
        if (bi === 0) for (let k = 0; k < 3; k++) tx[k] += res.rootTranslation[k];
        const tr = x.boneTracks[bi];
        tr.t.set(tx, i * 3);
        tr.r.set(quatFromRows(rws.map((r, k) => r.map((c) => c / sc[k]))), i * 4);
        tr.s.set(sc, i * 3);
      });
    });
  });

  // Keep each quaternion track on one side (no flips between samples).
  for (const tr of tracks) {
    for (let i = 1; i < n; i++) {
      let dot = 0;
      for (let k = 0; k < 4; k++) dot += tr.r[i * 4 + k] * tr.r[(i - 1) * 4 + k];
      if (dot < 0) for (let k = 0; k < 4; k++) tr.r[i * 4 + k] = -tr.r[i * 4 + k];
    }
  }
  const bin = new Bin();
  const input = bin.add(times, 'SCALAR', n, true);
  const samplers: Record<string, unknown>[] = [];
  const channels: Record<string, unknown>[] = [];
  for (const tr of tracks) {
    for (const [path, arr, type] of [['translation', tr.t, 'VEC3'], ['rotation', tr.r, 'VEC4'], ['scale', tr.s, 'VEC3']] as const) {
      samplers.push({ input, output: bin.add(arr, type, n), interpolation: 'STEP' });
      channels.push({ sampler: samplers.length - 1, target: { node: tr.node, path } });
    }
    // The first sample as the node's rest TRS.
    const nd = nodes[tr.node];
    nd.translation = [...tr.t.subarray(0, 3)];
    nd.rotation = [...tr.r.subarray(0, 4)];
    nd.scale = [...tr.s.subarray(0, 3)];
  }
  for (const nd of nodes) if (Array.isArray(nd.children) && !nd.children.length) delete nd.children;
  const yfov = (50 * Math.PI) / 180;
  const json = {
    asset: { version: '2.0', generator: 'Conker Explorer (cutscene playback)' },
    scene: 0,
    scenes: [{ name: `cutscene ${v.level}/${v.cutscene}`, nodes: [0, ...actors.map((x) => x.node)] }],
    nodes,
    cameras: [
      {
        type: 'perspective',
        perspective: { yfov, aspectRatio: Math.tan((60.6 * Math.PI) / 360) / Math.tan(yfov / 2), znear: v.stage.near, zfar: v.stage.far },
        extras: { fovX: fovX.map((x) => (x === undefined ? null : Number(x.toFixed(3)))), fovY: fovY.map((x) => (x === undefined ? null : Number(x.toFixed(3)))), note: 'per-sample FOVs in degrees (guPerspectiveF: x scale cot(fovX/2), y scale cot(fovY/2))' },
      },
    ],
    buffers: [{ byteLength: bin.length }],
    bufferViews: bin.views,
    accessors: bin.accessors,
    animations: [{ name: 'cutscene', samplers, channels }],
    extras: { ticksPerSecond: clock.ticksPerSecond, ticksPerFrame: clock.ticksPerFrame, startTick: clock.start, level: v.stage.level },
  };
  return [{ name: `${a.id.replace(/\//g, '_')}_motion.glb`, mime: 'model/gltf-binary', data: glb(json, bin.bytes()) }];
}
