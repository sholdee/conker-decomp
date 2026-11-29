// Shared state of the audio formats: where the audio bank is, and the parsed bank and sequence file
// (memoized per ROM with Explorer.memo, since every derived sound/instrument/sequence reads them).

import type { Asset } from '../../core/asset.ts';
import type { Explorer } from '../../core/explorer.ts';
import { pathId } from '../../core/romtable.ts';
import { parseBankFile, type BankFile, type Sound } from './bank.ts';
import { parseSeqFile, parseSequence, programsOf, type SeqFile, type Sequence } from './seq.ts';
import { decodeAdpcm, decodeLoopPass, decodeRaw16 } from './vadpcm.ts';
import { AL_ADPCM_WAVE } from './bank.ts';

/**
 * The root-table bank of the audio files. Retail and debug: 0x17 (seqplayer.c:audio_init loads
 * rom_findPath(0, 2, 0x17, n)). The ECTS prototype's tables are shifted by one: its "B1" bank file
 * and "S1" sequence file are entries 0 and 3 of bank 0x18 (found by their magic; its code is not
 * decompiled).
 */
export function audioBankNo(ex: Explorer): number {
  return ex.version.id === 'ects' ? 0x18 : 0x17;
}

export type AudioEntry = 0 | 1 | 2 | 3;

/** Which audio file an asset is (0 bank file, 1 bank data, 2 wave ROM, 3 sequence file), if any. */
export function audioEntryOf(a: Asset, ex: Explorer): AudioEntry | undefined {
  const p = a.path;
  if (!p || p.length !== 2 || p[0] !== audioBankNo(ex) || p[1] > 3) return undefined;
  return p[1] as AudioEntry;
}

export function audioAsset(ex: Explorer, entry: AudioEntry): Asset {
  const id = pathId([audioBankNo(ex), entry]);
  const a = ex.asset(id);
  if (!a) throw new Error(`audio file ${id} is missing`);
  return a;
}

export function bankOf(ex: Explorer): BankFile {
  return ex.memo('audio:bank', () => parseBankFile(ex.unpacked(audioAsset(ex, 0)), ex.unpacked(audioAsset(ex, 1))));
}

export function seqFileOf(ex: Explorer): SeqFile {
  return ex.memo('audio:seqfile', () => parseSeqFile(ex.unpacked(audioAsset(ex, 3))));
}

export function sequenceOf(ex: Explorer, index: number): Sequence {
  return ex.memo(`audio:seq:${index}`, () => {
    const e = seqFileOf(ex).entries[index];
    if (!e) throw new Error(`no sequence ${index}`);
    const b = ex.unpacked(audioAsset(ex, 3));
    if (e.offset + e.len > b.length || e.len < 0) throw new Error(`sequence ${index} (0x${e.offset.toString(16)}+${e.len}) is outside the sequence file`);
    return parseSequence(b.subarray(e.offset, e.offset + e.len));
  });
}

/** Instrument number -> the sequences whose program changes select it. */
export function sequencesByProgram(ex: Explorer): Map<number, number[]> {
  return ex.memo('audio:programs', () => {
    const m = new Map<number, number[]>();
    for (const e of seqFileOf(ex).entries) {
      let progs: number[] = [];
      try {
        progs = programsOf(sequenceOf(ex, e.index));
      } catch {
        /* reported by the sequence's own decode */
      }
      for (const p of progs) (m.get(p) ?? m.set(p, []).get(p)!).push(e.index);
    }
    return m;
  });
}

export const sfxId = (k: number) => `snd/${k}`;
export const instId = (n: number) => `inst/${n}`;
export const seqId = (n: number) => `seq/${n}`;

/** PCM and loop facts of a sound, decoded from the wave ROM. */
export interface SoundPcm {
  pcm: Int16Array;
  /** For an ADPCM loop: how the game's loop pass (from the stored state) compares with the linear decode. */
  loopCheck?: { maxDiff: number } | { error: string };
  /** Zero samples appended after the wave data because the loop ends past it (see decodeSound). */
  padded?: number;
}

// src: src/init/Audio/AdpcmLoad/adpcmload.c:n_alAdpcmPull
export function decodeSound(ex: Explorer, s: Sound): SoundPcm {
  const wave = ex.unpacked(audioAsset(ex, 2));
  const w = s.wave;
  if (w.base + w.used > wave.length) throw new Error(`wave data 0x${w.base.toString(16)}+${w.used} is outside the wave ROM`);
  if (w.type !== AL_ADPCM_WAVE) return { pcm: decodeRaw16(wave, w.base, w.samples) };
  let pcm = decodeAdpcm(wave, w.base, w.used / 9, w.book!);
  let loopCheck: SoundPcm['loopCheck'];
  let padded: number | undefined;
  if (w.loop?.state) {
    const n = pcm.length;
    if (w.loop.start >= w.loop.end || w.loop.start >= n) {
      loopCheck = { error: `loop ${w.loop.start}-${w.loop.end} does not fit the ${n} samples` };
    } else {
      // A loop may end past the wave data (one sound effect does). The game plays zeros there: the
      // DMA is cut at the table's end and the rest of the buffer is cleared (overFlow / nOver ->
      // aClearBuffer), and it still jumps back at loop.end. So the PCM is zero-padded to loop.end.
      // src: src/init/Audio/AdpcmLoad/adpcmload.c:n_alAdpcmPull
      if (w.loop.end > n) {
        padded = w.loop.end - n;
        const p = new Int16Array(w.loop.end);
        p.set(pcm);
        pcm = p;
      }
      // The loop pass is checked over the decoded data only (past it both are zeros).
      const end = Math.min(w.loop.end, n);
      const pass = decodeLoopPass(wave, w.base, { start: w.loop.start, end, state: w.loop.state }, w.book!);
      let d = 0;
      for (let i = 0; i < pass.length; i++) d = Math.max(d, Math.abs(pass[i] - pcm[w.loop.start + i]));
      loopCheck = { maxDiff: d };
    }
  }
  return { pcm, loopCheck, padded };
}

/** The pitch ratio the game plays a sound effect at (sound player, n_sndplayer.c). */
// src: src/libultra/audio/n_sndplayer.c:_n_handleEvent (case 0x4000: ratio = alCents2Ratio(keyBase * 100 + detune - 6000);
//      the detune is left out when keyMax bit 0x20 is set)
export function sfxRatio(s: Sound): number {
  const cents = s.keyMap.keyBase * 100 + (s.keyMap.keyMax & 0x20 ? 0 : s.keyMap.detune) - 6000;
  return Math.pow(2, cents / 1200);
}
