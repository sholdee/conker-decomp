// Per-version ROM layout. US offsets come from conker.us.yaml and the linker map (via src/gen/symbols.us.ts).
// The EU, debug and ECTS values were read out of each ROM's own boot code and data (how each one was found is
// in docs/formats/containers.md, "Finding the layout of each version"); test/versions.test.ts re-checks every
// value against the ROM bytes. Everything else is found at run time from the ROM's own tables.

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

/**
 * The version-independent name of a root bank. A number is the retail (US/EU) bank index, which is what the
 * decomp's C passes to rom_findPath. A string names a bank that only the prototypes have, by where it sits
 * relative to the retail banks.
 */
export type BankKey = number | ProtoBank;

/**
 * Banks that the retail ROMs do not have.
 *  - before00: ECTS bank 00 (71 files of 0x80 bytes); every later ECTS bank is the retail bank one lower.
 *  - after17: debug bank 18 and ECTS bank 19 (the same 6 files in both); it sits between the retail audio
 *    bank 17 and the retail bank 18, so every retail bank from 18 on is one higher in these ROMs.
 */
export type ProtoBank = 'before00' | 'after17';

export interface VersionInfo {
  id: VersionId;
  name: string;
  sha1: string;
  /** ROM start of the compressed game code block: [u32 data offset][xor'd page offsets][pages][data]. */
  gameRzip?: number;
  /**
   * ECTS keeps the game code uncompressed: code [start, dataStart) at VRAM 0x15000000, then the game's .data
   * [dataStart, end), which boot_mainThread copies to dataVram.
   */
  gameRaw?: { start: number; dataStart: number; end: number };
  /** End of the game code block (= start of the debugger segment). */
  debugger: { start: number; end: number };
  /** XOR key of the page offset table (boot_mainThread). */
  pageKey: number;
  /** VRAM of the game's .data (game_data_VRAM), where the data blob is loaded. */
  dataVram: number;
  /** VRAM of the init code (init_VRAM; the TLB maps it, boot_mapCodeSegment). conker.<ver>.yaml `init`. */
  initVram: number;
  /** The compressed texture pool (texture_getRomAddress) and its expected item count. */
  texturePool: { start: number; end: number; count: number };
  rootTable: number;
  /**
   * The root banks in ROM order: index = the bank index in this ROM, value = its retail bank number or the
   * prototype bank it is. US and EU are the identity.
   */
  banks: readonly BankKey[];
  fixed: FixedRegion[];
  /** Known .data addresses for this version (VRAM). US values are generated from the linker map. */
  symbols: Partial<Record<DataSymbol, number>>;
  /**
   * texturetables.c (src/game/Texture/TextureTables) when this version lays it out differently from US: runs of
   * [offset from US gLevelAssetList4, bytes, VRAM in this version]. A word of the US unit outside every run has no known
   * counterpart. Absent: the unit has the US layout from `symbols.gLevelAssetList4` (or where findTextureTables finds it).
   */
  textureTables?: readonly (readonly [number, number, number])[];
  /**
   * True once every decoder is checked against this version (UI shows a warning otherwise). What "checked" means is in
   * docs/formats/containers.md, "Verified versions"; test/versions.test.ts asserts the ROM-wide part of it.
   */
  verified: boolean;
}

/** .data tables the extractor reads out of the game's own data (the US addresses are in src/gen/symbols.us.ts). */
export type DataSymbol = keyof typeof US_SYMBOLS;

const ROM_SIZE = 0x4000000;

/** Retail bank numbers 0x00..0x1D. */
const RETAIL_BANKS: readonly number[] = Array.from({ length: 0x1e }, (_, i) => i);
/** Retail banks with the prototype bank `after17` between 17 and 18 (debug). */
const DEBUG_BANKS: readonly BankKey[] = [...RETAIL_BANKS.slice(0, 0x18), 'after17', ...RETAIL_BANKS.slice(0x18)];
/** ECTS: the `before00` bank first, then the debug layout. */
const ECTS_BANKS: readonly BankKey[] = ['before00', ...DEBUG_BANKS];

/** US gLevelAssetList4 and the size of texturetables.c (src/game/Texture/TextureTables/texturetables.c). */
const TEX_UNIT_US = US_SYMBOLS.gLevelAssetList4;
const TEX_UNIT_SIZE = 0x1820;
const texUnitSymbols = (Object.keys(US_SYMBOLS) as DataSymbol[]).filter((k) => US_SYMBOLS[k] >= TEX_UNIT_US && US_SYMBOLS[k] < TEX_UNIT_US + TEX_UNIT_SIZE);

/** The texturetables.c symbols of a version whose unit has the US layout, from the VRAM of its first word. */
function texUnitAt(start: number): Partial<Record<DataSymbol, number>> {
  return Object.fromEntries(texUnitSymbols.map((k) => [k, start + US_SYMBOLS[k] - TEX_UNIT_US]));
}

/** The texturetables.c symbols that lie in one of a relocated unit's runs (VersionInfo.textureTables). */
function texUnitRuns(runs: readonly (readonly [number, number, number])[]): Partial<Record<DataSymbol, number>> {
  const out: Partial<Record<DataSymbol, number>> = {};
  for (const k of texUnitSymbols) {
    const o = US_SYMBOLS[k] - TEX_UNIT_US;
    const r = runs.find(([u, len]) => o >= u && o < u + len);
    if (r) out[k] = r[2] + o - r[0];
  }
  return out;
}

/**
 * ECTS texturetables.c (prototype only): runs [offset from US gLevelAssetList4, bytes, ECTS VRAM]. Found by aligning the
 * US unit's words with ECTS .data 0x80077300-0x80079400, a US texture id matching where the ECTS word is the id of
 * the byte-identical ECTS pool texture. Kept: the runs with no mismatching id and at least one matching id per 16
 * words (36 runs, 848 of the 1544 US words, 493 of them matching ids). The unit's first 0x9C bytes (gLevelAssetList4 to
 * D_800901F0, the ids of textures that changed) and most of its TextureDescs (US +0x9B4 to +0x1378) have no run.
 * test/versions.test.ts re-checks every run.
 */
const ECTS_TEXTURE_TABLES: readonly (readonly [number, number, number])[] = [
  [0x9c, 0x38, 0x800774ec], [0xe0, 0x3ac, 0x80077524], [0x48c, 0xc, 0x800778dc], [0x498, 0x180, 0x800778f4],
  [0x618, 0x20, 0x80077ad4], [0x638, 0x4, 0x80077af8], [0x63c, 0x8c, 0x80077b08], [0x6c8, 0x8, 0x80077bac],
  [0x6d0, 0x8, 0x80077bb8], [0x6d8, 0x4, 0x80077bc4], [0x6dc, 0x8, 0x80077bcc], [0x6e4, 0xc, 0x80077bd8],
  [0x6f0, 0x10, 0x80077be8], [0x700, 0xc, 0x80077c08], [0x70c, 0x1c, 0x80077c18], [0x728, 0x4, 0x80077c38],
  [0x72c, 0x4, 0x80077c40], [0x730, 0x4, 0x80077ccc], [0x734, 0xc, 0x80077d38], [0x740, 0x70, 0x80077d48],
  [0x7b0, 0x14, 0x80077dbc], [0x7c4, 0x58, 0x80077ddc], [0x81c, 0x1c, 0x80077e38], [0x838, 0xc, 0x80077e58],
  [0x844, 0xc0, 0x80077e68], [0x914, 0x90, 0x80077f28], [0x9a4, 0x10, 0x80077fd8], [0x1378, 0x60, 0x800789e0],
  [0x13d8, 0x14, 0x80078a48], [0x13ec, 0x94, 0x80078a60], [0x1480, 0x8, 0x80078b1c], [0x1488, 0x90, 0x80078b54],
  [0x154c, 0xac, 0x80078be4], [0x161c, 0x78, 0x80078c90], [0x1694, 0xc8, 0x80078d14], [0x175c, 0xb8, 0x80078de8],
];

/** The fixed regions in front of the game code. All four ROMs have the same six, at different offsets. */
function bootRegions(r: { initData: number; ucode: number; font: number; game: number }): FixedRegion[] {
  return [
    { id: 'header', label: 'ROM header', start: 0x0, end: 0x40, kind: 'meta' },
    { id: 'boot', label: 'IPL3 boot code', start: 0x40, end: 0x1000, kind: 'code' },
    { id: 'init', label: 'init code', start: 0x1000, end: r.initData, kind: 'code', note: 'init_VRAM 0x10001000' },
    // init_data starts with the RSP boot microcode and the audio microcode text, and ends with the audio
    // microcode data (audiomgr.c:audio_handleFrame; the same sizes in every version, docs/formats/audio-engine.md).
    { id: 'rspboot', label: 'RSP boot microcode', start: r.initData, end: r.initData + 0xd0, kind: 'code', note: 'rspbootTextStart (audiomgr.c)' },
    { id: 'audio_ucode', label: 'Audio microcode (text)', start: r.initData + 0xd0, end: r.initData + 0xd0 + 0x1930, kind: 'code', note: 'audio_handleFrame (audiomgr.c)' },
    {
      id: 'init_data',
      label: 'init data',
      start: r.initData + 0xd0 + 0x1930,
      end: r.ucode - 0xb50,
      kind: 'code',
      note: `VRAM 0x${(0x80000000 + r.initData + 0xd0 + 0x1930).toString(16).toUpperCase()}; the init .bss follows the init data (boot_romEntry clears it)`,
    },
    { id: 'audio_ucode_data', label: 'Audio microcode (data)', start: r.ucode - 0xb50, end: r.ucode, kind: 'code', note: 'gAudioUcodeData in US (audiomgr.c): 0xB50 bytes, the same in every version' },
    {
      id: 'ucode',
      label: 'RSP microcode',
      start: r.ucode,
      end: r.font,
      kind: 'code',
      note: 'ucode_ROM_START; gUcodeRomTable (sequence.c) holds offsets relative to it',
    },
    { id: 'font', label: 'Font glyphs', start: r.font, end: r.game, kind: 'asset', note: 'gFontRomRanges / text_loadFont (fontload.c)' },
  ];
}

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
    banks: RETAIL_BANKS,
    fixed: bootRegions({ initData: 0x290d0, ucode: 0x2d4b0, font: 0x40f10, game: 0x42450 }),
    symbols: { ...US_SYMBOLS },
    verified: true,
  },
  eu: {
    id: 'eu',
    name: 'EU (PAL, retail)',
    sha1: 'ee7bc6656fd1e1d9ffb3d19add759f28b88df710',
    gameRzip: 0x427b0,
    debugger: { start: 0x19ede8, end: 0x1a3b40 },
    pageKey: 0x8039ccca,
    dataVram: 0x80082eb0,
    initVram: 0x10001000, // conker.eu.yaml init vram
    texturePool: { start: 0x1a3b40, end: 0xab223e, count: 7764 },
    rootTable: 0xab2240,
    banks: RETAIL_BANKS,
    fixed: bootRegions({ initData: 0x29400, ucode: 0x2d810, font: 0x41270, game: 0x427b0 }),
    // How each address was found is in docs/formats/containers.md ("Tables in the .data of other versions");
    // test/versions.test.ts repeats every search.
    symbols: {
      gTextureRomSizes: 0x800920d0,
      gParticleTexInfos: 0x80096090,
      gFixedFontTexture: 0x80084cc0,
      gTextIconA8Texture: 0x8009198c,
      gScriptStartHandlers: 0x800887c0,
      ...texUnitAt(0x80090500),
      gCosTable: 0x8009a5e0,
      gTintPresets: 0x800a30a0,
      gTintPresetSteps: 0x800a30b8,
      gTintPresetAmps: 0x800a30bc,
      gTintPresetTargets: 0x800a30d4,
      gRandomState: 0x80088950,
      gSkyTextureSets: 0x8008955c,
      gLevelAssetLists: 0x80082eb0,
      gGroupedObjectDefaults: 0x800a2a90,
      gPartSets: 0x80087064,
    },
    verified: true,
  },
  debug: {
    id: 'debug',
    name: 'Debug prototype (Oct 25 2000)',
    sha1: '3b99222ee76f6277a963142cd807b3df25d5174f',
    gameRzip: 0x22240,
    debugger: { start: 0x189840, end: 0x199ba0 },
    pageKey: 0x8039ccca,
    dataVram: 0x8005b0f0,
    initVram: 0x10001000, // conker.debug.yaml init vram
    texturePool: { start: 0x199ba0, end: 0xabbcfd, count: 7810 },
    rootTable: 0xabbd00,
    banks: DEBUG_BANKS,
    fixed: bootRegions({ initData: 0xa4e0, ucode: 0xd2b0, font: 0x20d10, game: 0x22240 }),
    symbols: {
      gTextureRomSizes: 0x8006b000,
      gParticleTexInfos: 0x8006ef60,
      gFixedFontTexture: 0x8005cfc0,
      gTextIconA8Texture: 0x8006a5cc,
      gScriptStartHandlers: 0x80060ad0, // the dispatcher's address (manifest.ts findHandlerDispatcher); 8 zero bytes after the records
      ...texUnitAt(0x80069140),
      gCosTable: 0x800734c0,
      gTintPresets: 0x8007bf30,
      gTintPresetSteps: 0x8007bf48,
      gTintPresetAmps: 0x8007bf4c,
      gTintPresetTargets: 0x8007bf64,
      gRandomState: 0x80060c60,
      gSkyTextureSets: 0x800623bc,
      gLevelAssetLists: 0x8005b0f0,
      gGroupedObjectDefaults: 0x8007b930,
      gPartSets: 0x8005f344,
    },
    verified: true,
  },
  ects: {
    id: 'ects',
    name: 'ECTS prototype (Aug 2000)',
    sha1: '06597dc935651f8995bfacc30fde6e621d44c3e1',
    gameRaw: { start: 0x21a30, dataStart: 0x20fb20, end: 0x23da50 },
    debugger: { start: 0x23da50, end: 0x246e10 },
    pageKey: 0,
    dataVram: 0x80068f90,
    initVram: 0x10001000, // conker.ects.yaml init vram
    texturePool: { start: 0x246e10, end: 0xb802df, count: 8429 },
    rootTable: 0xb802e0,
    banks: ECTS_BANKS,
    fixed: bootRegions({ initData: 0x9db0, ucode: 0xcaf0, font: 0x20550, game: 0x21a30 }),
    // gParticleTexInfos and gGroupedObjectDefaults are fuzzy matches (67 of 69 and 102 of 114 US records equal).
    // No gLevelAssetLists: the ECTS LevelHeader has no assetList (formats/leveldata/structs.ts).
    // gScriptStartHandlers: where script_callStartHandler loads it (manifest.ts findHandlerDispatcher); the tables do not follow
    // the task records there (0x124 bytes of other data come between).
    symbols: {
      gTextureRomSizes: 0x800794a0,
      gParticleTexInfos: 0x8007d8d0,
      gFixedFontTexture: 0x8006ab00,
      gTextIconA8Texture: 0x80078b58,
      ...texUnitRuns(ECTS_TEXTURE_TABLES),
      gCosTable: 0x800815e0,
      gTintPresets: 0x800897f0,
      gTintPresetSteps: 0x80089808,
      gTintPresetAmps: 0x8008980c,
      gTintPresetTargets: 0x80089824,
      gRandomState: 0x8006ea70,
      gSkyTextureSets: 0x8006fd54,
      gGroupedObjectDefaults: 0x800892f0,
      gScriptStartHandlers: 0x8006e8e0,
      gPartSets: 0x8006ccc4,
    },
    textureTables: ECTS_TEXTURE_TABLES,
    verified: true,
  },
};

export { ROM_SIZE };

export function versionBySha1(sha1: string): VersionInfo | undefined {
  return Object.values(VERSIONS).find((v) => v.sha1 === sha1.toLowerCase());
}

/** The index in this ROM's root table of the bank `key`, or undefined when this version has no such bank. */
export function physicalBank(v: VersionInfo, key: BankKey): number | undefined {
  const i = v.banks.indexOf(key);
  return i < 0 ? undefined : i;
}

/** What root bank `index` of this ROM is (its retail number or prototype bank), or undefined past the end. */
export function bankKey(v: VersionInfo, index: number): BankKey | undefined {
  return v.banks[index];
}
