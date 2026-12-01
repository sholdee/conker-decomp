// Eyes, blinking and expressions of a character: which textures the game binds to segments 6, 7, 10
// and 11. Pure functions over a FaceState that mirrors the Actor fields they use. docs/formats/runtime.md.
//
// src: src/game/Actor/ObjectUpdate/objectupdate.c:actor_bindSwapTextures, actor_updateEyes, actor_getEyeTarget
// src: src/game/Face/Expression/expression.c (face_updateBlink, face_applyExpression, face_requestExpression,
//      face_revertExpression, face_canBlink, face_showEyeParts)

import { CHARACTER_TYPE } from '../gen/names.ts';
import type { GameRandom } from './random.ts';

/** src: include/conker/face.h:ExpressionRecord */
export interface FaceExpression {
  eyeCode: [number, number];
  morphTarget: number;
  morphDuration: number;
  action: number;
  /** ExpressionRecord.swapTexture[2]: the swap textures, 0 = the model's default. */
  swapTexture: [number, number];
}

/** What a model definition (bank 0x11) gives the face code. */
export interface FaceDef {
  /** enum CharacterType. */
  model: number;
  /** ModelDef.texture[slot][eye state]: texture table indices. */
  eyeTextures: [number[], number[]];
  /** ModelDef.swapTextureDefault[2]: the default Actor.swapTexture. */
  swapTextureDefault: [number, number];
  expressions: FaceExpression[];
}

/** The Actor fields of the face code. src: include/structs.h:Actor (0x068-0x073) */
export interface FaceState {
  swapTexture: [number, number];
  /** Per eye, toggled by blinking (Actor.eyeClosed). */
  eyeClosed: [number, number];
  /** Per eye: 0-2 index ModelDef.texture[eye][...]; >= 10: set by an expression (texture index + 10). */
  eyeCode: [number, number];
  blinkTimer: number;
  expression: number;
  defaultExpression: number;
  expressionPriority: number;
  expressionTimer: number;
}

const model = (name: string): number => {
  for (const [k, v] of Object.entries(CHARACTER_TYPE)) if (v === name) return Number(k);
  return -1;
};
const MODEL_CONKER = model('MODEL_CONKER');
const MODEL_THE_BOILER = model('MODEL_THE_BOILER');
const MODEL_CARL_AND_QUENTIN = model('MODEL_CARL_AND_QUENTIN');
const LADY_COGS = new Set([model('MODEL_RED_LADY_COG'), model('MODEL_BLUE_LADY_COG'), model('MODEL_GREEN_LADY_COG')]);

/**
 * Names of expressions, where the C says what an index is for. The game has no name table; these
 * come from the code that requests the index.
 */
export function expressionName(def: Pick<FaceDef, 'model'>, index: number): string | undefined {
  if (index === 0) return 'default';
  if (def.model !== MODEL_CONKER) return undefined;
  switch (index) {
    // src: src/game/Script/ActorCmd/actorcmd.c (command 0x24 argument 1), src/game/Event/TimedEvent/timedevent.c:event_setPissedUp
    case 0x15:
      return 'drunk (pissed_up)';
    // src: src/game/Actor/ActorActions/actoractions.c (pissed_hangover), actorcmd.c (command 0x24 argument 2)
    case 0x2a:
      return 'hangover';
    // src: src/game/Actor/ActorActions/actoractions.c:actor_updateContextB (context 0x2A, a random one of the two)
    case 0x35:
    case 0x39:
      return 'context 0x2A idle (random)';
    // src: src/init/Audio/Tune/tune.c:music_readMarkers (gMusicEventFlags & 1)
    case 0x44:
      return 'music marker';
  }
  return undefined;
}

/**
 * The state of a freshly spawned actor: expression 0 with no expression applied, eyes open, the
 * model's default swap textures, the first blink in 50-99 ticks.
 * src: src/game/Collision/Spawn/spawn.c (swapTexture = def->swapTextureDefault),
 *      src/game/Actor/ActorMotion/actormotion.c (blinkTimer = math_random() % 50 + 50)
 */
export function spawnFace(def: FaceDef, rng?: GameRandom): FaceState {
  return {
    swapTexture: [def.swapTextureDefault[0], def.swapTextureDefault[1]],
    eyeClosed: [0, 0],
    eyeCode: [0, 0],
    blinkTimer: rng ? (rng.next() % 50) + 50 : 50,
    expression: 0,
    defaultExpression: 0,
    expressionPriority: 0,
    expressionTimer: 0,
  };
}

/** face_applyExpression: the record's eye codes (+ 10) and swap textures (0: the model default). */
export function applyExpression(def: FaceDef, s: FaceState): FaceState {
  const r = def.expressions[s.expression];
  if (!r) return s;
  return {
    ...s,
    eyeCode: [(r.eyeCode[0] + 10) & 0xff, (r.eyeCode[1] + 10) & 0xff],
    swapTexture: [r.swapTexture[0] || def.swapTextureDefault[0], r.swapTexture[1] || def.swapTextureDefault[1]],
  };
}

/**
 * face_requestExpression with priority 3 (always taken) and no timeout: what a cutscene or script
 * does to show an expression. The action (an attachment set) is not modelled.
 */
export function requestExpression(def: FaceDef, s: FaceState, index: number, timer = 0xffff): FaceState {
  if (index >= def.expressions.length) return s;
  if (index === s.expression && s.expressionPriority === 3 && timer === s.expressionTimer) return s;
  return applyExpression(def, { ...s, expression: index, expressionTimer: timer, expressionPriority: 3 });
}

/** face_revertExpression: back to the default expression, and expression eye codes cleared. */
export function revertExpression(def: FaceDef, s: FaceState): FaceState {
  const t = requestExpression(def, s, s.defaultExpression, 0xffff);
  const eyeCode: [number, number] = [t.eyeCode[0], t.eyeCode[1]];
  const eyeClosed: [number, number] = [t.eyeClosed[0], t.eyeClosed[1]];
  for (const i of [0, 1]) {
    if (eyeCode[i] >= 10) {
      eyeCode[i] = 0;
      eyeClosed[i] = 0;
    }
  }
  return { ...t, expressionPriority: 0, expressionTimer: 0, eyeCode, eyeClosed };
}

/** Shows expression `index`: the default reverts (as face_revertExpression), any other is requested. */
export function showExpression(def: FaceDef, s: FaceState, index: number): FaceState {
  return index === s.defaultExpression ? revertExpression(def, s) : requestExpression(def, s, index);
}

/** face_canBlink for a living actor (energy != 0). */
export function canBlink(def: Pick<FaceDef, 'model'>, s: FaceState): boolean {
  if (s.expression === s.defaultExpression) return true;
  if (def.model === MODEL_CONKER) return s.expression === 0x15;
  return def.model === MODEL_CARL_AND_QUENTIN;
}

/**
 * face_updateBlink for a living actor outside a cutscene: open for 10-149 ticks, then closed until
 * the next frame. `frameTicks` is gFrameTicks (2 at 30 frames a second).
 */
export function updateBlink(def: Pick<FaceDef, 'model'>, s: FaceState, frameTicks: number, rng: GameRandom): FaceState {
  if (def.model === MODEL_THE_BOILER) return s;
  const eyeClosed: [number, number] = [s.eyeClosed[0] >= 3 ? 0 : s.eyeClosed[0], s.eyeClosed[1] >= 3 ? 0 : s.eyeClosed[1]];
  if (s.blinkTimer >= frameTicks) return { ...s, eyeClosed, blinkTimer: (s.blinkTimer - frameTicks) & 0xff };
  let blinkTimer = 0;
  if (s.eyeCode[0] !== 1) {
    eyeClosed[0] ^= 1;
    eyeClosed[1] ^= 1;
    blinkTimer = eyeClosed[0] === 0 ? (rng.next() % 140) + 10 : 1;
  }
  return { ...s, eyeClosed, blinkTimer };
}

/** actor_getEyeTarget: Actor.eyeClosed mapped to 0, 1 or 2 (2-3 give 0-1, 4 and up 2). */
export function eyeTarget(eyeClosed: number): number {
  if (eyeClosed >= 2) return eyeClosed >= 4 ? 2 : eyeClosed - 2;
  return eyeClosed;
}

/** actor_updateEyes: each eye code below 10 steps one state towards its target per frame. */
export function updateEyes(s: FaceState): FaceState {
  const eyeCode: [number, number] = [s.eyeCode[0], s.eyeCode[1]];
  for (const i of [0, 1]) {
    if (eyeCode[i] >= 10) continue;
    const t = eyeTarget(s.eyeClosed[i]);
    if (t === 0) {
      if (eyeCode[i] > 0) eyeCode[i]--;
    } else if (t === 1) {
      if (eyeCode[i] < 2) eyeCode[i]++;
    } else eyeCode[i] = 1;
  }
  return { ...s, eyeCode };
}

/**
 * One game frame of the face: face_update's blink (src/game/Actor/Movement/movement.c calls it in the
 * actor update) then actor_updateEyes (the object update, src/game/Actor/ObjectUpdate/objectupdate.c).
 * The expression timer is not stepped: the viewer holds the chosen expression.
 */
export function stepFace(def: FaceDef, s: FaceState, frameTicks: number, rng: GameRandom): FaceState {
  const t = canBlink(def, s) ? updateBlink(def, s, frameTicks, rng) : s;
  return updateEyes(t);
}

/** Texture table indices bound to segments 6, 7 (eyes) and 10, 11 (swap textures). */
export interface FaceTextures {
  eye: [number, number];
  swap: [number, number];
}

/** actor_bindSwapTextures. */
export function bindFaceTextures(def: FaceDef, s: FaceState): FaceTextures {
  const eye: [number, number] = [0, 0];
  let override: FaceExpression | undefined;
  for (const i of [0, 1]) {
    if (s.eyeCode[i] >= 10) {
      eye[i] = (s.eyeCode[i] - 10) & 0xff;
      continue;
    }
    eye[i] = def.eyeTextures[i][s.eyeCode[i]] ?? 0;
    if (s.expression && !override) override = def.expressions[s.expression];
    if (override) {
      // An expression that the eye state does not override keeps its own eye texture while the eye is
      // open, and always when its texture is the model's closed-eye texture.
      const o = override.eyeCode[i];
      if (o !== def.eyeTextures[i][2]) {
        if (s.eyeCode[i] === 0) eye[i] = o;
      } else eye[i] = o;
    }
  }
  return { eye, swap: [s.swapTexture[0], s.swapTexture[1]] };
}

/**
 * face_showEyeParts: the lady cogs draw their eyes as model parts 1-6 instead of textures. Returns
 * the hidden-part bits for parts 1-6 (the other bits are not touched), or undefined for other models.
 */
export function eyePartsHidden(def: Pick<FaceDef, 'model'>, s: FaceState): number | undefined {
  if (!LADY_COGS.has(def.model)) return undefined;
  const part = [0, 0];
  for (const i of [0, 1]) {
    let p = s.eyeCode[i];
    if (p >= 10) {
      p -= 10;
      p = p === 5 ? 0 : p === 1 ? 1 : 2;
    } else if (p < 2) p++;
    part[i] = p;
  }
  let hidden = 0x7e;
  hidden &= ~(part[0] === 0 ? 8 : part[0] === 1 ? 0x10 : 4);
  hidden &= ~(part[1] === 0 ? 0x20 : part[1] === 1 ? 0x40 : 2);
  return hidden;
}

/** The `from` of an eye slot choice that only an eye code of 10 or more reaches (no eye state or expression picks
 *  it): a cutscene's eye event names it. The texture evidence (texture/runtimetex.ts) keeps such entries weak. */
export const anyEyeCodeChoice = (k: number): string => `texture table ${k} (any eye code: a cutscene eye event)`;
export const isAnyEyeCodeChoice = (from: string): boolean => from.endsWith('(any eye code: a cutscene eye event)');

/**
 * The texture table indices the face code can bind on a slot, over every state and expression. An eye code of 10 or
 * more binds texture table entry eyeCode - 10 (actor_bindSwapTextures), and a cutscene's eye event (type 9) sets any
 * code (eyeCode[unk4] = value + 10), so every entry of the model's texture table (`tableSize` entries) is an eye
 * candidate: the eye states and the expressions' codes come first.
 * src: src/game/Actor/ObjectUpdate/objectupdate.c:actor_bindSwapTextures; src/game/Cutscene/SeqEvents/seqevents.c (type 9)
 */
export function faceCandidates(def: FaceDef, tableSize = 0): { eye: [Set<number>, Set<number>]; swap: [Set<number>, Set<number>] } {
  const eye: [Set<number>, Set<number>] = [new Set(def.eyeTextures[0]), new Set(def.eyeTextures[1])];
  const swap: [Set<number>, Set<number>] = [new Set([def.swapTextureDefault[0]]), new Set([def.swapTextureDefault[1]])];
  for (const r of def.expressions) {
    for (const i of [0, 1]) {
      eye[i].add(r.eyeCode[i]);
      swap[i].add(r.swapTexture[i] || def.swapTextureDefault[i]);
    }
  }
  for (let k = 0; k < tableSize; k++) for (const i of [0, 1]) eye[i].add(k);
  return { eye, swap };
}
