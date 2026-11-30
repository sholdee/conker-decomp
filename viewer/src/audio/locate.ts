// Finds what the audio engine needs in a ROM: the audio bank's four files and the audio microcode.
//
// Nothing here is version-specific: the bank is found by its file headers and the microcode by its
// structure, so the same code serves US, EU, the debug prototype and ECTS (whose audio bank is 0x18).
// The game side: init/Audio/SeqPlayer/seqplayer.c:audio_init (the bank files) and
// init/Audio/AudioMgr/audiomgr.c:audio_handleFrame (the microcode addresses of the audio task).

import { s32, u16, u32 } from '../core/bytes.ts';
import { unrzip } from '../core/rzip.ts';

/** Reads `length` ROM bytes at `start` (big-endian ROM order). May be asynchronous. */
export type RomReader = (start: number, length: number) => Uint8Array | Promise<Uint8Array>;

export interface AudioLayout {
  /** Root-table index of the audio bank (0x17 in the retail and debug ROMs, 0x18 in ECTS). */
  bank: number;
  /** ROM range and compression of the bank's files 0-3: bank file, instrument data, wave table, sequences. */
  files: { start: number; size: number; compressed: boolean }[];
  /** ROM offset of rspboot (0xD0 bytes); the audio microcode text follows it. */
  ucodeBoot: number;
  /** Length of the microcode text: both overlays (see UcodeOverlay). */
  ucodeTextSize: number;
  /** ROM offset of the audio microcode data (DATA_TOTAL bytes; rspboot loads the first DATA_SIZE). */
  ucodeData: number;
  overlays: UcodeOverlay[];
  /** ROM offset and length of gMusicInfo (init/Audio/Tune/tune.c), when found. */
  musicInfo?: { start: number; count: number };
}

/**
 * One part of the microcode text, from the table at the start of the microcode data: {u32 offset into
 * the text; u16 size - 1; u16 IMEM address}. Part 0 is what rspboot loads (IMEM 0x1080). The text is
 * longer than IMEM, so the microcode loads part 1 over the end of part 0 when a command needs it.
 */
export interface UcodeOverlay {
  offset: number;
  size: number;
  address: number;
}

/** Everything the engine reads from the ROM, as byte slices. Holds game data: never store or send it. */
export interface AudioPack {
  layout: AudioLayout;
  /** The unpacked bank file (an ALBankFile). */
  bankFile: Uint8Array;
  /** ROM slices the engine reads on demand: instrument data, wave table, sequences. */
  slices: { start: number; bytes: Uint8Array }[];
  /** rspboot and the whole microcode text (at least 0xD0 + 0xF80 bytes: rspboot always copies 0xF80). */
  ucodeText: Uint8Array;
  /** The microcode data: DATA_TOTAL bytes (what rspboot loads and the tables after it). */
  ucodeData: Uint8Array;
  /** PAL timing (EU): VI clock and field rate. */
  pal: boolean;
  /** Per-sequence volume from gMusicInfo, when found. */
  musicVolumes?: number[];
}

export const BOOT_SIZE = 0xd0;
/** What rspboot copies to IMEM 0x1080. */
export const BOOT_COPY_SIZE = 0xf80;
/** SP_UCODE_DATA_SIZE: what rspboot copies to DMEM. src: init/Audio/AudioMgr/audiomgr.c:audio_handleFrame */
export const DATA_SIZE = 0x800;
/**
 * The whole microcode data object: gAudioUcodeData is 0xB50 bytes in the US build (conker.us.yaml: the rodata
 * slice 0x2C960-0x2D4B0), and the same 0xB50 bytes are in every version. rspboot loads the first 0x800.
 */
export const DATA_TOTAL = 0xb50;
/** Dispatch table of the microcode: 16 handler addresses (IMEM), 16 bits each, from this data offset. */
export const DISPATCH_OFFSET = 0x10;
/** The init code and data are in the first megabyte of every version. */
const SCAN_END = 0x100000;

const AL_BANK_VERSION = 0x4231; // 'B1'
const AL_SEQBANK_VERSION = 0x5331; // 'S1'

interface Entry {
  start: number;
  size: number;
  compressed: boolean;
}

/**
 * A RomTableEntry table at `base`: {s32 offset; s32 info}. The first entry's offset is the size of the
 * table, offsets are relative to the table, and info holds the size (28 bits) and the compression flag.
 * src: game/Rom/RomTable/romtable.c:rom_getTableEntry (the entry), rom_relocateTable (offsets),
 * rom_loadInto (the info word)
 */
async function readTable(read: RomReader, base: number, max = 64): Promise<Entry[]> {
  const head = await read(base, 8);
  const off0 = s32(head, 0);
  if (off0 <= 0 || off0 % 8 !== 0) return [];
  const n = Math.min(off0 / 8, max);
  const t = await read(base, n * 8);
  const out: Entry[] = [];
  for (let i = 0; i < n; i++) {
    const info = s32(t, i * 8 + 4);
    out.push({ start: base + s32(t, i * 8), size: info & 0x0fffffff, compressed: ((info >>> 28) & 7) === 1 });
  }
  return out;
}

/**
 * src: init/Audio/AudioMgr/audiomgr.c:audio_handleFrame (ucode_boot = rspbootTextStart, 0xD0 bytes; the
 * audio microcode text follows it).
 * The start of rspboot: the SDK's boot microcode begins `j <start>; addi $at, $zero, 0xFC0;
 * lw $v0, 0x10($at)` (the task header sits at DMEM 0xFC0). The first word's target differs between SDK
 * builds, so only the next two are matched.
 */
function findBoot(code: Uint8Array, base: number): number[] {
  const out: number[] = [];
  for (let o = 0; o + BOOT_SIZE + 8 <= code.length; o += 4) {
    if (u32(code, o + 4) === 0x20010fc0 && u32(code, o + 8) === 0x8c220010) out.push(base + o);
  }
  return out;
}

/**
 * src: init/Audio/AudioMgr/audiomgr.c:audio_handleFrame (ucode_data = gAudioUcodeData).
 * The audio microcode data. It starts with a zero word and, from +0x10, the command dispatch table: IMEM
 * addresses of the handlers, 16 bits each. A candidate must have 16 entries that are word-aligned
 * addresses inside the microcode text (IMEM 0x1080-0x1FFF).
 */
function findData(code: Uint8Array, base: number, after: number): number[] {
  const out: number[] = [];
  for (let o = Math.max(0, after - base) & ~3; o + DATA_SIZE <= code.length; o += 4) {
    if (u32(code, o) !== 0) continue;
    let ok = true;
    for (let i = 0; i < 16 && ok; i++) {
      const a = u16(code, o + DISPATCH_OFFSET + i * 2);
      ok = a >= 0x1080 && a < 0x2000 && (a & 3) === 0;
    }
    if (ok) out.push(base + o);
  }
  return out;
}

/**
 * gMusicInfo: one 16-byte MusicInfo per sequence, {u16 volume; s32 flags; void *update; u8 unkC}. Found
 * as the longest run of records of that shape; `update` is 0 or a pointer into the init or game code.
 * src: init/Audio/Tune/tune.c:MusicInfo (the struct), music_updateChannelVolume (volume is the n_alCSPSetVol
 * volume of the sequence at full fade)
 */
function findMusicInfo(code: Uint8Array, base: number): { start: number; count: number } | undefined {
  const isRecord = (o: number): boolean => {
    const vol = u16(code, o);
    const cb = u32(code, o + 8);
    return (
      vol > 0 && vol <= 0x7fff && u16(code, o + 2) === 0 && u32(code, o + 4) < 0x100 &&
      (cb === 0 || cb >>> 24 === 0x10 || cb >>> 24 === 0x15 || cb >>> 24 === 0x80) &&
      code[o + 12] <= 16 && code[o + 13] === 0 && code[o + 14] === 0 && code[o + 15] === 0
    );
  };
  let best: { start: number; count: number } | undefined;
  for (let o = 0; o + 16 <= code.length; o += 4) {
    if (!isRecord(o)) continue;
    let n = 1;
    while (o + (n + 1) * 16 <= code.length && isRecord(o + n * 16)) n++;
    if (n >= 64 && (!best || n > best.count)) best = { start: base + o, count: n };
    o += (n - 1) * 16;
  }
  return best;
}

/**
 * Finds the audio bank and the audio microcode. `rootTable` is VersionInfo.rootTable.
 * src: init/Audio/SeqPlayer/seqplayer.c:audio_init (files 0-3 of bank 0x17: the bank file, compressed;
 * the instrument data; the wave table; the sequence table)
 */
export async function locateAudio(read: RomReader, rootTable: number): Promise<AudioLayout> {
  let found: { bank: number; files: Entry[] } | undefined;
  const banks = await readTable(read, rootTable);
  for (let b = 0; b < banks.length && !found; b++) {
    if (banks[b].size === 0 || banks[b].compressed) continue;
    const files = await readTable(read, banks[b].start, 8);
    if (files.length < 4 || !files[0].compressed || files[3].compressed || files[3].size < 4) continue;
    if (u16(await read(files[3].start, 2), 0) !== AL_SEQBANK_VERSION) continue;
    const packed = await read(files[0].start, files[0].size);
    let bankFile: Uint8Array;
    try {
      bankFile = unrzip(packed);
    } catch {
      continue;
    }
    if (u16(bankFile, 0) === AL_BANK_VERSION) found = { bank: b, files: files.slice(0, 4) };
  }
  if (!found) throw new Error('audio bank not found: no bank holds a B1 bank file and an S1 sequence table');

  const code = await read(0, SCAN_END);
  const boots = findBoot(code, 0);
  if (boots.length !== 1) throw new Error(`audio microcode: ${boots.length} rspboot candidates`);
  const datas = findData(code, 0, boots[0] + BOOT_SIZE);
  if (datas.length !== 1) throw new Error(`audio microcode: ${datas.length} data candidates`);
  const d = datas[0];
  const overlays: UcodeOverlay[] = [0, 8].map((o) => ({ offset: u32(code, d + o), size: u16(code, d + o + 4) + 1, address: u16(code, d + o + 6) }));
  if (overlays[0].offset !== 0 || overlays[0].address !== 0x1080) throw new Error('audio microcode: unexpected overlay table');
  const ucodeTextSize = Math.max(...overlays.map((v) => v.offset + v.size));
  return { bank: found.bank, files: found.files, ucodeBoot: boots[0], ucodeTextSize, ucodeData: d, overlays, musicInfo: findMusicInfo(code, 0) };
}

/** Reads everything the engine needs. With a ROM in memory, pass `(s, n) => rom.subarray(s, s + n)`. */
export async function loadAudioPack(read: RomReader, rootTable: number, pal: boolean): Promise<AudioPack> {
  const layout = await locateAudio(read, rootTable);
  const [f0, f1, f2, f3] = layout.files;
  const slices = [];
  for (const f of [f1, f2, f3]) slices.push({ start: f.start, bytes: await read(f.start, f.size) });
  let musicVolumes: number[] | undefined;
  if (layout.musicInfo) {
    const t = await read(layout.musicInfo.start, layout.musicInfo.count * 16);
    musicVolumes = Array.from({ length: layout.musicInfo.count }, (_, i) => u16(t, i * 16));
  }
  return {
    layout,
    bankFile: unrzip(await read(f0.start, f0.size)),
    slices,
    ucodeText: await read(layout.ucodeBoot, Math.min(0x2000, BOOT_SIZE + Math.max(BOOT_COPY_SIZE, layout.ucodeTextSize))),
    ucodeData: await read(layout.ucodeData, DATA_TOTAL),
    pal,
    musicVolumes,
  };
}
