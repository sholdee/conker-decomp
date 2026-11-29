import { describe, expect, it } from 'vitest';
import { mergeRanges, rangeBytes } from '../src/core/bytes.ts';
import { romRef } from '../src/formats/audio/bank.ts';
import { sequenceToMidi } from '../src/formats/audio/midi.ts';
import { parseSequence } from '../src/formats/audio/seq.ts';
import { audioAsset, bankOf } from '../src/formats/audio/shared.ts';
import { decodeAdpcm, decodeFrame, decodeLoopPass, expandBook } from '../src/formats/audio/vadpcm.ts';
import { writeWav } from '../src/formats/audio/wav.ts';
import { writeSf2 } from '../src/formats/audio/sf2.ts';
import type { InstrumentValue, SequenceValue, SoundValue } from '../src/formats/audio/index.ts';
import { ALL, explorer, hasRom } from './roms.ts';

// ---- unit tests (synthetic data) ------------------------------------------------------------------

describe('ROM references', () => {
  it('decodes instrument and sound references', () => {
    // (offset << 5) | size bits: offset 0x12340, instrument blob of (0x1F & 0xFE) << 6 = 0x780 bytes
    expect(romRef((0x12340 << 5) | 0x1f, 1)).toEqual({ offset: 0x12340, size: 0x780 });
    // offset 0x40, sound blob of 0xCF + 1 = 0xD0 bytes
    expect(romRef((0x40 << 5) | 0xcf, 0)).toEqual({ offset: 0x40, size: 0xd0 });
    expect(romRef(0x2bc, 0)).toBeNull(); // bit 0 clear: a pointer, not a reference
  });
});

describe('VADPCM', () => {
  const zeroBook = { order: 2, npredictors: 1, coefs: new Array(16).fill(0) };
  it('decodes residuals with a zero predictor', () => {
    // scale 1 << 1 = 2; nibbles 1, -1, 7, -8, then zeros
    const f = new Uint8Array([0x10, 0x1f, 0x78, 0, 0, 0, 0, 0, 0]);
    const pcm = decodeAdpcm(f, 0, 1, zeroBook);
    expect(Array.from(pcm.subarray(0, 5))).toEqual([2, -2, 14, -16, 0]);
  });

  it('rejects a frame whose predictor the book does not have', () => {
    // predictor index 1 with a one-predictor book: not a frame of this wave table
    const f = new Uint8Array([0x11, 0, 0, 0, 0, 0, 0, 0, 0]);
    expect(() => decodeAdpcm(f, 0, 1, zeroBook)).toThrow(/predictor 1/);
  });

  it('applies an order-2 predictor: a "hold" predictor repeats the last sample', () => {
    // book[0][1][0] = 2048: output 0 of a half copies x[n-1]; the expansion then gives output 1 a
    // weight of 2048 on residual 0. Everything else is 0.
    const coefs = new Array(16).fill(0);
    coefs[8] = 2048;
    const book = { order: 2, npredictors: 1, coefs };
    const fr = new Uint8Array(18);
    fr[1] = 0x40; // frame 0: residual 4 at sample 0, scale 1
    const pcm = decodeAdpcm(fr, 0, 2, book);
    // Sample 0 = 4; sample 1 = x[0] * 2048/2048 = 4; later samples of the half have x[n-1]
    // weight 0 in this book, and the expanded rows carry only r[0] * t[k-1][order-1] = 0.
    expect(pcm[0]).toBe(4);
    expect(pcm[1]).toBe(4);
    expect(pcm[2]).toBe(0);
    // Second half: x[-1] = pcm[7] = 0, so it stays 0; frame 1 likewise.
    expect(Array.from(pcm.subarray(8, 32)).every((x) => x === 0)).toBe(true);
  });

  it('expands the book the way the microcode uses it', () => {
    const coefs = Array.from({ length: 16 }, (_, i) => i + 1); // book[0][0] = 1..8, book[0][1] = 9..16
    const [t] = expandBook(2, 1, coefs);
    expect(Array.from(t[0])).toEqual([1, 9, 2048, 0, 0, 0, 0, 0, 0, 0]);
    expect(Array.from(t[1])).toEqual([2, 10, 9, 2048, 0, 0, 0, 0, 0, 0]);
    expect(t[7][2]).toBe(15); // t[k][order] = t[k-1][order-1]
    expect(t[7][8]).toBe(9); // t[j][k + order] = t[j - k][order]
    expect(t[7][9]).toBe(2048);
  });

  it('saturates to 16 bits', () => {
    const f = new Uint8Array([0xc0, 0x77, 0, 0, 0, 0, 0, 0, 0]); // scale 4096, nibbles 7, 7
    const pcm = decodeAdpcm(f, 0, 1, zeroBook);
    expect(pcm[0]).toBe(28672);
    const g = new Uint8Array([0xd0, 0x70, 0, 0, 0, 0, 0, 0, 0]); // scale 8192 * 7 = 57344 -> 32767
    expect(decodeAdpcm(g, 0, 1, zeroBook)[0]).toBe(32767);
    const h = new Uint8Array([0xd0, 0x80, 0, 0, 0, 0, 0, 0, 0]); // -8 * 8192 -> -32768
    expect(decodeAdpcm(h, 0, 1, zeroBook)[0]).toBe(-32768);
  });

  it('a loop pass from the true state equals the linear decode', () => {
    // A made-up second-order book: x[n-2] weights, then x[n-1] weights, per output of a half.
    const coefs = [-1700, -1500, -1300, -1100, -900, -700, -500, -300, 3500, 3000, 2500, 2000, 1500, 1000, 500, 0];
    const book = { order: 2, npredictors: 1, coefs };
    const data = new Uint8Array(9 * 6);
    for (let i = 0; i < data.length; i++) data[i] = (i * 37 + 11) & 0xff;
    for (let f = 0; f < 6; f++) data[f * 9] = 0x30; // scale 8, predictor 0
    const lin = decodeAdpcm(data, 0, 6, book);
    const start = 21;
    const end = 90;
    const state = Array.from(lin.subarray(16, 32)); // the frame that holds `start`
    const pass = decodeLoopPass(data, 0, { start, end, state }, book);
    expect(Array.from(pass)).toEqual(Array.from(lin.subarray(start, end)));
    // decodeFrame carries state between calls
    const st = new Int32Array(16);
    const out = new Int16Array(32);
    const tabs = expandBook(2, 1, coefs);
    decodeFrame(data, 0, tabs, 2, st, out, 0);
    decodeFrame(data, 9, tabs, 2, st, out, 16);
    expect(Array.from(out)).toEqual(Array.from(lin.subarray(0, 32)));
  });
});

describe('compact sequences', () => {
  const header = (tracks: number[], division: number) => {
    const b: number[] = [];
    for (let i = 0; i < 16; i++) {
      const v = tracks[i] ?? 0;
      b.push(v >>> 24, (v >> 16) & 0xff, (v >> 8) & 0xff, v & 0xff);
    }
    b.push(0, 0, division >> 8, division & 0xff);
    return b;
  };

  it('reads notes with durations, running status, loops and back-references', () => {
    // prettier-ignore
    const track = [
      /*  0 */ 0x00, 0xff, 0x51, 0x07, 0xa1, 0x20, // tempo 500000
      /*  6 */ 0x00, 0xff, 0x2e, 0x00, 0xff, // loop 0 start
      /* 11 */ 0x00, 0x92, 0x3c, 0x64, 0x60, // note 60 vel 100 dur 96 (the channel nibble becomes the track)
      /* 16 */ 0x60, 0x3e, 0x64, 0x60, // running status: note 62
      /* 20 */ 0x00, 0xfe, 0x00, 0x09, 0x04, // copy 4 bytes from (21 - 9) = 12: "92 3c 64 60"
      /* 25 */ 0x10, 0xff, 0x2d, 0xff, 0xff, 0x00, 0x00, 0x00, 23, // loop end: back to 34 - 23 = 11
      /* 34 */ 0x05, 0xff, 0x2f,
    ];
    const target = 11;
    const b = new Uint8Array([...header([0x44 + 1], 96), 0x00, ...track]);
    const s = parseSequence(b);
    expect(s.warnings).toEqual([]);
    expect(s.division).toBe(96);
    const t = s.tracks[0];
    expect(t.track).toBe(0);
    const kinds = t.events.map((e) => e.kind);
    expect(kinds).toEqual(['tempo', 'loopStart', 'note', 'note', 'note', 'loopEnd', 'end']);
    const notes = t.events.filter((e) => e.kind === 'note') as Extract<(typeof t.events)[number], { kind: 'note' }>[];
    expect(notes.map((n) => [n.tick, n.key, n.vel, n.dur])).toEqual([
      [0, 60, 100, 96],
      [96, 62, 100, 96],
      [96, 60, 100, 96],
    ]);
    expect(t.backrefs).toBe(1);
    const le = t.events.find((e) => e.kind === 'loopEnd')!;
    expect(le.kind === 'loopEnd' && le.target).toBe(0x45 + target);
    expect(t.endTick).toBe(96 + 0x10 + 5);
    expect(rangeBytes(s.covered)).toBe(b.length - 1); // byte 0x44 is not part of any track
  });

  it('reads FE FE as a literal FE byte', () => {
    // controller 10 = FE (escaped), then end of track
    const track = [0x00, 0xb0, 0x0a, 0xfe, 0xfe, 0x00, 0xff, 0x2f];
    const s = parseSequence(new Uint8Array([...header([0x44], 96), ...track]));
    expect(s.warnings).toEqual([]);
    const e = s.tracks[0].events[0];
    expect(e.kind === 'midi' && [e.status, e.b1, e.b2]).toEqual([0xb0, 0x0a, 0xfe]);
    expect(s.tracks[0].backrefs).toBe(0);
  });

  it('writes a format-1 MIDI file', () => {
    const track = [0x00, 0x90, 0x3c, 0x64, 0x30, 0x10, 0xff, 0x2f];
    const b = new Uint8Array([...header([0x44, 0, 0x44], 48), ...track]);
    const s = parseSequence(b);
    const mid = sequenceToMidi(s, 'test');
    const str = (o: number) => String.fromCharCode(...mid.subarray(o, o + 4));
    expect(str(0)).toBe('MThd');
    expect((mid[8] << 8) | mid[9]).toBe(1); // format 1
    expect((mid[10] << 8) | mid[11]).toBe(3); // conductor + 2 tracks
    expect((mid[12] << 8) | mid[13]).toBe(48);
    expect(str(14)).toBe('MTrk');
    // The conductor holds the game's initial tempo: 488 us per tick * 48 ticks.
    const tempoAt = mid.indexOf(0x51, 22);
    expect(mid[tempoAt - 1]).toBe(0xff);
    expect((mid[tempoAt + 2] << 16) | (mid[tempoAt + 3] << 8) | mid[tempoAt + 4]).toBe(488 * 48);
    // Track 2 uses channel 2 (the channel is the track number).
    expect(mid.includes(0x92)).toBe(true);
    expect(mid.includes(0x82)).toBe(true);
  });
  // Reads the channel note events of MTrk `n` (0 = conductor) as [tick, status, key].
  const notesOf = (mid: Uint8Array, n: number): number[][] => {
    let p = 14;
    for (let i = 0; i < n; i++) p += 8 + ((mid[p + 4] << 24) | (mid[p + 5] << 16) | (mid[p + 6] << 8) | mid[p + 7]);
    const end = p + 8 + ((mid[p + 4] << 24) | (mid[p + 5] << 16) | (mid[p + 6] << 8) | mid[p + 7]);
    p += 8;
    const vlq = () => {
      let v = 0;
      for (;;) {
        const c = mid[p++];
        v = v * 128 + (c & 0x7f);
        if (!(c & 0x80)) return v;
      }
    };
    const out: number[][] = [];
    let t = 0;
    while (p < end) {
      t += vlq();
      const st = mid[p++];
      if (st === 0xff) {
        p++;
        const len = vlq(); // (not `p += vlq()`: that adds to p as it was before vlq moved it)
        p += len;
      } else {
        if ((st & 0xe0) === 0x80) out.push([t, st & 0xf0, mid[p]]);
        p += (st & 0xf0) === 0xc0 || (st & 0xf0) === 0xd0 ? 1 : 2;
      }
    }
    return out;
  };

  it('ends an overlapped same-key note at the next note-on in MIDI', () => {
    // key 60 at 0 for 100 ticks, key 60 again at 40 for 20 ticks (ends before the first), key 60 at
    // 200 for 10 ticks after a gap. The game releases the oldest voice first, so the key sounds 0-100.
    // prettier-ignore
    const track = [
      0x00, 0x90, 0x3c, 0x64, 0x64, // note 60 dur 100
      0x28, 0x3c, 0x64, 0x14, // +40: note 60 dur 20
      0x81, 0x20, 0x3c, 0x64, 0x0a, // +160: note 60 dur 10
      0x10, 0xff, 0x2f,
    ];
    const s = parseSequence(new Uint8Array([...header([0x44], 96), ...track]));
    expect(s.warnings).toEqual([]);
    expect(notesOf(sequenceToMidi(s, 't'), 1)).toEqual([
      [0, 0x90, 60],
      [40, 0x80, 60],
      [40, 0x90, 60],
      [100, 0x80, 60],
      [200, 0x90, 60],
      [210, 0x80, 60],
    ]);
  });

  it('writes one MIDI note for the same key twice at one tick', () => {
    // prettier-ignore
    const track = [
      0x00, 0x90, 0x3c, 0x64, 0x10, // note 60 dur 16
      0x00, 0x3c, 0x50, 0x20, // same tick: note 60 dur 32
      0x20, 0xff, 0x2f,
    ];
    const s = parseSequence(new Uint8Array([...header([0x44], 96), ...track]));
    expect(notesOf(sequenceToMidi(s, 't'), 1)).toEqual([
      [0, 0x90, 60],
      [32, 0x80, 60],
    ]);
  });

  it('keeps a later-ending overlapped note to its own end in MIDI', () => {
    // prettier-ignore
    const track = [
      0x00, 0x90, 0x3c, 0x64, 0x30, // note 60 dur 48
      0x10, 0x3c, 0x64, 0x60, // +16: note 60 dur 96 (ends at 112)
      0x00, 0x3e, 0x64, 0x08, // another key is not affected
      0x70, 0xff, 0x2f,
    ];
    const s = parseSequence(new Uint8Array([...header([0x44], 96), ...track]));
    expect(notesOf(sequenceToMidi(s, 't'), 1)).toEqual([
      [0, 0x90, 60],
      [16, 0x80, 60],
      [16, 0x90, 60],
      [16, 0x90, 62],
      [24, 0x80, 62],
      [112, 0x80, 60],
    ]);
  });
});

describe('writers', () => {
  it('writes a WAV with a smpl loop', () => {
    const w = writeWav(new Int16Array([1, -1, 2, -2]), { rate: 22050, unity: 59.5, loop: { start: 1, end: 4, playCount: 0 } });
    const dv = new DataView(w.buffer);
    const tag = (o: number) => String.fromCharCode(...w.subarray(o, o + 4));
    expect(tag(0)).toBe('RIFF');
    expect(dv.getUint32(4, true)).toBe(w.length - 8);
    expect(dv.getUint32(24, true)).toBe(22050);
    expect(tag(36)).toBe('data');
    expect(dv.getInt16(46, true)).toBe(-1);
    const s = 44 + 8;
    expect(tag(s)).toBe('smpl');
    expect(dv.getUint32(s + 8 + 12, true)).toBe(59); // unity note
    expect(dv.getUint32(s + 8 + 16, true)).toBe(0x80000000); // + half a semitone
    expect(dv.getUint32(s + 8 + 28, true)).toBe(1); // one loop
    expect(dv.getUint32(s + 8 + 36 + 8, true)).toBe(1);
    expect(dv.getUint32(s + 8 + 36 + 12, true)).toBe(3); // inclusive end
  });

  it('writes a well-formed SoundFont', () => {
    const env = { attackTime: 0, decayTime: -1, releaseTime: 100000, attackVolume: 127, decayVolume: 127 };
    const km = { velocityMin: 0, velocityMax: 127, keyMin: 0, keyMax: 127, keyBase: 60, detune: 0 };
    const sf = writeSf2('t', [{ number: 130, name: 'x', volume: 127, sounds: [{ sample: 0, keyMap: km, envelope: env, samplePan: 64, sampleVolume: 127 }] }], [
      { name: 's', pcm: new Int16Array(100), rate: 22050, rootKey: 60, loop: { start: 10, end: 90 } },
    ]);
    const dv = new DataView(sf.buffer);
    expect(String.fromCharCode(...sf.subarray(0, 4))).toBe('RIFF');
    expect(dv.getUint32(4, true)).toBe(sf.length - 8);
    expect(String.fromCharCode(...sf.subarray(8, 12))).toBe('sfbk');
    // Walk the three LISTs.
    let p = 12;
    const lists: string[] = [];
    while (p < sf.length) {
      lists.push(String.fromCharCode(...sf.subarray(p + 8, p + 12)));
      p += 8 + dv.getUint32(p + 4, true);
    }
    expect(lists).toEqual(['INFO', 'sdta', 'pdta']);
  });
});

// ---- every asset on every local ROM ---------------------------------------------------------------

for (const v of ALL) {
  describe.skipIf(!hasRom(v))(`audio on ${v}`, () => {
    it('parses the bank with no warnings and covers entries 0-2 completely', async () => {
      const ex = await explorer(v);
      const bf = bankOf(ex);
      expect(bf.warnings).toEqual([]);
      for (const e of [0, 1, 2] as const) {
        const a = audioAsset(ex, e);
        const d = await ex.decode(a);
        const len = ex.unpacked(a).length;
        expect(rangeBytes([...d.covered, ...(d.padding ?? [])]), `entry ${e}`).toBe(len);
        expect(d.warnings ?? []).toEqual([]);
      }
    });

    it('covers the sequence file completely', async () => {
      const ex = await explorer(v);
      const a = audioAsset(ex, 3);
      const d = await ex.decode(a);
      expect(d.warnings ?? []).toEqual([]);
      expect(rangeBytes([...d.covered, ...(d.padding ?? [])])).toBe(ex.unpacked(a).length);
      // Padding is only the < 4-byte alignment before sequences and the < 8-byte file tail, and
      // lies outside every sequence's range: every byte inside a sequence is read by a track.
      const seqs = ex.children(a.id).map((id) => ex.asset(id)!.rom).map((r) => ({ start: r.start - a.rom.start, end: r.end - a.rom.start }));
      for (const r of d.padding ?? []) {
        expect(r.end - r.start).toBeLessThan(r.end === ex.unpacked(a).length ? 8 : 4);
        for (const q of seqs) expect(r.end <= q.start || r.start >= q.end, `padding 0x${r.start.toString(16)} inside a sequence`).toBe(true);
      }
      const inSeqs = mergeRanges(seqs);
      const read = mergeRanges(d.covered);
      expect(rangeBytes(inSeqs.flatMap((q) => read.filter((r) => r.end > q.start && r.start < q.end).map((r) => ({ start: Math.max(r.start, q.start), end: Math.min(r.end, q.end) }))))).toBe(rangeBytes(inSeqs));
    });

    it('decodes every sound effect, instrument and sequence', async () => {
      const ex = await explorer(v);
      const counts = { sound: 0, instrument: 0, sequence: 0 };
      let loops = 0;
      let exact = 0;
      let padded = 0;
      for (const a of ex.assets.values()) {
        if (!a.parent) continue;
        expect(ex.asset(a.parent)).toBeDefined();
        const d = await ex.decode(a);
        const val = d.value as SoundValue | InstrumentValue | SequenceValue;
        counts[val.kind]++;
        if (val.kind === 'sound' || val.kind === 'instrument') {
          const sounds = val.kind === 'sound' ? [val.sound] : val.sounds;
          for (const s of sounds) {
            if (!s) continue;
            // decodeSound zero-pads only a loop that ends past the data, up to the loop end.
            expect(s.pcm.length).toBe(s.wave.samples + (s.padded ?? 0));
            if (s.padded) {
              padded++;
              expect(s.wave.loop!.end).toBe(s.pcm.length);
              expect(s.pcm.subarray(s.wave.samples).every((x) => x === 0)).toBe(true);
            }
            if (s.loopCheck && 'maxDiff' in s.loopCheck) {
              loops++;
              if (s.loopCheck.maxDiff === 0) exact++;
            }
          }
        }
        if (val.kind === 'sequence') {
          expect(rangeBytes(d.covered)).toBe(a.rom.end - a.rom.start);
          expect(d.warnings ?? []).toEqual([]);
        }
      }
      expect(counts.sound).toBeGreaterThan(1000);
      expect(counts.instrument).toBeGreaterThan(100);
      expect(counts.sequence).toBeGreaterThan(80);
      // The loop state stored by the encoder matches our linear decode for nearly every loop: a
      // check of the decoder against the tool's own decoder.
      expect(exact / loops).toBeGreaterThan(0.97);
      // One sound effect's loop runs past its data (see decodeSound); it is counted, not dropped.
      expect(padded).toBe(1);
    }, 120_000);

    it('exports WAV, MIDI and SF2', async () => {
      const ex = await explorer(v);
      const snd = [...ex.assets.values()].find((a) => a.format === 'audio-sound')!;
      const [wav] = await ex.export(snd.id, 'wav');
      expect(String.fromCharCode(...(wav.data as Uint8Array).subarray(0, 4))).toBe('RIFF');
      const seq = [...ex.assets.values()].find((a) => a.format === 'audio-seq' && a.rom.end - a.rom.start > 1000)!;
      const [mid] = await ex.export(seq.id, 'mid');
      expect(String.fromCharCode(...(mid.data as Uint8Array).subarray(0, 4))).toBe('MThd');
      const inst = [...ex.assets.values()].find((a) => a.format === 'audio-inst')!;
      const [sf2] = await ex.export(inst.id, 'sf2');
      expect(String.fromCharCode(...(sf2.data as Uint8Array).subarray(8, 12))).toBe('sfbk');
    });

    it('exports every sequence as MIDI', async () => {
      const ex = await explorer(v);
      const files = await ex.export(audioAsset(ex, 3).id, 'mid-all');
      expect(files.length).toBe(ex.children(audioAsset(ex, 3).id).length);
    });
  });
}
