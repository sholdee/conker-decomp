// Per-version ROM layout. Offsets come from conker.<ver>.yaml / game.<ver>.rzip.yaml and, for US, from
// the linker map (via src/gen/symbols.us.ts). Everything else is found at run time from the ROM's own
// tables, so this file stays small.

import { US_SYMBOLS } from '../gen/symbols.us.ts';

export type VersionId = 'us' | 'eu' | 'debug' | 'ects';

/** A fixed top-level ROM region that is not reached through the asset tables. */
export interface FixedRegion {
  id: string;
  label: string;
  start: number;
  end: number;
  /** code: CPU/RSP instructions and their data; asset: decodable content; meta: headers/tables. */
  kind: 'code' | 'asset' | 'meta';
  note?: string;
}

export interface VersionInfo {
  id: VersionId;
  name: string;
  sha1: string;
  /** ROM start of the compressed game code block: [u32 data offset][xor'd page offsets][pages][data]. */
  gameRzip?: number;
  /** ECTS keeps game code uncompressed: its ROM range. */
  gameRaw?: { start: number; end: number };
  /** End of the game code block (= start of the debugger segment). */
  debugger: { start: number; end: number };
  /** XOR key of the page offset table (boot_mainThread). */
  pageKey: number;
  /** VRAM of the game's .data (game_data_VRAM), where the decompressed data blob is loaded. */
  dataVram?: number;
  /** VRAM of the init code (init_VRAM; the TLB maps it, boot_mapCodeSegment). conker.<ver>.yaml `init`. */
  initVram: number;
  /** The compressed texture pool (texture_getRomAddress) and its expected item count. */
  texturePool: { start: number; end: number; count: number };
  rootTable: number;
  fixed: FixedRegion[];
  /** Known .data addresses for this version (VRAM). US values are generated from the linker map. */
  symbols: Partial<Record<DataSymbol, number>>;
  /** True once every decoder is verified against this version (UI shows a warning otherwise). */
  verified: boolean;
}

/** .data tables the extractor reads out of the game's own data. */
export type DataSymbol = 'gTextureRomSizes' | 'gParticleTexInfos';

const ROM_SIZE = 0x4000000;

export const VERSIONS: Record<VersionId, VersionInfo> = {
  us: {
    id: 'us',
    name: 'US (NTSC, retail)',
    sha1: '4cbadd3c4e0729dec46af64ad018050eada4f47a',
    gameRzip: 0x42450,
    debugger: { start: 0x19ea88, end: 0x1a37e0 },
    pageKey: 0x8039ccca,
    dataVram: 0x80082b20,
    initVram: 0x10001000, // conker.us.yaml init vram
    texturePool: { start: 0x1a37e0, end: 0xab1941, count: 7762 },
    rootTable: 0xab1950,
    fixed: [
      { id: 'header', label: 'ROM header', start: 0x0, end: 0x40, kind: 'meta' },
      { id: 'boot', label: 'IPL3 boot code', start: 0x40, end: 0x1000, kind: 'code' },
      { id: 'init', label: 'init code', start: 0x1000, end: 0x290d0, kind: 'code', note: 'init_VRAM 0x10001000' },
      { id: 'init_data', label: 'init data', start: 0x290d0, end: 0x2d4b0, kind: 'code', note: 'init_data_VRAM 0x800290D0' },
      { id: 'ucode', label: 'RSP microcode', start: 0x2d4b0, end: 0x40f10, kind: 'code', note: 'gUcodeRomTable (sequence.c)' },
      { id: 'font', label: 'Font glyphs', start: 0x40f10, end: 0x42450, kind: 'asset', note: 'text_loadFont (fontload.c)' },
    ],
    symbols: { ...US_SYMBOLS },
    verified: false,
  },
  eu: {
    id: 'eu',
    name: 'EU (PAL, retail)',
    sha1: 'ee7bc6656fd1e1d9ffb3d19add759f28b88df710',
    gameRzip: 0x427b0,
    debugger: { start: 0x19ede8, end: 0x1a3b40 },
    pageKey: 0x8039ccca,
    dataVram: 0x80082eb0, // conker.eu.yaml game_data vram (the game code's %hi/%lo pairs reach gUcodeRomTable there)
    initVram: 0x10001000, // conker.eu.yaml init vram
    texturePool: { start: 0x1a3b40, end: 0xab223e, count: 7764 },
    rootTable: 0xab2240,
    fixed: [
      { id: 'header', label: 'ROM header', start: 0x0, end: 0x40, kind: 'meta' },
      { id: 'boot', label: 'IPL3 boot code', start: 0x40, end: 0x1000, kind: 'code' },
      // init / init_data / ucode: init_data starts with rspboot (undefined_syms.us.txt: rspbootTextStart =
      // D_800290D0, the start of init_data) and ends where boot_romEntry starts clearing .bss
      // (src/init/Boot/EntryPoint/entrypoint.s); the microcode block (0x13A60 bytes) follows it.
      { id: 'init', label: 'init code', start: 0x1000, end: 0x29400, kind: 'code', note: 'init_VRAM 0x10001000 (conker.eu.yaml)' },
      { id: 'init_data', label: 'init data', start: 0x29400, end: 0x2d810, kind: 'code', note: 'init_data VRAM 0x80000000 + ROM offset' },
      { id: 'ucode', label: 'RSP microcode', start: 0x2d810, end: 0x2d810 + 0x13a60, kind: 'code', note: 'gUcodeRomTable (sequence.c)' },
    ],
    symbols: {},
    verified: false,
  },
  debug: {
    id: 'debug',
    name: 'Debug prototype (Oct 25 2000)',
    sha1: '3b99222ee76f6277a963142cd807b3df25d5174f',
    gameRzip: 0x22240,
    debugger: { start: 0x189840, end: 0x199ba0 },
    pageKey: 0x8039ccca,
    dataVram: 0x8005b0f0, // conker.debug.yaml game_data vram (the game code's %hi/%lo pairs reach gUcodeRomTable there)
    initVram: 0x10001000, // conker.debug.yaml init vram
    texturePool: { start: 0x199ba0, end: 0xabbcfd, count: 7810 },
    rootTable: 0xabbd00,
    fixed: [
      { id: 'header', label: 'ROM header', start: 0x0, end: 0x40, kind: 'meta' },
      { id: 'boot', label: 'IPL3 boot code', start: 0x40, end: 0x1000, kind: 'code' },
      // init / init_data / ucode: as for EU (docs/formats/code.md).
      { id: 'init', label: 'init code', start: 0x1000, end: 0xa4e0, kind: 'code', note: 'init_VRAM 0x10001000 (conker.debug.yaml)' },
      { id: 'init_data', label: 'init data', start: 0xa4e0, end: 0xd2b0, kind: 'code', note: 'init_data VRAM 0x80000000 + ROM offset' },
      { id: 'ucode', label: 'RSP microcode', start: 0xd2b0, end: 0xd2b0 + 0x13a60, kind: 'code', note: 'gUcodeRomTable (sequence.c)' },
    ],
    symbols: {},
    verified: false,
  },
  ects: {
    id: 'ects',
    name: 'ECTS prototype (Aug 2000)',
    sha1: '06597dc935651f8995bfacc30fde6e621d44c3e1',
    gameRaw: { start: 0x26040, end: 0x23da50 },
    debugger: { start: 0x23da50, end: 0x246e10 },
    pageKey: 0,
    initVram: 0x10001000, // conker.ects.yaml init vram
    texturePool: { start: 0x246e10, end: 0xb802df, count: 8429 },
    rootTable: 0xb802e0,
    fixed: [
      { id: 'header', label: 'ROM header', start: 0x0, end: 0x40, kind: 'meta' },
      { id: 'boot', label: 'IPL3 boot code', start: 0x40, end: 0x1000, kind: 'code' },
      // init / init_data / ucode: as for EU (docs/formats/code.md).
      { id: 'init', label: 'init code', start: 0x1000, end: 0x9db0, kind: 'code', note: 'init_VRAM 0x10001000 (conker.ects.yaml)' },
      { id: 'init_data', label: 'init data', start: 0x9db0, end: 0xcaf0, kind: 'code', note: 'init_data VRAM 0x80000000 + ROM offset' },
      { id: 'ucode', label: 'RSP microcode', start: 0xcaf0, end: 0xcaf0 + 0x13a60, kind: 'code', note: 'gUcodeRomTable (sequence.c)' },
    ],
    symbols: {},
    verified: false,
  },
};

export { ROM_SIZE };

export function versionBySha1(sha1: string): VersionInfo | undefined {
  return Object.values(VERSIONS).find((v) => v.sha1 === sha1.toLowerCase());
}
