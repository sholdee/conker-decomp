// The .data tables the run-time state needs, read from the ROM's own game data. docs/formats/runtime.md.
//
// The texture id words (src/game/Texture/TextureTables/texturetables.c, a data-only unit) are read
// relative to its first word gLevelAssetList4. The US address comes from the linker map (src/gen/symbols.us.ts),
// the EU and debug ones from versions.ts (same layout; findTextureTables finds the unit by its shape). The ECTS
// prototype lays the unit out differently: versions.ts `textureTables` maps runs of US words to its words.
// The other tables are read by their symbols (versions.ts `symbols`); without one a version falls back to
// labelled defaults.

import { f32, u32 } from '../core/bytes.ts';
import type { GameCode } from '../core/gamecode.ts';
import type { VersionInfo } from '../core/versions.ts';
import { US_SYMBOLS } from '../gen/symbols.us.ts';

/** First word of texturetables.c in the US ROM: every texture table address is taken relative to it. */
export const TEXTURE_TABLES_US = US_SYMBOLS.gLevelAssetList4;
/** Size of the unit (0x80090150..0x80091970 in the US ROM). src: texturetables.c (file comment) */
export const TEXTURE_TABLES_SIZE = 0x1820;

/**
 * Finds texturetables.c in a .data blob by its shape, which holds in every version: gLevelAssetList4[7],
 * gLevelAssetList1[6], gLevelAssetList2[16] and gLevelAssetList3[11] each end with a 0 word; gLevelAssetList1[0..4] equals
 * gLevelAssetList2[0..4] and gLevelAssetList2[5..14] equals gLevelAssetList3[0..9] (the lists of gLevelAssetLists
 * share their entries). Returns the offset of gLevelAssetList4 in the blob, or -1.
 */
export function findTextureTables(d: Uint8Array): number {
  for (let o = 0; o + 0xa0 <= d.length; o += 4) {
    if (u32(d, o + 0x18) || u32(d, o + 0x30) || u32(d, o + 0x70) || u32(d, o + 0x9c)) continue;
    let ok = true;
    for (let k = 0; k < 5 && ok; k++) ok = u32(d, o + 0x1c + k * 4) !== 0 && u32(d, o + 0x1c + k * 4) === u32(d, o + 0x34 + k * 4);
    for (let k = 0; k < 10 && ok; k++) ok = u32(d, o + 0x48 + k * 4) !== 0 && u32(d, o + 0x48 + k * 4) === u32(d, o + 0x74 + k * 4);
    if (ok) return o;
  }
  return -1;
}

/** The game tables a version provides. Structured-clone-able. */
export interface GameTables {
  version: string;
  /** Offset of gLevelAssetList4 in .data, or -1 when the unit was not found (or is relocated, see textureWords). */
  textureTablesAt: number;
  /**
   * The unit's words (a copy, in the US layout), so that the tables travel with a decoded value. For a version with
   * `textureTables` runs, the words outside every run are 0 (no counterpart known).
   */
  textureWords?: Uint32Array;
  /** gCosTable (65 floats, a quarter turn of 256 binary-angle steps), when known. */
  cosTable?: number[];
  /** gTintPresets[7][3], gTintPresetSteps[1][3], gTintPresetAmps[7][3], gTintPresetTargets[7][3]. */
  tint?: { presets: number[][]; steps: number[][]; amps: number[][]; targets: number[][] };
  /** The initial gRandomState. */
  seed?: bigint;
  /** Texture pool size, to check ids. */
  poolCount: number;
}

export function readGameTables(g: GameCode, v: VersionInfo): GameTables {
  const out: GameTables = { version: v.id, textureTablesAt: -1, poolCount: v.texturePool.count };
  const d = g.data;
  if (!d) return out;
  const at = (sym: keyof typeof US_SYMBOLS): number => {
    const vram = v.symbols[sym];
    if (vram === undefined || g.dataVram === undefined) return -1;
    const o = vram - g.dataVram;
    return o >= 0 && o < d.length ? o : -1;
  };
  if (v.textureTables && g.dataVram !== undefined) {
    // A relocated unit: copy each run of US words from where this version keeps it.
    const w = new Uint32Array(TEXTURE_TABLES_SIZE / 4);
    for (const [usOff, len, vram] of v.textureTables) {
      const o = vram - g.dataVram;
      for (let k = 0; k < len; k += 4) if (o + k + 4 <= d.length && usOff + k < TEXTURE_TABLES_SIZE) w[(usOff + k) / 4] = u32(d, o + k);
    }
    out.textureWords = w;
  }
  let t = out.textureWords ? -1 : at('gLevelAssetList4');
  if (!out.textureWords && (t < 0 || findTextureTables(d.subarray(t, t + 0xa0)) !== 0)) t = findTextureTables(d);
  if (t >= 0 && t + TEXTURE_TABLES_SIZE <= d.length) {
    out.textureTablesAt = t;
    const w = new Uint32Array(TEXTURE_TABLES_SIZE / 4);
    for (let i = 0; i < w.length; i++) w[i] = u32(d, t + i * 4);
    out.textureWords = w;
  }
  // src: src/game/Math/BinAngle/binangle.c:math_cosBinAngle (gCosTable[0..64])
  const c = at('gCosTable');
  if (c >= 0) {
    const cos: number[] = [];
    for (let i = 0; i <= 64; i++) cos.push(f32(d, c + i * 4));
    if (Math.abs(cos[0] - 1) < 1e-3 && Math.abs(cos[64]) < 1e-3) out.cosTable = cos;
  }
  // src: src/game/Texture/TextureLoad/textureload.c (gTintPresets and the three row tables)
  const rows = (sym: keyof typeof US_SYMBOLS, n: number) => {
    const o = at(sym);
    if (o < 0) return undefined;
    return Array.from({ length: n }, (_, i) => [d[o + i * 3], d[o + i * 3 + 1], d[o + i * 3 + 2]]);
  };
  const presets = rows('gTintPresets', 7);
  const steps = rows('gTintPresetSteps', 1);
  const amps = rows('gTintPresetAmps', 7);
  const targets = rows('gTintPresetTargets', 7);
  if (presets && steps && amps && targets) out.tint = { presets, steps, amps, targets };
  const r = at('gRandomState');
  if (r >= 0) out.seed = (BigInt(u32(d, r)) << 32n) | BigInt(u32(d, r + 4));
  return out;
}

/**
 * The s32 at US address `vram` inside texturetables.c, in this version's copy of the unit: a texture
 * id. Undefined when the unit was not found or the word is no texture id.
 */
export function textureWord(t: GameTables, vram: number): number | undefined {
  if (!t.textureWords) return undefined;
  const i = (vram - TEXTURE_TABLES_US) / 4;
  if (!Number.isInteger(i) || i < 0 || i >= t.textureWords.length) return undefined;
  const id = t.textureWords[i];
  return id > 0 && id < t.poolCount ? id : undefined;
}

/** math_cosBinAngle(angle) (an 8-bit binary angle). Falls back to Math.cos without the table. */
export function cosBinAngle(t: Pick<GameTables, 'cosTable'>, angle: number): number {
  const a = angle & 0xff;
  const c = t.cosTable;
  const q = (i: number) => (c ? c[i] : Math.cos((i * Math.PI) / 128));
  // src: src/game/Math/BinAngle/binangle.c:math_cosBinAngle
  if (a > 64) {
    if (a > 128) return a > 192 ? q(256 - a) : -q(a - 128);
    return -q(128 - a);
  }
  return q(a);
}
