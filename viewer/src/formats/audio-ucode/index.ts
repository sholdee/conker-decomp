// The RSP microcode of the audio task: rspboot, Rare's audio microcode text and its data.
//
// These are code regions (the coverage report counts them as code, not as decoded assets). The decoder
// reads the two tables at the start of the microcode data that say how the text is used, and the view
// hosts the game synth, which runs this microcode (src/audio/, docs/formats/audio-engine.md).
// src: init/Audio/AudioMgr/audiomgr.c:audio_handleFrame (the task's microcode pointers and sizes).

import type { Decoded } from '../../core/asset.ts';
import { u16, u32 } from '../../core/bytes.ts';
import type { FormatModule } from '../../core/format.ts';
import { DISPATCH_OFFSET, type UcodeOverlay } from '../../audio/locate.ts';
import { buildListing } from '../code/analyze.ts';
import { exportS } from '../code/index.ts';
import type { CodeListing } from '../code/types.ts';

export interface AudioUcode {
  part: 'boot' | 'text' | 'data';
  /** Instruction words in the region (boot, text). */
  words?: number;
  /** Data: the two parts of the text ({u32 offset; u16 size - 1; u16 IMEM address} each). */
  overlays?: UcodeOverlay[];
  /** Data: IMEM address of the handler of each of the 16 commands. */
  dispatch?: number[];
  /** The RSP (or, for the data, hex and table) listing of the region, as the code view shows it. */
  listing?: CodeListing;
}

/**
 * What each command is, from the C that emits it (include/2.0L/PR/abi.h, libultra/audio/n_abi.h) and, for
 * the three that the SDK's n_audio microcode does not have, from Rare's C.
 */
export const COMMANDS: { name: string; note: string }[] = [
  { name: 'Rare: scale', note: 'scales a DMEM buffer by gain / count (n_auxbus.c, voicelowpass.c); A_SPNOOP in the SDK' },
  { name: 'A_ADPCM', note: 'decode ADPCM frames (adpcmload.c)' },
  { name: 'A_CLEARBUFF', note: 'zero a DMEM buffer' },
  { name: 'A_ENVMIXER', note: 'volume envelope and pan into the dry and wet buses (n_env.c)' },
  { name: 'A_LOADBUFF', note: 'RDRAM to DMEM: sample data, reverb delay line' },
  { name: 'A_RESAMPLE', note: 'pitch shift (n_resample.c, n_reverb.c)' },
  { name: 'A_SAVEBUFF', note: 'DMEM to RDRAM: output, reverb delay line' },
  { name: 'Rare: MP3', note: 'emitted by game/Audio/Mp3Player only; runs the second part of the text. A_SEGMENT in the SDK' },
  { name: 'Rare: MP3', note: 'emitted by game/Audio/Mp3Player only. A_SETBUFF in the SDK' },
  { name: 'A_SETVOL', note: 'envelope mixer volumes, targets and rates' },
  { name: 'A_DMEMMOVE', note: 'copy inside DMEM' },
  { name: 'A_LOADADPCM', note: 'load a 16-bit coefficient table: ADPCM predictors or low-pass coefficients' },
  { name: 'A_MIXER', note: 'mix one DMEM buffer into another with a gain' },
  { name: 'A_INTERLEAVE', note: 'interleave left and right into the output buffer' },
  { name: 'A_POLEF', note: 'pole (low-pass) filter (n_reverb.c, n_mainbus.c, voicelowpass.c)' },
  { name: 'A_SETLOOP', note: 'address of the ADPCM loop state' },
];

const PARTS: Record<string, AudioUcode['part']> = {
  'fixed/rspboot': 'boot',
  'fixed/audio_ucode': 'text',
  'fixed/audio_ucode_data': 'data',
};

export const audioUcode: FormatModule<AudioUcode> = {
  id: 'audio-ucode',
  label: 'Audio microcode',
  match: (a) => a.id in PARTS,
  async decode(b, a, ex): Promise<Decoded<AudioUcode>> {
    const part = PARTS[a.id];
    // The disassembly, as the code view builds it for every code region (src/formats/code/space.ts plans
    // these three parts of the init data block).
    const listing = await buildListing(ex, a.id);
    if (part !== 'data') return { value: { part, words: b.length >> 2, listing }, covered: [] };
    const overlays = [0, 8].map((o) => ({ offset: u32(b, o), size: u16(b, o + 4) + 1, address: u16(b, o + 6) }));
    const dispatch = Array.from({ length: 16 }, (_, i) => u16(b, DISPATCH_OFFSET + i * 2));
    const warnings = dispatch.every((x) => x >= 0x1080 && x < 0x2000 && (x & 3) === 0) ? undefined : ['dispatch table entries are not IMEM addresses'];
    return {
      value: { part, overlays, dispatch, listing },
      covered: [{ start: 0, end: 0x10 }, { start: DISPATCH_OFFSET, end: DISPATCH_OFFSET + 32 }],
      warnings,
      links: [{ id: 'fixed/audio_ucode', rel: 'microcode text' }],
    };
  },
  exporters: [
    {
      id: 'asm',
      label: 'Disassembly .s',
      run: (v, a) => (v.listing ? exportS.run(v.listing, a) : []),
    },
  ],
};
