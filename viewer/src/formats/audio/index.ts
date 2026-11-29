// The audio formats of bank 0x17 (0x18 on ECTS): the sound bank (entries 0-2) and the sequences
// (entry 3), plus derived assets for every sound effect (snd/<k>), instrument (inst/<n>) and
// sequence (seq/<n>). See docs/formats/audio.md.

import type { Asset, Decoded, ExportFile } from '../../core/asset.ts';
import { mergeRanges, rangeBytes, type Range } from '../../core/bytes.ts';
import type { Explorer } from '../../core/explorer.ts';
import type { FormatModule } from '../../core/format.ts';
import { zeroGaps, type Envelope, type Instrument, type KeyMap, type Sound } from './bank.ts';
import { sequenceToMidi } from './midi.ts';
import { programsOf, type SeqEvent } from './seq.ts';
import { writeSf2, type Sf2Instrument, type Sf2Sample } from './sf2.ts';
import {
  audioAsset,
  audioEntryOf,
  bankOf,
  decodeSound,
  instId,
  seqFileOf,
  seqId,
  sequenceOf,
  sequencesByProgram,
  sfxId,
  sfxRatio,
} from './shared.ts';
import { writeWav } from './wav.ts';

const SRC_SEQ = ['src/init/Audio/SeqPlayer/seqplayer.c:audio_playSequence', 'src/libultra/audio/n_csq.c:__n_alCSeqGetTrackEvent'];

// ---- value types (what the views get) -------------------------------------------------------------

/** A sound's metadata as the views show it. */
export interface SoundInfo {
  /** Asset that plays it: snd/<k> for a sound effect, inst/<n> for an instrument sound. */
  asset: string;
  /** Index in its instrument's soundArray. */
  index: number;
  envelope: Envelope;
  keyMap: KeyMap;
  samplePan: number;
  sampleVolume: number;
  flags: number;
  wave: { base: number; len: number; type: number; samples: number; loop?: { start: number; end: number; count: number }; predictors: number; order: number; ext?: number };
}

export interface InstrumentInfo {
  index: number;
  volume: number;
  pan: number;
  priority: number;
  bendRange: number;
  trem: [number, number, number, number];
  vib: [number, number, number, number];
  where: 'file' | 'data';
  at: number;
  dmaSize?: number;
  sounds: (SoundInfo | null)[];
}

export interface BankValue {
  kind: 'bank';
  revision: number;
  sampleRate: number;
  instCount: number;
  banks: number;
  instruments: (InstrumentInfo | null)[];
  /** Instrument number -> sequences that select it. */
  usedBy: Record<number, number[]>;
}

export interface PlayableSound extends SoundInfo {
  rate: number;
  pcm: Int16Array;
  /** Playback rate multiplier the game uses at its reference pitch (sound effects: sfxRatio; instruments: detune at keyBase). */
  ratio: number;
  loopCheck?: { maxDiff: number } | { error: string };
  /** Zero samples appended because the loop ends past the wave data (as the game plays it). */
  padded?: number;
}

export interface SoundValue {
  kind: 'sound';
  label: string;
  sound: PlayableSound;
  /** Other sounds that play the same wave data. */
  sharedWith: string[];
}

export interface InstrumentValue {
  kind: 'instrument';
  info: InstrumentInfo;
  sounds: (PlayableSound | null)[];
  usedBy: number[];
}

export interface SeqTrackInfo {
  track: number;
  events: number;
  notes: number;
  controllers: number;
  programs: number[];
  pitchBends: number;
  loops: number;
  backrefs: number;
  endTick: number;
}

export interface SequenceValue {
  kind: 'sequence';
  index: number;
  division: number;
  length: number;
  /** Seconds, with the tempo map (the game's 488 us per tick before the first tempo event). */
  seconds: number;
  tempos: { tick: number; usPerQuarter: number }[];
  tracks: SeqTrackInfo[];
  /** Piano roll: [tick, dur, key, vel, track] per note, flattened. */
  notes: Int32Array;
  loops: { tick: number; track: number; kind: 'start' | 'end'; num?: number }[];
  programs: number[];
  /** First events of each track, for the event list. */
  listing: { track: number; tick: number; text: string }[];
}

export interface ListValue {
  kind: 'list';
  title: string;
  columns: string[];
  rows: { id?: string; cells: (string | number)[] }[];
  summary: string[];
}

// ---- helpers ----------------------------------------------------------------------------------------

function soundInfo(s: Sound, asset: string, index: number): SoundInfo {
  const w = s.wave;
  return {
    asset,
    index,
    envelope: s.envelope,
    keyMap: s.keyMap,
    samplePan: s.samplePan,
    sampleVolume: s.sampleVolume,
    flags: s.flags,
    wave: {
      base: w.base,
      len: w.len,
      type: w.type,
      samples: w.samples,
      loop: w.loop && { start: w.loop.start, end: w.loop.end, count: w.loop.count },
      predictors: w.book?.npredictors ?? 0,
      order: w.book?.order ?? 0,
      ext: w.ext?.entries.length,
    },
  };
}

function instInfo(inst: Instrument): InstrumentInfo {
  return {
    index: inst.index,
    volume: inst.volume,
    pan: inst.pan,
    priority: inst.priority,
    bendRange: inst.bendRange,
    trem: [inst.tremType, inst.tremRate, inst.tremDepth, inst.tremDelay],
    vib: [inst.vibType, inst.vibRate, inst.vibDepth, inst.vibDelay],
    where: inst.where,
    at: inst.at,
    dmaSize: inst.dmaSize,
    sounds: inst.sounds.map((s, k) => (s ? soundInfo(s, inst.index === 0 ? sfxId(k) : instId(inst.index), k) : null)),
  };
}

function bank0(ex: Explorer) {
  const b = bankOf(ex).banks[0];
  if (!b) throw new Error('the bank file has no bank 0');
  return b;
}

function playable(ex: Explorer, s: Sound, asset: string, index: number, sfx: boolean): PlayableSound {
  const { pcm, loopCheck, padded } = decodeSound(ex, s);
  return {
    ...soundInfo(s, asset, index),
    rate: bank0(ex).sampleRate,
    pcm,
    padded,
    ratio: sfx ? sfxRatio(s) : Math.pow(2, s.keyMap.detune / 1200),
    loopCheck,
  };
}

/** The fractional MIDI note at which a sound plays at its stored rate (see wav.ts). */
function unityOf(s: SoundInfo, sfx: boolean): number {
  if (sfx) return 120 - s.keyMap.keyBase - (s.keyMap.keyMax & 0x20 ? 0 : s.keyMap.detune) / 100;
  return s.keyMap.keyBase - s.keyMap.detune / 100;
}

function wavOf(s: PlayableSound, sfx: boolean, unity = true): Uint8Array {
  // decodeSound zero-pads the PCM to a loop that ends past the wave data, so a loop that still
  // does not fit is malformed (start at or past the end).
  const loop = s.wave.loop && s.wave.loop.end <= s.pcm.length && s.wave.loop.start < s.wave.loop.end ? s.wave.loop : undefined;
  return writeWav(s.pcm, {
    rate: s.rate,
    unity: unity ? unityOf(s, sfx) : undefined,
    loop: loop && { start: loop.start, end: loop.end, playCount: loop.count === 0xffffffff ? 0 : loop.count },
  });
}

const fileOf = (name: string, data: Uint8Array, mime: string): ExportFile => ({ name, data, mime });

/** SoundFont of instruments 1..N (instrument 0 holds the sound effects, whose key maps Rare reuses for other fields). */
function bankSf2(ex: Explorer, which: number[]): Uint8Array {
  const b = bank0(ex);
  const samples: Sf2Sample[] = [];
  const byWave = new Map<string, number>();
  const insts: Sf2Instrument[] = [];
  for (const n of which) {
    const inst = b.instruments[n];
    if (!inst || n === 0) continue;
    const sounds: Sf2Instrument['sounds'] = [];
    inst.sounds.forEach((s, k) => {
      if (!s) return;
      const key = `${s.wave.base}:${s.wave.used}`;
      let si = byWave.get(key);
      if (si === undefined) {
        const { pcm } = decodeSound(ex, s);
        const l = s.wave.loop;
        si = samples.length;
        samples.push({
          name: `i${n}s${k}`,
          pcm,
          rate: b.sampleRate,
          rootKey: s.keyMap.keyBase,
          loop: l && l.end <= pcm.length && l.start < l.end ? { start: l.start, end: l.end } : undefined,
        });
        byWave.set(key, si);
      }
      sounds.push({ sample: si, keyMap: s.keyMap, envelope: s.envelope, samplePan: s.samplePan, sampleVolume: s.sampleVolume });
    });
    insts.push({ number: n, name: `Instrument ${n}`, volume: inst.volume, sounds });
  }
  return writeSf2('Conker bank', insts, samples);
}

function seqSeconds(tempos: { tick: number; usPerQuarter: number }[], division: number, length: number): number {
  // src: src/libultra/audio/n_csplayer.c:__n_setUsptFromTempo (uspt = (s32)(tempo * qnpt))
  let us = 0;
  let at = 0;
  let uspt = 488;
  for (const t of [...tempos].sort((a, b) => a.tick - b.tick)) {
    if (t.tick > length) break;
    us += (t.tick - at) * uspt;
    at = t.tick;
    uspt = Math.trunc(t.usPerQuarter / division);
  }
  us += (length - at) * uspt;
  return us / 1e6;
}

function eventText(e: SeqEvent): string {
  switch (e.kind) {
    case 'note':
      return `note ${e.key} vel ${e.vel} dur ${e.dur}`;
    case 'midi': {
      const t = e.status & 0xf0;
      if (t === 0xb0) return `controller ${e.b1} = ${e.b2}`;
      if (t === 0xc0) return `program ${e.b1}`;
      if (t === 0xe0) return `pitch bend ${((e.b2 << 7) | e.b1) - 8192}`;
      if (t === 0xd0) return `channel pressure ${e.b1}`;
      if (t === 0xa0) return `key pressure ${e.b1} ${e.b2}`;
      if (t === 0x80) return `note off ${e.b1}`;
      return `status ${e.status.toString(16)} ${e.b1} ${e.b2}`;
    }
    case 'tempo':
      return `tempo ${e.usPerQuarter} us/quarter (${(60e6 / e.usPerQuarter).toFixed(1)} bpm)`;
    case 'loopStart':
      return `loop ${e.num} start`;
    case 'loopEnd':
      return `loop end (count ${e.curCount === 0xff ? 'forever' : e.curCount})`;
    case 'end':
      return 'end of track';
  }
}

// ---- the table entries ----------------------------------------------------------------------------

/** Entry 0: the ALBankFile. */
export const audioBankFile: FormatModule<BankValue> = {
  id: 'audio-bankfile',
  label: 'Sound bank (ALBankFile)',
  category: 'sounds',
  match: (a, ex) => audioEntryOf(a, ex) === 0,
  describe: () => ({ label: 'Audio · sound bank (ALBankFile)', name: 'ALBankFile' }),
  decode(b, _a, ex) {
    const bf = bankOf(ex);
    const bank = bf.banks[0];
    const by = sequencesByProgram(ex);
    return {
      value: {
        kind: 'bank',
        revision: bf.revision,
        sampleRate: bank?.sampleRate ?? 0,
        instCount: bank?.instCount ?? 0,
        banks: bf.banks.length,
        instruments: (bank?.instruments ?? []).map((i) => (i ? instInfo(i) : null)),
        usedBy: Object.fromEntries(by),
      },
      covered: bf.covered0,
      padding: bf.padding0.filter((r) => r.end <= b.length),
      warnings: bf.warnings.length ? bf.warnings.slice(0, 50) : undefined,
      links: [
        { id: audioAsset(ex, 1).id, rel: 'bank data' },
        { id: audioAsset(ex, 2).id, rel: 'wave ROM' },
        { id: audioAsset(ex, 3).id, rel: 'sequences' },
      ],
    };
  },
  exporters: [
    {
      id: 'sf2',
      label: 'SoundFont (.sf2)',
      run: (v, _a, ex) => [fileOf('conker_bank.sf2', bankSf2(ex, v.instruments.map((_, i) => i)), 'audio/x-soundfont')],
    },
    {
      id: 'json',
      label: 'Bank JSON',
      run: (v) => [fileOf('conker_bank.json', new TextEncoder().encode(JSON.stringify(v, null, 1)), 'application/json')],
    },
    {
      id: 'wav-all',
      label: 'All samples (WAV)',
      run: (v, _a, ex) => {
        const b = bank0(ex);
        const out: ExportFile[] = [];
        b.instruments.forEach((inst, n) => {
          inst?.sounds.forEach((s, k) => {
            if (!s) return;
            const p = playable(ex, s, '', k, n === 0);
            out.push(fileOf(n === 0 ? `sfx/snd_${k}.wav` : `instruments/inst_${n}_sound_${k}.wav`, wavOf(p, n === 0), 'audio/wav'));
          });
        });
        void v;
        return out;
      },
    },
  ],
};

/** Entry 1: the bank data (instrument and sound-effect blobs). */
export const audioBankData: FormatModule<ListValue> = {
  id: 'audio-bankdata',
  label: 'Sound bank data',
  category: 'sounds',
  match: (a, ex) => audioEntryOf(a, ex) === 1,
  describe: () => ({ label: 'Audio · bank data (instruments and sound effects)', name: 'bankAddress' }),
  decode(_b, _a, ex) {
    const bf = bankOf(ex);
    const bank = bank0(ex);
    const rows: ListValue['rows'] = [];
    const inst0 = bank.instruments[0];
    let sfxBytes = 0;
    inst0?.soundBlobs?.forEach((bl) => bl && (sfxBytes += bl.size));
    for (const inst of bank.instruments) {
      if (!inst || inst.index === 0) continue;
      rows.push({ id: instId(inst.index), cells: [`Instrument ${inst.index}`, `0x${inst.at.toString(16)}`, inst.extent ?? 0, inst.dmaSize ?? 0, inst.sounds.length] });
    }
    return {
      value: {
        kind: 'list',
        title: 'Bank data',
        columns: ['Blob', 'Offset', 'Bytes', 'DMA size', 'Sounds'],
        rows,
        summary: [
          `${inst0?.sounds.length ?? 0} sound-effect blobs (${sfxBytes} bytes, instrument 0) and ${rows.length} instrument blobs.`,
          'Each blob is fetched from ROM on first use (audio_fetchBank); offsets inside it are relative to the blob.',
        ],
      },
      covered: bf.covered1,
      padding: bf.padding1,
      links: [{ id: audioAsset(ex, 0).id, rel: 'bank file' }],
    };
  },
  derive(a, ex) {
    const bank = bank0(ex);
    const out: Asset[] = [];
    for (const inst of bank.instruments) {
      if (!inst || inst.index === 0 || inst.where !== 'data') continue;
      const start = a.rom.start + inst.at;
      out.push({
        id: instId(inst.index),
        label: `Instrument ${inst.index}`,
        category: 'music',
        format: 'audio-inst',
        rom: { start, end: start + (inst.extent ?? 0x10) },
        compressed: false,
        src: ['src/libultra/audio/n_seqplayer.c:audio_loadChannelProgram', 'src/init/Audio/AudioMgr/audiomgr.c:audio_updateBanks'],
        note: `program ${inst.index & 127}, bank ${inst.index >> 7} (controller 0x20)`,
      });
    }
    return out;
  },
};

/** Entry 2: the wave ROM (ADPCM sample data). */
export const audioWaveRom: FormatModule<ListValue> = {
  id: 'audio-waverom',
  label: 'Wave ROM (VADPCM samples)',
  category: 'sounds',
  match: (a, ex) => audioEntryOf(a, ex) === 2,
  describe: () => ({ label: 'Audio · wave ROM (sample data)', name: 'waveRom' }),
  decode(b, _a, ex) {
    const bf = bankOf(ex);
    const covered = mergeRanges(bf.waves.map((w) => ({ start: w.range.start, end: Math.min(b.length, w.range.end) })));
    const warnings: string[] = [];
    for (const w of bf.waves) if (w.range.end > b.length) warnings.push(`wave 0x${w.range.start.toString(16)} (${w.users[0]}) runs past the wave ROM`);
    const padding = zeroGaps(b, covered, 16);
    const rows = bf.waves.slice(0, 4000).map((w) => {
      const u = w.users[0];
      const id = u.startsWith('sound ') ? sfxId(Number(u.split(' ')[1])) : instId(Number(u.split(' ')[1]));
      return { id, cells: [`0x${w.range.start.toString(16)}`, w.range.end - w.range.start, w.users.join(', ')] };
    });
    return {
      value: {
        kind: 'list',
        title: 'Wave ROM',
        columns: ['Offset', 'Bytes', 'Used by'],
        rows,
        summary: [
          `${bf.waves.length} wave ranges, ${covered.reduce((n, r) => n + r.end - r.start, 0)} of ${b.length} bytes; the gaps are zero fill (alignment, and the bytes past the last whole 9-byte frame).`,
        ],
      },
      covered,
      padding,
      warnings: warnings.length ? warnings.slice(0, 50) : undefined,
    };
  },
  derive(a, ex) {
    const inst0 = bank0(ex).instruments[0];
    const out: Asset[] = [];
    inst0?.sounds.forEach((s, k) => {
      if (!s) return;
      const start = a.rom.start + s.wave.base;
      const end = Math.min(a.rom.end, start + s.wave.used);
      out.push({
        id: sfxId(k),
        label: `Sound effect ${k}`,
        category: 'sounds',
        format: 'audio-sound',
        rom: { start, end: Math.max(start, end) },
        compressed: false,
        src: ['src/libultra/audio/n_sndplayer.c:_n_handleEvent', 'src/init/Audio/AdpcmLoad/adpcmload.c:n_alAdpcmPull'],
      });
    });
    return out;
  },
};

/** Entry 3: the ALSeqFile. */
export const audioSeqFile: FormatModule<ListValue> = {
  id: 'audio-seqfile',
  label: 'Sequence file (ALSeqFile)',
  category: 'music',
  match: (a, ex) => audioEntryOf(a, ex) === 3,
  describe: () => ({ label: 'Audio · sequences (ALSeqFile)', name: 'ALSeqFile' }),
  decode(b, _a, ex) {
    const sf = seqFileOf(ex);
    const covered: Range[] = [{ start: 0, end: 4 + sf.entries.length * 8 }];
    const warnings: string[] = [];
    const rows: ListValue['rows'] = [];
    for (const e of sf.entries) {
      try {
        const s = sequenceOf(ex, e.index);
        for (const r of s.covered) covered.push({ start: e.offset + r.start, end: e.offset + r.end });
        if (s.warnings.length) warnings.push(`sequence ${e.index}: ${s.warnings[0]}`);
        const unread = e.len - rangeBytes(s.covered);
        if (unread) warnings.push(`sequence ${e.index}: ${unread} bytes of its range are not read by any track`);
        rows.push({ id: seqId(e.index), cells: [e.index, `0x${e.offset.toString(16)}`, e.len, s.tracks.length, s.division] });
      } catch (err) {
        warnings.push(`sequence ${e.index}: ${(err as Error).message}`);
      }
    }
    const merged = mergeRanges(covered);
    // Sequences start 4-aligned and the file is padded to 8 bytes: the 1-3 bytes before each
    // sequence and the 1-7 after the last are stale leftovers no ALSeqData range includes. Padding
    // is taken only from bytes outside the header and every [offset, offset + len), so unread bytes
    // inside a sequence stay uncovered (and are warned about above).
    const owned = mergeRanges([covered[0], ...sf.entries.filter((e) => e.len > 0).map((e) => ({ start: e.offset, end: Math.min(b.length, e.offset + e.len) }))]);
    const padding = gapsUnder(b.length, owned, 4, 8);
    return {
      value: {
        kind: 'list',
        title: 'Sequences',
        columns: ['#', 'Offset', 'Bytes', 'Tracks', 'Division'],
        rows,
        summary: [`${sf.entries.length} sequences (revision 'S1').`, 'Each sequence is read from ROM into a player buffer when it starts (audio_playSequence).'],
      },
      covered: merged,
      padding,
      warnings: warnings.length ? warnings.slice(0, 50) : undefined,
    };
  },
  derive(a, ex) {
    const sf = seqFileOf(ex);
    return sf.entries
      .filter((e) => e.len > 0 && e.offset + e.len <= a.rom.end - a.rom.start)
      .map((e) => ({
        id: seqId(e.index),
        label: `Sequence ${e.index}`,
        category: 'music' as const,
        format: 'audio-seq',
        rom: { start: a.rom.start + e.offset, end: a.rom.start + e.offset + e.len },
        compressed: false,
        src: SRC_SEQ,
      }));
  },
  exporters: [
    {
      id: 'mid-all',
      label: 'All sequences (MIDI)',
      run: (_v, _a, ex) =>
        seqFileOf(ex).entries.flatMap((e) => {
          try {
            return [fileOf(`seq_${e.index}.mid`, sequenceToMidi(sequenceOf(ex, e.index), `Sequence ${e.index}`), 'audio/midi')];
          } catch {
            return [];
          }
        }),
    },
  ],
};

/** Gaps shorter than `max` between `owned` ranges, and a tail shorter than `maxTail` (alignment). */
function gapsUnder(len: number, owned: Range[], max: number, maxTail: number): Range[] {
  const out: Range[] = [];
  let at = 0;
  for (const r of owned) {
    if (r.start > at && r.start - at < max) out.push({ start: at, end: r.start });
    at = Math.max(at, r.end);
  }
  if (len > at && len - at < maxTail) out.push({ start: at, end: len });
  return out;
}

// ---- derived assets ---------------------------------------------------------------------------------

/** snd/<k>: one sound effect (instrument 0, sound k). */
export const audioSound: FormatModule<SoundValue> = {
  id: 'audio-sound',
  label: 'Sound effect (VADPCM)',
  match: () => false,
  decode(b, a, ex) {
    const k = Number(a.id.split('/')[1]);
    const inst0 = bank0(ex).instruments[0];
    const s = inst0?.sounds[k];
    if (!s) throw new Error(`sound effect ${k} did not parse`);
    const p = playable(ex, s, a.id, k, true);
    const shared = bankOf(ex).waves.find((w) => w.range.start === s.wave.base && w.range.end === s.wave.base + s.wave.used);
    const warnings: string[] = [];
    if (p.loopCheck && 'error' in p.loopCheck) warnings.push(p.loopCheck.error);
    return {
      value: {
        kind: 'sound',
        label: a.label,
        sound: p,
        sharedWith: (shared?.users ?? []).filter((u) => u !== `sound ${k}`),
      },
      covered: [{ start: 0, end: b.length }],
      warnings: warnings.length ? warnings : undefined,
      links: [{ id: audioAsset(ex, 0).id, rel: 'bank file' }],
    };
  },
  exporters: [
    { id: 'wav', label: 'WAV', run: (v, a) => [fileOf(`${a.id.replace('/', '_')}.wav`, wavOf(v.sound, true), 'audio/wav')] },
    {
      // The sound player plays a sound effect at keyBase/detune's ratio of the output rate
      // (sfxRatio); this WAV bakes that ratio into its sample rate so any player sounds like the game.
      id: 'wav-game',
      label: 'WAV (game pitch)',
      run: (v, a) => [fileOf(`${a.id.replace('/', '_')}_game.wav`, wavOf({ ...v.sound, rate: Math.round(v.sound.rate * v.sound.ratio) }, true, false), 'audio/wav')],
    },
  ],
};

/** inst/<n>: one instrument and its sounds. */
export const audioInstrument: FormatModule<InstrumentValue> = {
  id: 'audio-inst',
  label: 'Instrument (ALInstrument)',
  match: () => false,
  decode(b, a, ex) {
    const n = Number(a.id.split('/')[1]);
    const inst = bank0(ex).instruments[n];
    if (!inst) throw new Error(`instrument ${n} did not parse`);
    const warnings: string[] = [];
    const sounds = inst.sounds.map((s, k) => {
      if (!s) return null;
      const p = playable(ex, s, a.id, k, false);
      if (p.loopCheck && 'error' in p.loopCheck) warnings.push(`sound ${k}: ${p.loopCheck.error}`);
      return p;
    });
    const usedBy = sequencesByProgram(ex).get(n) ?? [];
    return {
      value: { kind: 'instrument', info: instInfo(inst), sounds, usedBy },
      covered: [{ start: 0, end: b.length }],
      warnings: warnings.length ? warnings : undefined,
      links: usedBy.map((s) => ({ id: seqId(s), rel: 'used by' })),
    };
  },
  exporters: [
    {
      id: 'wav',
      label: 'WAV (each sound)',
      run: (v, a) => v.sounds.flatMap((s, k) => (s ? [fileOf(`${a.id.replace('/', '_')}_sound_${k}.wav`, wavOf(s, false), 'audio/wav')] : [])),
    },
    { id: 'sf2', label: 'SoundFont (.sf2)', run: (v, a, ex) => [fileOf(`${a.id.replace('/', '_')}.sf2`, bankSf2(ex, [v.info.index]), 'audio/x-soundfont')] },
  ],
};

/** seq/<n>: one compact MIDI sequence. */
export const audioSequence: FormatModule<SequenceValue> = {
  id: 'audio-seq',
  label: 'Sequence (compact MIDI)',
  match: () => false,
  decode(b, a, ex) {
    const index = Number(a.id.split('/')[1]);
    const s = sequenceOf(ex, index);
    const tempos: SequenceValue['tempos'] = [];
    const loops: SequenceValue['loops'] = [];
    const listing: SequenceValue['listing'] = [];
    let nNotes = 0;
    for (const t of s.tracks) for (const e of t.events) if (e.kind === 'note') nNotes++;
    const notes = new Int32Array(nNotes * 5);
    let ni = 0;
    const tracks: SeqTrackInfo[] = s.tracks.map((t) => {
      const info: SeqTrackInfo = { track: t.track, events: t.events.length, notes: 0, controllers: 0, programs: [], pitchBends: 0, loops: 0, backrefs: t.backrefs, endTick: t.endTick };
      let bankSel = 0;
      t.events.forEach((e, i) => {
        if (i < 400) listing.push({ track: t.track, tick: e.tick, text: eventText(e) });
        if (e.kind === 'note') {
          info.notes++;
          notes.set([e.tick, e.dur, e.key, e.vel, t.track], ni);
          ni += 5;
        } else if (e.kind === 'midi') {
          const ty = e.status & 0xf0;
          if (ty === 0xb0) {
            info.controllers++;
            if (e.b1 === 0x20) bankSel = e.b2;
          } else if (ty === 0xc0) info.programs.push(bankSel * 128 + e.b1);
          else if (ty === 0xe0) info.pitchBends++;
        } else if (e.kind === 'tempo') tempos.push({ tick: e.tick, usPerQuarter: e.usPerQuarter });
        else if (e.kind === 'loopStart') {
          info.loops++;
          loops.push({ tick: e.tick, track: t.track, kind: 'start', num: e.num });
        } else if (e.kind === 'loopEnd') loops.push({ tick: e.tick, track: t.track, kind: 'end' });
      });
      info.programs = [...new Set(info.programs)];
      return info;
    });
    const programs = programsOf(s);
    const instCount = bank0(ex).instCount;
    const warnings = [...s.warnings];
    for (const p of programs) if (p >= instCount) warnings.push(`program ${p} is past the bank's ${instCount} instruments (the player ignores it)`);
    listing.sort((x, y) => x.tick - y.tick || x.track - y.track);
    return {
      value: {
        kind: 'sequence',
        index,
        division: s.division,
        length: s.length,
        seconds: seqSeconds(tempos, s.division, s.length),
        tempos,
        tracks,
        notes,
        loops,
        programs,
        listing: listing.slice(0, 2000),
      },
      covered: s.covered.filter((r) => r.end <= b.length),
      warnings: warnings.length ? warnings : undefined,
      links: programs.filter((p) => p > 0 && p < instCount).map((p) => ({ id: instId(p), rel: 'instrument' })),
    };
  },
  exporters: [
    {
      id: 'mid',
      label: 'MIDI (.mid)',
      run: (v, a, ex) => [fileOf(`${a.id.replace('/', '_')}.mid`, sequenceToMidi(sequenceOf(ex, v.index), a.label), 'audio/midi')],
    },
  ],
};

export const AUDIO_FORMATS: FormatModule[] = [
  audioBankFile as FormatModule,
  audioBankData as FormatModule,
  audioWaveRom as FormatModule,
  audioSeqFile as FormatModule,
  audioSound as FormatModule,
  audioInstrument as FormatModule,
  audioSequence as FormatModule,
];

export type AudioDecoded = Decoded<BankValue | ListValue | SoundValue | InstrumentValue | SequenceValue>;
