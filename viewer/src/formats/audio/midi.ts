// Standard MIDI File (format 1) export of a parsed compact sequence.
//
// - Division: ALCMidiHdr.division ticks per quarter note.
// - Track 0 is a conductor track: the tempo events of every track, and the loop markers.
//   Before the first tempo event the game's player runs at 488 us per tick
//   (n_csplayer.c:n_alCSPNew), so a tempo of 488 * division us per quarter is written at tick 0
//   when no tempo event is there.
// - Then one MTrk per sequence track; its channel is the track number (the game's reader replaces the
//   channel nibble with the track: n_csq.c:__n_alCSeqGetTrackEvent).
// - A note-on carries its duration in the compact format; it becomes note-on + note-off.
// - Loop starts and ends (FF 2E / FF 2D) become marker events "loopStart" / "loopEnd" and a text
//   event with the N64 details (loop number, count). Controller 0x20 is Rare's bank select for the
//   next program change (program = bank * 128 + number); it is also GM's bank select LSB, so it is
//   kept as is.

import { loopNumberOf, INITIAL_USPT, type Sequence } from './seq.ts';

class Bytes {
  a: number[] = [];
  u8(v: number) {
    this.a.push(v & 0xff);
  }
  u16(v: number) {
    this.a.push((v >> 8) & 0xff, v & 0xff);
  }
  u32(v: number) {
    this.a.push((v >>> 24) & 0xff, (v >>> 16) & 0xff, (v >>> 8) & 0xff, v & 0xff);
  }
  vlq(v: number) {
    const out = [v & 0x7f];
    v = Math.floor(v / 128);
    while (v > 0) {
      out.unshift((v & 0x7f) | 0x80);
      v = Math.floor(v / 128);
    }
    this.a.push(...out);
  }
  str(s: string) {
    for (let i = 0; i < s.length; i++) this.a.push(s.charCodeAt(i) & 0xff);
  }
  /** Appends without spreading (large arrays would overflow the argument stack). */
  all(xs: ArrayLike<number>) {
    for (let i = 0; i < xs.length; i++) this.a.push(xs[i]);
  }
}

interface Ev {
  tick: number;
  /** Sort order within a tick: note-offs first, then everything else in source order. */
  pri: number;
  seq: number;
  bytes: number[];
}

const meta = (type: number, data: number[]): number[] => {
  const b = new Bytes();
  b.u8(0xff);
  b.u8(type);
  b.vlq(data.length);
  b.a.push(...data);
  return b.a;
};
const text = (s: string) => Array.from(s, (c) => c.charCodeAt(0) & 0x7f);

function trackChunk(evs: Ev[], name: string, endTick = 0): number[] {
  evs.sort((x, y) => x.tick - y.tick || x.pri - y.pri || x.seq - y.seq);
  const b = new Bytes();
  b.vlq(0);
  b.all(meta(0x03, text(name)));
  let t = 0;
  for (const e of evs) {
    b.vlq(e.tick - t);
    t = e.tick;
    b.all(e.bytes);
  }
  b.vlq(Math.max(0, endTick - t));
  b.a.push(0xff, 0x2f, 0x00);
  const chunk = new Bytes();
  chunk.str('MTrk');
  chunk.u32(b.a.length);
  chunk.all(b.a);
  return chunk.a;
}

export function sequenceToMidi(seq: Sequence, title: string): Uint8Array {
  const division = Math.min(0x7fff, Math.max(1, seq.division));
  const conductor: Ev[] = [];
  let n = 0;
  const tempos = seq.tracks.flatMap((t) => t.events.filter((e) => e.kind === 'tempo'));
  if (!tempos.some((e) => e.tick === 0)) {
    const us = Math.min(0xffffff, INITIAL_USPT * seq.division);
    conductor.push({ tick: 0, pri: 0, seq: n++, bytes: meta(0x51, [us >> 16, (us >> 8) & 0xff, us & 0xff]) });
  }
  const loopMarks = new Set<string>();
  const tracks: number[][] = [];
  for (const tr of seq.tracks) {
    const ch = tr.track & 0x0f;
    const evs: Ev[] = [];
    for (const e of tr.events) {
      switch (e.kind) {
        case 'note':
          if (e.vel === 0) {
            evs.push({ tick: e.tick, pri: 0, seq: n++, bytes: [0x80 | ch, e.key & 0x7f, 0] });
          } else {
            evs.push({ tick: e.tick, pri: 1, seq: n++, bytes: [0x90 | ch, e.key & 0x7f, e.vel & 0x7f] });
            evs.push({ tick: e.tick + e.dur, pri: 0, seq: n++, bytes: [0x80 | ch, e.key & 0x7f, 0] });
          }
          break;
        case 'midi': {
          const type = e.status & 0xf0;
          if (type < 0x80 || type === 0xf0 || e.b1 > 0x7f || e.b2 > 0x7f) {
            // Not a valid channel message: keep it as a sequencer-specific meta event (0x7D:
            // non-commercial manufacturer id) holding the raw status and data bytes.
            evs.push({ tick: e.tick, pri: 1, seq: n++, bytes: meta(0x7f, [0x7d, e.status, e.b1, e.b2]) });
          } else if (type === 0xc0 || type === 0xd0) {
            evs.push({ tick: e.tick, pri: 1, seq: n++, bytes: [type | ch, e.b1] });
          } else {
            evs.push({ tick: e.tick, pri: 1, seq: n++, bytes: [type | ch, e.b1, e.b2] });
          }
          break;
        }
        case 'tempo': {
          const us = e.usPerQuarter;
          conductor.push({ tick: e.tick, pri: 1, seq: n++, bytes: meta(0x51, [us >> 16, (us >> 8) & 0xff, us & 0xff]) });
          break;
        }
        case 'loopStart': {
          const info = `N64 loop ${e.num} start`;
          evs.push({ tick: e.tick, pri: 1, seq: n++, bytes: meta(0x06, text('loopStart')) });
          evs.push({ tick: e.tick, pri: 1, seq: n++, bytes: meta(0x01, text(info)) });
          const key = `${e.tick}:s:${e.num}`;
          if (!loopMarks.has(key)) {
            loopMarks.add(key);
            conductor.push({ tick: e.tick, pri: 1, seq: n++, bytes: meta(0x06, text('loopStart')) });
            conductor.push({ tick: e.tick, pri: 1, seq: n++, bytes: meta(0x01, text(info)) });
          }
          break;
        }
        case 'loopEnd': {
          const num = loopNumberOf(tr, e.target);
          const count = e.curCount === 0xff ? 'forever' : `${e.curCount} more times`;
          const info = num === undefined ? 'N64 loop end (never reached: no loop start at its target)' : `N64 loop ${num} end, repeats ${count}`;
          evs.push({ tick: e.tick, pri: 1, seq: n++, bytes: meta(0x06, text('loopEnd')) });
          evs.push({ tick: e.tick, pri: 1, seq: n++, bytes: meta(0x01, text(info)) });
          const key = `${e.tick}:e:${num}`;
          if (num !== undefined && !loopMarks.has(key)) {
            loopMarks.add(key);
            conductor.push({ tick: e.tick, pri: 1, seq: n++, bytes: meta(0x06, text('loopEnd')) });
            conductor.push({ tick: e.tick, pri: 1, seq: n++, bytes: meta(0x01, text(info)) });
          }
          break;
        }
        case 'end':
          break;
      }
    }
    // The track ends at its own end-of-track tick (or its last note-off, if later).
    tracks.push(trackChunk(evs, `Track ${tr.track}`, tr.endTick));
  }
  const out = new Bytes();
  out.str('MThd');
  out.u32(6);
  out.u16(1);
  out.u16(tracks.length + 1);
  out.u16(division);
  out.all(trackChunk(conductor, title, seq.length));
  for (const t of tracks) out.all(t);
  return new Uint8Array(out.a);
}
