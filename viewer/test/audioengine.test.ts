// End-to-end tests of the game-accurate audio engine (src/audio/engine.ts): the game's C builds the command
// lists, Rare's microcode from the local ROM runs them on the RSP interpreter. Only hashes and statistics of
// the rendered PCM are checked or stored: no game data.

import { createHash } from 'node:crypto';
import { describe, expect, it } from 'vitest';
import { AudioEngine, SEQ_PLAYING, SEQ_STOPPED } from '../src/audio/engine.ts';
import { loadAudioPack, locateAudio, type AudioPack } from '../src/audio/locate.ts';
import { s16, u16, u32 } from '../src/core/bytes.ts';
import { writeWav } from '../src/formats/audio/wav.ts';
import { ALL, hasRom, rom } from './roms.ts';
import { hasWasm, wasmBytes } from './wasm.ts';
import type { VersionId } from '../src/core/versions.ts';

const packs = new Map<VersionId, Promise<AudioPack>>();
function pack(v: VersionId): Promise<AudioPack> {
  if (!packs.has(v)) {
    packs.set(v, rom(v).then((r) => loadAudioPack((s, n) => r.bytes.subarray(s, s + n), r.version.rootTable, v === 'eu')));
  }
  return packs.get(v)!;
}
const engine = async (v: VersionId) => AudioEngine.create(wasmBytes(), await pack(v));

function levels(pcm: Int16Array) {
  let peak = 0;
  let sq = 0;
  let rail = 0;
  for (const s of pcm) {
    const a = Math.abs(s);
    if (a > peak) peak = a;
    if (a >= 32767) rail++;
    sq += s * s;
  }
  return { peak, rms: Math.sqrt(sq / Math.max(1, pcm.length)), railed: rail / Math.max(1, pcm.length) };
}
const sha1 = (pcm: Int16Array) => createHash('sha1').update(new Uint8Array(pcm.buffer, pcm.byteOffset, pcm.byteLength)).digest('hex');

describe.skipIf(!hasWasm())('audio engine: ROM layout', () => {
  for (const v of ALL) {
    it.skipIf(!hasRom(v))(`${v}: finds the audio bank and the microcode`, async () => {
      const r = await rom(v);
      const l = await locateAudio((s, n) => r.bytes.subarray(s, s + n), r.version.rootTable);
      expect(l.bank).toBe(v === 'ects' ? 0x18 : 0x17);
      expect(l.files.map((f) => f.compressed)).toEqual([true, false, false, false]);
      // The two parts of the microcode text, from the table at the start of its data.
      expect(l.overlays).toEqual([{ offset: 0, size: 0xf70, address: 0x1080 }, { offset: 0xf70, size: 0x9c0, address: 0x1238 }]);
      if (v === 'us') {
        // conker.us.yaml: rspbootTextStart (symbol_addrs.us.txt) and the rodata slice gAudioUcodeData.
        expect(l.ucodeBoot).toBe(0x290d0);
        expect(l.ucodeData).toBe(0x2c960);
        // gMusicInfo[150] (init/Audio/Tune/tune.c) follows D_8002B070 in tune.c's .data at 0x2B070.
        expect(l.musicInfo).toEqual({ start: 0x2b074, count: 150 });
      }
    });
  }
});

// ---- the typed byte-swap (viewer/wasm/audio/swap.c) ------------------------------------------------------

describe.skipIf(!hasWasm())('audio engine: byte-swap of ROM structures', () => {
  for (const v of ALL) {
    it.skipIf(!hasRom(v))(`${v}: every instrument and sound blob swaps exactly its described fields`, async () => {
      const p = await pack(v);
      const e = await engine(v);
      const { x, mem } = e.raw;
      const scratch = (x.ae_scratch() >>> 0) + 0x8000; // second half: the first holds the command list copy
      const bank = p.bankFile;
      const instData = p.slices[0];
      const b0 = u32(bank, 4);
      const instCount = s16(bank, b0);
      const inst0 = u32(bank, b0 + 12);
      const soundCount = s16(bank, inst0 + 14);
      let blobs = 0;
      let fields = 0;

      const check = (kind: number, raw: Uint8Array) => {
        mem.set(raw, scratch);
        x.ae_swap(kind, scratch, raw.length);
        const n = x.ae_stat(11) >>> 0;
        expect(n).toBeLessThan(0x6000);
        const log = new Uint32Array(x.memory.buffer, x.ae_stat(12) >>> 0, n * 3);
        const got = mem.subarray(scratch, scratch + raw.length);
        const touched = new Uint8Array(raw.length);
        for (let i = 0; i < n; i++) {
          const [off, width, count] = [log[i * 3], log[i * 3 + 1], log[i * 3 + 2]];
          for (let k = 0; k < count; k++) {
            const o = off + k * width;
            expect(o + width).toBeLessThanOrEqual(raw.length);
            for (let j = 0; j < width; j++) {
              if (touched[o + j]) throw new Error(`byte ${o + j} swapped twice`);
              touched[o + j] = 1;
              if (got[o + j] !== raw[o + width - 1 - j]) throw new Error(`field at ${o} is not the byte-reversed original`);
            }
            fields++;
          }
        }
        for (let i = 0; i < raw.length; i++) if (!touched[i] && got[i] !== raw[i]) throw new Error(`byte ${i} changed outside a described field`);
        blobs++;
        return new DataView(mem.buffer, scratch, raw.length);
      };

      // Instruments 1.. are ROM references: offset in bits 5.., size / 64 in the low byte (audio_fetchBank, mode 1).
      for (let i = 1; i < instCount; i++) {
        const ref = u32(bank, b0 + 12 + i * 4);
        if (ref === 0) continue;
        expect(ref & 1).toBe(1);
        const off = (ref >>> 5) & ~7;
        const size = (ref & 0xfe) << 6;
        const raw = instData.bytes.subarray(off, off + size);
        const view = check(1, raw);
        expect(view.getInt16(14, true)).toBe(s16(raw, 14)); // soundCount, now in host order
      }
      // The sounds of instrument 0: size - 1 in the low byte (audio_fetchBank, mode 0).
      for (let i = 0; i < soundCount; i++) {
        const ref = u32(bank, inst0 + 16 + i * 4);
        const off = (ref >>> 5) & ~7;
        const size = ((ref & 0xff) + 1 + 15) & ~15;
        const raw = instData.bytes.subarray(off, off + size);
        const view = check(0, raw);
        expect(view.getUint32(8, true)).toBe(u32(raw, 8)); // wavetable offset
      }
      // The bank file and the sequence table.
      const bv = check(2, bank);
      expect(bv.getUint16(0, true)).toBe(0x4231);
      const seqs = p.slices[2].bytes;
      const sv = check(3, seqs.subarray(0, 4 + u16(seqs, 2) * 8));
      expect(sv.getUint16(2, true)).toBe(u16(seqs, 2));
      expect(blobs).toBeGreaterThan(1500);
      expect(fields).toBeGreaterThan(50_000);
    });
  }
});

// ---- rendering --------------------------------------------------------------------------------------------

/** A plain VADPCM decoder (order 2), as a reference for what the microcode's ADPCM command must produce. */
function decodeVadpcm(data: Uint8Array, book: Int16Array, frames: number): Int16Array {
  const out = new Int16Array(frames * 16);
  let p1 = 0; // the last output
  let p2 = 0; // the one before it
  for (let f = 0; f < frames; f++) {
    const hdr = data[f * 9];
    const scale = hdr >> 4;
    const c = (hdr & 15) * 16;
    for (let half = 0; half < 2; half++) {
      const r: number[] = [];
      for (let i = 0; i < 8; i++) {
        const b = data[f * 9 + 1 + half * 4 + (i >> 1)];
        const nib = i & 1 ? b & 15 : b >> 4;
        r.push((nib >= 8 ? nib - 16 : nib) << scale);
      }
      const o: number[] = [];
      for (let i = 0; i < 8; i++) {
        let acc = book[c + i] * p2 + book[c + 8 + i] * p1 + r[i] * 2048;
        for (let j = 0; j < i; j++) acc += book[c + 8 + (i - 1 - j)] * r[j];
        o.push(Math.max(-32768, Math.min(32767, Math.floor(acc / 2048))));
      }
      p2 = o[6];
      p1 = o[7];
      out.set(o, f * 16 + half * 8);
    }
  }
  return out;
}

/** The best normalized correlation of `ref` against `sig` over lags 0..maxLag. */
function bestCorrelation(sig: Float64Array, ref: Float64Array, maxLag: number): { r: number; lag: number } {
  let best = { r: 0, lag: 0 };
  let rr = 0;
  for (const x of ref) rr += x * x;
  for (let lag = 0; lag <= maxLag && lag + ref.length <= sig.length; lag++) {
    let sr = 0;
    let ss = 0;
    for (let i = 0; i < ref.length; i++) {
      sr += sig[lag + i] * ref[i];
      ss += sig[lag + i] * sig[lag + i];
    }
    const r = ss > 0 ? sr / Math.sqrt(ss * rr) : 0;
    if (r > best.r) best = { r, lag };
  }
  return best;
}

describe.skipIf(!hasWasm() || !hasRom('us'))('audio engine: rendering (US)', () => {
  it('is silent with nothing playing, and paces its frames by the AI', async () => {
    const e = await engine('us');
    expect(e.sampleRate).toBe(22018); // osAiSetFrequency(22020) with the NTSC VI clock
    expect([e.sequenceCount, e.soundCount, e.instrumentCount]).toEqual([149, 1762, 170]);
    // The audio heap after audio_init: 976 of 0x3E000 bytes free, as measured on the console
    // (scripts/acmd-console.ts). The blocks are then at the console's offsets.
    expect(e.audioHeap().length - e.stats().audioHeap).toBe(976);
    const sizes = new Map<number, number>();
    let total = 0;
    for (let i = 0; i < 900; i++) {
      const f = e.frame();
      sizes.set(f.length / 2, (sizes.get(f.length / 2) ?? 0) + 1);
      total += f.length / 2;
      expect(levels(f).peak).toBe(0);
    }
    // 184-sample units: 736 normally, 552 when the AI runs ahead (audio_handleFrame); nothing in the first two steps.
    expect([...sizes.keys()].sort((a, b) => a - b)).toEqual([0, 552, 736]);
    expect(sizes.get(0)).toBe(2);
    expect(e.stats().dropped).toBe(0);
    // 30 s of audio thread steps (29.97 per second) make 30 s of samples, within one frame.
    expect(Math.abs(total - (898 * 22018 * 1001) / 30000)).toBeLessThan(1500);
  });

  it('builds command lists of the audio commands, ending in interleave and save', async () => {
    const e = await engine('us');
    e.captureCommands(true);
    e.playSequence(1);
    const seen = new Set<number>();
    for (let i = 0; i < 90; i++) {
      e.frame();
      const c = e.lastCommands();
      expect(c.length / 2).toBe(e.stats().commands);
      expect(c.length / 2).toBeLessThanOrEqual(0xc00); // maxACMDSize (audio_init)
      for (let k = 0; k < c.length; k += 2) seen.add(c[k] >>> 24);
      // src: libultra/audio/n_synthesizer.c:n_alAudioFrame: every 184-sample pull ends with these two.
      expect(c[c.length - 4]).toBe(0x0d000000);
      expect(c[c.length - 2]).toBe(0x062e0000);
    }
    // A sequence uses every command but two: clear, ADPCM, envelope mixer, load, resample, save, set volume,
    // DMEM move, load ADPCM book, mix, interleave, pole filter, set loop. Command 8 is not in this microcode's
    // n_audio (the buffers are fixed) and command 7 is the MP3 decoder's.
    expect([...seen].sort((a, b) => a - b)).toEqual([0x1, 0x2, 0x3, 0x4, 0x5, 0x6, 0x9, 0xa, 0xb, 0xc, 0xd, 0xe, 0xf]);
    // Rare's command 0 (libultra/audio/n_auxbus.c, init/Audio/VoiceLowPass/voicelowpass.c) needs a voice
    // with a low-pass count, which only some sequences' controllers set: not seen here.
  });

  it('renders sequences: audible, not clipping, deterministic', async () => {
    const hashes: Record<string, string> = {};
    for (const seq of [1, 2, 3]) {
      const a = await engine('us');
      a.playSequence(seq);
      const pcm = a.render(4);
      expect(a.sequenceState()).toBe(SEQ_PLAYING);
      expect(pcm.length).toBe(4 * 22018 * 2);
      const l = levels(pcm);
      expect(l.rms, `sequence ${seq} rms`).toBeGreaterThan(200);
      expect(l.railed, `sequence ${seq} clipping`).toBeLessThan(0.001);
      expect(a.stats().loadedBanks).toBeGreaterThan(0);
      expect(a.stats().dropped).toBe(0);
      const b = await engine('us');
      b.playSequence(seq);
      expect(sha1(b.render(4)), `sequence ${seq} is deterministic`).toBe(sha1(pcm));
      hashes[`sequence ${seq}, 4 s`] = sha1(pcm);
    }
    expect(hashes).toMatchSnapshot();
  });

  it('starts a sequence with channels muted, and keeps mutes set while the start is pending', async () => {
    // audio_playSequence enables all 16 channels (seqchannel.c:audio_enableAllCspChannels), so the start
    // mask has to be applied after it, as tune.c does with MusicTrack.tuneOffChannels.
    const open = await engine('us');
    open.playSequence(1);
    const full = open.render(3);
    expect(levels(full).rms).toBeGreaterThan(1000);

    const muted = await engine('us');
    muted.playSequence(1, { mutedChannels: 0xffff });
    const silent = muted.render(3);
    expect(sha1(silent)).not.toBe(sha1(full));
    expect(levels(silent).peak).toBeLessThan(8);
    expect(muted.sequenceState()).toBe(SEQ_PLAYING);

    // setChannelsEnabled right after playSequence (the start has not happened yet) changes the start mask.
    const late = await engine('us');
    late.playSequence(1);
    late.setChannelsEnabled(0xffff, false);
    expect(sha1(late.render(3))).toBe(sha1(silent));

    // A subset: quieter than everything, louder than nothing, and unmuting brings the rest back.
    const some = await engine('us');
    some.playSequence(1, { mutedChannels: 0xff00 });
    const part = levels(some.render(3)).rms;
    expect(part).toBeGreaterThan(50);
    expect(part).toBeLessThan(levels(full).rms);
    some.setChannelsEnabled(0xff00, true);
    expect(levels(some.render(3)).rms).toBeGreaterThan(part);

    // A switch from a playing sequence (the stop takes a few frames) keeps the mask too.
    const sw = await engine('us');
    sw.playSequence(2);
    sw.render(1);
    sw.playSequence(1, { mutedChannels: 0xffff });
    sw.render(6); // sequence 2's release and reverb tail
    expect(sw.sequenceState()).toBe(SEQ_PLAYING);
    expect(levels(sw.render(2)).peak).toBeLessThan(8);
  });

  it('stops a sequence: the player returns to stopped and the output decays to silence', async () => {
    const e = await engine('us');
    e.playSequence(2);
    expect(levels(e.render(2)).rms).toBeGreaterThan(200);
    e.stopSequence();
    e.render(1);
    expect(e.sequenceState()).toBe(SEQ_STOPPED);
    expect(levels(e.render(6).subarray(5 * 22018 * 2)).peak).toBeLessThan(8); // reverb tail gone
    // and it can start another one
    e.playSequence(3);
    expect(levels(e.render(2)).rms).toBeGreaterThan(200);
  });

  it('plays a sound whose samples match a reference ADPCM decode of its wave', async () => {
    const p = await pack('us');
    const bank = p.bankFile;
    const inst = p.slices[0].bytes;
    const waves = p.slices[1].bytes;
    const inst0 = u32(bank, u32(bank, 4) + 12);
    // A one-shot sound at its recorded pitch: key 60, no detune, no loop, immediate attack.
    let pick = -1;
    let wave = 0;
    let blob = 0;
    for (let i = 0; i < 400 && pick < 0; i++) {
      blob = (u32(bank, inst0 + 16 + i * 4) >>> 5) & ~7;
      const env = blob + u32(inst, blob);
      const key = blob + u32(inst, blob + 4);
      wave = blob + u32(inst, blob + 8);
      const ok =
        inst[key + 4] === 60 && inst[key + 5] === 0 && (inst[key + 3] & 0x20) === 0 && u32(inst, env) === 0 &&
        inst[wave + 8] === 0 && u32(inst, wave + 12) === 0 && u32(inst, wave + 4) >= 9 * 300;
      if (ok) pick = i;
    }
    expect(pick).toBeGreaterThanOrEqual(0);
    const bookAt = blob + u32(inst, wave + 16);
    expect(u32(inst, bookAt)).toBe(2);
    const book = Int16Array.from({ length: u32(inst, bookAt + 4) * 16 }, (_, i) => s16(inst, bookAt + 8 + i * 2));
    const frames = Math.min(Math.floor(u32(inst, wave + 4) / 9), 400);
    const ref = decodeVadpcm(waves.subarray(u32(inst, wave), u32(inst, wave) + frames * 9), book, frames);
    expect(levels(ref).rms).toBeGreaterThan(100);

    const e = await engine('us');
    const h = e.playSound(pick);
    expect(h).toBeGreaterThanOrEqual(0);
    const pcm = e.render(1.5);
    const left = Float64Array.from({ length: pcm.length / 2 }, (_, i) => pcm[i * 2]);
    const right = Float64Array.from({ length: pcm.length / 2 }, (_, i) => pcm[i * 2 + 1]);
    const { r, lag } = bestCorrelation(left, Float64Array.from(ref), 6000);
    // The microcode's resampler filters even at ratio 1, so the match is close, not exact.
    if (process.env.AUDIO_TEST_VERBOSE) console.log(`sound ${pick}: correlation ${r.toFixed(5)} at lag ${lag}`);
    expect(r, `correlation at lag ${lag}`).toBeGreaterThan(0.97);
    expect(bestCorrelation(right, Float64Array.from(ref), 6000).r).toBeGreaterThan(0.97);
    expect(e.soundPlaying(h)).toBe(false); // it ended by itself
  });

  it('plays single notes of an instrument through the note player', async () => {
    const e = await engine('us');
    e.noteOn(1, 60);
    const on = e.render(1);
    expect(levels(on).rms).toBeGreaterThan(200);
    expect(e.stats().loadedBanks).toBe(1);
    e.noteOff(60);
    expect(levels(e.render(6).subarray(5 * 22018 * 2)).peak).toBeLessThan(8);
    // a second instrument on another channel
    e.noteOn(5, 64, 100, 1);
    expect(levels(e.render(0.5)).rms).toBeGreaterThan(100);
  });

  it('exports WAV', async () => {
    const e = await engine('us');
    e.playSound(0);
    const pcm = e.render(0.25);
    const wav = writeWav(pcm, { rate: e.sampleRate, channels: 2 });
    const v = new DataView(wav.buffer);
    expect(String.fromCharCode(...wav.subarray(0, 4), ...wav.subarray(8, 12))).toBe('RIFFWAVE');
    expect(v.getUint16(22, true)).toBe(2); // channels
    expect(v.getUint32(24, true)).toBe(22018);
    expect(v.getUint32(28, true)).toBe(22018 * 4); // bytes per second
    expect(v.getUint16(32, true)).toBe(4); // block align
    expect(v.getUint32(40, true)).toBe(pcm.byteLength);
    expect(wav.length).toBe(44 + pcm.byteLength);
  });
});

describe.skipIf(!hasWasm())('audio engine: other versions', () => {
  for (const v of ['eu', 'debug', 'ects'] as VersionId[]) {
    it.skipIf(!hasRom(v))(`${v}: plays a sequence, a sound and a note without errors`, async () => {
      const e = await engine(v);
      expect(e.sampleRate).toBe(v === 'eu' ? 22020 : 22018);
      e.playSequence(1);
      const l = levels(e.render(3));
      expect(l.rms).toBeGreaterThan(200);
      expect(l.railed).toBeLessThan(0.01);
      e.stopSequence();
      e.playSound(3);
      e.noteOn(2, 60);
      expect(levels(e.render(1)).rms).toBeGreaterThan(20);
      expect(e.stats().dropped).toBe(0);
    });
  }
});
