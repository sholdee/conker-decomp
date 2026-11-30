// The sound bank: the ALBankFile (bank 0x17 entry 0) and the bank data it points into (entry 1).
//
// Rare's loader keeps most of the bank in ROM and fetches it on demand:
//  - Entry 0 (rzip) is the ALBankFile. alBnkfNew relocates bankArray[] and, in each bank, the
//    percussion and instrument 0 by the file's own address. Instrument 0 holds the sound effects.
//  - Every other instArray[] slot, every sound slot of instrument 0 and soundArray[0] of the
//    percussion holds a "ROM reference" into entry 1 (bit 0 set). audio_fetchBank DMAs the blob it
//    names on first use. An instrument blob (mode 1) holds the ALInstrument, its sounds and their
//    envelopes, key maps, wave tables, ADPCM books and loops, at offsets from the blob. A sound blob
//    (mode 0) holds one ALSound and its parts, at offsets from the sound.
//  - Every wave table's `base` is an offset into entry 2, the wave ROM.
// Everything here is big-endian and structured-clone-able.

import { hex, mergeRanges, s16, s32, u16, u32, u8, s8, type Range } from '../../core/bytes.ts';

export const AL_BANK_VERSION = 0x4231; // 'B1'  src: include/2.0L/PR/libaudio.h:AL_BANK_VERSION
export const AL_ADPCM_WAVE = 0; // src: include/2.0L/PR/libaudio.h (enum AL_ADPCM_WAVE, AL_RAW16_WAVE)
export const AL_RAW16_WAVE = 1;
const ADPCMFBYTES = 9; // src: src/init/Audio/AdpcmLoad/adpcmload.c:ADPCMFBYTES

export interface Envelope {
  /** Microseconds. decayTime -1 means the decay never ends (a looping/sustained sound). */
  attackTime: number;
  decayTime: number;
  releaseTime: number;
  attackVolume: number;
  decayVolume: number;
}

export interface KeyMap {
  velocityMin: number;
  velocityMax: number;
  keyMin: number;
  keyMax: number;
  keyBase: number;
  /** Cents. */
  detune: number;
}

export interface AdpcmBook {
  order: number;
  npredictors: number;
  /** book[pred][order][8], flattened (s16). */
  coefs: number[];
}

export interface WaveLoop {
  /** Sample positions; `end` is exclusive (adpcmload.c: playback jumps back on reaching it). */
  start: number;
  end: number;
  /** 0xFFFFFFFF (-1) loops forever. */
  count: number;
  /** ADPCM_STATE: the 16 decoded samples of the frame holding `start` (ADPCM loops only). */
  state?: number[];
}

export interface Wave {
  /** Offset of the sample data in the wave ROM (entry 2). */
  base: number;
  /** Stored length in bytes. */
  len: number;
  type: number;
  /** Bytes the decoder reads: ADPCM truncates `len` to whole 9-byte frames. */
  used: number;
  /** Number of PCM samples. */
  samples: number;
  loop?: WaveLoop;
  book?: AdpcmBook;
  /**
   * WaveTable.unk14, when not 0: the offset (from the blob) of a list the bank tool wrote. The game
   * never reads it: _bnkfPatchWaveTable sets unk14 to 0 while relocating. The list is 6-byte
   * entries {u16 sample, u16 (always 0x4200 in US), u16 (1 then 0, alternating)} ended by a u16
   * 0xFFFF; the entries pair up into sample ranges. Its meaning is an open question.
   */
  ext?: { at: number; entries: { sample: number; word: number; flag: number }[] };
}

export interface Sound {
  /** Offset of the ALSound in entry 1. */
  at: number;
  envelope: Envelope;
  keyMap: KeyMap;
  wave: Wave;
  samplePan: number;
  sampleVolume: number;
  flags: number;
}

export interface Instrument {
  index: number;
  /** 'file': stored in entry 0 (instrument 0 / percussion); 'data': a blob in entry 1. */
  where: 'file' | 'data';
  /** Offset of the ALInstrument (entry 0 or entry 1, see `where`). */
  at: number;
  /** Entry-1 blob for `where === 'data'`: the DMA size the ROM reference asks for (multiple of 128). */
  dmaSize?: number;
  /** Bytes of entry 1 the blob's structures actually span (from `at`). */
  extent?: number;
  volume: number;
  pan: number;
  priority: number;
  flags: number;
  tremType: number;
  tremRate: number;
  tremDepth: number;
  tremDelay: number;
  vibType: number;
  vibRate: number;
  vibDepth: number;
  vibDelay: number;
  bendRange: number;
  sounds: (Sound | null)[];
  /** For instrument 0 and the percussion: each sound's own entry-1 blob (mode 0 references). */
  soundBlobs?: ({ offset: number; size: number } | null)[];
}

export interface Bank {
  /** Offset of the ALBank in entry 0. */
  at: number;
  instCount: number;
  flags: number;
  sampleRate: number;
  percussion: Instrument | null;
  /** instArray[]; null for an empty slot or one that failed to parse (see warnings). */
  instruments: (Instrument | null)[];
}

export interface BankFile {
  revision: number;
  banks: (Bank | null)[];
  /** Ranges of entry 0 / entry 1 the structures cover, and verified zero fill. */
  covered0: Range[];
  padding0: Range[];
  covered1: Range[];
  padding1: Range[];
  /** Every wave table range in the wave ROM, with the sounds using it. */
  waves: { range: Range; users: string[] }[];
  warnings: string[];
}

/**
 * Decodes a ROM reference (an instArray[]/soundArray[] slot with bit 0 set). `mode` 1 is an
 * instrument, 0 a sound. The offset is relative to entry 1: alBnkfNew adds
 * `(bankAddress & ~7) << 5`, and audio_fetchBank DMAs from `(value >> 5) & ~7`.
 */
// src: src/libultra/audio/bnkf.c:_bnkfPatchBank (and audio_patchPercussionSound, audio_patchInstSounds)
// src: src/init/Audio/AudioMgr/audiomgr.c:audio_fetchBank
export function romRef(value: number, mode: 0 | 1): { offset: number; size: number } | null {
  if (!(value & 1)) return null;
  const offset = ((value >>> 5) & ~7) >>> 0;
  const size = mode === 0 ? (value & 0xff) + 1 : (value & 0xff & ~1) << 6;
  return { offset, size };
}

class Claims {
  ranges: Range[] = [];
  /** Identified structures the game never reads (see Wave.ext). */
  dead: Range[] = [];
  add(start: number, len: number) {
    this.ranges.push({ start, end: start + len });
  }
}

function need(b: Uint8Array, o: number, len: number, what: string) {
  if (o < 0 || o + len > b.length || !Number.isInteger(o)) throw new Error(`${what} at 0x${hex(o)} is outside its data (0x${hex(b.length)} bytes)`);
}

// src: include/2.0L/PR/libaudio.h:ALEnvelope
function readEnvelope(b: Uint8Array, o: number, c: Claims): Envelope {
  need(b, o, 0x10, 'envelope');
  c.add(o, 0x10); // 3 x s32, 2 x u8, 2 bytes of struct padding (s32 alignment)
  return {
    attackTime: s32(b, o),
    decayTime: s32(b, o + 4),
    releaseTime: s32(b, o + 8),
    attackVolume: u8(b, o + 12),
    decayVolume: u8(b, o + 13),
  };
}

// src: include/2.0L/PR/libaudio.h:ALKeyMap
function readKeyMap(b: Uint8Array, o: number, c: Claims): KeyMap {
  need(b, o, 6, 'key map');
  c.add(o, 6);
  return { velocityMin: u8(b, o), velocityMax: u8(b, o + 1), keyMin: u8(b, o + 2), keyMax: u8(b, o + 3), keyBase: u8(b, o + 4), detune: s8(b, o + 5) };
}

/**
 * A wave table and its book and loop. Offsets inside the blob are relative to `rel`; the wave data
 * offset `base` is relative to the wave ROM.
 */
// src: include/2.0L/PR/n_libaudio.h:WaveTable
// src: src/libultra/audio/bnkf.c:_bnkfPatchWaveTable
function readWave(b: Uint8Array, rel: number, o: number, c: Claims): Wave {
  need(b, o, 0x18, 'wave table');
  c.add(o, 0x18);
  const base = u32(b, o);
  const len = s32(b, o + 4);
  const type = u8(b, o + 8);
  const loopOff = u32(b, o + 0xc);
  const bookOff = u32(b, o + 0x10);
  const extOff = u32(b, o + 0x14);
  const w: Wave = { base, len, type, used: 0, samples: 0 };
  if (type === AL_ADPCM_WAVE) {
    if (extOff) {
      // src: src/libultra/audio/bnkf.c:_bnkfPatchWaveTable (wave->unk14 = 0: never read, padding)
      const xo = rel + extOff;
      const entries: { sample: number; word: number; flag: number }[] = [];
      let p = xo;
      for (;;) {
        need(b, p, 2, 'wave extension');
        if (u16(b, p) === 0xffff) break;
        need(b, p, 6, 'wave extension');
        if (entries.length >= 256) throw new Error(`wave extension at 0x${hex(xo)} has no end`);
        entries.push({ sample: u16(b, p), word: u16(b, p + 2), flag: u16(b, p + 4) });
        p += 6;
      }
      c.dead.push({ start: xo, end: p + 2 });
      w.ext = { at: xo, entries };
    }
    // src: src/init/Audio/AdpcmLoad/adpcmload.c:audio_setDecoderParam (len = len / 9 * 9)
    w.used = Math.floor(len / ADPCMFBYTES) * ADPCMFBYTES;
    w.samples = (w.used / ADPCMFBYTES) * 16;
    // src: include/2.0L/PR/libaudio.h:ALADPCMBook
    const bo = rel + bookOff;
    need(b, bo, 8, 'ADPCM book');
    const order = s32(b, bo);
    const npredictors = s32(b, bo + 4);
    if (order < 1 || order > 8 || npredictors < 1 || npredictors > 16) throw new Error(`ADPCM book at 0x${hex(bo)}: order ${order}, ${npredictors} predictors`);
    const n = order * npredictors * 8;
    need(b, bo + 8, n * 2, 'ADPCM book');
    c.add(bo, 8 + n * 2);
    const coefs = new Array<number>(n);
    for (let i = 0; i < n; i++) coefs[i] = s16(b, bo + 8 + i * 2);
    w.book = { order, npredictors, coefs };
    if (loopOff) {
      // src: include/2.0L/PR/libaudio.h:ALADPCMloop (ADPCM_STATE is s16[16])
      const lo = rel + loopOff;
      need(b, lo, 0x2c, 'ADPCM loop');
      c.add(lo, 0x2c);
      const state = new Array<number>(16);
      for (let i = 0; i < 16; i++) state[i] = s16(b, lo + 12 + i * 2);
      w.loop = { start: u32(b, lo), end: u32(b, lo + 4), count: u32(b, lo + 8), state };
    }
  } else if (type === AL_RAW16_WAVE) {
    w.used = len & ~1;
    w.samples = w.used >> 1;
    if (loopOff) {
      // src: include/2.0L/PR/libaudio.h:ALRawLoop
      const lo = rel + loopOff;
      need(b, lo, 0x0c, 'raw loop');
      c.add(lo, 0x0c);
      w.loop = { start: u32(b, lo), end: u32(b, lo + 4), count: u32(b, lo + 8) };
    }
  } else {
    throw new Error(`wave table at 0x${hex(o)}: unknown type ${type}`);
  }
  return w;
}

/**
 * An ALSound and its parts, at offsets from `rel` (the sound itself for a mode-0 blob, the
 * instrument for an instrument blob).
 */
// src: include/2.0L/PR/libaudio.h:ALSound
// src: src/libultra/audio/bnkf.c:_bnkfPatchSound
// src: src/libultra/audio/n_seqplayer.c:audio_loadChannelProgram (instrument sounds: rel = instrument)
// src: src/libultra/audio/n_sndplayer.c:_n_handleEvent (sound effects: rel = the sound)
function readSound(b: Uint8Array, rel: number, o: number, c: Claims): Sound {
  need(b, o, 0x10, 'sound');
  c.add(o, 0x10); // 3 pointers, samplePan, sampleVolume, flags, 1 byte of struct padding
  return {
    at: o,
    envelope: readEnvelope(b, rel + u32(b, o), c),
    keyMap: readKeyMap(b, rel + u32(b, o + 4), c),
    wave: readWave(b, rel, rel + u32(b, o + 8), c),
    samplePan: u8(b, o + 12),
    sampleVolume: u8(b, o + 13),
    flags: u8(b, o + 14),
  };
}

// src: include/2.0L/PR/libaudio.h:ALInstrument
function readInstHeader(b: Uint8Array, o: number, index: number, where: 'file' | 'data', c: Claims): Instrument {
  need(b, o, 0x10, 'instrument');
  const soundCount = s16(b, o + 14);
  if (soundCount < 0 || soundCount > 4096) throw new Error(`instrument ${index}: soundCount ${soundCount}`);
  need(b, o + 0x10, soundCount * 4, 'instrument sound array');
  c.add(o, 0x10 + soundCount * 4);
  return {
    index,
    where,
    at: o,
    volume: u8(b, o),
    pan: u8(b, o + 1),
    priority: u8(b, o + 2),
    flags: u8(b, o + 3),
    tremType: u8(b, o + 4),
    tremRate: u8(b, o + 5),
    tremDepth: u8(b, o + 6),
    tremDelay: u8(b, o + 7),
    vibType: u8(b, o + 8),
    vibRate: u8(b, o + 9),
    vibDepth: u8(b, o + 10),
    vibDelay: u8(b, o + 11),
    bendRange: s16(b, o + 12),
    sounds: new Array(soundCount).fill(null),
  };
}

/** Parses entry 0 (the ALBankFile) and every blob of entry 1 it references. */
// src: src/init/Audio/SeqPlayer/seqplayer.c:audio_init (entries 0, 1, 2 of bank 0x17)
// src: src/libultra/audio/bnkf.c:alBnkfNew
export function parseBankFile(e0: Uint8Array, e1: Uint8Array): BankFile {
  const c0 = new Claims();
  const c1 = new Claims();
  const warnings: string[] = [];
  const waveUsers = new Map<string, { range: Range; users: string[] }>();
  const useWave = (w: Wave, who: string) => {
    const key = `${w.base}:${w.used}`;
    const e = waveUsers.get(key) ?? waveUsers.set(key, { range: { start: w.base, end: w.base + w.used }, users: [] }).get(key)!;
    e.users.push(who);
  };

  need(e0, 0, 4, 'bank file header');
  const revision = u16(e0, 0);
  // src: src/libultra/audio/bnkf.c:alBnkfNew (ALFailIf(file->revision != AL_BANK_VERSION))
  if (revision !== AL_BANK_VERSION) throw new Error(`bank file revision 0x${hex(revision, 4)} is not 'B1'`);
  const bankCount = s16(e0, 2);
  need(e0, 4, bankCount * 4, 'bank array');
  c0.add(0, 4 + bankCount * 4);

  /** A sound referenced by a mode-0 ROM reference: its own blob in entry 1. */
  const sfxSound = (slot: number, who: string): { sound: Sound | null; blob: { offset: number; size: number } | null } => {
    const r = romRef(slot, 0);
    if (!r) {
      if (slot) warnings.push(`${who}: slot 0x${hex(slot, 8)} is not a ROM reference`);
      return { sound: null, blob: null };
    }
    try {
      const local = new Claims();
      const s = readSound(e1, r.offset, r.offset, local);
      for (const x of local.ranges) {
        if (x.start < r.offset || x.end > r.offset + r.size) throw new Error(`structure 0x${hex(x.start)}-0x${hex(x.end)} lies outside its blob 0x${hex(r.offset)}+0x${hex(r.size)}`);
      }
      for (const x of local.dead) {
        if (x.start < r.offset || x.end > r.offset + r.size) throw new Error(`wave extension 0x${hex(x.start)} lies outside its blob`);
      }
      c1.ranges.push(...local.ranges);
      c1.dead.push(...local.dead);
      useWave(s.wave, who);
      return { sound: s, blob: r };
    } catch (e) {
      warnings.push(`${who}: ${(e as Error).message}`);
      return { sound: null, blob: r };
    }
  };

  const banks: (Bank | null)[] = [];
  for (let bi = 0; bi < bankCount; bi++) {
    const bo = u32(e0, 4 + bi * 4);
    if (!bo) {
      banks.push(null);
      continue;
    }
    try {
      // src: include/2.0L/PR/libaudio.h:ALBank
      need(e0, bo, 12, 'bank');
      const instCount = s16(e0, bo);
      need(e0, bo + 12, instCount * 4, 'instrument array');
      c0.add(bo, 12 + instCount * 4);
      const bank: Bank = { at: bo, instCount, flags: u8(e0, bo + 2), sampleRate: s32(e0, bo + 4), percussion: null, instruments: [] };

      // The percussion: in the file; only soundArray[0] is a ROM reference.
      // src: src/libultra/audio/bnkf.c:audio_patchPercussionSound
      const perc = u32(e0, bo + 8);
      if (perc) {
        try {
          const inst = readInstHeader(e0, perc, -1, 'file', c0);
          inst.soundBlobs = inst.sounds.map(() => null);
          if (inst.sounds.length) {
            const { sound, blob } = sfxSound(u32(e0, perc + 0x10), `bank ${bi} percussion sound 0`);
            inst.sounds[0] = sound;
            inst.soundBlobs[0] = blob;
          }
          bank.percussion = inst;
        } catch (e) {
          warnings.push(`bank ${bi} percussion: ${(e as Error).message}`);
        }
      }

      for (let i = 0; i < instCount; i++) {
        const slot = u32(e0, bo + 12 + i * 4);
        if (!slot) {
          bank.instruments.push(null);
          continue;
        }
        try {
          if (i === 0) {
            // Instrument 0 lives in the file; each sound slot is a mode-0 ROM reference.
            // src: src/libultra/audio/bnkf.c:audio_patchInstSounds
            const inst = readInstHeader(e0, slot, 0, 'file', c0);
            inst.soundBlobs = [];
            for (let k = 0; k < inst.sounds.length; k++) {
              const { sound, blob } = sfxSound(u32(e0, slot + 0x10 + k * 4), `sound ${k}`);
              inst.sounds[k] = sound;
              inst.soundBlobs.push(blob);
            }
            bank.instruments.push(inst);
          } else {
            // A mode-1 ROM reference: the instrument blob in entry 1, with offsets from the blob.
            // src: src/init/Audio/AudioMgr/audiomgr.c:audio_updateBanks (soundArray[] += buffer)
            // src: src/libultra/audio/n_seqplayer.c:audio_loadChannelProgram
            const r = romRef(slot, 1);
            if (!r) throw new Error(`slot 0x${hex(slot, 8)} is not a ROM reference`);
            const local = new Claims();
            const inst = readInstHeader(e1, r.offset, i, 'data', local);
            inst.dmaSize = r.size;
            for (let k = 0; k < inst.sounds.length; k++) {
              try {
                const so = r.offset + u32(e1, r.offset + 0x10 + k * 4);
                const s = readSound(e1, r.offset, so, local);
                inst.sounds[k] = s;
                useWave(s.wave, `instrument ${i} sound ${k}`);
              } catch (e) {
                warnings.push(`instrument ${i} sound ${k}: ${(e as Error).message}`);
              }
            }
            const end = Math.max(...local.ranges.map((x) => x.end), ...local.dead.map((x) => x.end));
            inst.extent = end - r.offset;
            if (end > r.offset + r.size) warnings.push(`instrument ${i}: structures end 0x${hex(end - r.offset)} past its DMA size 0x${hex(r.size)}`);
            c1.ranges.push(...local.ranges);
            c1.dead.push(...local.dead);
            bank.instruments.push(inst);
          }
        } catch (e) {
          warnings.push(`instrument ${i}: ${(e as Error).message}`);
          bank.instruments.push(null);
        }
      }
      banks.push(bank);
    } catch (e) {
      warnings.push(`bank ${bi}: ${(e as Error).message}`);
      banks.push(null);
    }
  }

  const covered0 = mergeRanges(c0.ranges);
  const covered1 = mergeRanges(c1.ranges);
  const dead1 = mergeRanges(c1.dead);
  return {
    revision,
    banks,
    covered0,
    padding0: zeroGaps(e0, covered0, 16),
    covered1,
    padding1: mergeRanges([...dead1, ...zeroGaps(e1, mergeRanges([...covered1, ...dead1]), 16)]),
    waves: [...waveUsers.values()].sort((a, b) => a.range.start - b.range.start),
    warnings,
  };
}

/**
 * The gaps between covered ranges (and after the last one) that are all zero and shorter than
 * `align`: the alignment padding the bank tool left between structures. Longer or non-zero gaps
 * stay uncovered.
 */
export function zeroGaps(b: Uint8Array, covered: Range[], align: number): Range[] {
  const out: Range[] = [];
  let at = 0;
  const check = (s: number, e: number) => {
    if (e <= s || e - s >= align) return;
    for (let i = s; i < e; i++) if (b[i] !== 0) return;
    out.push({ start: s, end: e });
  };
  for (const r of covered) {
    check(at, r.start);
    at = Math.max(at, r.end);
  }
  check(at, b.length);
  return out;
}
