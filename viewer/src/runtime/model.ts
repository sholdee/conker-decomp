// The run-time state of one model, and what it turns into for the renderer: segment bindings, tile
// offsets, colours, lights and the render mode table. Pure: the inputs are the decoded model's
// ModelRuntime (made in the worker by src/formats/model/runtime.ts) and a RuntimeState.
// docs/formats/runtime.md.

import type { DlColor, DlMaterial, DlResult } from '../n64/dl.ts';
import type { DecodedImage } from '../n64/texprovider.ts';
import { actorColours, levelColours, levelTint, worldObjectColours, NO_TINT, type DrawColours } from './colours.ts';
import { bindFaceTextures, eyePartsHidden, showExpression, spawnFace, stepFace, type FaceDef, type FaceState } from './face.ts';
import { levelBindings, levelTileSizes, materialTileSizes, stepLevel, initialLevelState, type LevelHeaderInfo, type LevelState } from './level.ts';
import { actorLights, lightSetupAt, worldPointLights, type LevelLightSetup } from './lights.ts';
import { cloneLights, initialLights, pickedLights, stepLights, worldPick, type LightsState, type PickCamera } from './pointlights.ts';
import { eyeTileSizes, headTurn, type HeadLimits, type TileSize } from './look.ts';
import { GameRandom } from './random.ts';
import { stepTexAnim, type TexAnimState } from './objects.ts';
import type { TexAnimRow } from '../gen/levelscroll.ts';
import { renderModeTable, type DrawKind } from './rendermode.ts';
import { newTexScroll, texScrollAfter, texScrollTile, tileOffset } from './scroll.ts';
import type { GameTables } from './tables.ts';

/** One texture a runtime slot can hold. */
export interface SlotChoice {
  texture: number | undefined;
  /** Where the C takes it from (a table word, a texture table index). */
  from: string;
  /** When the game binds it. */
  when?: string;
}

/** How a runtime texture slot gets its texture. */
export type SlotSource = 'game' | 'default' | 'none';

export interface RuntimeSlotInfo {
  segment: number;
  name: string;
  /**
   * 'game': the ported game logic picks the texture; 'default': a labelled default stands in for live
   * gameplay state (or the C leaves the segment to an earlier draw); 'none': nothing to show.
   */
  source: SlotSource;
  note: string;
  /** The texture shown in the default state (and exported). */
  texture?: number;
  /** Set when the segment points at the palette at the end of the bound texture (texture_addBinding's palette). */
  palette?: 256 | 16;
  /** The segment always holds the same texture as segment `linked` (a texture and its palette). */
  linked?: number;
  choices: SlotChoice[];
}

/** A slot image decoded with one of its slot's textures. */
export interface SlotVariant {
  /** Index into DlResult.images. */
  image: number;
  segment: number;
  texture: number;
  decoded: DecodedImage | null;
}

/** A tile whose origin the run-time state moves, and why. */
export type ScrollTarget =
  | { kind: 'look'; material: number; tile: 0 | 1; tileNo: number; file: { uls: number; ult: number } }
  | { kind: 'levelTile'; material: number; tile: 0 | 1; tileNo: number; file: { uls: number; ult: number } }
  | { kind: 'material'; material: number; tile: 0 | 1; segment: number; file: { uls: number; ult: number } }
  | {
      kind: 'texScroll';
      material: number;
      tile: 0 | 1;
      /** The mip level of this tile: the game halves the position once per level (flamethrower_updateTexScrolls). */
      mip: number;
      /** This tile's own G_SETTILESIZE in the file. */
      file: { uls: number; ult: number; lrs: number; lrt: number };
      /**
       * The G_SETTILESIZE the TexScroll was made from, when it is not this tile's: the first tile after the
       * G_SETTIMG (mip level 0). Its size is the period and its origin the start (flamethrower_newTexScroll).
       */
      base?: { uls: number; ult: number; lrs: number; lrt: number };
      doubled: boolean;
      speedS: number;
      speedT: number;
      src: string;
    };

export interface ModelRuntime {
  draw: DrawKind | 'level';
  slots: RuntimeSlotInfo[];
  variants: SlotVariant[];
  /** Characters: the face code's inputs, and the pool id of each texture table entry. */
  face?: FaceDef & { textureIds: number[]; names: (string | undefined)[] };
  /** Characters: the head turn limits and the texture whose size the eye tiles take. */
  look?: { limits: HeadLimits; texture: { width: number; height: number } };
  level?: { levelId: number; header?: LevelHeaderInfo; objectAnim?: { row: TexAnimRow; ids: (number | undefined)[] } };
  scrolls: ScrollTarget[];
  renderModes: { choices: string[]; initial: string };
  lights: LevelLightSetup;
  tables: GameTables;
  /** Level tint preset (LevelHeader.tintPreset), for the under water tint. */
  tintPreset?: number;
  fog?: { on: boolean; colour: [number, number, number] };
}

/** What the user and the clock set. */
export interface RuntimeState {
  frame: number;
  /** gFrameTicks per game frame (2: 30 frames a second). */
  frameTicks: number;
  /**
   * The texture scrolls' tick count, when it is set apart from `frame * frameTicks` (the fidelity harness: the game's
   * ticks per frame vary). The scrolls advance by ticks; the level tint advances by frames, so it keeps `frame`.
   */
  scrollTicks?: number;
  face?: FaceState;
  /** Let the game's blink logic run. */
  blink: boolean;
  /** A fixed eye state (0 open, 1 half, 2 closed) instead of the blink logic, or -1. */
  eyeState: number;
  look: { yaw: number; pitch: number };
  level?: LevelState;
  /** The object texture animation (WorldObject.touch animState). */
  texAnim: TexAnimState;
  /** Harbour material zones active (gameplay state). */
  zonesActive: [boolean, boolean, boolean];
  alpha: number;
  /** actor_emitModel's draw mode (0 normal, 3 shadow). */
  drawMode: number;
  /** A table chosen by the user instead of the game's rule, or ''. */
  renderModeOverride: string;
  underwater: boolean;
  /** Level meshes: light them with the level's point lights too (on by default). */
  pointLights: boolean;
  /** Fog alpha (255: no fade). The game takes it from the camera distance. */
  fogAlpha: number;
  /** Slot textures chosen by the user (segment -> pool id). */
  slotOverride: Record<number, number>;
  /** Level meshes: the point lights as their effects leave them at `frame` (runtime/pointlights.ts). */
  lights?: LightsState;
  /**
   * light_setDaylight at level start: day (default: a new game, gTaskDoneBits[4] bit 7 clear) or night (story
   * progress). Only levels with LevelLightSetup.daylight change with it.
   */
  daylight: boolean;
  seed: bigint;
}

export function initialRuntimeState(rt: ModelRuntime, opts: { daylight?: boolean } = {}): RuntimeState {
  const daylight = opts.daylight ?? true;
  const seed = rt.tables.seed ?? 1n;
  const rng = new GameRandom(seed);
  return {
    frame: 0,
    frameTicks: 2,
    face: rt.face ? spawnFace(rt.face, rng) : undefined,
    blink: false,
    eyeState: -1,
    look: { yaw: 0, pitch: 0 },
    level: rt.level ? initialLevelState(rt.level.levelId, rng) : undefined,
    lights: rt.draw === 'level' ? initialLights(lightSetupAt(rt.lights, daylight), rng) : undefined,
    daylight,
    texAnim: { tick: 0, direction: 0 },
    zonesActive: [false, false, false],
    alpha: 255,
    drawMode: 0,
    renderModeOverride: '',
    underwater: false,
    pointLights: true,
    fogAlpha: 255,
    slotOverride: {},
    seed: rng.state,
  };
}

/**
 * light_setDaylight(day) on a running state (as a script would call it): the ambient follows s.daylight, and
 * light_setGroupDisabled switches the group's lights. src: src/game/Effects/Light/light.c:light_setDaylight
 */
export function withDaylight(rt: ModelRuntime, s: RuntimeState, day: boolean): RuntimeState {
  const group = rt.lights.daylight?.group;
  let lights = s.lights;
  if (lights && group !== undefined) {
    lights = cloneLights(lights);
    rt.lights.points.forEach((p, i) => {
      if (p.group === group) lights!.lights[i].disabled = day;
    });
  }
  return { ...s, daylight: day, lights };
}

/** Shows an expression (index 0 reverts to the default). */
export function withExpression(rt: ModelRuntime, s: RuntimeState, index: number): RuntimeState {
  if (!rt.face || !s.face) return s;
  return { ...s, face: showExpression(rt.face, s.face, index) };
}

/** Advances the clock by one game frame: the face and the level hooks run. */
export function stepRuntime(rt: ModelRuntime, s: RuntimeState): RuntimeState {
  const rng = new GameRandom(s.seed);
  let face = s.face;
  if (face && rt.face && s.blink && s.eyeState < 0) face = stepFace(rt.face, face, s.frameTicks, rng);
  let level = s.level;
  if (level && rt.level) level = stepLevel(rt.level.levelId, rt.level.header?.updateCallback ?? 0, { ...level, zonesActive: [...s.zonesActive] }, s.frameTicks, rng);
  const texAnim = rt.level?.objectAnim ? stepTexAnim(rt.level.objectAnim.row, s.texAnim).state : s.texAnim;
  const lights = s.lights ? stepLights(cloneLights(s.lights), s.frameTicks, rng, rt.lights) : undefined;
  return { ...s, frame: s.frame + 1, face, level, texAnim, lights, seed: rng.state };
}

export interface RuntimeFrame {
  /** Segment -> pool texture bound this frame (undefined: nothing to show). */
  textures: Record<number, number | undefined>;
  /** Per material: texel offsets of its two tiles. */
  tileOffsets: Map<number, [[number, number], [number, number]]>;
  colours: DrawColours;
  /**
   * Colours 0-1. `points`: a level mesh's point lights: with a camera the ten light_pickLights gives the world draw
   * (runtime/pointlights.ts:worldPick), else every world light that is on (runtime/lights.ts:worldPointLights).
   * `picked`: the indices of those lights in ModelRuntime.lights.points.
   */
  lights: {
    ambient: [number, number, number];
    directional: [number, number, number];
    points: { pos: [number, number, number]; radius: number; color: [number, number, number]; dir?: [number, number, number] }[];
    picked?: number[];
  };
  renderModeTable: string;
  /** Lady cogs: hidden-part bits 1-6 (face_showEyeParts). */
  eyeParts?: number;
}

const unit = (c: number[]) => c.map((x) => x / 255) as [number, number, number];

/** `camera`: where the view's camera is (world units), for light_pickLights. */
export function runtimeFrame(rt: ModelRuntime, s: RuntimeState, opts: { camera?: PickCamera } = {}): RuntimeFrame {
  const textures: Record<number, number | undefined> = {};
  for (const sl of rt.slots) textures[sl.segment] = sl.texture;
  let eyeParts: number | undefined;
  if (rt.face && s.face) {
    let f = s.face;
    if (s.eyeState >= 0) f = { ...f, eyeCode: [f.eyeCode[0] >= 10 ? f.eyeCode[0] : s.eyeState, f.eyeCode[1] >= 10 ? f.eyeCode[1] : s.eyeState] };
    const b = bindFaceTextures(rt.face, f);
    const id = (i: number) => rt.face!.textureIds[i];
    textures[6] = id(b.eye[0]);
    textures[7] = id(b.eye[1]);
    textures[10] = id(b.swap[0]);
    textures[11] = id(b.swap[1]);
    eyeParts = eyePartsHidden(rt.face, f);
  }
  if (rt.level && s.level) {
    for (const [seg, b] of Object.entries(levelBindings(rt.level.levelId, { ...s.level, zonesActive: [...s.zonesActive] }, rt.tables))) textures[Number(seg)] = b.texture;
  }
  if (rt.level?.objectAnim) {
    // The frame the next prop_animateTexture call binds (it steps before it binds).
    const id = rt.level.objectAnim.ids[stepTexAnim(rt.level.objectAnim.row, s.texAnim).frame];
    for (const sl of rt.slots) if (sl.note.includes('prop_animateTexture')) textures[sl.segment] = id;
  }
  for (const [seg, t] of Object.entries(s.slotOverride)) {
    textures[Number(seg)] = t;
    for (const sl of rt.slots) if (sl.linked === Number(seg)) textures[sl.segment] = t;
  }

  const tileOffsets = new Map<number, [[number, number], [number, number]]>();
  const put = (m: number, tile: 0 | 1, o: [number, number]) => {
    const e = tileOffsets.get(m) ?? [[0, 0], [0, 0]];
    e[tile] = o;
    tileOffsets.set(m, e);
  };
  let eyeTiles: Record<number, TileSize> | undefined;
  if (rt.look) eyeTiles = eyeTileSizes(rt.look.texture, headTurn(rt.look.limits, s.look.yaw, s.look.pitch));
  const levelTiles = rt.level && s.level ? levelTileSizes(rt.level.levelId, s.level) : undefined;
  const matTiles = rt.level && s.level ? materialTileSizes(rt.level.levelId, s.level) : undefined;
  for (const t of rt.scrolls) {
    if (t.kind === 'look' && eyeTiles?.[t.tileNo]) put(t.material, t.tile, tileOffset(t.file, eyeTiles[t.tileNo]));
    else if (t.kind === 'levelTile' && levelTiles?.[t.tileNo]) put(t.material, t.tile, tileOffset(t.file, levelTiles[t.tileNo]));
    else if (t.kind === 'material' && matTiles?.[t.segment]) put(t.material, t.tile, tileOffset(t.file, matTiles[t.segment]));
    else if (t.kind === 'texScroll') {
      const scroll = newTexScroll(t.base ?? t.file, t.doubled, t.speedS, t.speedT);
      const sc = s.scrollTicks !== undefined ? texScrollAfter(scroll, s.scrollTicks, 1) : texScrollAfter(scroll, s.frame, s.frameTicks);
      put(t.material, t.tile, tileOffset(t.file, texScrollTile(sc, t.mip)));
    }
  }

  // src: textureload.c:texture_updateTint: the wave phase steps once a call, and projection.c calls it once a frame
  // for each view, so the tint counts frames (gFrameTicks moves only the levels toward their targets).
  const tint = rt.tintPreset !== undefined ? (levelTint(rt.tables, rt.tintPreset, s.frame, s.underwater) ?? NO_TINT) : NO_TINT;
  // Effect models take prim and env from their particle parameters (math_pickPrimColour,
  // math_pickEnvColour in src/game/Effects/ModelEffect/modeleffect.c:effect_drawModelEffect), not from
  // the tint: not ported, so they keep the decoder's state (black, prim alpha 0, env alpha 255; fog
  // 0, 0, 0, 255 as the C sets it).
  const colours =
    rt.draw === 'actor'
      ? actorColours(tint, s.alpha, s.fogAlpha, rt.fog)
      : rt.draw === 'level'
        ? levelColours(tint)
        : rt.draw === 'effect'
          ? actorColours(NO_TINT, 0xff, 0xff)
          : worldObjectColours(tint, s.alpha);
  const l = actorLights(lightSetupAt(rt.lights, s.daylight), rt.draw === 'actor');
  const renderMode = rt.draw === 'level' ? '' : s.renderModeOverride || renderModeTable(rt.draw, { alpha: s.alpha, mode: s.drawMode });
  // Only a level file is shown where its lights are: the other models have no place in a level here.
  let points: RuntimeFrame['lights']['points'] = [];
  let picked: number[] | undefined;
  if (rt.draw === 'level' && s.pointLights) {
    if (s.lights && opts.camera) {
      picked = worldPick(rt.lights, s.lights, opts.camera);
      points = pickedLights(s.lights, picked);
    } else if (s.lights) {
      picked = rt.lights.points.flatMap((p, i) => (p.mask & 1 && !s.lights!.lights[i].disabled && s.lights!.lights[i].radius > 0 ? [i] : []));
      points = pickedLights(s.lights, picked);
    } else points = worldPointLights(lightSetupAt(rt.lights, s.daylight)).map((p) => ({ pos: p.pos, radius: p.radius, color: unit(p.colour) }));
  }
  return { textures, tileOffsets, colours, lights: { ambient: unit(l.ambient), directional: unit(l.directional), points, picked }, renderModeTable: renderMode, eyeParts };
}

/** Index of the variant to show for each slot image, given the frame's bindings (-1: keep the decoded one). */
export function variantFor(rt: ModelRuntime, mesh: DlResult, f: RuntimeFrame): Map<number, SlotVariant | null> {
  const out = new Map<number, SlotVariant | null>();
  mesh.images.forEach((img, i) => {
    if (img.ref.kind !== 'slot') return;
    const tex = f.textures[img.ref.id];
    if (tex === undefined) {
      out.set(i, null);
      return;
    }
    out.set(i, rt.variants.find((v) => v.image === i && v.texture === tex) ?? null);
  });
  return out;
}

/**
 * The materials with the frame's colours: prim, env and fog come from the draw code (no asset
 * display list sets them), so they replace the decoded ones on every material.
 */
export function withColours(materials: readonly DlMaterial[], c: DrawColours): DlMaterial[] {
  const same = (a: DlColor, b: DlColor) => a.r === b.r && a.g === b.g && a.b === b.b && a.a === b.a;
  return materials.map((m) => (same(m.prim, c.prim) && same(m.env, c.env) && same(m.fog, c.fog) ? m : { ...m, prim: c.prim, env: c.env, fog: c.fog }));
}
