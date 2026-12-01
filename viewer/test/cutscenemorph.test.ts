// Lip sync: Conker's mouth (and the fire imp's) moves by vertex morph. The voice streams' cues and the cutscene's
// expression events set Actor.morphTarget through the expression records, the morph events (type 4) set it directly,
// and every frame anim_morphVertices blends the head vertices from keyframe prev to cur.
// src: src/game/Anim/VertexMorph/vertexmorph.c:anim_morphVertices; src/game/Face/Expression/expression.c;
//      src/game/Face/ScriptedExpression/scriptedexpression.c; src/game/Cutscene/SeqEvents/seqevents.c (types 4, 0xC)

import { describe, expect, it } from 'vitest';
import { VTX_MORPH_GROUPS } from '../src/formats/anim/morph.ts';
import type { CutsceneValue } from '../src/formats/cutscene/index.ts';
import { morphAt, sampleFrame } from '../src/formats/cutscene/playback.ts';
import { cueMorphDuration, morphOps, morphSchedule, type MorphOp } from '../src/formats/cutscene/stage.ts';
import { expressionMorphsOf } from '../src/formats/modeldef/index.ts';
import type { TimedEvent } from '../src/formats/cutscene/timeline.ts';
import type { DecodedModel } from '../src/formats/model/common.ts';
import { applyScriptedExpressionMorph, blendAfter, morphOffsets, spawnMorph, spawnMorphActor, stepMorph } from '../src/runtime/morph.ts';
import { explorer, hasRom } from './roms.ts';

const f = Math.fround;

describe('stepMorph (anim_morphVertices)', () => {
  it('starts from keyframe 0 the first time and adds rate * gFrameTicks in the frame the target changes', () => {
    let m = stepMorph(spawnMorph(), 3, 8, 2);
    expect(m).toMatchObject({ prev: 0, cur: 3, blend: 0.25, rate: 0.125, hold: 3 });
    for (let i = 0; i < 3; i++) m = stepMorph(m, 3, 8, 2);
    expect(m.blend).toBe(1);
    expect(m.hold).toBe(2);
  });
  it('starts a new blend from the keyframe it was blending to, not from where the blend stood', () => {
    let m = stepMorph(spawnMorph(), 3, 8, 2);
    m = stepMorph(m, 5, 10, 2);
    expect(m).toMatchObject({ prev: 3, cur: 5, blend: f(0.2) });
  });
  it('takes a duration of 0 as 1 tick, and keeps the blend once done', () => {
    let m = stepMorph(spawnMorph(), 2, 0, 2);
    expect(m.blend).toBe(1);
    for (let i = 0; i < 5; i++) m = stepMorph(m, 2, 0, 2);
    expect(m).toMatchObject({ prev: 2, cur: 2, blend: 1, hold: 0 });
  });
  it('sums the blend in f32 as the game does', () => {
    expect(blendAfter(f(1 / 7), 3, 2)).toBe(f(f(f(f(2 / 7)) + f(2 / 7)) + f(2 / 7)));
    expect(blendAfter(f(1 / 7), 4, 2)).toBe(1);
  });
});

describe('the expression code, its morph part', () => {
  const recs = [
    { morphTarget: 0, morphDuration: 6 },
    { morphTarget: 1, morphDuration: 5 },
    { morphTarget: 4, morphDuration: 5 },
    { morphTarget: 4, morphDuration: 9 },
  ];
  it('a cue sets the expression with its duration clamped to 1-20 and freezes the face', () => {
    const a = spawnMorphActor();
    applyScriptedExpressionMorph(recs, a, 2, 45);
    expect(a).toMatchObject({ expression: 2, morphTarget: 4, morphDuration: 20, expressionTimer: 0xfffe });
    // Same target: face_applyExpression leaves it, face_setExpression still sets the duration.
    applyScriptedExpressionMorph(recs, a, 3, 7);
    expect(a).toMatchObject({ expression: 3, morphTarget: 4, morphDuration: 7 });
  });
  it('cue 0 goes back to expression 0 over 10 ticks, cue 1 changes nothing but the timer', () => {
    const a = spawnMorphActor();
    applyScriptedExpressionMorph(recs, a, 2, 6);
    applyScriptedExpressionMorph(recs, a, 1, 6);
    expect(a).toMatchObject({ expression: 2, morphTarget: 4, expressionTimer: 0xfffe });
    applyScriptedExpressionMorph(recs, a, 0, 6);
    expect(a).toMatchObject({ expression: 0, morphTarget: 0, morphDuration: 10, expressionTimer: 20 });
  });
  it('a model without an expression table is left alone', () => {
    const a = spawnMorphActor();
    applyScriptedExpressionMorph([], a, 2, 6);
    expect(a).toEqual(spawnMorphActor());
  });
});

describe('morphSchedule', () => {
  const recs = [
    { morphTarget: 0, morphDuration: 6 },
    { morphTarget: 1, morphDuration: 5 },
    { morphTarget: 7, morphDuration: 4 },
  ];
  it('reverts a timed expression request after its timer, over 10 ticks', () => {
    const ops: MorphOp[] = [{ time: 10, kind: 'request', expression: 2, timer: 20, duration: 0 }];
    const ch = morphSchedule(ops, recs, 0, 60);
    // Frame 0 shows keyframe 0; tick 10 takes keyframe 7 over the record's 4 ticks. face_update runs before the
    // events in a frame (game_updateFrame), so it first counts the timer at tick 12 (18 left) and reverts at tick 30.
    expect(ch.map((c) => [c.time, c.prev, c.cur, c.rate])).toEqual([
      [0, 0, 0, 1],
      [10, 0, 7, 0.25],
      [30, 7, 0, f(0.1)],
    ]);
  });
  it('a morph event in the frame of a revert wins: the events run after face_update', () => {
    const ops: MorphOp[] = [
      { time: 10, kind: 'request', expression: 2, timer: 20, duration: 0 },
      { time: 29, track: 0, index: 5, kind: 'morph', target: 5, duration: 8 },
    ];
    expect(morphSchedule(ops, recs, 0, 40).map((c) => [c.time, c.prev, c.cur])).toEqual([
      [0, 0, 0],
      [10, 0, 7],
      [30, 7, 5],
    ]);
  });
  it('applies a frame\'s cues before its events', () => {
    const ops: MorphOp[] = [
      { time: 11, track: 0, index: 3, kind: 'morph', target: 5, duration: 8 },
      { time: 12, kind: 'cue', expression: 1, duration: 6 },
      { time: 12, kind: 'cue', expression: 2, duration: 6 },
    ];
    // Ticks 11 and 12 fall in the frame of tick 12: the cue sets keyframe 7, then the morph event sets 5.
    expect(morphSchedule(ops, recs, 0, 20).map((c) => [c.time, c.cur])).toEqual([
      [0, 0],
      [12, 5],
    ]);
  });
  it('morphAt blends from the frame that started the change', () => {
    const morph = { group: 0, ticksPerFrame: 2, changes: [{ time: 0, prev: 0, cur: 0, rate: 1 }, { time: 10, prev: 0, cur: 7, rate: f(0.125) }] };
    expect(morphAt({ morph }, 8)).toEqual({ prev: 0, cur: 0, blend: 1 });
    expect(morphAt({ morph }, 10)).toEqual({ prev: 0, cur: 7, blend: 0.25 });
    expect(morphAt({ morph }, 14)).toEqual({ prev: 0, cur: 7, blend: 0.75 });
    expect(morphAt({ morph }, 40)).toEqual({ prev: 0, cur: 7, blend: 1 });
    expect(morphAt({}, 40)).toBeUndefined();
  });
});

describe('morphOps (seqevents.c types 4 and 0xC)', () => {
  const ev = (index: number, time: number, type: number, value: number, a4 = 0, a5 = 0, a6 = 0) => ({ index, time, type, value, a4, a5, a6, delta: 1 }) as unknown as TimedEvent;
  it('gives a morph event half the ticks to the next one, 1 to 255, and skips end markers', () => {
    const list = [ev(1, 10, 4, 3), ev(2, 15, 4, 6), ev(3, 16, 4, 0, 1), ev(4, 900, 12, 5, 4)];
    const ops = morphOps([{ track: 2, list }], 1000);
    expect(ops).toEqual([
      { time: 10, track: 2, index: 1, kind: 'morph', target: 3, duration: 2 },
      { time: 15, track: 2, index: 2, kind: 'morph', target: 6, duration: 1 },
      { time: 900, track: 2, index: 4, kind: 'request', expression: 5, timer: 100, duration: 4 },
    ]);
    expect(morphOps([{ track: 0, list: [ev(1, 0, 4, 3)] }], 2000)[0]).toMatchObject({ duration: 255 });
  });
  it('the cue duration: samples / 367 (US), / 441 (EU), with a default for 0', () => {
    expect(cueMorphDuration(3000, 'us')).toBe(8);
    expect(cueMorphDuration(3000, 'eu')).toBe(6);
    expect(cueMorphDuration(100, 'us')).toBe(20);
    expect(cueMorphDuration(100, 'eu')).toBe(16);
  });
});

describe.skipIf(!hasRom('us'))('lip sync on US', () => {
  it('shows the keyframe of every cue and morph event that names one, and only keyframes of the group', async () => {
    const ex = await explorer('us');
    let checked = 0;
    for (const a of ex.assets.values()) {
      if (a.format !== 'cutscene') continue;
      const v = (await ex.decode(a)).value as CutsceneValue;
      for (const act of v.stage.actors) {
        if (!act.morph) continue;
        const recs = expressionMorphsOf(ex, act.type!);
        const frames = VTX_MORPH_GROUPS[act.morph.group].frameCount;
        const shown = new Set(act.morph.changes.map((c) => c.cur));
        for (const c of act.morph.changes) {
          expect(c.cur).toBeLessThan(frames);
          expect(c.prev).toBeLessThan(frames);
        }
        // A cue that sets an expression (2 and up) shows its record's keyframe at once (it freezes the face).
        const named = act.faces.filter((fc) => fc.lip && fc.expression >= 2).map((fc) => recs[fc.expression]?.morphTarget).filter((k) => k !== undefined);
        for (const k of new Set(named)) expect(shown.has(k!)).toBe(true);
        checked += named.length;
      }
    }
    expect(checked).toBeGreaterThan(0);
  });

  it('the playback frame carries the morph, and the head vertices move with it', async () => {
    const ex = await explorer('us');
    const v = (await ex.decode('t/6/0/1')).value as CutsceneValue;
    const conker = v.stage.actors.find((x) => x.morph && x.morph.changes.length > 20)!;
    const ch = conker.morph!.changes.find((c) => c.cur !== 0)!;
    const fr = sampleFrame(v, ch.time).actors.find((x) => x.id === conker.id)!;
    expect(fr.morph).toMatchObject({ prev: ch.prev, cur: ch.cur });
    expect(fr.morph!.blend).toBeGreaterThan(0);
    const model = (await ex.decode(conker.model!)).value as DecodedModel;
    const off = morphOffsets(model.morph!.targets, fr.morph!.prev, fr.morph!.cur, fr.morph!.blend)!;
    expect(off.some((x) => x !== 0)).toBe(true);
    // Keyframe 0 is the model's own vertices.
    expect(morphOffsets(model.morph!.targets, 0, 0, 1)!.every((x) => x === 0)).toBe(true);
  });
});
