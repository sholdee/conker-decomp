// The asset model shared by the worker (decoding) and the UI (viewing). Everything here must be
// structured-clone-able: it crosses the worker boundary.

import type { Range } from './bytes.ts';
import type { BankKey } from './versions.ts';

export type Category =
  | 'characters'
  | 'levels'
  | 'objects'
  | 'animations'
  | 'textures'
  | 'sounds'
  | 'music'
  | 'voice'
  | 'cutscenes'
  | 'text'
  | 'scripts'
  | 'fonts'
  | 'collision'
  | 'data'
  | 'code'
  | 'meta';

export const CATEGORY_LABELS: Record<Category, string> = {
  characters: 'Characters',
  levels: 'Levels',
  objects: 'Objects',
  animations: 'Animations',
  textures: 'Textures',
  sounds: 'Sounds',
  music: 'Music',
  voice: 'Voice',
  cutscenes: 'Cutscenes',
  text: 'Text',
  scripts: 'Scripts',
  fonts: 'Fonts',
  collision: 'Collision',
  data: 'Game data',
  code: 'Code',
  meta: 'ROM structure',
};

/** One addressable asset: a ROM table leaf, a texture pool item, or a fixed region. */
export interface Asset {
  /** Stable id: 't/1/42' (table path), 'tex/1234' (texture pool), 'fixed/font', 'game/code', ... */
  id: string;
  label: string;
  category: Category;
  /** Id of the format module that decodes it ('raw' when none claims it yet). */
  format: string;
  /** Stored bytes in ROM (compressed size when compressed). */
  rom: Range;
  compressed: boolean;
  /** ROM table path, when reached through the tables: the indices this ROM's rom_findPath walks. */
  path?: number[];
  /**
   * What root bank path[0] is, independent of the version: the retail bank number (what the decomp's C
   * passes to rom_findPath) or a prototype-only bank. Match on this, not on path[0], which differs in the
   * debug and ECTS ROMs (versions.ts `banks`).
   */
  bank?: BankKey;
  /** Short machine-ish name, e.g. the enum constant it is indexed by. */
  name?: string;
  /** Source references for the dev panel: 'src/game/Model/ModelLoad/modelload.c:model_load'. */
  src?: string[];
  note?: string;
  /**
   * Set on a derived ("virtual") asset: the id of the asset whose bytes contain it (see
   * FormatModule.derive). `rom` then lies inside the parent's ROM range. Coverage skips derived
   * assets: the parent's decoder accounts for their bytes.
   */
  parent?: string;
  /**
   * For an asset inside the game's .data (see core/dataassets.ts): its byte range in the decompressed
   * .data (`ex.game.data`). Its `rom` is then an empty range at the start of the .data's ROM bytes,
   * `compressed` is false, `ex.stored()` and `ex.unpacked()` both return the .data slice, and coverage
   * paints no ROM bytes for it (they belong to the `game/data` code asset).
   */
  inData?: Range;
}

/** What a format decoder returns. `value` is format-specific and goes to the format's view. */
export interface Decoded<T = unknown> {
  value: T;
  /** Byte ranges of the (decompressed) data the decoder accounts for. */
  covered: Range[];
  /**
   * Filler or proven-unused bytes whose content is known (zero fill, records no code reads). Merged into covered: they
   * count as decoded. Not the same as `dead`.
   */
  padding?: Range[];
  /**
   * Identified dead data: bytes with a proof that the game never uses them (for textures, a never-drawn load verdict)
   * and a reading that is guessed or not counted, so no evidence fixes their content (for example a texture file the
   * game never loads). Counts as identified, never as decoded. Only under this rule (docs/formats/textures.md,
   * "Guesses"); each version has the proofs of its own load census.
   */
  dead?: Range[];
  warnings?: string[];
  /** References to other assets (e.g. a model's textures). */
  links?: { id: string; rel: string }[];
}

export interface ExportFile {
  name: string;
  mime: string;
  data: Uint8Array | string;
}

export interface TreeNode {
  id: string;
  label: string;
  /** Asset id this node opens, if any. */
  asset?: string;
  children?: TreeNode[];
  /** Bytes under this node (ROM). */
  bytes?: number;
  badge?: string;
}

export type ByteStatus = 'decoded' | 'padding' | 'dead' | 'code' | 'meta' | 'undecoded' | 'unknown';

export interface CoverageReport {
  version: string;
  romSize: number;
  /** ROM bytes per status. decoded + padding + dead + code + meta = identified. */
  bytes: Record<ByteStatus, number>;
  /** Per format: assets, stored bytes, decoded stored bytes (weighted), unpacked bytes, covered unpacked. */
  formats: Record<string, { assets: number; stored: number; decodedStored: number; unpacked: number; coveredUnpacked: number; deadUnpacked: number; errors: number }>;
  /** ROM ranges still unknown (merged), capped. */
  unknown: Range[];
  errors: { id: string; message: string }[];
}
