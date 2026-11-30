// The animation clip of banks 02 (actors) and 0A (AnimInstance models): a data header (table entry 2k) and its frames
// (entry 2k + 1). Both entries are stored uncompressed: the game DMAs the header once when the clip starts and then
// the one or two frames it needs on every draw.
//
// src: src/game/Actor/ActorMotion/actormotion.c:actor_startAnimState (loads the header, header[3], [5], [7], [8], [0xB])
// src: src/game/Actor/ObjectUpdate/objectupdate.c:actor_loadAnimFrames (which stored frames it DMAs)
// src: src/game/Anim/BoneMtxEval/bonemtxeval.s:anim_decodeChannel (the header descriptors and the frame bit stream)

import { s16, s8, u16, isFill, type Range } from '../../core/bytes.ts';

/** AnimInstance.header bit 7 flags (header[7] & 0xF0; the low nibble is the root Z bit count). */
export const ANIM_FLAG_TRANSLATIONS = 0x80; // per-bone s16 translation offsets (masked bones) start each frame
export const ANIM_FLAG_ROOT_MOTION = 0x40; // root Z is not posed; it drives the actor forward (s16 total at 0xA)
export const ANIM_FLAG_END_TURN = 0x20; // header[0xB]: Actor.animEndTurn; also sets gAnimModAngle from bone 0's Y angle
export const ANIM_FLAG_QUAT_LERP = 0x10; // frames are decoded whole and blended as quaternions (not in packed form)

/** One packed channel of a frame: `bits` wide (0 = constant), added to `base` after scaling. */
export interface PackedChannel {
  base: number;
  bits: number;
}

/** A rotation component of one bone (X, Y or Z) and its optional scale. */
export interface RotationChannel extends PackedChannel {
  /** Set when bit 4 of the descriptor is set: a second descriptor for the row scale follows. */
  scale?: PackedChannel;
}

export interface AnimHeader {
  /** Bytes the header holds (the table entry size; the game DMAs it rounded up to 16). */
  size: number;
  /** header[1] - 1: bones the clip animates (header[1] counts the root too). */
  numBones: number;
  /** header[3]: frame count (0xFF: see frameCountFor). */
  frameCountByte: number;
  /** header[5]: bytes per stored frame (0: a static clip, frameRom = 1). */
  frameSize: number;
  /** header[8] + 1: one frame is stored every `step` frames. */
  step: number;
  flags: number;
  /** Root translation: base = (s8)header[0/2/4] << 12, then the packed value << 5 (units of 1/1024). */
  root: [PackedChannel, PackedChannel, PackedChannel];
  /** s16 at 0xA when ANIM_FLAG_ROOT_MOTION: the root Z the clip ends at (gAnimRootMotionEnd). */
  rootMotionEnd?: number;
  /** header[0xB] when ANIM_FLAG_END_TURN: Actor.animEndTurn (the actor turns by it << 8 at the end). */
  endTurn?: number;
  /** Bones with a translation track, in bone order (ANIM_FLAG_TRANSLATIONS). */
  translated: boolean[];
  /** numBones * 3 rotation components, bone-major (X, Y, Z). */
  rotations: RotationChannel[];
  /** Bytes of header that the descriptors use. */
  used: number;
  /** Bytes in 0xA..used that no code reads (the skipped half of a 0x40 + 0x20 header, a 0x20 high byte that is not
   *  the sign extension of header[0xB]). */
  unread: Range[];
  /** Header oddities, for the decoder's warnings. */
  notes: string[];
  /** Bytes of descriptors past the end of the entry (read from the rest of AnimInstance.header, here as 0). */
  overrun: number;
  /** Bytes a frame needs: 6 per translated bone plus the packed bit stream. */
  frameBytes: number;
  /** Width of the packed bit stream. */
  frameBits: number;
  /**
   * 'retail': the layout the game's code reads (header[8] the step, header[9] unused, descriptors from 0xA).
   * 'early': an older export with no bytes 8-9 (step 1, descriptors from 0x8); see parseAnimHeader.
   */
  layout: 'retail' | 'early';
  /** Where the flag words and descriptors start: 0xA (retail) or 0x8 (early). */
  descStart: number;
}

/**
 * Parses an animation data header (AnimInstance.header[ch]). Throws when the descriptors run past the data.
 *
 * The game reads every header with the retail layout. A few clips (2/82/0 in every ROM; ECTS 2/0/310, 312, 314, 2/21/4,
 * 2/24/4, 2/30/4) were exported in an older layout without bytes 8-9: under the retail layout their descriptors run
 * past the entry (so the game would read stale AnimInstance.header bytes, and the clip has no defined reading), while
 * with the descriptors at 0x8 they end at the entry's data (the rest is the zero fill to 8 bytes) and a frame's bits
 * fill header[5] bytes exactly. Only then is the early layout used. With it the frames entries hold the header's frame
 * count at step 1, and none of these clips is named by an anim table of its ROM (test/anim.test.ts).
 * docs/formats/anim.md, "Early header layout".
 */
export function parseAnimHeader(b: Uint8Array): AnimHeader {
  const retail = parseLayout(b, 'retail');
  // The early clips have no root motion or end turn (flags 0x40, 0x20), whose words the retail code reads at 0xA.
  if (retail.overrun > 0 && !(b[7] & (ANIM_FLAG_ROOT_MOTION | ANIM_FLAG_END_TURN))) {
    const early = parseLayout(b, 'early');
    if (early.overrun === 0 && isFill(b, early.used, b.length, 0) && b.length - early.used < 8 && early.frameBytes === early.frameSize) return early;
  }
  return retail;
}

function parseLayout(b: Uint8Array, layout: 'retail' | 'early'): AnimHeader {
  if (b.length < 0xa) throw new Error(`anim header too short (${b.length} bytes)`);
  // src: src/game/Anim/BoneMtxEval/bonemtxeval.s:anim_decodeChannel (t6 = header[1]; t3 = header + 0xA)
  const numBones = b[1] - 1;
  const flags = b[7];
  const descStart = layout === 'retail' ? 0xa : 0x8;
  let o = descStart;
  const unread: Range[] = [];
  const notes: string[] = [];
  let rootMotionEnd: number | undefined;
  let endTurn: number | undefined;
  if (flags & ANIM_FLAG_ROOT_MOTION) {
    rootMotionEnd = s16(b, descStart); // src: bonemtxeval.s (lh 0xA(a3) -> gAnimRootMotionEnd)
    o += 2;
  }
  if (flags & ANIM_FLAG_END_TURN) {
    endTurn = b[0xb]; // src: actormotion.c:actor_startAnimState (actor->animEndTurn = header[0xB])
    // src: bonemtxeval.s:func_150A8B00 (t3 += (flags & 0x40) >> 5, then += (flags & 0x20) >> 4: 2 bytes per flag)
    if (flags & ANIM_FLAG_ROOT_MOTION) {
      // Both readers use 0xA-0xB (the root motion s16 and header[0xB]); the 2 bytes that the asm skips are not read.
      unread.push({ start: 0xc, end: 0xe });
    } else if (b[0xa] !== (b[0xb] & 0x80 ? 0xff : 0)) {
      // Only header[0xB] is read. In the clips, 0xA is the sign extension of an s16 turn; anything else is unread.
      unread.push({ start: 0xa, end: 0xb });
    }
    o += 2;
  }
  const translated: boolean[] = new Array(Math.max(0, numBones)).fill(false);
  if (flags & ANIM_FLAG_TRANSLATIONS) {
    // src: bonemtxeval.s (ldl/ldr t2 = 64-bit mask; t3 += ((nb + 15) >> 4) * 2; one bit per bone, MSB first)
    for (let i = 0; i < numBones && i < 64; i++) translated[i] = ((b[o + (i >> 3)] >> (7 - (i & 7))) & 1) === 1;
    o += ((numBones + 15) >> 4) * 2;
  }
  const root: AnimHeader['root'] = [
    { base: s8(b, 0) << 12, bits: b[6] >> 4 },
    { base: s8(b, 2) << 12, bits: b[6] & 0xf },
    { base: s8(b, 4) << 12, bits: flags & 0xf },
  ];
  const rotations: RotationChannel[] = [];
  let bits = root[0].bits + root[1].bits + root[2].bits;
  // The game DMAs the header into AnimInstance.header (0x1D0 bytes, zeroed by actor_stopAnim): descriptors past the
  // entry read that buffer. They are read as 0 here and reported (`overrun`).
  const rd = (p: number) => (p + 2 <= b.length ? u16(b, p) : 0);
  if (0xa + numBones * 6 > 0x1d0) throw new Error(`anim header of ${numBones} bones does not fit AnimInstance.header`);
  for (let c = 0; c < numBones * 3; c++) {
    // src: bonemtxeval.s:.L150A8DFC (s1 = desc & 0xF bits; s0 = desc & 0xFFF0 base; bit 4: a scale descriptor follows)
    const d = rd(o);
    o += 2;
    const ch: RotationChannel = { base: d & 0xfff0, bits: d & 0xf };
    bits += ch.bits;
    if (d & 0x10) {
      const s = rd(o); // src: bonemtxeval.s:.L150A8F4C
      o += 2;
      ch.scale = { base: s & 0xfff0, bits: s & 0xf };
      bits += ch.scale.bits;
    }
    rotations.push(ch);
  }
  const nTrans = translated.filter(Boolean).length;
  return {
    size: b.length,
    numBones,
    frameCountByte: b[3],
    frameSize: b[5],
    step: layout === 'retail' ? b[8] + 1 : 1,
    flags,
    root,
    rootMotionEnd,
    endTurn,
    translated,
    rotations,
    used: Math.min(o, b.length),
    unread,
    notes,
    overrun: Math.max(0, o - b.length),
    frameBytes: nTrans * 6 + Math.ceil(bits / 8),
    frameBits: bits,
    layout,
    descStart,
  };
}

/**
 * Frames stored for a clip of `numFrames` frames. actor_loadAnimFrames reads stored frame frame / step, and for the
 * last frame (numFrames - 1 + step - 1) / step, so the last frame is always stored.
 * src: src/game/Actor/ObjectUpdate/objectupdate.c:actor_loadAnimFrames
 */
export function storedFrameCount(numFrames: number, step: number): number {
  if (numFrames <= 0) return 0;
  return Math.trunc((numFrames - 1 + (step - 1)) / step) + 1;
}

/**
 * The clip's frame count (AnimInstance.numFrames[0]). header[3] is a u8; 0xFF marks the clips that are longer.
 * src: src/game/Actor/ActorMotion/actormotion.c:actor_startAnimState (gLongAnimFrameCounts, the weasel band's 641)
 * `actor` is the CharacterType that plays the clip and `anim` its index in the model's anim table.
 */
export const LONG_ANIM_FRAME_COUNTS = [0x215, 0x10e, 0x108, 0x249]; // src: actormotion.c:gLongAnimFrameCounts
export const MODEL_MIGHTY_POO = 0x92; // src: include/structs.h:enum CharacterType
export const WEASEL_BAND = [0xb7, 0xb8, 0xb9]; // MODEL_WEASEL_BAND_DOUBLE_BASS, _CLARINET, _DRUMMER
export function frameCountFor(h: AnimHeader, actor?: number, anim?: number): number {
  if (h.frameCountByte === 0xff && actor !== undefined) {
    if (actor === MODEL_MIGHTY_POO && anim !== undefined && anim >= 20 && anim < 24) return LONG_ANIM_FRAME_COUNTS[anim - 20];
    if (WEASEL_BAND.includes(actor)) return 641;
  }
  return h.frameCountByte;
}

/** Raw packed values of one stored frame. */
export interface RawFrame {
  /** s16 x, y, z per translated bone (bone order). */
  translations: number[];
  root: [number, number, number];
  /** One value per rotation component, then (for scaled components) the scale value; -1 where a channel is constant. */
  rotations: number[];
  scales: number[];
}

/** MSB-first bit reader over a frame (the 64-bit window of anim_decodeChannel reads the same bits in the same order). */
class BitReader {
  private pos = 0;
  private b: Uint8Array;
  private start: number;
  constructor(b: Uint8Array, start: number) {
    this.b = b;
    this.start = start;
  }
  read(n: number): number {
    let v = 0;
    for (let i = 0; i < n; i++) {
      const p = this.pos++;
      v = (v << 1) | ((this.b[this.start + (p >> 3)] >> (7 - (p & 7))) & 1);
    }
    return v >>> 0;
  }
  get bits(): number {
    return this.pos;
  }
}

/** Reads the packed values of the stored frame that starts at `off` in `frames`. */
export function readRawFrame(h: AnimHeader, frames: Uint8Array, off: number): RawFrame {
  const translations: number[] = [];
  let o = off;
  for (let i = 0; i < h.numBones; i++) {
    if (!h.translated[i]) continue;
    translations.push(s16(frames, o), s16(frames, o + 2), s16(frames, o + 4)); // src: bonemtxeval.s:.L150A8B84
    o += 6;
  }
  const r = new BitReader(frames, o);
  const root: [number, number, number] = [r.read(h.root[0].bits), r.read(h.root[1].bits), r.read(h.root[2].bits)];
  const rotations: number[] = [];
  const scales: number[] = [];
  for (const c of h.rotations) {
    rotations.push(c.bits ? r.read(c.bits) : -1);
    if (c.scale) scales.push(c.scale.bits ? r.read(c.scale.bits) : -1);
  }
  return { translations, root, rotations, scales };
}

export interface FramesLayout {
  /** Whole frames in the entry (all decoded). */
  stored: number;
  /** Frames the game reads at this frame count and step (storedFrameCount). */
  played: number;
  /** Bytes of each stored frame that the decoder reads. */
  covered: Range[];
  padding: Range[];
  warnings: string[];
  /** Facts about proven-unused bytes (counted as padding), for the view. */
  notes: string[];
}

/**
 * Checks the frames entry against its header: `stored` frames of frameSize bytes, then zero fill up to the entry
 * size (rounded to 8). The unused tail of each frame (frameSize > frameBytes) counts as padding only when it is 0.
 */
export function framesLayout(h: AnimHeader, frames: Uint8Array, numFrames: number): FramesLayout {
  const warnings: string[] = [];
  const notes: string[] = [];
  const covered: Range[] = [];
  const padding: Range[] = [];
  if (h.frameSize === 0) {
    if (frames.length && !isFill(frames, 0, frames.length, 0)) warnings.push('static clip with non-zero frame data');
    else if (frames.length) padding.push({ start: 0, end: frames.length });
    return { stored: 0, played: 0, covered, padding, warnings, notes };
  }
  if (h.frameBytes > h.frameSize) throw new Error(`frame needs ${h.frameBytes} bytes, header says ${h.frameSize}`);
  const want = storedFrameCount(numFrames, h.step);
  const stored = Math.floor(frames.length / h.frameSize);
  if (stored < want) warnings.push(`frames entry holds ${stored} frames, the header needs ${want}`);
  else if (stored > want && (frames.length - want * h.frameSize >= 8 || !isFill(frames, want * h.frameSize, frames.length, 0))) {
    warnings.push(`frames entry holds ${stored} frames; at ${numFrames} frames and step ${h.step} the game reads ${want}`);
  }
  // Every whole frame in the entry is claimed, also those past the ones the game reads, unless the header contradicts
  // the entry: descriptors that run past it (the game then reads stale AnimInstance.header bytes), or far more frames
  // than the header's count and step reach. Then only the frames the game reads are claimed.
  const claimed = h.overrun > 0 || stored > 2 * want + 8 ? Math.min(want, stored) : stored;
  if (claimed < stored) warnings.push(`only the ${claimed} frames that the game reads are claimed; ${stored - claimed} more are not read under this header`);
  let tails = 0;
  for (let i = claimed; i < stored; i++) {
    const s = i * h.frameSize;
    if (isFill(frames, s, s + h.frameSize, 0)) padding.push({ start: s, end: s + h.frameSize });
  }
  // The tail of a frame past frameBytes is never read (padding): actor_loadAnimFrames copies header[5] bytes per stored frame (the
  // only reader of frameRom), but the asm consumes exactly the 6-byte translations and the header's channel widths:
  // src: bonemtxeval.s:func_150A8B00 (t4 += 6 per translated bone) and func_150A8BEC on (each channel shifts the 64-bit
  // window left by its width, dsllv; bits past the last channel are never shifted into a value). So the tail counts as
  // padding whatever it holds, when the reading is defined: with descriptors past the entry (overrun) the widths come
  // from stale AnimInstance.header bytes, so only a zero tail counts as padding then.
  let unread = 0;
  for (let i = 0; i < claimed; i++) {
    const s = i * h.frameSize;
    covered.push({ start: s, end: s + h.frameBytes });
    if (h.frameSize > h.frameBytes) {
      const zero = isFill(frames, s + h.frameBytes, s + h.frameSize, 0);
      if (zero || h.overrun === 0) padding.push({ start: s + h.frameBytes, end: s + h.frameSize });
      else unread++;
      if (!zero) tails++;
    }
  }
  if (unread) warnings.push(`${unread} frames have non-zero bytes past the ${h.frameBytes} the decoder reads`);
  else if (tails) notes.push(`${tails} frames have non-zero bytes past the ${h.frameBytes} that the game's bit reader consumes (never read, counted as padding)`);
  const end = stored * h.frameSize;
  if (end < frames.length) {
    if (isFill(frames, end, frames.length, 0)) padding.push({ start: end, end: frames.length });
    else warnings.push(`${frames.length - end} bytes after the ${stored} frames are not read`);
  }
  return { stored, played: Math.min(want, stored), covered, padding, warnings, notes };
}
