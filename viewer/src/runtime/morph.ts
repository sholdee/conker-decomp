// Vertex morphs: how a character's face moves while it speaks. Conker (and the fire imp) have a morph group
// (gVtxMorphGroups): bank 13 holds keyframes of the vertices of its head parts, and every frame the actor update
// blends the model's vertices from keyframe `prev` to keyframe `cur`. Actor.morphTarget picks the keyframe and
// Actor.morphDuration the ticks the blend takes. Three writers set them in a cutscene:
//  - the expressions (face_applyExpression copies ExpressionRecord.morphTarget, and its morphDuration or the
//    caller's), among them the lip-sync cues of the voice streams (face_applyScriptedExpression, face_setExpression);
//  - the morph events (SeqEvent type 4: morphTarget = value, morphDuration = half the span to the next one);
//  - face_update, which reverts a timed-out expression (face_revertExpression, morph duration 10).
// Pure functions over plain objects that mirror the Actor fields they use. docs/formats/runtime.md, "Vertex morphs".
//
// src: src/game/Anim/VertexMorph/vertexmorph.c:anim_morphVertices
// src: src/game/Collision/Spawn/spawn.c:collision_spawnObject (VtxMorphState: prev 0, cur 0xFF, blend 0, rate 1)
// src: src/game/Actor/ObjectUpdate/objectupdate.c (anim_morphVertices(actor->morphTarget, actor->morphDuration, index)
//      at the end of each actor update)
// src: src/game/Face/Expression/expression.c:face_setExpression, face_applyExpression, face_requestExpression,
//      face_revertExpression, face_setDefaultExpression, face_update
// src: src/game/Face/ScriptedExpression/scriptedexpression.c:face_applyScriptedExpression

const f = Math.fround;

/** src: include/structs.h:VtxMorphState */
export interface VtxMorphState {
  /** 0 (keyframe prev) to 1 (keyframe cur). */
  blend: number;
  /** Blend increase per tick: 1 / duration. */
  rate: number;
  prev: number;
  cur: number;
  /** Counts down once the blend has reached 1. */
  hold: number;
}

/** The state collision_spawnObject gives an actor whose model has a morph group. */
export const spawnMorph = (): VtxMorphState => ({ blend: 0, rate: 1, prev: 0, cur: 0xff, hold: 0 });

/**
 * One frame of anim_morphVertices(frame, duration): a new target starts a blend from the keyframe shown last (cur;
 * prev keeps keyframe 0 the first time) at rate 1 / duration, and every frame the blend grows by rate * gFrameTicks,
 * up to 1. The vertices are then prev + (cur - prev) * blend. This is the path for an actor at LOD 0 whose keyframes
 * load; the game is not paused.
 */
export function stepMorph(m: VtxMorphState, frame: number, duration: number, frameTicks: number): VtxMorphState {
  if (frame === m.cur && m.hold === 0) return { ...m, prev: m.cur };
  const s = { ...m };
  if (frame !== s.cur) {
    if (s.cur !== 0xff) s.prev = s.cur;
    s.cur = frame;
    s.blend = 0;
    if (duration <= 0) duration = 1;
    s.hold = 3;
    s.rate = f(1 / duration);
  }
  s.blend = f(s.blend + f(s.rate * frameTicks));
  if (s.blend > 1) s.blend = 1;
  if (s.blend === 1) s.hold--;
  else s.hold = 3;
  return s;
}

/** The ExpressionRecord fields the morph reads (FaceExpression has them). */
export interface MorphExpression {
  morphTarget: number;
  morphDuration: number;
}

/** The Actor fields of the expression code that the morph depends on. src: include/structs.h:Actor */
export interface MorphActor {
  expression: number;
  defaultExpression: number;
  expressionPriority: number;
  /** u16: 0xFFFF never times out, 0xFFFE freezes face_update. */
  expressionTimer: number;
  morphTarget: number;
  morphDuration: number;
}

/** A spawned actor: expression 0, nothing timed, morph target 0 (keyframe 0: the model's own vertices). */
export const spawnMorphActor = (): MorphActor => ({ expression: 0, defaultExpression: 0, expressionPriority: 0, expressionTimer: 0, morphTarget: 0, morphDuration: 0 });

/** face_applyExpression, its morph part: a record with another target sets it, with `morphDuration` or the record's. */
export function applyExpressionMorph(recs: readonly MorphExpression[], a: MorphActor, morphDuration: number): void {
  const r = recs[a.expression];
  if (!r) return;
  if (a.morphTarget !== r.morphTarget) {
    a.morphTarget = r.morphTarget;
    a.morphDuration = morphDuration === 0 ? r.morphDuration : morphDuration & 0xff;
  }
}

/** face_setExpression: switches to expression `index` (inside the table) and sets morphDuration either way. */
export function setExpressionMorph(recs: readonly MorphExpression[], a: MorphActor, index: number, morphDuration: number): void {
  if (index >= recs.length) return;
  a.expression = index;
  applyExpressionMorph(recs, a, morphDuration);
  a.morphDuration = (morphDuration !== 0 ? morphDuration : recs[index].morphDuration) & 0xff;
}

/** face_requestExpression(actor, index, priority, timer, morphDuration). */
export function requestExpressionMorph(recs: readonly MorphExpression[], a: MorphActor, index: number, priority: number, timer: number, morphDuration: number): void {
  index &= 0xff;
  timer &= 0xffff;
  if (
    (index !== a.expression || priority !== a.expressionPriority || timer !== a.expressionTimer) &&
    (priority === 3 || a.expression === a.defaultExpression || a.expression === index || a.expressionTimer === 0 || a.expressionPriority < priority) &&
    index < recs.length
  ) {
    a.expression = index;
    a.expressionTimer = timer;
    a.expressionPriority = priority;
    applyExpressionMorph(recs, a, morphDuration);
  }
}

/** face_revertExpression: the default expression over 10 ticks, priority and timer cleared. */
export function revertExpressionMorph(recs: readonly MorphExpression[], a: MorphActor): void {
  requestExpressionMorph(recs, a, a.defaultExpression, 3, 0xffff, 10);
  a.expressionPriority = 0;
  a.expressionTimer = 0;
}

/** face_setDefaultExpression. */
export function setDefaultExpressionMorph(recs: readonly MorphExpression[], a: MorphActor, expression: number): void {
  if (expression !== a.defaultExpression) {
    a.defaultExpression = expression;
    revertExpressionMorph(recs, a);
  }
}

/**
 * face_applyScriptedExpression, for a model with an expression table (a lip-sync cue): 0 sets expression 0 over 10
 * ticks and times it out after 20; 1 only freezes the face (its scripted cycle never steps: nothing sets
 * D_800427F0); any other sets that expression with the cue's duration clamped to 1-20 and freezes the face.
 */
export function applyScriptedExpressionMorph(recs: readonly MorphExpression[], a: MorphActor, expression: number, morphDuration: number): void {
  if (recs.length === 0) return;
  if (expression === 0) {
    a.expressionTimer = 20;
    setExpressionMorph(recs, a, 0, 10);
    return;
  }
  a.expressionTimer = 0xfffe;
  if (expression === 1) return;
  if (morphDuration !== 0) morphDuration = Math.max(1, Math.min(20, morphDuration));
  setExpressionMorph(recs, a, expression, morphDuration);
}

/** face_update without the blink: the expression timer counts down by gFrameTicks, then the face reverts. */
export function updateFaceMorph(recs: readonly MorphExpression[], a: MorphActor, frameTicks: number): void {
  const timer = a.expressionTimer;
  if (timer !== 0) {
    if (timer === 0xfffe) return;
    if (timer !== 0xffff) a.expressionTimer = frameTicks < timer ? timer - frameTicks : 0;
  }
  if (a.expressionTimer === 0 && a.expression !== a.defaultExpression) revertExpressionMorph(recs, a);
}

/** The blend after `frames` frames (1 = the frame the target changed) at `rate` per tick: the game's f32 sum. */
export function blendAfter(rate: number, frames: number, frameTicks: number): number {
  const step = f(rate * frameTicks);
  let b = 0;
  for (let i = 0; i < frames && b < 1; i++) {
    b = f(b + step);
    if (b > 1) b = 1;
  }
  return b;
}

/** Per mesh vertex, the offset of the morphed position from the model's own: prev + (cur - prev) * blend.
 *  `targets[k]` holds keyframe k's offsets (formats/anim/character.ts:characterMorphs). */
export function morphOffsets(targets: readonly { deltas: Float32Array }[], prev: number, cur: number, blend: number, out?: Float32Array): Float32Array | null {
  const from = targets[prev]?.deltas;
  const to = targets[cur]?.deltas;
  if (!from || !to) return null;
  const o = out && out.length === to.length ? out : new Float32Array(to.length);
  for (let i = 0; i < to.length; i++) o[i] = from[i] + (to[i] - from[i]) * blend;
  return o;
}
