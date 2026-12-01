// The run-time state (src/runtime/): unit tests of each ported function, and a sweep over every model
// of the local ROMs that every runtime texture slot resolves to a texture or a labelled default.
// Prints the counts of what the game logic resolved and what fell back. Holds no game data.

import { describe, expect, it } from 'vitest';
import type { DecodedModel } from '../src/formats/model/common.ts';
import { RENDER_MODE_TABLES } from '../src/gen/rendermodes.ts';
import { CHARACTER_TYPE, LEVEL_ID } from '../src/gen/names.ts';
import { LEVEL_SETUP_FUNCS, LEVEL_SETUP_SCROLLS } from '../src/gen/levelscroll.ts';
import { US_SYMBOLS } from '../src/gen/symbols.us.ts';
import type { DlMaterial, DlTile } from '../src/n64/dl.ts';
import { attachSeg6, HELD_PROP_MODELS } from '../src/runtime/attach.ts';
import { findTexAnim, stepTexAnim } from '../src/runtime/objects.ts';
import { actorColours, levelTint, NO_TINT, worldObjectColours } from '../src/runtime/colours.ts';
import {
  applyExpression, bindFaceTextures, canBlink, expressionName, eyePartsHidden, eyeTarget, faceCandidates, revertExpression, showExpression,
  spawnFace, stepFace, updateBlink, updateEyes, type FaceDef,
} from '../src/runtime/face.ts';
import { initialLevelState, levelBindings, levelCandidates, levelProgram, levelTileSizes, levelUcodes, materialTileSizes, readLevelHeader, stepLevel, LEVEL_W1_DINO_ARENA, LEVEL_W1_POO_BOSS, LEVEL_W2_HARBOUR, LEVEL_WMP_HEIST, LEVEL_WMP_VOLCANO_RACE } from '../src/runtime/level.ts';
import { actorLights, defaultLightSetup, levelLightSetup, worldPointLights } from '../src/runtime/lights.ts';
import { eyeTileSizes, headTurn, lookTextureIndex } from '../src/runtime/look.ts';
import { initialRuntimeState, runtimeFrame, stepRuntime, variantFor, withColours, withExpression, type ModelRuntime } from '../src/runtime/model.ts';
import { GameRandom } from '../src/runtime/random.ts';
import { renderModeTable, withRenderModeTable } from '../src/runtime/rendermode.ts';
import { newTexScroll, texScrollAfter, texScrollClock, texScrollTile, tileOffset } from '../src/runtime/scroll.ts';
import { cosBinAngle, findTextureTables, textureWord, TEXTURE_TABLES_US, type GameTables } from '../src/runtime/tables.ts';
import { ALL, explorer, hasRom } from './roms.ts';

const id = (name: string) => Number(Object.entries(CHARACTER_TYPE).find(([, v]) => v === name)![0]);

/** Synthetic texture tables: word i of the unit holds 1000 + i. */
function tables(extra: Partial<GameTables> = {}): GameTables {
  const w = new Uint32Array(0x1820 / 4);
  for (let i = 0; i < w.length; i++) w[i] = 1000 + i;
  return { version: 'test', textureTablesAt: 0, textureWords: w, poolCount: 8000, ...extra };
}
const wordAt = (vram: number) => 1000 + (vram - TEXTURE_TABLES_US) / 4;

describe('math_random', () => {
  // The same generator written the other way round: bit 0 and bits 1-32 make a 33-bit value, bits 0-19
  // go in above bit 12, and the top bits fold into the low 12.
  const ref = (s: bigint) => {
    let a = ((s & 1n) << 32n) | ((s >> 1n) & 0xffffffffn);
    a ^= (s & 0xfffffn) << 12n;
    return (a ^ ((a >> 20n) & 0xfffn)) & ((1n << 64n) - 1n);
  };
  it('matches an independent formulation and stays in u32', () => {
    const r = new GameRandom(0x123456789abcdefn);
    let s = 0x123456789abcdefn;
    for (let i = 0; i < 200; i++) {
      const v = r.next();
      s = ref(s);
      expect(r.state).toBe(s);
      expect(v).toBe(Number(s & 0xffffffffn));
      expect(v).toBeGreaterThanOrEqual(0);
    }
  });
  it('is deterministic from a seed', () => {
    const a = new GameRandom(42n);
    const b = new GameRandom(42n);
    expect([a.next(), a.next(), a.next()]).toEqual([b.next(), b.next(), b.next()]);
    expect(new GameRandom(0n).state).toBe(1n);
  });
});

describe('texture tables', () => {
  it('finds the unit by its shape', () => {
    const d = new Uint8Array(0x400);
    const dv = new DataView(d.buffer);
    const at = 0x40;
    const put = (o: number, v: number) => dv.setUint32(at + o, v);
    for (let k = 0; k < 6; k++) put(k * 4, 10 + k); // gLevelAssetList4[0..5], [6] = 0
    for (let k = 0; k < 5; k++) put(0x1c + k * 4, 20 + k), put(0x34 + k * 4, 20 + k); // shared with gLevelAssetList2
    for (let k = 0; k < 10; k++) put(0x48 + k * 4, 30 + k), put(0x74 + k * 4, 30 + k); // shared with gLevelAssetList3
    put(0x9c + 4, 1);
    expect(findTextureTables(d)).toBe(at);
    expect(findTextureTables(new Uint8Array(0x400))).toBe(-1);
  });
  it('reads ids relative to gLevelAssetList4 and rejects non-ids', () => {
    const t = tables();
    expect(textureWord(t, US_SYMBOLS.D_80090324)).toBe(wordAt(US_SYMBOLS.D_80090324));
    expect(textureWord(t, US_SYMBOLS.gLevelAssetList4 - 4)).toBeUndefined();
    expect(textureWord({ ...t, poolCount: 10 }, US_SYMBOLS.D_80090324)).toBeUndefined();
  });
  it('math_cosBinAngle has the quadrant signs', () => {
    const t = {};
    expect(cosBinAngle(t, 0)).toBeCloseTo(1);
    expect(cosBinAngle(t, 64)).toBeCloseTo(0);
    expect(cosBinAngle(t, 128)).toBeCloseTo(-1);
    expect(cosBinAngle(t, 192)).toBeCloseTo(0);
    expect(cosBinAngle(t, 32)).toBeCloseTo(Math.SQRT1_2);
    expect(cosBinAngle(t, 160)).toBeCloseTo(-Math.SQRT1_2);
    expect(cosBinAngle(t, 224)).toBeCloseTo(Math.SQRT1_2);
  });
});

const CONKER: FaceDef = {
  model: id('MODEL_CONKER'),
  eyeTextures: [[25, 26, 27], [25, 26, 27]],
  swapTextureDefault: [14, 14],
  expressions: [
    { eyeCode: [25, 25], morphTarget: 0, morphDuration: 0, action: 0, swapTexture: [0, 0] },
    { eyeCode: [31, 30], morphTarget: 0, morphDuration: 0, action: 0, swapTexture: [38, 0] },
    { eyeCode: [27, 25], morphTarget: 0, morphDuration: 0, action: 0, swapTexture: [0, 0] },
  ],
};

describe('face', () => {
  it('spawns with open eyes and the default swap textures', () => {
    const s = spawnFace(CONKER, new GameRandom(7n));
    expect(s.eyeCode).toEqual([0, 0]);
    expect(s.swapTexture).toEqual([14, 14]);
    expect(s.blinkTimer).toBeGreaterThanOrEqual(50);
    expect(s.blinkTimer).toBeLessThan(100);
    expect(bindFaceTextures(CONKER, s)).toEqual({ eye: [25, 25], swap: [14, 14] });
  });
  it('binds the eye state textures (actor_bindSwapTextures)', () => {
    const s = spawnFace(CONKER);
    expect(bindFaceTextures(CONKER, { ...s, eyeCode: [1, 2] }).eye).toEqual([26, 27]);
  });
  it('applies an expression: eye codes + 10, swap textures with the default for 0', () => {
    const s = applyExpression(CONKER, { ...spawnFace(CONKER), expression: 1 });
    expect(s.eyeCode).toEqual([41, 40]);
    expect(s.swapTexture).toEqual([38, 14]);
    expect(bindFaceTextures(CONKER, s)).toEqual({ eye: [31, 30], swap: [38, 14] });
  });
  it('lets an expression override the open eye and the closed eye texture', () => {
    // expression 2 with eye codes below 10 (as after a revert of eye codes): the open eye shows the
    // expression's texture; a half-closed eye keeps its state texture unless the expression's is the closed one.
    const s = { ...spawnFace(CONKER), expression: 2, eyeCode: [0, 1] as [number, number] };
    expect(bindFaceTextures(CONKER, s).eye).toEqual([27, 26]);
    expect(bindFaceTextures(CONKER, { ...s, eyeCode: [1, 0] }).eye).toEqual([27, 25]);
  });
  it('reverts to the default and clears expression eye codes', () => {
    const s = showExpression(CONKER, spawnFace(CONKER), 1);
    expect(s.expression).toBe(1);
    const r = revertExpression(CONKER, s);
    expect(r.expression).toBe(0);
    expect(r.eyeCode).toEqual([0, 0]);
    expect(r.swapTexture).toEqual([14, 14]);
    expect(showExpression(CONKER, s, 0).eyeCode).toEqual([0, 0]);
  });
  it('blinks as face_updateBlink and actor_updateEyes do', () => {
    const rng = new GameRandom(3n);
    let s = { ...spawnFace(CONKER), blinkTimer: 3 };
    s = updateBlink(CONKER, s, 2, rng); // 3 >= 2: count down
    expect(s.blinkTimer).toBe(1);
    expect(s.eyeClosed).toEqual([0, 0]);
    s = updateBlink(CONKER, s, 2, rng); // 1 < 2: close, for one frame
    expect(s.eyeClosed).toEqual([1, 1]);
    expect(s.blinkTimer).toBe(1);
    s = updateEyes(s);
    expect(s.eyeCode).toEqual([1, 1]);
    // While the eye code is 1 the blink does not reopen: the eye goes on to closed.
    s = updateBlink(CONKER, s, 2, rng);
    expect(s.eyeClosed).toEqual([1, 1]);
    expect(s.blinkTimer).toBe(0);
    s = updateEyes(s);
    expect(s.eyeCode).toEqual([2, 2]);
    s = updateBlink(CONKER, s, 2, rng); // open again, 10-149 ticks
    expect(s.eyeClosed).toEqual([0, 0]);
    expect(s.blinkTimer).toBeGreaterThanOrEqual(10);
    expect(s.blinkTimer).toBeLessThan(150);
    s = updateEyes(s);
    expect(s.eyeCode).toEqual([1, 1]);
    expect(updateEyes(s).eyeCode).toEqual([0, 0]);
    // A held close reaches the closed texture.
    const held = updateEyes(updateEyes({ ...s, eyeClosed: [1, 1] }));
    expect(bindFaceTextures(CONKER, held).eye).toEqual([27, 27]);
    expect([0, 1, 2, 3, 4, 9].map(eyeTarget)).toEqual([0, 1, 0, 1, 2, 2]);
  });
  it('blinks only in the default expression (Conker: and 0x15)', () => {
    const s = spawnFace(CONKER);
    expect(canBlink(CONKER, s)).toBe(true);
    expect(canBlink(CONKER, { ...s, expression: 1 })).toBe(false);
    expect(canBlink(CONKER, { ...s, expression: 0x15 })).toBe(true);
    expect(canBlink({ model: id('MODEL_CARL_AND_QUENTIN') }, { ...s, expression: 1 })).toBe(true);
    // The boiler never blinks.
    expect(updateBlink({ model: id('MODEL_THE_BOILER') }, { ...s, blinkTimer: 0 }, 2, new GameRandom()).eyeClosed).toEqual([0, 0]);
  });
  it('blinks over time with the game timing', () => {
    const rng = new GameRandom(11n);
    let s = spawnFace(CONKER, rng);
    let closedFrames = 0;
    for (let i = 0; i < 30 * 60; i++) {
      s = stepFace(CONKER, s, 2, rng);
      if (s.eyeCode[0]) closedFrames++;
    }
    // A blink every 10-149 ticks (5-75 frames): about 48 a minute, each one frame half closed.
    expect(closedFrames).toBeGreaterThan(15);
    expect(closedFrames).toBeLessThan(200);
  });
  it('shows the lady cog eye parts', () => {
    const cog = { model: id('MODEL_RED_LADY_COG') };
    expect(eyePartsHidden(cog, spawnFace(CONKER))).toBe(0x7e & ~0x10 & ~0x40);
    expect(eyePartsHidden(CONKER, spawnFace(CONKER))).toBeUndefined();
  });
  it('lists every texture a slot can take, and names expressions from the C', () => {
    const c = faceCandidates(CONKER);
    expect([...c.eye[0]].sort()).toEqual([25, 26, 27, 31]);
    expect([...c.swap[0]].sort()).toEqual([14, 38]);
    expect(expressionName(CONKER, 0x2a)).toBe('hangover');
    expect(expressionName({ model: 5 }, 0x2a)).toBeUndefined();
  });
});

describe('look', () => {
  it('turns the head within the model limits (aim_turnHead)', () => {
    const lim = { headYaw: [-36, 12] as [number, number], headPitch: [32, -7] as [number, number] };
    expect(headTurn(lim, 0, 0)).toEqual({ headYaw: [0, 0], headPitch: [0, 0] });
    expect(headTurn(lim, 45, 30)).toEqual({ headYaw: [36, 12], headPitch: [32, 32] });
    expect(headTurn(lim, -90, -15)).toEqual({ headYaw: [-12, -36], headPitch: [-7, -7] });
  });
  it('sizes tiles 5 and 4 (actor_setTextureScroll)', () => {
    const t = eyeTileSizes({ width: 32, height: 16 }, { headYaw: [4, -6], headPitch: [0, 8] });
    expect(t[5]).toEqual({ uls: 6, ult: 2, lrs: 126, lrt: 62 });
    expect(t[4]).toEqual({ uls: (-4) & 0xfff, ult: 10, lrs: 126, lrt: 62 });
    expect(lookTextureIndex(id('MODEL_CONKER'))).toBe(14);
    expect(lookTextureIndex(id('MODEL_BOMB'))).toBeUndefined();
    expect(lookTextureIndex(id('MODEL_CONKER_LOD2'))).toBe(5);
  });
});

describe('render mode tables', () => {
  it('follows the draw functions', () => {
    expect(renderModeTable('actor', { alpha: 255 })).toBe('gModelOpaRenderModes');
    expect(renderModeTable('actor', { alpha: 128 })).toBe('gModelXluRenderModes');
    expect(renderModeTable('actor', { alpha: 255, mode: 3 })).toBe('gModelShadowRenderModes');
    expect(renderModeTable('worldObject', { alpha: 254 })).toBe('gWorldObjectXluRenderModes');
    expect(renderModeTable('effect', { alpha: 255, noZ: true })).toBe('gEffectOpaNoZRenderModes');
    expect(renderModeTable('effect', { alpha: 10 })).toBe('gEffectXluRenderModes');
  });
  it('swaps the other modes of table entries only', () => {
    const base = { renderMode: 5, otherModeH: 1, otherModeL: 2 } as DlMaterial;
    const own = { renderMode: -1, otherModeH: 7, otherModeL: 8 } as DlMaterial;
    const [a, b] = withRenderModeTable([base, own], 'gModelXluRenderModes');
    expect([a.otherModeH, a.otherModeL]).toEqual([...RENDER_MODE_TABLES.gModelXluRenderModes[5]]);
    expect(b).toBe(own);
    expect(() => withRenderModeTable([], 'nope')).toThrow();
  });
});

describe('colours', () => {
  it('stays untinted above water', () => {
    expect(levelTint({}, 0, 10, false)).toEqual(NO_TINT);
  });
  it('waves the tint under water (texture_updateTint)', () => {
    const t = { tint: { presets: [[0, 0, 0]], steps: [[16, 0, 0]], amps: [[20, 0, 0]], targets: [[200, 127, 50]] } };
    const f0 = levelTint(t, 0, 0, true)!;
    expect(f0.prim[0]).toBe(93); // 20 * cos 0 + 200 - 127
    expect(f0.prim[1]).toBe(0);
    expect(f0.env[2]).toBe(77);
    // A quarter turn later the wave is 0: 200 - 127 = 73.
    expect(levelTint(t, 0, 64, true)!.prim[0]).toBe(73);
  });
  it('gives the actor and object colours of the draw code', () => {
    const c = actorColours(NO_TINT, 200, 255);
    expect(c.prim.a).toBe(0);
    expect(c.env.a).toBe(200);
    expect(actorColours(NO_TINT, 255, 128, { on: true, colour: [1, 2, 3] }).fog).toEqual({ r: 1, g: 2, b: 3, a: 128 });
    expect(worldObjectColours(NO_TINT, 99).prim.a).toBe(255);
    const m = { prim: { r: 0, g: 0, b: 0, a: 0 }, env: { r: 0, g: 0, b: 0, a: 255 }, fog: { r: 0, g: 0, b: 0, a: 255 } } as DlMaterial;
    expect(withColours([m], c)[0].env.a).toBe(200);
    expect(withColours([m], actorColours(NO_TINT, 255, 255))[0]).toBe(m);
  });
});

describe('texture scrolls', () => {
  const tile = { uls: 0, ult: 0, lrs: 124, lrt: 124 };
  it('starts at the file and moves by speed * ticks / 8 per frame', () => {
    const s = newTexScroll(tile, false, 0, -8);
    expect(texScrollTile(s)).toEqual({ uls: 2, ult: 2 });
    const t = texScrollAfter(s, 1, 2);
    // ult = (scrollT - 16) / 8 + 2, wrapped to the 126-wide period.
    expect(t.scrollT).toBe(126 * 8 - 16);
    // 992 / 8 + 2 = 126 is the period: it wraps to 0.
    expect(texScrollTile(t).ult).toBe(0);
    expect(tileOffset({ uls: 0, ult: 0 }, { uls: 4, ult: 8 })).toEqual([1, 2]);
  });
  it('doubles the period and halves mip levels', () => {
    const s = newTexScroll(tile, true, 4, 0);
    expect(s.width).toBe(252);
    const a = texScrollAfter(s, 10, 2);
    expect(a.scrollS).toBe(80);
    expect(texScrollTile(a, 1).uls).toBe(Math.trunc((80 / 8 + 2) / 2));
    // Wraps around a full period.
    expect(texScrollAfter(s, 252 * 8 / 8, 2).scrollS).toBe(0);
  });
  it('finds the level clock that gives the tile sizes of a frame, nearest to the frames counted', () => {
    // A mip-mapped scrolled texture: the second tile is level 1 of the first tile's scroll (half its position,
    // with the first tile's size as the period), not a scroll of its own.
    const t0 = { uls: 0, ult: 0, lrs: 252, lrt: 252 };
    const t1 = { uls: 0, ult: 0, lrs: 124, lrt: 124 };
    const tiles = [
      { mip: 0, file: t0, doubled: false, speedS: 0, speedT: -8 },
      { mip: 1, file: t1, base: t0, doubled: false, speedS: 0, speedT: -8 },
    ];
    const at = (ticks: number) =>
      tiles.map((s) => {
        const now = texScrollTile(texScrollAfter(newTexScroll(s.base ?? s.file, s.doubled, s.speedS, s.speedT), ticks, 1), s.mip);
        return { ...now, lrs: s.file.lrs, lrt: s.file.lrt };
      });
    // Level 1 follows level 0: 300 ticks at -8 is ult (254 * 8 - 2400 + 2032) / 8 + 2 = 210, and half of it.
    expect(at(300).map((r) => r.ult)).toEqual([210, 105]);
    const file = [t0, t1, { uls: 0, ult: 0, lrs: 60, lrt: 60 }];
    // The frame has the two scrolled commands and one the file has too. The period is 254 ticks: of the clocks
    // that fit, the one nearest to the hint.
    const frame = [...at(300), file[2]];
    expect(texScrollClock(tiles, file, frame, 290)).toBe(300);
    expect(texScrollClock(tiles, file, frame, 560)).toBe(554);
    // Nothing moved: no answer.
    expect(texScrollClock(tiles, file, file, 290)).toBeUndefined();
  });
  it('the generator copied every level setup scroll', () => {
    expect(LEVEL_SETUP_FUNCS[12]).toBe('level_setupDinoArena');
    const dino = LEVEL_SETUP_SCROLLS[12];
    expect(dino.map((c) => [c.which, c.speedT, c.doubled])).toEqual([[0, -4, 1], [1, -4, 1]]);
    for (const list of Object.values(LEVEL_SETUP_SCROLLS)) for (const c of list) expect(c.vram).toBeGreaterThanOrEqual(TEXTURE_TABLES_US);
  });
});

describe('level binds', () => {
  const t = tables();
  it('picks the bind function by level, as view_buildWorldDisplayList', () => {
    expect(levelProgram(LEVEL_W1_DINO_ARENA)).toBe('bounceRecords');
    expect(levelProgram(LEVEL_WMP_HEIST)).toBe('flagLights');
    expect(levelProgram(LEVEL_W2_HARBOUR)).toBe('materialScroll');
    expect(levelProgram(LEVEL_W1_POO_BOSS)).toBe('tileScroll');
    expect(levelProgram(LEVEL_WMP_VOLCANO_RACE)).toBe('animatedTextures');
    expect(levelProgram(0)).toBe('none');
  });
  it('binds the bounce record frames to segments 1-10', () => {
    const rng = new GameRandom(5n);
    let s = initialLevelState(LEVEL_W1_DINO_ARENA, rng);
    expect(s.bounce).toHaveLength(10);
    const b = levelBindings(LEVEL_W1_DINO_ARENA, s, t);
    expect(b[1].texture).toBe(wordAt(US_SYMBOLS.gTexFrameTable0));
    expect(b[10].texture).toBe(wordAt(US_SYMBOLS.gTexFrameTable1));
    for (let i = 0; i < 300; i++) s = stepLevel(LEVEL_W1_DINO_ARENA, 9, s, 2, rng);
    for (const r of s.bounce) {
      expect(r.pos).toBeGreaterThanOrEqual(0);
      expect(r.pos).toBeLessThan(0x500);
    }
    expect(new Set(s.bounce.map((r) => r.pos >> 8)).size).toBeGreaterThan(1);
    expect(levelCandidates(LEVEL_W1_DINO_ARENA, t)[3]).toHaveLength(5);
  });
  it('binds the flag light textures', () => {
    const rng = new GameRandom(9n);
    let s = initialLevelState(LEVEL_WMP_HEIST, rng);
    const b = levelBindings(LEVEL_WMP_HEIST, s, t);
    expect(b[2].texture).toBe(wordAt(US_SYMBOLS.D_80090324));
    expect(b[4].texture).toBe(wordAt(US_SYMBOLS.D_80090324 + 12));
    for (let i = 0; i < 8; i++) s = stepLevel(LEVEL_WMP_HEIST, 10, s, 2, rng);
    expect(s.texFrame).toBe(8);
    expect(levelBindings(LEVEL_WMP_HEIST, s, t)[2].texture).toBe(wordAt(US_SYMBOLS.D_80090324 + 8));
  });
  it('binds the harbour materials by zone state and scrolls them while active', () => {
    const s = initialLevelState(LEVEL_W2_HARBOUR, new GameRandom());
    expect(levelBindings(LEVEL_W2_HARBOUR, s, t)[3].texture).toBe(wordAt(US_SYMBOLS.D_80090324 + 32));
    let a = { ...s, zonesActive: [true, false, false] };
    for (let i = 0; i < 20; i++) a = stepLevel(LEVEL_W2_HARBOUR, 7, a, 2, new GameRandom());
    expect(a.glow[0]).toBe(40);
    expect(levelBindings(LEVEL_W2_HARBOUR, a, t)[2].texture).toBe(wordAt(US_SYMBOLS.D_80090324 + (9 + a.texFrame) * 4));
    expect(materialTileSizes(LEVEL_W2_HARBOUR, a)![2].ult).toBeGreaterThan(2);
    expect(materialTileSizes(LEVEL_W2_HARBOUR, a)![3].ult).toBe(2);
  });
  it('animates the volcano race textures and the poo boss tiles', () => {
    let s = initialLevelState(LEVEL_WMP_VOLCANO_RACE, new GameRandom());
    for (let i = 0; i < 2; i++) s = stepLevel(LEVEL_WMP_VOLCANO_RACE, 24, s, 2, new GameRandom());
    expect(s.texAnimClock).toBe(256);
    expect(levelBindings(LEVEL_WMP_VOLCANO_RACE, s, t)[2].texture).toBe(wordAt(US_SYMBOLS.gTexFrameTable0 + 4));
    expect(levelBindings(LEVEL_WMP_VOLCANO_RACE, s, t)[7].texture).toBe(wordAt(US_SYMBOLS.gTexFrameTable1 + ((1 + 65) % 5) * 4));
    let p = initialLevelState(LEVEL_W1_POO_BOSS, new GameRandom());
    for (let i = 0; i < 10; i++) p = stepLevel(LEVEL_W1_POO_BOSS, 20, p, 2, new GameRandom());
    expect(p.tileScroll).toEqual([520, -560, -560]);
    expect(levelTileSizes(LEVEL_W1_POO_BOSS, p)![0]).toEqual({ uls: 4, ult: (-560 >> 7) & 0xfff, lrs: 0x47e, lrt: 0x47e });
  });
  it('reads the level header fields', () => {
    const b = new Uint8Array(0x4c);
    b[0x0a] = 15;
    b[0x0b] = 7;
    b[0x29] = 4;
    b[0x2b] = 1;
    b[0x3f] = 9;
    b.set([1, 2, 3, 4], 0x42);
    expect(readLevelHeader(b)).toEqual({ setupCallback: 15, updateCallback: 7, tintPreset: 4, ucode: 1, fogEnd: 9, fogColour: [1, 2, 3, 4] });
    expect(readLevelHeader(new Uint8Array(4))).toBeUndefined();
  });
});

describe('attachments', () => {
  const t = tables();
  it('resolves segment 6 by hook', () => {
    expect(attachSeg6(0x19, t)!.texture).toBe(wordAt(US_SYMBOLS.gAttachCycleTexIds));
    expect(attachSeg6(0x13, t)!.texture).toBe(wordAt(US_SYMBOLS.D_80090298 + 24));
    expect(attachSeg6(0x31, t)!.texture).toBe(wordAt(US_SYMBOLS.gBeamFrameTexIds + 24));
    expect(attachSeg6(0x99, t)!.texture).toBe(wordAt(US_SYMBOLS.gAttachToggleTexIds));
    // D_80090298[27] is the word of gAttachToggleTexIds[2].
    expect(attachSeg6(0x50, t)!.texture).toBe(wordAt(US_SYMBOLS.gAttachToggleTexIds + 8));
    expect(attachSeg6(0x8d, t)!.note).toContain('gameplay default');
    expect(attachSeg6(0x01, t)).toBeUndefined();
    expect(HELD_PROP_MODELS.has(0x8d)).toBe(true);
  });
});

describe('object texture animations', () => {
  it('finds the row by level and level model, as prop_animateTexture', () => {
    const windmill = 6;
    expect(findTexAnim(windmill, 9)?.framesName).toBe('D_8009177C');
    expect(findTexAnim(windmill, 8)).toBeUndefined();
    // Nursery part 1: kind 9 has its own row, every other object takes the kind 255 row.
    const nursery = Number(Object.entries(LEVEL_ID).find(([, n]) => n === 'LEVEL_W1_DOG_FISH_NURSERY_PART1')![0]);
    expect(findTexAnim(nursery, 9)?.framesName).toBe('D_800917D8');
    expect(findTexAnim(nursery, 5)?.framesName).toBe('D_80090338');
  });
  it('plays back and forth from frame 1', () => {
    const row = { frames: 0, framesName: '', frameCount: 3, kind: 1, levelId: 1, ticksPerFrame: 1, pingPong: 1 };
    let s = { tick: 0, direction: 0 };
    const frames: number[] = [];
    for (let i = 0; i < 6; i++) {
      const r = stepTexAnim(row, s);
      s = r.state;
      frames.push(r.frame);
    }
    expect(frames).toEqual([1, 2, 2, 1, 0, 1]);
    const loop = { ...row, pingPong: 0, ticksPerFrame: 2 };
    s = { tick: 0, direction: 0 };
    const f2: number[] = [];
    for (let i = 0; i < 7; i++) {
      const r = stepTexAnim(loop, s);
      s = r.state;
      f2.push(r.frame);
    }
    expect(f2).toEqual([0, 1, 1, 2, 2, 0, 0]);
  });
});

describe('lights', () => {
  it('defaults to light_reset: white ambient, no directional light', () => {
    expect(actorLights(defaultLightSetup(), true)).toEqual({ ambient: [254, 254, 254], directional: [0, 0, 0] });
  });
  it('reads the level light zones and mixes them as light_pickLights', () => {
    const z = new Uint8Array(0x34 * 2);
    const dv = new DataView(z.buffer);
    z[0x15] = 0x0a << 2;
    dv.setUint32(0x18, 0x00405060); // ambient r 0x60 g 0x50 b 0x40
    z[0x34 + 0x15] = 0x10 << 2;
    dv.setUint32(0x34 + 0x18, 0x80ffffff); // white directional, ambient amount 0x80
    dv.setUint32(0x34 + 0x1c, 0x40ffffff); // white tint, directional amount 0x40
    const s = levelLightSetup(z);
    expect(s.ambient).toEqual([0x60, 0x50, 0x40]);
    expect(s.dirAmount).toBe(0x40);
    expect(s.ambientAmount).toBe(0x80);
    const l = actorLights(s, true);
    expect(l.directional[0]).toBe((255 * ((((255 - 0x60) * 0x40) >> 8) + 0x60)) >> 8);
    expect(l.ambient[0]).toBe((255 * ((((255 - 0x60) * 0x80) >> 8) + 0x60)) >> 8);
    expect(actorLights(s, false)).toEqual({ ambient: [0x60, 0x50, 0x40], directional: [0, 0, 0] });
  });
  it('reads the point lights of the LIGHT_SETUP zones as light_applyZone does', () => {
    const z = new Uint8Array(0x34 * 3);
    const dv = new DataView(z.buffer);
    const zone = (i: number, x: number, y: number, zz: number, d1: number, d2: number, d3: number) => {
      const o = i * 0x34;
      dv.setInt16(o, x);
      dv.setInt16(o + 2, y);
      dv.setInt16(o + 4, zz);
      z[o + 0x15] = 0x09 << 2;
      dv.setUint32(o + 0x18, d1);
      dv.setUint32(o + 0x1c, d2);
      dv.setUint32(o + 0x20, d3);
    };
    zone(0, -100, 200, 300, 0x03112233, 0x00003200, 0x0000002a); // world and actor light, radius 0x32, callback 0x2a
    zone(1, 1, 2, 3, 0x82ffffff, 0x00001000, 0); // actor light only, off at level start
    zone(2, 4, 5, 6, 0x01ffffff, 0x00001000, 0); // world light
    const s = levelLightSetup(z);
    expect(s.points.map(({ driver: _d, ...p }) => p)).toEqual([
      { pos: [-100, 200, 300], radius: 0x32, colour: [0x33, 0x22, 0x11], mask: 3, disabled: false, callback: 0x2a, group: 0, source: 'zone 0' },
      { pos: [1, 2, 3], radius: 0x10, colour: [255, 255, 255], mask: 2, disabled: true, callback: 0, group: 0, source: 'zone 1' },
      { pos: [4, 5, 6], radius: 0x10, colour: [255, 255, 255], mask: 1, disabled: false, callback: 0, group: 0, source: 'zone 2' },
    ]);
    // Callback 0x2a is gLightCallbacks[42], light_cbColourAnimFollow60: a radius that follows a sine colour animation.
    expect(s.points[0].driver).toMatchObject({ status: 'ported' });
    expect(s.points[0].driver?.fn).toContain('light_cbColourAnimFollow60');
    // The world pick (level meshes, world objects): mask bit 0 and switched on.
    expect(worldPointLights(s).map((p) => p.pos)).toEqual([[-100, 200, 300], [4, 5, 6]]);
  });
  it('names the two microcodes of a level as cutscene_loadMicrocodes does', () => {
    expect(levelUcodes(0)).toEqual({ main: 0, alt: 4 });
    expect(levelUcodes(1)).toEqual({ main: 1, alt: 5 });
    // From 2 up the level meshes run on the main microcode too.
    expect(levelUcodes(2)).toEqual({ main: 0, alt: 0 });
    expect(levelUcodes(3)).toEqual({ main: 1, alt: 1 });
  });
});

describe('runtime frame', () => {
  const tile = (o: Partial<DlTile>): DlTile => ({ fmt: 0, siz: 2, line: 8, tmem: 0, palette: 0, cmS: 0, cmT: 0, maskS: 5, maskT: 5, shiftS: 0, shiftT: 0, uls: 2, ult: 2, lrs: 126, lrt: 126, image: 0, ...o });
  const rt: ModelRuntime = {
    draw: 'actor',
    slots: [{ segment: 6, name: 'eye', source: 'game', note: '', texture: 101, choices: [] }],
    variants: [{ image: 0, segment: 6, texture: 103, decoded: null }],
    face: { ...CONKER, textureIds: Array.from({ length: 40 }, (_, i) => 100 + i), names: [] },
    look: { limits: { headYaw: [-36, 12], headPitch: [32, -7] }, texture: { width: 32, height: 32 } },
    scrolls: [{ kind: 'look', material: 0, tile: 0, tileNo: 4, file: { uls: 2, ult: 2 } }],
    renderModes: { choices: [], initial: 'gModelOpaRenderModes' },
    lights: defaultLightSetup(),
    tables: tables(),
  };
  it('binds the face, moves the eye tiles and picks the table', () => {
    let s = initialRuntimeState(rt);
    let f = runtimeFrame(rt, s);
    expect(f.textures[6]).toBe(125);
    expect(f.textures[10]).toBe(114);
    expect(f.renderModeTable).toBe('gModelOpaRenderModes');
    s = withExpression(rt, s, 1);
    f = runtimeFrame(rt, { ...s, look: { yaw: 45, pitch: 0 }, alpha: 100 });
    expect(f.textures[6]).toBe(131);
    expect(f.textures[10]).toBe(138);
    // Tile 4 takes headYaw[1] = 12 at a 45 degree turn: uls 14 against the file's 2.
    expect(f.tileOffsets.get(0)![0]).toEqual([3, 0]);
    expect(f.renderModeTable).toBe('gModelXluRenderModes');
    expect(runtimeFrame(rt, { ...s, eyeState: 2 }).textures[6]).toBe(131); // the expression's eye code wins
    expect(runtimeFrame(rt, { ...initialRuntimeState(rt), eyeState: 2 }).textures[6]).toBe(127);
    expect(runtimeFrame(rt, { ...s, slotOverride: { 6: 103 } }).textures[6]).toBe(103);
  });
  it('keeps the effect models out of the tint rule (their colours are particle parameters)', () => {
    const fx: ModelRuntime = { ...rt, draw: 'effect', face: undefined, look: undefined, scrolls: [], tintPreset: 0 };
    const c = runtimeFrame(fx, { ...initialRuntimeState(fx), underwater: true, alpha: 10 }).colours;
    expect(c).toEqual(actorColours(NO_TINT, 255, 255));
  });
  it('picks the variant of a slot image and steps the clock', () => {
    const mesh = { images: [{ ref: { kind: 'slot', id: 6, offset: 0 } }] } as unknown as Parameters<typeof variantFor>[1];
    const s = initialRuntimeState(rt);
    expect(variantFor(rt, mesh, runtimeFrame(rt, { ...s, slotOverride: { 6: 103 } })).get(0)).toBe(rt.variants[0]);
    expect(variantFor(rt, mesh, runtimeFrame(rt, s)).get(0)).toBeNull();
    let b = { ...s, blink: true };
    for (let i = 0; i < 400; i++) b = stepRuntime(rt, b);
    expect(b.frame).toBe(400);
    expect(b.seed).not.toBe(s.seed);
    void tile;
  });
});

// ---- sweep over the ROMs --------------------------------------------------------------------------

const MODEL_FORMATS = new Set(['model', 'modelasset', 'levelmodels', 'attachmodel', 'swarmmodel']);

interface Counts {
  models: number;
  withSlots: number;
  slots: number;
  game: number;
  fallback: number;
  none: number;
  bySource: Record<string, number>;
  variants: number;
  scrolls: Record<string, number>;
  problems: string[];
}

describe.each(ALL)('runtime sweep %s', (v) => {
  it.skipIf(!hasRom(v))('resolves every runtime slot to a texture or a labelled default', async () => {
    const ex = await explorer(v);
    const c: Counts = { models: 0, withSlots: 0, slots: 0, game: 0, fallback: 0, none: 0, bySource: {}, variants: 0, scrolls: {}, problems: [] };
    for (const a of ex.assets.values()) {
      if (!MODEL_FORMATS.has(a.format) || !a.path) continue;
      const d = await ex.format(a.format)!.decode(ex.unpacked(a), a, ex);
      const m = d.value as DecodedModel;
      c.models++;
      const rt = m.runtime;
      if (!rt) continue;
      if (rt.slots.length) c.withSlots++;
      // Every texture slot the display lists use has a runtime entry with a note.
      for (const s of m.mesh.slots) {
        if (s.use !== 'texture' && s.use !== 'palette') continue;
        const info = rt.slots.find((x) => x.segment === s.segment);
        if (!info) c.problems.push(`${a.id}: segment ${s.segment} has no runtime entry`);
      }
      for (const s of rt.slots) {
        c.slots++;
        const key = `${a.format} ${s.source}`;
        c.bySource[key] = (c.bySource[key] ?? 0) + 1;
        if (!s.note) c.problems.push(`${a.id}: segment ${s.segment} has no note`);
        if (s.source === 'none') {
          c.none++;
          continue;
        }
        if (s.texture === undefined || !ex.asset(`tex/${s.texture}`)) c.problems.push(`${a.id}: segment ${s.segment} resolves to texture ${s.texture}, not in the pool`);
        if (s.source === 'game') c.game++;
        else c.fallback++;
      }
      // Slot images of resolved slots are decoded.
      m.mesh.images.forEach((img, i) => {
        if (img.ref.kind !== 'slot') return;
        const info = rt.slots.find((x) => x.segment === img.ref.id);
        if (info?.texture !== undefined && !m.images[i]) c.problems.push(`${a.id}: image ${i} (segment ${img.ref.id}) did not decode`);
      });
      c.variants += rt.variants.length;
      for (const t of rt.scrolls) c.scrolls[t.kind] = (c.scrolls[t.kind] ?? 0) + 1;
      // The frame functions run on every model.
      let s = initialRuntimeState(rt);
      runtimeFrame(rt, s);
      s = stepRuntime(rt, { ...s, blink: true });
      runtimeFrame(rt, s);
    }
    console.log(`runtime ${v}: ${c.models} models, ${c.withSlots} with runtime texture slots; ${c.slots} slots: ${c.game} by game logic, ${c.fallback} labelled defaults, ${c.none} not bound (labelled); ${c.variants} variants; scrolls ${JSON.stringify(c.scrolls)}`);
    console.log(`runtime ${v} by format: ${JSON.stringify(c.bySource)}`);
    // Every version: the .data tables come from versions.ts (ECTS: the relocated texturetables.c runs).
    expect(c.problems).toEqual([]);
    expect(c.game).toBeGreaterThan(200);
  });
});
