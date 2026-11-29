// The two ROM structure assets that are not content: the cartridge header (fixed/header, ROM 0x0-0x40) and the
// game code page table (game/header, rzip versions only). Spec: docs/formats/containers.md, "ROM header" and
// "Game code block".

import type { Range } from '../../core/bytes.ts';
import { u32 } from '../../core/bytes.ts';
import type { FormatModule } from '../../core/format.ts';
import { GAME_CODE_VRAM } from '../../core/gamecode.ts';

// ---- the cartridge header ------------------------------------------------------------------------

/** One field of the 64-byte header: where it is, its value, and who reads it. */
export interface HeaderField {
  offset: number;
  size: number;
  name: string;
  /** The value as text (hex, decoded ASCII, ...). */
  value: string;
  meaning: string;
  /** What reads the field ('none' for the reserved words). */
  reader: string;
}

export interface RomHeader {
  kind: 'header';
  fields: HeaderField[];
  /** PI domain 1 timing from word 0 (the four PI_BSD_DOM1_* registers). */
  pi: { latency: number; pulseWidth: number; pageSize: number; release: number };
  /** Header word 4 with the low nibble masked, as osInitialize uses it; 0 = keep OS_CLOCK_RATE. */
  clockRate: number;
  entry: number;
  crc: { stored: [number, number]; computed: [number, number]; ok: boolean };
  title: string;
  gameCode: string;
  version: number;
}

// CIC-NUS-6105 checksum (tools/n64crc.py:checksums): the IPL3 boot code (fixed/boot) computes it over the first
// 1 MiB after the boot code and hangs when it differs from header words 0x10 and 0x14.
const SEED_6105 = 0xdf26f436;
export function cic6105Checksums(rom: Uint8Array): [number, number] {
  let t1 = SEED_6105, t2 = SEED_6105, t3 = SEED_6105, t4 = SEED_6105, t5 = SEED_6105, t6 = SEED_6105;
  for (let i = 0x1000; i < 0x101000; i += 4) {
    const d = u32(rom, i);
    if ((t6 + d) >>> 0 < t6) t4 = (t4 + 1) >>> 0;
    t6 = (t6 + d) >>> 0;
    t3 = (t3 ^ d) >>> 0;
    const s = d & 0x1f;
    const r = s ? ((d << s) | (d >>> (32 - s))) >>> 0 : d;
    t5 = (t5 + r) >>> 0;
    t2 = (t2 > d ? t2 ^ r : t2 ^ t6 ^ d) >>> 0;
    t1 = (t1 + ((u32(rom, 0x0750 + (i & 0xff)) ^ d) >>> 0)) >>> 0; // CIC-6105 mixes in the boot code
  }
  return [(t6 ^ t4 ^ t3) >>> 0, (t5 ^ t2 ^ t1) >>> 0];
}

const h8 = (n: number) => '0x' + (n >>> 0).toString(16).toUpperCase().padStart(8, '0');
const ascii = (b: Uint8Array, s: number, e: number) => String.fromCharCode(...b.subarray(s, e));
const allZero = (b: Uint8Array, s: number, e: number) => b.subarray(s, e).every((x) => x === 0);

export function decodeHeader(b: Uint8Array, rom: Uint8Array): { value: RomHeader; covered: Range[]; padding: Range[]; warnings: string[] } {
  const warnings: string[] = [];
  const w0 = u32(b, 0);
  // src: include/2.0L/PR/rcp.h (PI_BSD_DOM1_LAT/PWD/PGS/RLS_REG: [7:0], [7:0], [3:0], [1:0]); the console's boot
  // ROM loads word 0 into these registers before it runs the cartridge's IPL3.
  const pi = { latency: w0 & 0xff, pulseWidth: (w0 >>> 8) & 0xff, pageSize: (w0 >>> 16) & 0xf, release: (w0 >>> 20) & 0x3 };
  // src: src/libultra/os/initialize.c:__osInitialize_common - osPiRawReadIo(4, &clock); clock &= ~0xF;
  const clockRate = u32(b, 4) & ~0xf;
  const entry = u32(b, 8);
  const stored: [number, number] = [u32(b, 0x10), u32(b, 0x14)];
  const computed = cic6105Checksums(rom);
  const ok = stored[0] === computed[0] && stored[1] === computed[1];
  if (!ok) warnings.push(`CRC mismatch: header ${h8(stored[0])} ${h8(stored[1])}, computed ${h8(computed[0])} ${h8(computed[1])}`);
  const title = ascii(b, 0x20, 0x34).replace(/ +$/, '');
  const gameCode = ascii(b, 0x3b, 0x3f);
  const version = b[0x3f];
  const release = u32(b, 0x0c);
  const relText = release >>> 16 ? h8(release) : `${((release >>> 8) / 10).toFixed(1)}${(release & 0xff) >= 0x41 && (release & 0xff) <= 0x5a ? String.fromCharCode(release & 0xff) : '?'}`;
  const ipl3 = 'IPL3';
  const fields: HeaderField[] = [
    { offset: 0x00, size: 4, name: 'piDomain1', value: h8(w0), meaning: `PI timing: latency ${pi.latency}, pulse ${pi.pulseWidth}, page ${pi.pageSize}, release ${pi.release}`, reader: 'console boot ROM' },
    { offset: 0x04, size: 4, name: 'clockRate', value: h8(u32(b, 4)), meaning: clockRate ? `clock rate ${clockRate} Hz` : 'masked to 0: the default 62.5 MHz', reader: 'osInitialize' },
    { offset: 0x08, size: 4, name: 'entryPoint', value: h8(entry), meaning: 'IPL3 copies 1 MiB from ROM 0x1000 here and jumps to it (boot_romEntry)', reader: `${ipl3} 0x558, 0x7C8` },
    { offset: 0x0c, size: 4, name: 'release', value: h8(release), meaning: `libultra ${relText}`, reader: 'none' },
    { offset: 0x10, size: 4, name: 'crc1', value: h8(stored[0]), meaning: `computed ${h8(computed[0])}${stored[0] === computed[0] ? ': match' : ': MISMATCH'} (IPL3 hangs on a mismatch)`, reader: `${ipl3} 0x778` },
    { offset: 0x14, size: 4, name: 'crc2', value: h8(stored[1]), meaning: `computed ${h8(computed[1])}${stored[1] === computed[1] ? ': match' : ': MISMATCH'} (IPL3 hangs on a mismatch)`, reader: `${ipl3} 0x784` },
    { offset: 0x18, size: 8, name: 'reserved18', value: allZero(b, 0x18, 0x20) ? '0' : `${h8(u32(b, 0x18))} ${h8(u32(b, 0x1c))}`, meaning: allZero(b, 0x18, 0x20) ? 'reserved, zero' : 'reserved; not zero here', reader: 'none' },
    { offset: 0x20, size: 20, name: 'title', value: JSON.stringify(ascii(b, 0x20, 0x34)), meaning: 'ASCII, space-filled', reader: 'none' },
    { offset: 0x34, size: 7, name: 'reserved34', value: allZero(b, 0x34, 0x3b) ? '0' : 'not zero', meaning: 'reserved, zero', reader: 'none' },
    { offset: 0x3b, size: 1, name: 'mediaFormat', value: JSON.stringify(gameCode[0]), meaning: "'N': cartridge", reader: 'none' },
    { offset: 0x3c, size: 2, name: 'cartId', value: JSON.stringify(gameCode.slice(1, 3)), meaning: 'two-letter game id', reader: 'none' },
    { offset: 0x3e, size: 1, name: 'region', value: JSON.stringify(gameCode[3]), meaning: ({ E: 'North America', P: 'Europe (PAL)', J: 'Japan' } as Record<string, string>)[gameCode[3]] ?? 'region code', reader: 'none' },
    { offset: 0x3f, size: 1, name: 'version', value: String(version), meaning: 'ROM revision', reader: 'none' },
  ];
  // The reserved words are unused: IPL3 reads only words 0x08, 0x10 and 0x14 (and osInitialize word 0x04), and no
  // load of header words 0x18-0x1F is in the init, game or debugger code of any of the four ROMs
  // (docs/formats/containers.md, "ROM header"). They count as padding; every other byte is a field.
  const padding: Range[] = [{ start: 0x18, end: 0x20 }, { start: 0x34, end: 0x3b }];
  if (!allZero(b, 0x34, 0x3b)) warnings.push('header bytes 0x34-0x3A are not zero');
  const covered: Range[] = [{ start: 0, end: 0x18 }, { start: 0x20, end: 0x34 }, { start: 0x3b, end: 0x40 }];
  return { value: { kind: 'header', fields, pi, clockRate, entry, crc: { stored, computed, ok }, title, gameCode, version }, covered, padding, warnings };
}

export const romheader: FormatModule<RomHeader> = {
  id: 'romheader',
  label: 'Cartridge header',
  category: 'meta',
  match: (a) => a.id === 'fixed/header',
  decode(b, _a, ex) {
    const d = decodeHeader(b, ex.rom);
    return { ...d, warnings: d.warnings.length ? d.warnings : undefined, links: [{ id: 'fixed/boot', rel: 'IPL3 boot code (checks the CRCs)' }, { id: 'fixed/init', rel: 'entry point (boot_romEntry)' }] };
  },
};

// ---- the game code page table -----------------------------------------------------------------------

export interface CodePage {
  index: number;
  /** VRAM of the page (GAME_CODE_VRAM + index * 0x1000). */
  vram: number;
  /** The stored table word (offset XOR pageKey). */
  word: number;
  /** Offset of the page's rzip from the block start, and its ROM address. */
  offset: number;
  rom: number;
  /** Stored bytes, to the next page's offset. */
  stored: number;
  /** Unpacked size from the rzip's size word (0x1000 for every page but possibly the last). */
  unpacked: number;
}

export interface PageTable {
  kind: 'pagetable';
  /** ROM address of the block (game_us_rzip_ROM_START). */
  base: number;
  key: number;
  /** Word 0: offset of the .data rzip from the block start, and its ROM address. */
  dataOffset: number;
  dataRom: number;
  pages: CodePage[];
  /** The last table offset: the end of the last page. */
  endOffset: number;
}

export function decodePageTable(b: Uint8Array, rom: Uint8Array, base: number, key: number): { value: PageTable; covered: Range[]; padding: Range[]; warnings: string[] } {
  const warnings: string[] = [];
  // src: src/init/Boot/BootMain/bootmain.c:boot_mainThread - rom_read(romBase, gLevelAssetLists, 16, 1);
  // compressedRomAddr = gLevelAssetLists[0] + romBase (the .data rzip).
  const dataOffset = u32(b, 0);
  // src: bootmain.c:boot_mainThread - rom_read(romBase + 4, gChunk0Offsets, ...); for (i = 0; i < blockCount + 1; i++)
  // gChunk0Offsets[i] = (gChunk0Offsets[i] ^ 0x8039CCCA) + romBase. Page i is [off[i], off[i + 1]) (pagefault.s).
  const words: number[] = [];
  for (let o = 4; o + 4 <= b.length; o += 4) words.push(u32(b, o));
  const term = words.pop();
  if (term !== 0) warnings.push('the table does not end with a zero word');
  const offs = words.map((w) => (w ^ key) >>> 0);
  const pages: CodePage[] = [];
  for (let i = 0; i + 1 < offs.length; i++) {
    const rz = base + offs[i];
    pages.push({
      index: i,
      vram: GAME_CODE_VRAM + i * 0x1000,
      word: words[i],
      offset: offs[i],
      rom: rz,
      stored: offs[i + 1] - offs[i],
      // src: src/game/Rom/RomTable/romtable.c (rzip: big-endian u32 unpacked size, bit 31 masked off; containers.md "rzip")
      unpacked: u32(rom, rz) & 0x7fffffff,
    });
    if (offs[i + 1] <= offs[i]) warnings.push(`page ${i}: offsets do not increase`);
  }
  const endOffset = offs[offs.length - 1];
  if (dataOffset < endOffset) warnings.push('the .data rzip starts before the last page ends');
  // The zero word after the offsets: boot_mainThread DMAs ((blockCount + 2) << 2) bytes rounded up to 16, so it
  // reads this word, but its XOR loop stops at blockCount + 1 entries and nothing reads gChunk0Offsets[blockCount + 1].
  // It is checked zero above, so it counts as padding (the extractor uses it as the end of the table).
  const end = b.length;
  return {
    value: { kind: 'pagetable', base, key, dataOffset, dataRom: base + dataOffset, pages, endOffset },
    covered: [{ start: 0, end: end - 4 }],
    padding: term === 0 ? [{ start: end - 4, end }] : [],
    warnings,
  };
}

export const pagetable: FormatModule<PageTable> = {
  id: 'pagetable',
  label: 'Game code page table',
  category: 'meta',
  match: (a) => a.id === 'game/header',
  decode(b, a, ex) {
    const d = decodePageTable(b, ex.rom, a.rom.start, ex.version.pageKey);
    return { ...d, warnings: d.warnings.length ? d.warnings : undefined, links: [{ id: 'game/code', rel: 'the pages' }, { id: 'game/data', rel: '.data rzip (word 0)' }] };
  },
};
