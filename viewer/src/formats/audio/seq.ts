// The sequence file (bank 0x17 entry 3, "S1") and the compact MIDI sequences it holds (n_audio's
// ALCSeq format, with Rare's changes). The track reader below follows the game's reader exactly,
// with loops not taken (the way audio_findLoopMarkers scans a sequence), and records which bytes it
// reads.

import { hex, mergeRanges, s16, s32, u32, type Range } from '../../core/bytes.ts';

export const AL_SEQBANK_VERSION = 0x5331; // 'S1'  src: include/2.0L/PR/libaudio.h:AL_SEQBANK_VERSION
const AL_CMIDI_BLOCK_CODE = 0xfe; // src: include/2.0L/PR/libaudio.h
const AL_CMIDI_LOOPSTART_CODE = 0x2e;
const AL_CMIDI_LOOPEND_CODE = 0x2d;
const AL_MIDI_META_TEMPO = 0x51;
const AL_MIDI_META_EOT = 0x2f;
/** The sequence player's microseconds per tick before the first tempo event. */
export const INITIAL_USPT = 488; // src: src/libultra/audio/n_csplayer.c:n_alCSPNew (seqp->uspt = 488)

export interface SeqEntry {
  index: number;
  /** Offset of the sequence in entry 3 (alSeqFileNew adds the file's ROM address). */
  offset: number;
  len: number;
}

export interface SeqFile {
  revision: number;
  entries: SeqEntry[];
}

/** One event of a track, in the track's own time (ticks from the sequence start). */
export type SeqEvent =
  | { tick: number; at: number; kind: 'note'; key: number; vel: number; dur: number }
  | { tick: number; at: number; kind: 'midi'; status: number; b1: number; b2: number }
  | { tick: number; at: number; kind: 'tempo'; usPerQuarter: number }
  | { tick: number; at: number; kind: 'loopStart'; num: number; b2: number }
  | { tick: number; at: number; kind: 'loopEnd'; loopCount: number; curCount: number; back: number; target: number }
  | { tick: number; at: number; kind: 'end' };

export interface SeqTrack {
  track: number;
  /** Offset of the track data in the sequence (ALCMidiHdr.trackOffset). */
  offset: number;
  events: SeqEvent[];
  /** Tick of the track's end-of-track event. */
  endTick: number;
  /** Number of 0xFE back-references (block copies) the reader followed. */
  backrefs: number;
}

export interface Sequence {
  division: number;
  tracks: SeqTrack[];
  /** Last tick of the sequence (the latest end-of-track). */
  length: number;
  /** Bytes of the sequence the reader reads (header and track data). */
  covered: Range[];
  warnings: string[];
}

/** Parses the ALSeqFile header. */
// src: src/init/Audio/SeqPlayer/seqplayer.c:audio_init (seqCount * sizeof(ALSeqData) + 4 bytes)
// src: src/libultra/audio/bnkf.c:alSeqFileNew
export function parseSeqFile(b: Uint8Array): SeqFile {
  if (b.length < 4) throw new Error('sequence file is too short');
  const revision = (b[0] << 8) | b[1];
  if (revision !== AL_SEQBANK_VERSION) throw new Error(`sequence file revision 0x${hex(revision, 4)} is not 'S1'`);
  const count = s16(b, 2);
  if (count < 0 || 4 + count * 8 > b.length) throw new Error(`sequence count ${count} does not fit`);
  const entries: SeqEntry[] = [];
  for (let i = 0; i < count; i++) entries.push({ index: i, offset: u32(b, 4 + i * 8), len: s32(b, 8 + i * 8) });
  return { revision, entries };
}

/** The per-track part of ALCSeq, and a record of the bytes read. */
class TrackReader {
  loc: number;
  buPtr = 0;
  buLen = 0;
  lastStatus = 0;
  backrefs = 0;
  private b: Uint8Array;
  private read: Uint8Array;
  private track: number;
  constructor(b: Uint8Array, start: number, read: Uint8Array, track: number) {
    this.b = b;
    this.read = read;
    this.track = track;
    this.loc = start;
  }
  private raw(): number {
    if (this.loc >= this.b.length) throw new Error(`track ${this.track} reads past the end of the sequence`);
    this.read[this.loc] = 1;
    return this.b[this.loc++];
  }
  // src: src/libultra/audio/n_csq.c:__getTrackByte
  byte(): number {
    if (this.buLen) {
      if (this.buPtr < 0 || this.buPtr >= this.b.length) throw new Error(`track ${this.track}: back-reference outside the sequence`);
      const v = this.b[this.buPtr++];
      this.buLen--;
      return v;
    }
    let v = this.raw();
    if (v === AL_CMIDI_BLOCK_CODE) {
      const next = this.raw();
      if (next !== AL_CMIDI_BLOCK_CODE) {
        // FE hi lo len: copy `len` bytes from (offset of FE) - (hi << 8 | lo).
        const lo = this.raw();
        const len = this.raw();
        const backup = (next << 8) | lo;
        this.buPtr = this.loc - (backup + 4);
        this.buLen = len;
        this.backrefs++;
        if (!len) throw new Error(`track ${this.track}: zero-length back-reference at 0x${hex(this.loc - 4)}`);
        if (this.buPtr < 0) throw new Error(`track ${this.track}: back-reference before the sequence start`);
        v = this.b[this.buPtr++];
        this.buLen--;
      }
      // FE FE is a literal FE.
    }
    return v;
  }
  // src: src/libultra/audio/n_csq.c:__readVarLen
  varLen(): number {
    let value = this.byte();
    if (value & 0x80) {
      value &= 0x7f;
      let c: number;
      let n = 0;
      do {
        c = this.byte();
        value = value * 128 + (c & 0x7f);
        if (++n > 4) throw new Error(`track ${this.track}: variable-length number longer than 5 bytes`);
      } while (c & 0x80);
    }
    return value >>> 0;
  }
  /** Bytes the loop-end event reads straight from curLoc (not through __getTrackByte). */
  rawAt(i: number): number {
    const o = this.loc + i;
    if (o >= this.b.length) throw new Error(`track ${this.track} reads past the end of the sequence`);
    this.read[o] = 1;
    return this.b[o];
  }
}

/**
 * Parses one sequence (an ALCMidiHdr and its tracks). Loop ends are not taken. `b` is the
 * sequence's bytes (ALSeqData.offset .. + len).
 */
// src: src/libultra/audio/n_csq.c:n_alCSeqNew, n_alCSeqNextEvent, __n_alCSeqGetTrackEvent
// src: src/libultra/audio/n_csq.c:audio_findLoopMarkers (scans with loops off: arg3 = 0)
export function parseSequence(b: Uint8Array): Sequence {
  if (b.length < 0x44) throw new Error(`sequence is ${b.length} bytes, shorter than its 0x44-byte header`);
  const warnings: string[] = [];
  const read = new Uint8Array(b.length);
  read.fill(1, 0, 0x44);
  // src: include/2.0L/PR/libaudio.h:ALCMidiHdr
  const division = u32(b, 0x40);
  const tracks: SeqTrack[] = [];
  for (let t = 0; t < 16; t++) {
    const offset = u32(b, t * 4);
    if (!offset) continue;
    const tr: SeqTrack = { track: t, offset, events: [], endTick: 0, backrefs: 0 };
    tracks.push(tr);
    if (offset >= b.length) {
      warnings.push(`track ${t}: offset 0x${hex(offset)} is outside the sequence`);
      continue;
    }
    const r = new TrackReader(b, offset, read, t);
    try {
      let tick = r.varLen();
      for (let guard = 0; ; guard++) {
        if (guard > 1_000_000) throw new Error(`track ${t}: no end-of-track event`);
        const at = r.loc;
        const status = r.byte();
        if (status === 0xff) {
          const c = r.byte();
          if (c === AL_MIDI_META_TEMPO) {
            const v = (r.byte() << 16) | (r.byte() << 8) | r.byte();
            tr.events.push({ tick, at, kind: 'tempo', usPerQuarter: v });
            r.lastStatus = 0;
          } else if (c === AL_MIDI_META_EOT) {
            tr.events.push({ tick, at, kind: 'end' });
            tr.endTick = tick;
            break;
          } else if (c === AL_CMIDI_LOOPSTART_CODE) {
            // Rare: two bytes; audio_findLoopMarkers takes the first (duration >> 8) as the loop number.
            const num = r.byte();
            const b2 = r.byte();
            tr.events.push({ tick, at, kind: 'loopStart', num, b2 });
            r.lastStatus = 0;
          } else if (c === AL_CMIDI_LOOPEND_CODE) {
            // {loop count, current count, u32 offset back from the end of the event}, read raw.
            const loopCount = r.rawAt(0);
            const curCount = r.rawAt(1);
            const back = ((r.rawAt(2) << 24) | (r.rawAt(3) << 16) | (r.rawAt(4) << 8) | r.rawAt(5)) >>> 0;
            r.loc += 6;
            tr.events.push({ tick, at, kind: 'loopEnd', loopCount, curCount, back, target: r.loc - back });
            r.lastStatus = 0;
          } else {
            throw new Error(`track ${t}: unknown meta event FF ${hex(c, 2)} at 0x${hex(at)}`);
          }
        } else {
          let st: number;
          let b1: number;
          if (status & 0x80) {
            st = (status & 0xf0) | t; // the channel is the track number
            b1 = r.byte();
            r.lastStatus = st;
          } else {
            st = r.lastStatus;
            b1 = status;
            if (!st) warnings.push(`track ${t}: running status with no status at 0x${hex(at)}`);
          }
          const type = st & 0xf0;
          if (type === 0xf0) warnings.push(`track ${t}: system status ${hex(st, 2)} at 0x${hex(at)}`);
          if (type !== 0xc0 && type !== 0xd0) {
            const b2 = r.byte();
            if (type === 0x90) {
              const dur = r.varLen();
              tr.events.push({ tick, at, kind: 'note', key: b1, vel: b2, dur });
            } else {
              tr.events.push({ tick, at, kind: 'midi', status: st, b1, b2 });
            }
          } else {
            tr.events.push({ tick, at, kind: 'midi', status: st, b1, b2: 0 });
          }
        }
        tick += r.varLen();
      }
    } catch (e) {
      warnings.push((e as Error).message);
    }
    tr.backrefs = r.backrefs;
  }
  // Check that each loop end jumps back to the end of a loop start of its track.
  // A loop end after an endless one (current count 0xFF: always taken) is never reached; US has
  // such dead loop ends with an offset of 0x00FFFFFF.
  for (const tr of tracks) {
    let endless = false;
    for (const e of tr.events) {
      if (e.kind !== 'loopEnd') continue;
      if (loopNumberOf(tr, e.target) === undefined && !endless) {
        warnings.push(`track ${tr.track}: loop end at 0x${hex(e.at)} jumps to 0x${hex(e.target)}, not just after a loop start`);
      }
      if (e.curCount === 0xff) endless = true;
    }
  }
  const covered: Range[] = [];
  for (let i = 0; i < read.length; ) {
    if (!read[i]) {
      i++;
      continue;
    }
    let j = i;
    while (j < read.length && read[j]) j++;
    covered.push({ start: i, end: j });
    i = j;
  }
  return { division, tracks, length: Math.max(0, ...tracks.map((t) => t.endTick)), covered: mergeRanges(covered), warnings };
}

/**
 * The loop number a loop end belongs to: the loop start it jumps back to, if any. The target is
 * the byte after the loop-start event (the delta time of the next event); `at` is where each
 * event's status byte starts, so the target lies after a loop start's `at` and at or before the
 * next event's.
 */
export function loopNumberOf(tr: SeqTrack, target: number): number | undefined {
  for (let i = 0; i < tr.events.length - 1; i++) {
    const e = tr.events[i];
    if (e.kind === 'loopStart' && target > e.at && target <= tr.events[i + 1].at) return e.num;
  }
  return undefined;
}

/** Instrument numbers a sequence's program changes select: bank (controller 0x20) * 128 + program. */
// src: src/libultra/audio/n_csplayer.c:__n_CSPHandleMIDIMsg (AL_MIDI_ProgramChange)
// src: src/init/Audio/SeqCtrl/seqctrl.c:audio_ctrlBank
export function programsOf(seq: Sequence): number[] {
  const used = new Set<number>();
  for (const tr of seq.tracks) {
    let bank = 0; // src: src/libultra/audio/n_seqplayer.c:__n_resetPerfChanState (bank = 0)
    for (const e of tr.events) {
      if (e.kind !== 'midi') continue;
      if ((e.status & 0xf0) === 0xb0 && e.b1 === 0x20) bank = e.b2;
      if ((e.status & 0xf0) === 0xc0) used.add(bank * 128 + e.b1);
    }
  }
  return [...used].sort((a, b) => a - b);
}
