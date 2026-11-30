// The textures and tile sizes the world draw code binds for a level before its display lists, and the
// level update hooks that animate them. docs/formats/runtime.md.
//
// src: src/game/View/Projection/projection.c:view_buildWorldDisplayList (the per-level bind calls)
// src: src/game/Effects/LevelUpdate/levelupdate.c (gLevelUpdateHooks, effect_advanceLevelTexFrame)

import { LEVEL_ID } from '../gen/names.ts';
import { LEVEL_SETUP_FUNCS, LEVEL_SETUP_SCROLLS, type LevelScrollCall } from '../gen/levelscroll.ts';
import type { GameRandom } from './random.ts';
import { textureWord, type GameTables } from './tables.ts';
import { US_SYMBOLS } from '../gen/symbols.us.ts';

const level = (name: string): number => {
  for (const [k, v] of Object.entries(LEVEL_ID)) if (v === name) return Number(k);
  return -1;
};
export const LEVEL_W1_DINO_ARENA = level('LEVEL_W1_DINO_ARENA');
export const LEVEL_WMP_HEIST = level('LEVEL_WMP_HEIST');
export const LEVEL_W2_HARBOUR = level('LEVEL_W2_HARBOUR');
export const LEVEL_W1_POO_BOSS = level('LEVEL_W1_POO_BOSS');
export const LEVEL_WMP_VOLCANO_RACE = level('LEVEL_WMP_VOLCANO_RACE');

/** The LevelHeader fields the run-time state reads (bank 0x15, entry 0). src: include/structs.h:LevelHeader */
export interface LevelHeaderInfo {
  setupCallback: number;
  updateCallback: number;
  tintPreset: number;
  /** LevelHeader.ucode: which pair of graphics microcodes the level uses (levelUcodes). */
  ucode: number;
  fogEnd: number;
  fogColour: [number, number, number, number];
}

/** Reads the LevelHeader fields from a bank 0x15 entry 0 file (0x4C bytes). */
export function readLevelHeader(b: Uint8Array): LevelHeaderInfo | undefined {
  // The fields read here end at 0x45: the same offsets in every version (the ECTS header is 0x4B bytes).
  if (b.length < 0x46) return undefined;
  return {
    setupCallback: b[0x0a],
    updateCallback: b[0x0b],
    tintPreset: b[0x29],
    ucode: b[0x2b],
    fogEnd: ((b[0x3e] << 24) >> 16) | b[0x3f],
    fogColour: [b[0x42], b[0x43], b[0x44], b[0x45]],
  };
}

/**
 * The two graphics microcodes of a level, as gUcodeRomTable indices: `main` (gUcodeText) draws the
 * actors, objects and effects, `alt` (gAltUcodeText) the level meshes.
 * src: src/game/Cutscene/Sequence/sequence.c:cutscene_loadMicrocodes
 *   ucode = gLevelHeader->ucode; if (ucode >= 2) { ucode -= 2; altOffset = 0; } else altOffset = 4;
 *   gUcodeText is entry `ucode`, gAltUcodeText entry `ucode + altOffset`.
 * (gUcodeNearClip == 1 would add 2, the same microcodes with near clipping; no code sets it.)
 * src: src/game/View/Projection/projection.c:view_buildWorldDisplayList (gStartWithMainUcode = 0 after
 *      the level lists), src/game/Game/MainLoop/mainloop.c:game_processMessage (DL_LOAD_UCODE(gUcodeText))
 * US: every level has ucode 0 (F3DEX.NoN and F3DEXBG.NoN) except 14, 38 and 52 (1: F3DEXBS.NoN and
 * F3DEXBGBS.NoN) and 58 (2: F3DEX.NoN for the level meshes too).
 */
export function levelUcodes(headerUcode: number): { main: number; alt: number } {
  const main = (headerUcode >= 2 ? headerUcode - 2 : headerUcode) & 3;
  return { main, alt: headerUcode >= 2 ? main : main + 4 };
}

/** What a level's world draw binds. */
export type LevelProgram = 'bounceRecords' | 'flagLights' | 'materialScroll' | 'animatedTextures' | 'tileScroll' | 'none';

/** src: projection.c:view_buildWorldDisplayList (the switch on `level`) */
export function levelProgram(levelId: number): LevelProgram {
  switch (levelId) {
    case LEVEL_W1_DINO_ARENA:
      return 'bounceRecords';
    case LEVEL_WMP_HEIST:
      return 'flagLights';
    case LEVEL_W2_HARBOUR:
      return 'materialScroll';
    case LEVEL_W1_POO_BOSS:
      return 'tileScroll';
    case LEVEL_WMP_VOLCANO_RACE:
      return 'animatedTextures';
  }
  return 'none';
}

/** src: include/conker/effect.h:BounceRecord (the fields used) */
export interface BounceRecord {
  table: number;
  dir: number;
  pos: number;
  speed: number;
  targetSpeed: number;
}

/** The level state the bind functions read. Structured-clone-able. */
export interface LevelState {
  frame: number;
  /** gLevelTexFrame, gLevelTexFrameTime (u8). */
  texFrame: number;
  texFrameTime: number;
  /** gTexAnimClock (u16), src: src/game/Effects/TintedObject/tintedobject.c */
  texAnimClock: number;
  /** gBounceRecords. */
  bounce: BounceRecord[];
  /** gFlagLightStates[5]. */
  flags: number[];
  /** Harbour: whether each of the three material zones is active (gameplay state), and gMaterialGlowLevels. */
  zonesActive: boolean[];
  glow: number[];
  /** Harbour: the ult the update writes into the G_SETTILESIZE after each material's G_SETTIMG (uls stays 2 here). */
  materialUlt: number[];
  /** gTile0ScrollS/T, gTile1ScrollS. src: src/game/Effects/HopSprite/hopsprite.c */
  tileScroll: [number, number, number];
}

/** effect_randomizeBounceRecordSpeeds. src: src/game/Effects/BounceRecords/bouncerecords.c */
function randomizeBounce(recs: BounceRecord[], scale: number, rng: GameRandom) {
  const range = ((scale * 50) >> 8) + 50;
  const minSpeed = (scale * 300) >> 8;
  for (const r of recs) r.targetSpeed = minSpeed + (rng.next() % range);
}

/**
 * The state right after the level setup: game_initLevelSubsystems clears gLevelTexFrame, the Dino
 * Arena setup seeds the bounce records (level_initBounceRecords), the Heist setup clears the flags.
 * src: src/game/Game/LevelInit/levelinit.c, src/game/Level/LevelSetupDinoArena/levelsetupdinoarena.c,
 *      src/game/Level/LevelSetupHeist/levelsetupheist.c
 */
export function initialLevelState(levelId: number, rng: GameRandom): LevelState {
  const s: LevelState = {
    frame: 0, texFrame: 0, texFrameTime: 0, texAnimClock: 0, bounce: [], flags: [0, 0, 0, 0, 0],
    zonesActive: [false, false, false], glow: [0, 0, 0], materialUlt: [2, 2, 2], tileScroll: [0, 0, 0],
  };
  if (levelProgram(levelId) === 'bounceRecords') {
    for (let i = 0; i < 10; i++) s.bounce.push({ table: Math.trunc(i / 5), dir: -1, pos: rng.next() % 5, speed: 0, targetSpeed: 0 });
    randomizeBounce(s.bounce, 100, rng);
    for (const r of s.bounce) r.speed = r.targetSpeed;
  }
  return s;
}

/** effect_updateBounceRecords (frameSteps is gFrameSteps, half the ticks). */
function updateBounce(recs: BounceRecord[], frameTicks: number, frameSteps: number) {
  for (const r of recs) {
    if (r.speed !== r.targetSpeed) {
      let target = r.targetSpeed;
      if (r.speed < 0) target = -target;
      const diff = target - r.speed;
      const step = frameTicks * 16;
      if (Math.abs(diff) < step) r.speed = target;
      else r.speed += step * (diff < 0 ? -1 : 1);
    }
    r.pos += r.speed * r.dir * frameSteps;
    const pos = r.pos;
    if (pos >= 0x500) {
      r.pos = 0x500 - (pos - 0x500);
      r.dir = -r.dir;
      if (r.pos >= 0x500) r.pos = 0x500 - 1;
    } else if (pos < 0) {
      r.pos = -pos;
      r.dir = -r.dir;
      if (r.pos < 0) r.pos = 0;
    }
  }
}

/**
 * One game frame of the level update hook (LevelHeader.updateCallback indexes gLevelUpdateHooks; the
 * hooks here are the ones whose state a bind function reads).
 */
export function stepLevel(_levelId: number, updateCallback: number, s0: LevelState, frameTicks: number, rng: GameRandom): LevelState {
  const s: LevelState = structuredClone(s0);
  s.frame++;
  const advance = (time: number, count: number) => {
    // src: levelupdate.c:effect_advanceLevelTexFrame
    s.texFrameTime = (s.texFrameTime + frameTicks) & 0xff;
    if (time < s.texFrameTime) {
      s.texFrame = (s.texFrame + 1) & 0xff;
      if (s.texFrame >= count) s.texFrame = 0;
      s.texFrameTime = 0;
    }
  };
  switch (updateCallback) {
    case 7: {
      // src: src/game/Effects/MaterialScroll/materialscroll.c:effect_levelUpdateMaterialScroll
      advance(5, 4);
      for (let i = 0; i < 3; i++) {
        if (s.zonesActive[i]) {
          if (s.glow[i] < 0x60) s.glow[i] = Math.min(0x60, s.glow[i] + frameTicks);
          s.materialUlt[i] = (s.materialUlt[i] + (s.glow[i] >> 4) * frameTicks) & 0xfff;
        } else {
          s.glow[i] = 0;
          s.materialUlt[i] = 2;
        }
      }
      break;
    }
    case 9:
      // src: bouncerecords.c:effect_levelUpdateBounceRecords
      updateBounce(s.bounce, frameTicks, frameTicks >> 1);
      break;
    case 10: {
      // src: src/game/Effects/FlagLights/flaglights.c:effect_levelUpdateFlagLights
      s.texFrame = (s.texFrame + 1) & 0xff;
      for (let i = 0; i < 5; i++) {
        const chance = s.flags[i] ? 70 : 35;
        if (rng.next() % 1000 < chance) s.flags[i] ^= 1;
      }
      break;
    }
    case 20:
      // src: src/game/Effects/HopSprite/hopsprite.c:effect_scrollTileTextures
      s.tileScroll = [s.tileScroll[0] + frameTicks * 26, s.tileScroll[1] - frameTicks * 28, s.tileScroll[2] - frameTicks * 28];
      break;
    case 24:
      // src: src/game/Effects/TintedObject/tintedobject.c:effect_advanceTexAnimClock
      s.texAnimClock = (s.texAnimClock + (frameTicks << 6)) & 0xffff;
      break;
    case 6:
      // src: src/game/Effects/RotatingZone/rotatingzone.c:effect_levelUpdateRotatingZone
      advance(5, 3);
      break;
  }
  return s;
}

/** A texture bound to a segment, with the C expression that picked it. */
export interface Binding {
  texture: number | undefined;
  /** The table word, e.g. `D_80090324[8]`. */
  from: string;
}

const word = (t: GameTables, base: number, index: number, name: string): Binding => ({ texture: textureWord(t, base + index * 4), from: `${name}[${index}]` });

/** The segments the level's bind function sets this frame. */
export function levelBindings(levelId: number, s: LevelState, t: GameTables): Record<number, Binding> {
  const out: Record<number, Binding> = {};
  switch (levelProgram(levelId)) {
    case 'bounceRecords': {
      // src: bouncerecords.c:effect_bindBounceRecordFrames (gBounceRecordFrameTables = gTexFrameTable0, gTexFrameTable1)
      s.bounce.forEach((r, i) => {
        const frame = Math.max(0, Math.min(4, r.pos >> 8));
        const table = r.table >= 2 ? 0 : r.table;
        out[i + 1] = table ? word(t, US_SYMBOLS.gTexFrameTable1, frame, 'gTexFrameTable1') : word(t, US_SYMBOLS.gTexFrameTable0, frame, 'gTexFrameTable0');
      });
      break;
    }
    case 'flagLights': {
      // src: flaglights.c:effect_bindFlagLightTextures
      const frame = s.texFrame >> 2;
      out[2] = word(t, US_SYMBOLS.D_80090324, frame % 3, 'D_80090324');
      out[3] = word(t, US_SYMBOLS.D_80090324, (frame + 1) % 3, 'D_80090324');
      for (let i = 0; i < 5; i++) out[i + 4] = word(t, US_SYMBOLS.D_80090324, s.flags[i] + 3, 'D_80090324');
      break;
    }
    case 'materialScroll': {
      // src: materialscroll.c:effect_bindMaterialTextures (D_80090324[8..12] run into D_80090338)
      for (let i = 0; i < 3; i++) out[i + 2] = s.zonesActive[i] ? word(t, US_SYMBOLS.D_80090324, 9 + s.texFrame, 'D_80090324') : word(t, US_SYMBOLS.D_80090324, 8, 'D_80090324');
      break;
    }
    case 'animatedTextures': {
      // src: tintedobject.c:effect_bindAnimatedTextures (gTexAnimFrameTables = gTexFrameTable0, gTexFrameTable1)
      const frame = s.texAnimClock >> 8;
      for (let i = 0; i < 6; i++) {
        const k = (frame + i * 13) % 5;
        out[i + 2] = i >= 4 ? word(t, US_SYMBOLS.gTexFrameTable1, k, 'gTexFrameTable1') : word(t, US_SYMBOLS.gTexFrameTable0, k, 'gTexFrameTable0');
      }
      break;
    }
  }
  return out;
}

/**
 * Tile sizes the world draw sets before the level display lists 0 and 1 (Poo Boss only:
 * effect_setScrolledTileSizes; the tiles keep them where the lists do not size them).
 * src: hopsprite.c:effect_setScrolledTileSizes
 */
export function levelTileSizes(levelId: number, s: LevelState): Record<number, { uls: number; ult: number; lrs: number; lrt: number }> | undefined {
  if (levelProgram(levelId) !== 'tileScroll') return undefined;
  return {
    0: { uls: (s.tileScroll[0] >> 7) & 0xfff, ult: (s.tileScroll[1] >> 7) & 0xfff, lrs: 0x47e, lrt: 0x47e },
    1: { uls: (s.tileScroll[2] >> 7) & 0xfff, ult: 0, lrs: 0x47e, lrt: 0x47e },
  };
}

/**
 * Harbour: the tile size effect_levelUpdateMaterialScroll writes after the G_SETTIMG of segment 2 + i
 * in level display list 0 (uls 2; ult 2 while the zone is inactive, rising with its glow while active).
 */
export function materialTileSizes(levelId: number, s: LevelState): Record<number, { uls: number; ult: number }> | undefined {
  if (levelProgram(levelId) !== 'materialScroll') return undefined;
  return { 2: { uls: 2, ult: s.materialUlt[0] }, 3: { uls: 2, ult: s.materialUlt[1] }, 4: { uls: 2, ult: s.materialUlt[2] } };
}

/** Every texture a level's bind function can bind on a segment (for the viewer's variants). */
export function levelCandidates(levelId: number, t: GameTables): Record<number, Binding[]> {
  const out: Record<number, Binding[]> = {};
  const add = (seg: number, b: Binding) => {
    const l = (out[seg] ??= []);
    if (b.texture !== undefined && !l.some((x) => x.texture === b.texture)) l.push(b);
  };
  switch (levelProgram(levelId)) {
    case 'bounceRecords':
      for (let i = 0; i < 10; i++) for (let f = 0; f < 5; f++) add(i + 1, i >= 5 ? word(t, US_SYMBOLS.gTexFrameTable1, f, 'gTexFrameTable1') : word(t, US_SYMBOLS.gTexFrameTable0, f, 'gTexFrameTable0'));
      break;
    case 'flagLights':
      for (const seg of [2, 3]) for (let f = 0; f < 3; f++) add(seg, word(t, US_SYMBOLS.D_80090324, f, 'D_80090324'));
      for (let i = 0; i < 5; i++) for (const f of [3, 4]) add(i + 4, word(t, US_SYMBOLS.D_80090324, f, 'D_80090324'));
      break;
    case 'materialScroll':
      for (let i = 0; i < 3; i++) for (let f = 8; f <= 12; f++) add(i + 2, word(t, US_SYMBOLS.D_80090324, f, 'D_80090324'));
      break;
    case 'animatedTextures':
      for (let i = 0; i < 6; i++) for (let f = 0; f < 5; f++) add(i + 2, i >= 4 ? word(t, US_SYMBOLS.gTexFrameTable1, f, 'gTexFrameTable1') : word(t, US_SYMBOLS.gTexFrameTable0, f, 'gTexFrameTable0'));
      break;
  }
  return out;
}

/** The name of the level setup routine LevelHeader.setupCallback picks (gLevelSetupFuncs), or undefined for none. */
export function setupRoutine(setupCallback: number | undefined): string | undefined {
  return setupCallback ? LEVEL_SETUP_FUNCS[setupCallback] || undefined : undefined;
}

/** The texture scrolls the level's setup routine registers. */
export function levelScrollCalls(setupCallback: number): readonly LevelScrollCall[] {
  return LEVEL_SETUP_SCROLLS[setupCallback] ?? [];
}

/** The pool texture a scroll call names, in this version. */
export function scrollTexture(call: LevelScrollCall, t: GameTables): number | undefined {
  return textureWord(t, call.vram);
}
