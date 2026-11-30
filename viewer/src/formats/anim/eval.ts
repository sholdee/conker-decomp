// Bone matrices from an animation frame: a port of the game's hand-written evaluator.
//
// src: src/game/Anim/BoneMatrices/bonematrices.s:anim_buildBoneMatrices (set-up, the blend of two poses, quaternions)
// src: src/game/Anim/BoneMtxEval/bonemtxeval.s:anim_decodeChannel (decodes one channel), anim_halfAngleTerms (half-angle
//      quaternion terms), .L150A9000 (Euler matrices when nothing blends), func_150A9400 (the bone hierarchy)
// src: src/game/Math/TriBoxFace/triboxface.s:gQuarterSineTable (the sine table, from gQuarterSineTableStart = 0.0f)
// src: src/game/Actor/ObjectUpdate/objectupdate.c:actor_loadAnimFrames (which stored frames are loaded)
//
// Every float step is rounded to f32 (Math.fround) in the order of the original instructions, and integer steps use
// 32-bit arithmetic, so the result can match the game's matrices bit for bit. The bone commands (cmd, the s16 list
// that bone_buildCommands makes for head turns and the like) and the bone remap handlers (aim and others, called
// through gAnimQuatLerpFrac) are runtime state: this port takes the commands as an optional list and runs no handlers.

import type { AnimHeader } from './header.ts';
import { ANIM_FLAG_QUAT_LERP, ANIM_FLAG_ROOT_MOTION, ANIM_FLAG_TRANSLATIONS } from './header.ts';

const f = Math.fround;

/**
 * sin(i * pi / 1024) for i = 0..512, rounded to 6 decimals as the game's table is (gQuarterSineTableStart = 0.0f, then
 * gQuarterSineTable: 0.003068, 0.006136, ...). A fallback only: 12 entries of the game's table differ from it by
 * 1e-6, so decoders pass the ROM's own table (sineTable in index.ts) as EvalOptions.sine.
 */
export const QUARTER_SINE: Float32Array = (() => {
  const t = new Float32Array(513);
  for (let i = 0; i <= 512; i++) t[i] = Math.round(Math.sin((i * Math.PI) / 1024) * 1e6) / 1e6;
  return t;
})();

/** One bone record of a model's bone table (gModelBones, AttachModelHeader.bones): 16 bytes. */
export interface Bone {
  /** +0: parent matrix index (0xFF for the root). Not read for the first record. */
  parent: number;
  /** +1: the matrix this record writes (index into the bone matrix pool). */
  matrix: number;
  /** +2: the animation channel (index into the decoded bone arrays). */
  channel: number;
  /** +4: f32 x, y, z offset from the parent. */
  pos: [number, number, number];
}

/** What anim_buildBoneMatrices reads of one AnimInstance channel. */
export interface AnimChannel {
  h: AnimHeader;
  /** The whole frames entry (stored frames back to back). */
  frames: Uint8Array;
  /** AnimInstance.numFrames */
  numFrames: number;
  /** AnimInstance.frame */
  frame: number;
}

export interface EvalOptions {
  /** Channel 1: the previous animation, blended in while blendTimer > 0 (actor_startAnimState). */
  previous?: AnimChannel;
  /** AnimInstance.blendTimer: 0x3FF at the start of a blend, counting down. */
  blendTimer?: number;
  /** The model transform (MtxF, row-major, 16 floats); identity when absent. */
  root?: ArrayLike<number>;
  /** actor->scale_y * heightOffset as an s16 (actor_computeBones): added to the root Y << 12. */
  scale?: number;
  /** The bone command list (s16 pairs, ended by 0x1000); none when absent. */
  commands?: ArrayLike<number>;
  /** The game's 513-entry quarter sine table; QUARTER_SINE when absent. */
  sine?: ArrayLike<number>;
}

export interface EvalResult {
  /** numParts matrices (MtxF, row-major, 16 floats each), indexed by Bone.matrix. Column 3 is (0, 0, 0, 1). */
  matrices: Float32Array;
  /** The same before the hierarchy: each bone relative to its parent (the first one to the root transform). */
  locals: Float32Array;
  /** The root translation (the packed root channels / 1024), added to the root transform's translation. */
  rootTranslation: [number, number, number];
  /** gAnimModAngle: bone 0's Y angle (u16 as s16) when the clip has ANIM_FLAG_END_TURN, else 0. */
  modAngle: number;
  /** ANIM_FLAG_ROOT_MOTION: gAnimRootMotion (the root Z travelled so far, * 1024 / 32 units) and gAnimRootMotionEnd (the end). */
  rootMotion?: { value: number; end: number; atEnd: boolean };
}

/** The stored frames actor_loadAnimFrames DMAs for a channel: the current one and the next (or frame 0 at the end). */
export function loadFrames(ch: AnimChannel): { cur: number; next: number } | null {
  // src: src/game/Actor/ObjectUpdate/objectupdate.c:actor_loadAnimFrames
  const fs = ch.h.frameSize;
  if (!fs) return null;
  const pos = f(ch.frame);
  const frameCount = f(ch.numFrames);
  let frame = Math.trunc(pos); // f32 -> s32 (trunc.w.s)
  if (frameCount <= frame) frame = Math.trunc(f(frameCount - 1));
  const step = ch.h.step;
  if (step >= 2) {
    if (f(frameCount - 1) <= frame) frame = Math.trunc(f(f(f(frameCount - 1) + (step - 1)) / step));
    else frame = Math.trunc(frame / step); // s32 / s32
  }
  const wrap = frameCount <= f(pos + 1);
  return { cur: frame * fs, next: wrap ? 0 : (frame + 1) * fs };
}

/** f32 -> s32 with the FPU's default rounding (round to nearest, ties to even): cvt.w.s. */
function cvtW(x: number): number {
  const r = Math.round(x);
  return (Math.abs(x % 1) === 0.5 && r % 2 !== 0 ? r - 1 : r) | 0;
}

/** Reads `n` bits (MSB first) at bit `pos` of `b` from byte `base`; bits past the data read as 0. */
function bitsAt(b: Uint8Array, base: number, pos: number, n: number): number {
  let v = 0;
  for (let i = 0; i < n; i++) {
    const p = pos + i;
    const byte = b[base + (p >> 3)] ?? 0;
    v = (v << 1) | ((byte >> (7 - (p & 7))) & 1);
  }
  return v >>> 0;
}

const rdS16 = (b: Uint8Array, o: number) => ((((b[o] ?? 0) << 24) >> 16) | (b[o + 1] ?? 0));

/** The result of anim_decodeChannel for one channel. */
interface Decoded {
  rot: Uint16Array; // A: numBones * 3 angles (u16, 0x10000 = 360 degrees)
  scl: Uint16Array; // B: numBones * 3 row scales (u16 * 2^-14, 0 = 1)
  trans: Int16Array | null; // C: numBones * 3 translation offsets (s16 / 16), or none
  root: [number, number, number]; // t7 of X, Y, Z (units of 1/1024)
  frac: number; // gAnimQuatLerpFrac when ANIM_FLAG_QUAT_LERP
}

interface Globals {
  rootMotionValue: number; // gAnimRootMotion
  rootMotionEnd: number; // gAnimRootMotionEnd
  rootMotionAtEnd: number; // gAnimRootMotionAtEnd
}

/**
 * anim_decodeChannel: decodes channel `ch` of the AnimInstance at its frame. `first` is gAnimChannelOffset == 0 (channel 0);
 * `override` replaces the loaded frame pair (the second pass of the quaternion blend passes next/next).
 */
function decodeChannel(ch: AnimChannel, first: boolean, scale: number, g: Globals, override?: { cur: number; next: number }, n = ch.h.numBones): Decoded {
  const h = ch.h;
  const nb = h.numBones;
  const size = Math.max(nb, n) * 3;
  const rot = new Uint16Array(size);
  const scl = new Uint16Array(size);
  let trans: Int16Array | null = null;
  const fr = override ?? loadFrames(ch);
  const data = ch.frames;
  // No frame data: t4 = gAnimBoneAngles (the output array). Such clips have no packed bits, so nothing is read.
  let t4 = fr ? fr.cur : -1;
  let s4 = fr ? fr.next : -1;
  const read = (o: number) => (o < 0 ? new Uint8Array(0) : data);

  // The interpolation fraction t9 (0..1024).
  let f4 = f(ch.frame);
  const f24 = f(ch.numFrames);
  const f8 = f(f24 - 1);
  if (!(f8 <= f4)) {
    let f6 = f(h.step);
    let f22 = f(f8 / f6);
    f22 = f(Math.floor(f22));
    f22 = f(f22 * f6);
    if (!(f4 < f22)) {
      f4 = f(f4 - f22);
      f6 = f(f8 - f22);
    }
    f4 = f(f4 / f6);
  }
  const f6b = f(Math.floor(f4));
  const f8b = f(f4 - f6b);
  let t9 = cvtW(f(f8b * 1024));
  let frac = 0;
  if (h.flags & ANIM_FLAG_QUAT_LERP) {
    // func_150A8A00: gAnimQuatLerpFrac = t9; s4 = t4; t9 = 0 (decode this frame exactly)
    frac = t9;
    s4 = t4;
    t9 = 0;
  }

  // Translation track: s16 x, y, z per masked bone, at the start of the frame.
  let cur = t4;
  let nxt = s4;
  if (h.flags & ANIM_FLAG_TRANSLATIONS) {
    trans = new Int16Array(size);
    for (let i = 0; i < nb; i++) {
      if (!h.translated[i]) continue; // sdl/sdr zero
      for (let k = 0; k < 3; k++) {
        const a = rdS16(read(cur), cur + k * 2);
        const b = rdS16(read(nxt), nxt + k * 2);
        trans[i * 3 + k] = (a + ((Math.imul(b - a, t9) | 0) >> 10)) << 16 >> 16;
      }
      cur += 6;
      nxt += 6;
    }
  }

  // The packed bit stream: root X, Y, Z, then every rotation component (and its scale).
  let bit = 0;
  const takeCur = (nbits: number) => bitsAt(read(cur), cur, bit, nbits);
  const takeNxt = (nbits: number) => bitsAt(read(nxt), nxt, bit, nbits);
  const root: [number, number, number] = [0, 0, 0];
  for (let k = 0; k < 3; k++) {
    const c = h.root[k];
    let t7 = c.base;
    if (k === 1) t7 = (t7 + (scale << 12)) | 0;
    if (c.bits) {
      const s5 = takeCur(c.bits);
      const n8 = takeNxt(c.bits);
      bit += c.bits;
      const d = (n8 - s5) | 0;
      if (k === 2 && h.flags & ANIM_FLAG_ROOT_MOTION) {
        // .L150A8D74: the root Z is not posed; channel 0 records it as root motion.
        t7 = 0;
        if (first) {
          g.rootMotionEnd = h.rootMotionEnd ?? 0;
          let dd = d;
          if (f(f24 - 1) < f(ch.frame)) {
            g.rootMotionAtEnd = g.rootMotionEnd;
            dd = (g.rootMotionEnd - s5) | 0;
          }
          g.rootMotionValue = ((s5 << 10) + Math.imul(dd, t9)) | 0;
        }
      } else {
        t7 = (t7 + ((((s5 << 10) + Math.imul(d, t9)) | 0) >> 5)) | 0;
      }
    }
    root[k] = t7;
  }

  for (let c = 0; c < nb * 3; c++) {
    const rc = h.rotations[c];
    let s0 = rc.base;
    if (rc.bits) {
      const s5 = takeCur(rc.bits);
      const n8 = takeNxt(rc.bits);
      bit += rc.bits;
      let d = ((n8 - s5) << 21) >> 21; // sll 21 / sra 21: the short way round, in 11 bits
      d = Math.imul(d, t9) >> 10;
      s0 = (s0 + ((s5 + d) << 5)) | 0;
    }
    rot[c] = s0 & 0xffff;
    if (rc.scale) {
      let s = rc.scale.base;
      if (rc.scale.bits) {
        const s5 = takeCur(rc.scale.bits);
        const n8 = takeNxt(rc.scale.bits);
        bit += rc.scale.bits;
        const d = (n8 - s5) | 0;
        s = (s + ((((s5 << 7) + (Math.imul(d, t9) >> 3)) | 0) >> 2)) | 0;
      }
      scl[c] = s & 0xffff;
    } else {
      scl[c] = 0; // s0 & 0x10 == 0
    }
  }
  return { rot, scl, trans, root, frac };
}

/** Bone commands (func_150A8EBC): rotation offsets (< 0x800) and scale factors (>= 0x800, & 0x7FF) by byte offset. */
function applyCommands(d: Decoded, cmd: ArrayLike<number> | undefined) {
  if (!cmd) return;
  for (let i = 0; i + 1 < cmd.length; i += 2) {
    const op = cmd[i] & 0xffff;
    if (op === 0x1000) return;
    const arg = (cmd[i + 1] << 16) >> 16;
    if (op < 0x800) {
      const k = op >> 1;
      d.rot[k] = (d.rot[k] + arg) & 0xffff;
    } else {
      const k = (op & 0x7ff) >> 1;
      let v = (d.scl[k] << 16) >> 16;
      if (v === 0) v = 0x4000;
      d.scl[k] = (Math.imul(v, arg) >>> 14) & 0xffff;
    }
  }
}

/** cos/sin of a full u16 angle (.L150A9114: four quadrants of the quarter table). */
function fullAngle(T: ArrayLike<number>, u: number): [number, number] {
  const t2 = u >>> 5;
  const q = t2 & 0x600;
  const i = t2 & 0x1ff;
  if (q === 0) return [T[512 - i], T[i]];
  if (q === 0x200) return [f(0 - T[i]), T[512 - i]];
  if (q === 0x400) return [f(0 - T[512 - i]), f(0 - T[i])];
  return [T[i], f(0 - T[512 - i])];
}

/** cos/sin of half a u16 angle, read as s16 (anim_halfAngleTerms). */
function halfAngle(T: ArrayLike<number>, u: number): [number, number] {
  const s = (u << 16) >> 16;
  const i = (s >>> 6) & 0x1ff;
  if (s >= 0) return [T[512 - i], T[i]];
  return [f(0 - T[i]), T[512 - i]];
}

/** The quaternion (w, x, y, z) of a bone's Euler angles (anim_halfAngleTerms and the terms after each call). */
function quat(T: ArrayLike<number>, rot: Uint16Array, c: number): [number, number, number, number] {
  const [f0, f1] = halfAngle(T, rot[c]);
  const [f2, f3] = halfAngle(T, rot[c + 1]);
  const f6 = f(f0 * f2);
  const f7 = f(f0 * f3);
  const f8 = f(f1 * f2);
  const f9 = f(f1 * f3);
  const [f18, f19] = halfAngle(T, rot[c + 2]);
  const f10 = f(f6 * f18);
  const f11 = f(f9 * f19);
  const f12 = f(f8 * f18);
  const f13 = f(f7 * f19);
  const f14 = f(f7 * f18);
  const f15 = f(f8 * f19);
  const f16 = f(f6 * f19);
  const f17 = f(f9 * f18);
  return [f(f10 + f11), f(f12 - f13), f(f14 + f15), f(f16 - f17)];
}

const IDENTITY = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1];
const SCALE_UNIT = f(1 / 16384); // 0x38800000
const TRANS_UNIT = f(1 / 16); // 0x3D800000
const ROOT_UNIT = f(1 / 1024); // 0x3A800000

/**
 * anim_buildBoneMatrices for `bones` (the first numParts records of the model's bone table) at channel 0's frame.
 */
export function buildBoneMatrices(ch0: AnimChannel, bones: Bone[], opt: EvalOptions = {}): EvalResult {
  const numParts = bones.length;
  const out = new Float32Array(numParts * 16);
  const scale = opt.scale ?? 0;
  const blendTimer = opt.blendTimer ?? 0;
  const T = opt.sine ?? QUARTER_SINE;
  const g: Globals = { rootMotionValue: 0, rootMotionEnd: 0, rootMotionAtEnd: 0 };
  let maxCh = 0;
  for (const b of bones) maxCh = Math.max(maxCh, b.channel + 1, b.matrix + 1);
  const n = Math.max(maxCh, numParts);

  const quatLerp = blendTimer <= 0 && (ch0.h.flags & ANIM_FLAG_QUAT_LERP) !== 0; // gAnimQuatLerpNext
  const p = decodeChannel(ch0, true, scale, g, undefined, n);
  applyCommands(p, opt.commands);
  let modAngle = 0;
  let rootT: [number, number, number];

  // The local matrices, written at their matrix index (the pool is then multiplied in place, in record order).
  const local = (m: number) => m * 16;
  for (let i = 0; i < numParts; i++) out.set(IDENTITY, local(bones[i].matrix));

  let rootMotion: EvalResult['rootMotion'];
  if (!quatLerp && blendTimer <= 0) {
    // .L150A9000: one pose, Euler angles straight to matrices.
    if (ch0.h.flags & 0x20) modAngle = (p.rot[1] << 16) >> 16;
    for (const b of bones) {
      const o = local(b.matrix);
      const c = b.channel * 3;
      if (p.trans) {
        out[o + 12] = f(b.pos[0] + f(f(p.trans[c]) * TRANS_UNIT));
        out[o + 13] = f(b.pos[1] + f(f(p.trans[c + 1]) * TRANS_UNIT));
        out[o + 14] = f(b.pos[2] + f(f(p.trans[c + 2]) * TRANS_UNIT));
      } else {
        out[o + 12] = f(b.pos[0]);
        out[o + 13] = f(b.pos[1]);
        out[o + 14] = f(b.pos[2]);
      }
      const [f0, f1] = fullAngle(T, p.rot[c]);
      const [f4, f5] = fullAngle(T, p.rot[c + 2]);
      const f6 = f(f1 * f5);
      const f7 = f(f0 * f5);
      const f8 = f(f1 * f4);
      const f9 = f(f0 * f4);
      const [f2, f3] = fullAngle(T, p.rot[c + 1]);
      const rows = [
        [f(f2 * f4), f(f2 * f5), f(0 - f3)],
        [f(f(f8 * f3) - f7), f(f(f6 * f3) + f9), f(f1 * f2)],
        [f(f(f9 * f3) + f6), f(f(f7 * f3) - f8), f(f0 * f2)],
      ];
      for (let r = 0; r < 3; r++) {
        const s = p.scl[c + r];
        const k = s ? f(f(s) * SCALE_UNIT) : 1;
        for (let col = 0; col < 3; col++) out[o + r * 4 + col] = s ? f(rows[r][col] * k) : rows[r][col];
      }
    }
    rootT = p.root;
  } else {
    // Two poses: the next frame (quaternion lerp) or the previous animation (a blend).
    let q: Decoded;
    let t6: number;
    if (quatLerp) {
      const v0 = g.rootMotionValue; // gAnimRootMotionCur
      const fr = loadFrames(ch0);
      const nextOnly = fr ? { cur: fr.next, next: fr.next } : undefined;
      q = decodeChannel(ch0, true, scale, g, nextOnly, n);
      applyCommands(q, opt.commands);
      t6 = q.frac;
      if (g.rootMotionEnd) {
        g.rootMotionValue = g.rootMotionAtEnd ? v0 : (v0 + (Math.imul(g.rootMotionValue - v0, t6) >> 10)) | 0;
      }
    } else {
      if (!opt.previous) throw new Error('blendTimer > 0 needs the previous channel');
      q = decodeChannel(opt.previous, false, scale, g, undefined, n);
      applyCommands(q, opt.commands);
      t6 = blendTimer;
    }
    const lastHeader = quatLerp ? ch0.h : opt.previous!.h;
    if (lastHeader.flags & 0x20) modAngle = (q.rot[1] << 16) >> 16;
    const f28 = f(f(t6) / 1024);
    const f27 = f(1 - f28);
    // Root: Q + (P - Q) * (1 - w)
    rootT = [0, 1, 2].map((k) => {
      const P = f(p.root[k]);
      const Q = f(q.root[k]);
      return f(f(f(P - Q) * f27) + Q);
    }) as [number, number, number];
    // Row scales: 0 counts as 0x4000 unless both are 0.
    for (let k = 0; k < numParts * 3; k++) {
      let b2 = q.scl[k];
      let b1 = p.scl[k];
      if (b2 === 0 && b1 === 0) continue;
      if (b2 === 0) b2 = 0x4000;
      else if (b1 === 0) b1 = 0x4000;
      p.scl[k] = (b1 + (Math.imul(b2 - b1, t6) >> 10)) & 0xffff;
    }
    // Translations (func_150A8538).
    let tr: Int16Array | null = null;
    if (p.trans && q.trans) {
      tr = p.trans;
      for (let k = 0; k < numParts * 3; k++) tr[k] = (tr[k] + (Math.imul(q.trans[k] - tr[k], t6) >> 10)) << 16 >> 16;
    } else if (p.trans) {
      tr = p.trans;
      for (let k = 0; k < numParts * 3; k++) tr[k] = (tr[k] + (Math.imul(-tr[k], t6) >> 10)) << 16 >> 16;
    } else if (q.trans) {
      tr = q.trans;
      for (let k = 0; k < numParts * 3; k++) tr[k] = (Math.imul(tr[k], t6) >> 10) << 16 >> 16;
    }
    for (const b of bones) {
      const c = b.channel * 3;
      const P = quat(T, p.rot, c);
      let Q = quat(T, q.rot, c);
      let dot = f(P[0] * Q[0]);
      dot = f(dot + f(P[1] * Q[1]));
      dot = f(dot + f(P[2] * Q[2]));
      dot = f(dot + f(P[3] * Q[3]));
      const Pw = P.map((x) => f(x * f27));
      if (dot < 0) Q = Q.map((x) => f(0 - x)) as typeof Q;
      const Qw = Q.map((x) => f(x * f28));
      const w = f(Pw[0] + Qw[0]);
      const x = f(Pw[1] + Qw[1]);
      const y = f(Pw[2] + Qw[2]);
      const z = f(Pw[3] + Qw[3]);
      let nn = f(w * w);
      nn = f(nn + f(x * x));
      nn = f(nn + f(y * y));
      nn = f(nn + f(z * z));
      const s = f(2 / nn);
      const xs = f(x * s);
      const ys = f(y * s);
      const zs = f(z * s);
      const wx = f(w * xs);
      const wy = f(w * ys);
      const wz = f(w * zs);
      const xx = f(x * xs);
      const xy = f(x * ys);
      const xz = f(x * zs);
      const zz = f(z * zs);
      const yy = f(y * ys);
      const yz = f(y * zs);
      const rows = [
        [f(1 - f(yy + zz)), f(xy + wz), f(xz - wy)],
        [f(xy - wz), f(1 - f(xx + zz)), f(yz + wx)],
        [f(xz + wy), f(yz - wx), f(1 - f(xx + yy))],
      ];
      const o = local(b.matrix);
      for (let r = 0; r < 3; r++) {
        const sc = p.scl[c + r];
        const k = sc ? f(f(sc) * SCALE_UNIT) : 1;
        for (let col = 0; col < 3; col++) out[o + r * 4 + col] = sc ? f(rows[r][col] * k) : rows[r][col];
      }
      for (let k = 0; k < 3; k++) {
        out[o + 12 + k] = tr ? f(b.pos[k] + f(f(tr[c + k]) * TRANS_UNIT)) : f(b.pos[k]);
      }
    }
  }
  if (ch0.h.flags & ANIM_FLAG_ROOT_MOTION && g.rootMotionEnd !== undefined) {
    rootMotion = { value: g.rootMotionValue, end: g.rootMotionEnd, atEnd: g.rootMotionAtEnd !== 0 };
  }

  // func_150A9400: the root transform, moved by the root translation, then parent * child down the records.
  const R = opt.root ?? IDENTITY;
  const P = new Float32Array(12);
  for (let r = 0; r < 4; r++) for (let col = 0; col < 3; col++) P[r * 3 + col] = f(R[r * 4 + col]);
  const f22 = f(f(rootT[0]) * ROOT_UNIT);
  const f23 = f(f(rootT[1]) * ROOT_UNIT);
  const f24 = f(f(rootT[2]) * ROOT_UNIT);
  for (let col = 0; col < 3; col++) {
    let a = f(f22 * P[col]);
    a = f(a + f(f23 * P[3 + col]));
    a = f(a + f(f24 * P[6 + col]));
    P[9 + col] = f(P[9 + col] + a);
  }
  const locals = out.slice();
  for (let i = 0; i < numParts; i++) {
    const o = local(bones[i].matrix);
    locals[o + 3] = 0;
    locals[o + 7] = 0;
    locals[o + 11] = 0;
    locals[o + 15] = 1;
  }
  for (let i = 0; i < numParts; i++) {
    const b = bones[i];
    const o = local(b.matrix);
    let par: Float32Array = P;
    if (i > 0) {
      const po = b.parent * 16;
      par = new Float32Array(12);
      if (po + 16 <= out.length) for (let r = 0; r < 4; r++) for (let col = 0; col < 3; col++) par[r * 3 + col] = out[po + r * 4 + col];
    }
    mulInPlace(out, o, par);
  }
  for (let i = 0; i < numParts; i++) {
    const o = local(bones[i].matrix);
    out[o + 3] = 0;
    out[o + 7] = 0;
    out[o + 11] = 0;
    out[o + 15] = 1;
  }
  return { matrices: out, locals, rootTranslation: [f22, f23, f24], modAngle, rootMotion };
}

/** func_150A956C: L (at o, rows 0..3, cols 0..2) = L * P, with the original's order of additions. */
function mulInPlace(m: Float32Array, o: number, P: Float32Array) {
  const [p00, p01, p02, p10, p11, p12, p20, p21, p22, p30, p31, p32] = P;
  for (let r = 0; r < 3; r++) {
    const a = m[o + r * 4];
    const b = m[o + r * 4 + 1];
    const c = m[o + r * 4 + 2];
    m[o + r * 4] = f(f(f(a * p00) + f(b * p10)) + f(c * p20));
    m[o + r * 4 + 1] = f(f(f(c * p21) + f(a * p01)) + f(b * p11));
    m[o + r * 4 + 2] = f(f(f(a * p02) + f(b * p12)) + f(c * p22));
  }
  const a = m[o + 12];
  const b = m[o + 13];
  const c = m[o + 14];
  m[o + 12] = f(f(f(f(a * p00) + p30) + f(b * p10)) + f(c * p20));
  m[o + 13] = f(f(f(f(a * p01) + p31) + f(b * p11)) + f(c * p21));
  m[o + 14] = f(f(f(f(a * p02) + p32) + f(b * p12)) + f(c * p22));
}
