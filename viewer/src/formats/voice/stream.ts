// The streamed-voice container: an MPEG audio layer III stream as Rare's decoder walks it, with the
// lip-sync cue strings Rare inserted after some frames. Pure functions; no DOM.
//
// The walk emulates the C exactly, byte for byte, so that "where the stream ends" and "which bytes
// are a cue" match what the game does:
//   src: src/game/Audio/Mp3Frame/mp3frame.c:mp3_syncFrame      (sync, header, CRC, header checks)
//   src: src/game/Audio/Mp3Decoder/mp3decoder.c:mp3_readSideInfo (side info, frame and main-data size)
//   src: src/game/Audio/Mp3Frame/mp3frame.c:mp3_appendReservoir  (main data read)
//   src: src/game/Audio/Mp3Frame/mp3frame.c:mp3_decodeFrame      (cue string after a copyright frame)
//   src: src/game/Audio/Mp3Player/mp3player.c:mp3_readStream     (reads are clamped to the stream size)

import type { Range } from '../../core/bytes.ts';

// src: src/game/Audio/Mp3Decoder/mp3decoder.c:gMp3Bitrates  ([id][bitrateIndex], bits per second)
export const BITRATES: readonly (readonly number[])[] = [
  [0, 8000, 16000, 24000, 32000, 40000, 48000, 56000, 64000, 80000, 96000, 112000, 128000, 144000, 160000],
  [0, 32000, 40000, 48000, 56000, 64000, 80000, 96000, 112000, 128000, 160000, 192000, 224000, 256000, 320000],
];
// src: src/game/Audio/Mp3Decoder/mp3decoder.c:gMp3SampleRates  ([id][sampleRateIndex], Hz)
export const SAMPLE_RATES: readonly (readonly number[])[] = [
  [22050, 24000, 16000, 22050],
  [44100, 48000, 32000, 44100],
];

/** PCM samples one frame yields. mp3_decodeLayer3 decodes granule 0 only: 18 x 32 = 576 samples
 *  (mp3_pullFrame sets pcmCount = 0x240). MPEG-2 LSF frames have exactly one granule. */
export const SAMPLES_PER_FRAME = 576;

/** The 4-byte frame header, field by field (ISO 11172-3 2.4.1.3 / 13818-3 names). */
export interface FrameHeader {
  /** 1 = MPEG-1, 0 = MPEG-2 LSF. */
  id: number;
  /** Raw 2-bit layer field: 1 = layer III. */
  layer: number;
  /** 0 = a 16-bit CRC follows the header. */
  protectionBit: number;
  bitrateIndex: number;
  sampleRateIndex: number;
  paddingBit: number;
  privateBit: number;
  /** 3 = single channel. */
  mode: number;
  modeExtension: number;
  /** Set: a NUL-terminated cue string follows this frame (mp3_decodeFrame). */
  copyright: number;
  original: number;
  emphasis: number;
}

/** Layer III side info of granule 0, channel 0 (the only one the game decodes). */
export interface SideInfo {
  mainDataBegin: number;
  privateBits: number;
  part23Length: number;
  bigValues: number;
  globalGain: number;
  scalefacCompress: number;
  windowSwitching: number;
  blockType: number;
  mixedBlock: number;
  tableSelect: number[];
  subblockGain: number[];
  region0Count: number;
  region1Count: number;
  scalefacScale: number;
  count1TableSelect: number;
}

export interface Frame {
  /** Byte offset of the sync word in the stream. */
  offset: number;
  /** offset + header + CRC + side info + main data. A cue string, if any, starts here. */
  end: number;
  header: FrameHeader;
  /** 4, or 6 with the CRC. */
  headerLen: number;
  /** 9 (MPEG-2 mono), 17, or 32 (MPEG-1 stereo). */
  sideInfoLen: number;
  bitrate: number;
  sampleRate: number;
  /** bitrate * 72 / sampleRate (MPEG-2) or * 144 (MPEG-1), integer division, without padding. */
  frameSize: number;
  mainDataSize: number;
  side: SideInfo;
  /** Bytes the sync search passed over before this frame (0xFF/0xF3 bytes that did not sync, or a
   *  header mp3_syncFrame rejected). 0 in every stream of the retail ROMs. */
  skipped: number;
  /** True when the stream ran out inside this frame's main data (mp3_appendReservoir zero-fills). */
  truncated: boolean;
}

export type CueKind = 'expression' | 'other';

/** A cue string Rare put after a copyright frame. face_processMessages acts on type 0x4C ('L'). */
export interface Cue {
  /** Index of the frame the cue follows. */
  frame: number;
  /** Byte range of the string in the stream, including its NUL. */
  start: number;
  end: number;
  /** The string's bytes (without the NUL). */
  bytes: number[];
  kind: CueKind;
  /** message[0]. */
  type: number;
  /** message[3] - 1: the expression index in the speaker's expression table. */
  expression?: number;
  /** message[4..7], 7 bits per byte, most significant first (28 bits). */
  value?: number;
  /** value / 367, or 20 when that is 0: the morph duration face_processMessages passes on. */
  morphDuration?: number;
  /** Start of the cue's frame, in samples (frame * 576). */
  sample: number;
  /** sample / sample rate. */
  time: number;
}

export type EndReason =
  | 'end of data' // the next read returned no bytes
  | 'no sync' // a byte other than 0xFF / 0xF3 where the next frame header should be
  | 'unsupported layer' // layer field 2 or 3 (layer II / I): mp3_syncFrame returns 0
  | 'reserved layer' // layer field 0: the C would call an unset decoder
  | 'short side info' // fewer side-info bytes than needed
  | 'free format'; // bitrate index 0: frame size 0, which the C cannot handle

export interface StreamParse {
  frames: Frame[];
  cues: Cue[];
  /** End of the last frame (or of its cue): the game's next sync search fails here. */
  streamEnd: number;
  endReason: EndReason;
  /** The byte that stopped the sync search (for 'no sync'). */
  endByte?: number;
  /** Bytes after streamEnd, classified (all of them, in order). */
  trailer: Trailer[];
  sampleRate: number;
  /** Header fields every frame shares (the first frame's), or null for an empty stream. */
  first: FrameHeader | null;
  warnings: string[];
}

export interface Id3v1 {
  title: string;
  artist: string;
  album: string;
  year: string;
  comment: string;
  /** ID3v1.1 track number when comment[28] is 0 and comment[29] is not. */
  track?: number;
  genre: number;
}

/** A run of trailer bytes that is a byte-reversed copy of earlier bytes of the same file:
 *  b[at + q] === b[source + length - 1 - q] for q in [0, length). */
export interface MirrorRun {
  at: number;
  length: number;
  source: number;
}

export type Trailer =
  | { kind: 'id3v1'; start: number; end: number; tag: Id3v1 }
  | {
      kind: 'unread';
      start: number;
      end: number;
      /** How the bytes relate to the rest of the file (evidence only: the game never reads them).
       *  Consecutive runs from `start`, each the longest reversed copy of bytes before `start`. */
      mirror: MirrorRun[];
      /** Bytes at the end of the trailer that no run of MIRROR_MIN or more bytes explains. */
      unmatched: number;
    };

/** Shortest run findMirror reports: shorter runs match by chance. */
export const MIRROR_MIN = 16;

/**
 * Splits b[start, end) into runs that are byte-reversed copies of bytes in b[0, start), greedily
 * from `start`, taking the longest run (the closest source on a tie). Stops at the first position
 * that no run of MIRROR_MIN bytes starts at. ROM evidence, not C: most stream tails are such copies,
 * an artifact of the tool that built the files.
 */
export function findMirror(b: Uint8Array, start: number, end: number): { mirror: MirrorRun[]; unmatched: number } {
  const mirror: MirrorRun[] = [];
  let j = start;
  while (j < end) {
    let best = 0, bestLast = -1;
    const first = b[j];
    // e: the source's last byte, which the run's first byte copies
    for (let e = start - 1; e >= 0; e--) {
      if (b[e] !== first) continue;
      let q = 1;
      while (j + q < end && e - q >= 0 && b[j + q] === b[e - q]) q++;
      if (q > best) {
        best = q;
        bestLast = e;
      }
    }
    if (best < MIRROR_MIN) break;
    mirror.push({ at: j, length: best, source: bestLast - best + 1 });
    j += best;
  }
  return { mirror, unmatched: end - j };
}

/** Reads n bits MSB-first from b at bit position pos (like mp3_getBits). */
function bits(b: Uint8Array, pos: number, n: number): number {
  let v = 0;
  for (let i = 0; i < n; i++) {
    const p = pos + i;
    v = (v << 1) | ((b[p >> 3] >> (7 - (p & 7))) & 1);
  }
  return v >>> 0;
}

/** Decodes the 4 header bytes at b[o..o+4) (the sync word is not checked). */
export function parseHeader(b: Uint8Array, o: number): FrameHeader {
  // src: src/game/Audio/Mp3Frame/mp3frame.c:mp3_syncFrame  (headerBit = 12, then 1,2,1,4,2,1,1,2,2,1,1,2 bits)
  const p = o * 8 + 12;
  return {
    id: bits(b, p, 1),
    layer: bits(b, p + 1, 2),
    protectionBit: bits(b, p + 3, 1),
    bitrateIndex: bits(b, p + 4, 4),
    sampleRateIndex: bits(b, p + 8, 2),
    paddingBit: bits(b, p + 10, 1),
    privateBit: bits(b, p + 11, 1),
    mode: bits(b, p + 12, 2),
    modeExtension: bits(b, p + 14, 2),
    copyright: bits(b, p + 16, 1),
    original: bits(b, p + 17, 1),
    emphasis: bits(b, p + 18, 2),
  };
}

/** Reads granule 0 / channel 0 of the side info at byte o (MPEG-1 or MPEG-2 layout). */
export function parseSideInfo(b: Uint8Array, o: number, h: FrameHeader): SideInfo {
  // src: src/game/Audio/Mp3Decoder/mp3decoder.c:mp3_readSideInfo
  let p = o * 8;
  const get = (n: number) => {
    const v = n ? bits(b, p, n) : 0;
    p += n;
    return v;
  };
  const nch = h.mode === 3 ? 1 : 2;
  const mainDataBegin = h.id ? get(9) : get(8);
  const privateBits = h.id ? get(nch === 1 ? 5 : 3) : get(nch === 1 ? 1 : 2);
  if (h.id) for (let ch = 0; ch < nch; ch++) get(4); // scfsi[ch][0..3]
  const part23Length = get(12);
  const bigValues = get(9);
  const globalGain = get(8);
  const scalefacCompress = get(h.id ? 4 : 9);
  const windowSwitching = get(1);
  let blockType = 0, mixedBlock = 0, region0Count = 0, region1Count = 0;
  const tableSelect: number[] = [];
  const subblockGain: number[] = [];
  if (windowSwitching) {
    blockType = get(2);
    mixedBlock = get(1);
    tableSelect.push(get(5), get(5), 0);
    subblockGain.push(get(3), get(3), get(3));
  } else {
    tableSelect.push(get(5), get(5), get(5));
    region0Count = get(4);
    region1Count = get(3);
  }
  if (h.id) get(1); // preflag
  const scalefacScale = get(1);
  const count1TableSelect = get(1);
  return {
    mainDataBegin, privateBits, part23Length, bigValues, globalGain, scalefacCompress, windowSwitching,
    blockType, mixedBlock, tableSelect, subblockGain, region0Count, region1Count, scalefacScale, count1TableSelect,
  };
}

/** Decodes a cue string (without its NUL). */
export function decodeCue(bytes: number[]): Pick<Cue, 'kind' | 'type' | 'expression' | 'value' | 'morphDuration'> {
  // src: src/game/Face/ScriptedExpression/scriptedexpression.c:face_processMessages
  const type = bytes[0] ?? 0;
  if (type !== 0x4c || bytes.length < 8) return { kind: 'other', type };
  let value = bytes[4] & 0x7f;
  value = (bytes[5] & 0x7f) | (value << 7);
  value = (value << 7) | (bytes[6] & 0x7f);
  value = (value << 7) | (bytes[7] & 0x7f);
  let morphDuration = Math.trunc(value / 367);
  if (morphDuration === 0) morphDuration = 20;
  return { kind: 'expression', type, expression: bytes[3] - 1, value, morphDuration };
}

/** ID3v1 (a standard trailer: 'TAG', 30+30+30+4+30 Latin-1 bytes, genre). */
export function parseId3v1(b: Uint8Array, o: number): Id3v1 {
  const str = (s: number, n: number) => {
    let r = '';
    for (let i = 0; i < n; i++) {
      const c = b[o + s + i];
      if (c === 0) break;
      r += String.fromCharCode(c);
    }
    return r.replace(/\s+$/, '');
  };
  const tag: Id3v1 = { title: str(3, 30), artist: str(33, 30), album: str(63, 30), year: str(93, 4), comment: str(97, 30), genre: b[o + 127] };
  if (b[o + 125] === 0 && b[o + 126] !== 0) {
    tag.comment = str(97, 28);
    tag.track = b[o + 126];
  }
  return tag;
}

function classifyTrailer(b: Uint8Array, start: number): Trailer[] {
  const out: Trailer[] = [];
  let p = start;
  if (b.length - p >= 128 && b[p] === 0x54 && b[p + 1] === 0x41 && b[p + 2] === 0x47) {
    out.push({ kind: 'id3v1', start: p, end: p + 128, tag: parseId3v1(b, p) });
    p += 128;
  }
  if (p < b.length) out.push({ kind: 'unread', start: p, end: b.length, ...findMirror(b, p, b.length) });
  return out;
}

/**
 * Walks a stream the way mp3_open / mp3_decodeFrame do. Never throws on bad data: it stops where the
 * game would stop and says why.
 */
export function parseStream(b: Uint8Array): StreamParse {
  const size = b.length; // gStreamVoice.streamSize: mp3_readStream clamps every read to it
  const frames: Frame[] = [];
  const cues: Cue[] = [];
  const warnings: string[] = [];
  let pos = 0;
  let first: FrameHeader | null = null;
  let endReason: EndReason = 'end of data';
  let endByte: number | undefined;

  // One call of mp3_syncFrame. Returns the frame, or an end reason.
  const sync = (): Frame | EndReason => {
    const syncStart = pos;
    for (;;) {
      // src: src/game/Audio/Mp3Frame/mp3frame.c:mp3_syncFrame  (the 2-byte sync search)
      let syncLen = 0;
      let mask = 0xff;
      const hdr = [0, 0, 0, 0];
      for (;;) {
        if (pos >= size) return 'end of data';
        const c = b[pos++];
        if (c !== 0xff && c !== 0xf3) {
          endByte = c;
          return 'no sync';
        }
        if ((c & mask) !== mask) {
          mask = 0xff;
          syncLen = 0;
          continue;
        }
        hdr[syncLen++] = c;
        if (mask === 0xf0) break;
        mask = 0xf0;
      }
      const at = pos - 2;
      // the other two header bytes: read(2) returns what is left, and only 0 ends the stream
      if (pos >= size) return 'end of data';
      const got = Math.min(2, size - pos);
      const hb = new Uint8Array(4);
      hb[0] = hdr[0];
      hb[1] = hdr[1];
      hb[2] = b[pos];
      hb[3] = got > 1 ? b[pos + 1] : 0;
      pos += got;
      const h = parseHeader(hb, 0);
      if (h.bitrateIndex === 15 || h.sampleRateIndex === 3) continue; // return mp3_syncFrame(dec, -1)
      // The C compares with the first header since boot: gMp3Decoder is static and mp3_open never
      // clears haveFirstHeader, so the reference is the first frame of the first stream played.
      // Comparing with this stream's frame 0 is equivalent on every ROM: all their frames share
      // id 0, layer 1, protectionBit 1, sampleRateIndex 0, mode 3 and original 0.
      if (!first) first = h;
      else if (
        h.id !== first.id || h.layer !== first.layer || h.protectionBit !== first.protectionBit ||
        h.sampleRateIndex !== first.sampleRateIndex || h.mode !== first.mode || h.original !== first.original
      ) {
        continue; // a header that differs from the reference: sync again
      }
      let headerLen = 4;
      if (h.protectionBit === 0) {
        if (pos >= size) return 'end of data';
        pos += Math.min(2, size - pos);
        headerLen = 6;
      }
      if (h.layer === 2 || h.layer === 3) return 'unsupported layer';
      if (h.layer === 0) return 'reserved layer';
      // src: src/game/Audio/Mp3Decoder/mp3decoder.c:mp3_readSideInfo
      const sideInfoLen = h.id ? (h.mode === 3 ? 17 : 32) : h.mode === 3 ? 9 : 17;
      if (size - pos < sideInfoLen) return 'short side info';
      const side = parseSideInfo(b, pos, h);
      pos += sideInfoLen;
      const bitrate = BITRATES[h.id][h.bitrateIndex];
      const sampleRate = SAMPLE_RATES[h.id][h.sampleRateIndex];
      if (!bitrate) return 'free format';
      const frameSize = Math.trunc((bitrate * (h.id ? 144 : 72)) / sampleRate);
      const mainDataSize = frameSize + h.paddingBit - (headerLen + sideInfoLen);
      return { offset: at, end: 0, header: h, headerLen, sideInfoLen, bitrate, sampleRate, frameSize, mainDataSize, side, skipped: at - syncStart, truncated: false };
    }
  };

  // src: src/game/Audio/Mp3Frame/mp3frame.c:mp3_open  (syncs frame 0 at 0, then decodes from 0 again)
  let streamEnd = 0;
  for (;;) {
    streamEnd = pos;
    const f = sync();
    if (typeof f === 'string') {
      endReason = f;
      break;
    }
    // src: src/game/Audio/Mp3Frame/mp3frame.c:mp3_appendReservoir  (read clamps; the rest is zero-filled)
    const want = Math.max(0, f.mainDataSize);
    const got = Math.min(want, size - pos);
    f.truncated = got < want;
    pos += got;
    f.end = pos;
    const index = frames.length;
    frames.push(f);
    // mp3_decodeLayer3 returns 0 for the first frame (mp3_appendReservoir returns offset 0), and
    // mp3_decodeFrame then skips the cue read: frame 0 never carries a cue.
    if (f.header.copyright && index > 0) {
      // src: src/game/Audio/Mp3Frame/mp3frame.c:mp3_decodeFrame  (do { read 1 } while (tag[i++]))
      const start = pos;
      const bytes: number[] = [];
      while (pos < size) {
        const c = b[pos++];
        if (c === 0) break;
        bytes.push(c);
      }
      if (pos - start > 0x100) warnings.push(`cue after frame ${index} is ${pos - start} bytes; the game's buffer holds 0x100`);
      const sample = index * SAMPLES_PER_FRAME;
      cues.push({ frame: index, start, end: pos, bytes, ...decodeCue(bytes), sample, time: sample / f.sampleRate });
    }
  }
  const h0 = first as FrameHeader | null;
  const sampleRate = h0 ? SAMPLE_RATES[h0.id][h0.sampleRateIndex] : 22050;
  if (frames.some((f) => f.truncated)) warnings.push('the last frame runs past the end of the data (the game zero-fills it)');
  return { frames, cues, streamEnd, endReason, endByte, trailer: classifyTrailer(b, streamEnd), sampleRate, first: h0, warnings };
}

/**
 * The frames alone, back to back: a standard MPEG audio stream any player decodes. The cue strings
 * and the trailer are left out. With `clearCopyright` (the default) each frame's copyright bit,
 * which in Rare's streams means "a cue string follows", is cleared, so the output also means the
 * same thing to the game's own parser.
 */
export function cleanMp3(b: Uint8Array, frames: readonly Pick<Frame, 'offset' | 'end'>[], clearCopyright = true): Uint8Array {
  let n = 0;
  for (const f of frames) n += f.end - f.offset;
  const out = new Uint8Array(n);
  let o = 0;
  for (const f of frames) {
    out.set(b.subarray(f.offset, f.end), o);
    if (clearCopyright) out[o + 3] &= ~0x08;
    o += f.end - f.offset;
  }
  return out;
}

/** Ranges the stream's structure accounts for (frames incl. any skipped sync bytes, cues, ID3v1). */
export function streamRanges(p: StreamParse): { covered: Range[]; padding: Range[] } {
  const covered: Range[] = [];
  for (const f of p.frames) covered.push({ start: f.offset - f.skipped, end: f.end });
  for (const c of p.cues) covered.push({ start: c.start, end: c.end });
  const padding: Range[] = [];
  for (const t of p.trailer) (t.kind === 'id3v1' ? covered : padding).push({ start: t.start, end: t.end });
  return { covered, padding };
}
