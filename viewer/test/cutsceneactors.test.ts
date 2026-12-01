// What cutscene commands and anim timed events do to the actors: command 0x14 removes one, command 0x3D draws one
// on a bone of another, command 0x15 lets the anim timed events run (event_createPartSet / event_removePartSet).
// src: src/game/Cutscene/SeqEvents/seqevents.c:cutscene_handleEvent1 (0x14, 0x15, 0x3D);
//      src/game/Actor/ObjectUpdate/objectupdate.c:actor_buildRootMatrix;
//      src/game/Anim/AnimPlayback/animplayback.c:anim_advance; src/game/Event/TimedEvent/timedevent.c:event_runTimedEvents

import { createHash } from 'node:crypto';
import { describe, expect, it } from 'vitest';
import { characterSkeleton } from '../src/formats/anim/skeleton.ts';
import type { AnimClipValue } from '../src/formats/anim/index.ts';
import type { CutsceneValue } from '../src/formats/cutscene/index.ts';
import { actorPose, actorRoot, attachedRoot, sampleFrame } from '../src/formats/cutscene/playback.ts';
import { activePartSets, animTimedEvents, type StageAnim } from '../src/formats/cutscene/stage.ts';
import { explorer, hasRom } from './roms.ts';

const seg = (o: Partial<StageAnim>): StageAnim => ({
  track: 0, index: 4, start: 0, end: 100, anim: 1, clip: 'c', numFrames: 10, rate: 0.5, hold: false, startFrame: 0, blendStep: 0, ...o,
});
const ev = (time: number, id: number, parameter = 0) => ({ time, id, parameter });
const on = [{ time: 0, value: 1 }];

describe('animTimedEvents (anim_advance, event_runTimedEvents)', () => {
  it('runs each event once its frame is reached, and again after each wrap', () => {
    // 10 frames at 0.5 frame a tick: frame 4 at tick 8, the wrap at tick 20.
    const out = animTimedEvents([seg({})], () => [ev(4, 7), ev(999, 0)], on, 0, 44);
    expect(out.map((e) => e.time)).toEqual([8, 28]);
  });
  it('keeps the events while command 0x15 is off: the passed ones run when it turns on', () => {
    const out = animTimedEvents([seg({})], () => [ev(2, 7), ev(6, 8)], [{ time: 6, value: 1 }], 0, 18);
    expect(out.map((e) => [e.time, e.id])).toEqual([[6, 7], [12, 8]]);
  });
  it('uses up the events that the call after a wrap passes while command 0x15 is off', () => {
    // The wrap at tick 20 restarts the list with the flag off: its call (made either way) uses up the event at
    // frame 0, so after the flag turns on at tick 22 only the event at frame 2 runs (tick 24).
    const out = animTimedEvents([seg({})], () => [ev(0, 7), ev(2, 8)], [{ time: 0, value: 0 }, { time: 22, value: 1 }], 0, 28);
    expect(out.map((e) => [e.time, e.id])).toEqual([[24, 8]]);
  });
  it('runs a held clip up to its last frame once, and starts a new anim at its first event', () => {
    const out = animTimedEvents(
      [seg({ hold: true, end: 40 }), seg({ start: 40, anim: 2, rate: 1 })],
      (a) => (a === 1 ? [ev(9, 1)] : [ev(0, 2), ev(3, 3)]),
      on,
      0,
      56,
    );
    // The second clip wraps at tick 50 and runs its list again.
    expect(out.map((e) => [e.time, e.anim, e.id])).toEqual([[18, 1, 1], [40, 2, 2], [44, 2, 3], [50, 2, 2], [54, 2, 3]]);
  });
  it('keeps the list when the same anim plays on, and skips the event after event_skipNextEventInCutscene', () => {
    const list = [ev(1, 5), ev(2, 6), ev(3, 7)];
    const out = animTimedEvents([seg({ rate: 1, hold: true, end: 2 }), seg({ start: 2, rate: 1, startFrame: 2, hold: true })], () => list, on, 0, 10, 2, 5);
    expect(out.map((e) => e.id)).toEqual([5, 7]);
  });
});

describe('attachedRoot (actor_buildRootMatrix, unk101 & 4)', () => {
  it('normalises the bone rows, scales them by the actor and takes the bone translation', () => {
    const bones = new Float32Array(32);
    // bone 1: rows scaled by 2, 3, 4, at (10, 20, 30)
    bones.set([2, 0, 0, 0, 0, 0, 3, 0, 0, -4, 0, 0, 10, 20, 30, 1], 16);
    expect([...attachedRoot(bones, 1, 0.5, 2)!]).toEqual([0.5, 0, 0, 0, 0, 0, 2, 0, 0, -0.5, 0, 0, 10, 20, 30, 1]);
    expect(attachedRoot(bones, 2, 1, 1)).toBeNull();
  });
});

describe.skipIf(!hasRom('us'))('cutscene actors on US', () => {
  it('W1 Windmill / 1: the cash goes from the ground to the hand, then away', async () => {
    const ex = await explorer('us');
    const v = (await ex.decode('t/6/6/1')).value as CutsceneValue;
    const money = v.stage.actors.find((a) => a.id === 10)!;
    const conker = v.stage.actors.find((a) => a.id === 1)!;
    expect(money.removedAt).toBe(755);
    const at = (t: number) => sampleFrame(v, t).actors[v.stage.actors.indexOf(money)];
    expect(at(754).removed).toBeUndefined();
    expect(at(756)).toMatchObject({ removed: true, alpha: 0 });
    // Command 0x15 (tick 697) lets anim 52's events run: part set 15 at its frame 20, off at frame 60.
    expect(conker.partSets.events.map((e) => [e.time, e.set, e.action, e.anim])).toEqual([[758, 15, 0, 52], [834, 15, 1, 52]]);
    expect(activePartSets(conker.partSets, 800, 0).sets).toEqual([15]);
    expect(activePartSets(conker.partSets, 900, 0).sets).toEqual([]);
  });

  it('W2 Harbour / 1: the two soldiers sit on bones 1 and 2 of the plane, and fall with it', async () => {
    const ex = await explorer('us');
    const v = (await ex.decode('t/6/19/1')).value as CutsceneValue;
    // A dyntrace run of the game logs the same: attach_char is the plane's slot + 1, basemtx 1 and 2.
    expect(v.stage.actors.filter((a) => a.attach.length).map((a) => [a.id, a.attach])).toEqual([
      [25, [{ time: 0, parent: 21, bone: 1 }]],
      [26, [{ time: 0, parent: 21, bone: 2 }]],
    ]);
    const clips = new Map<string, AnimClipValue>();
    for (const a of v.stage.actors) for (const s of a.anims) if (s.clip && !clips.has(s.clip)) clips.set(s.clip, (await ex.decode(s.clip)).value as AnimClipValue);
    const planeIndex = v.stage.actors.findIndex((a) => a.id === 21);
    const bones = characterSkeleton(ex, v.stage.actors[planeIndex].type!)!.bones;
    const ys: number[] = [];
    for (const t of [100, 600]) {
      const fr = sampleFrame(v, t);
      const plane = fr.actors[planeIndex];
      const pose = actorPose(plane, bones, (id) => clips.get(id), undefined, actorRoot(plane))!;
      const soldier = fr.actors.find((a) => a.id === 25)!;
      expect(soldier.attach).toEqual({ parent: 21, bone: 1 });
      const root = attachedRoot(pose, 1, soldier.scaleXZ, soldier.scaleY)!;
      // Within the plane, not at the soldier's own (unmoving) track position.
      expect(Math.hypot(root[12] - plane.pos[0], root[13] - plane.pos[1], root[14] - plane.pos[2])).toBeLessThan(400);
      ys.push(root[13]);
    }
    expect(ys[0] - ys[1]).toBeGreaterThan(3000);
  });

  it('every scene: removals, attachments and anim part sets (counts and a hash of the schedules)', async () => {
    const ex = await explorer('us');
    const h = createHash('sha1');
    const n = { removed: 0, attached: 0, attachedToStage: 0, timed: 0, animPartSets: 0, files: new Set<string>() };
    for (const a of ex.assets.values()) {
      if (a.format !== 'cutscene') continue;
      const v = (await ex.decode(a)).value as CutsceneValue;
      const ids = new Set(v.stage.actors.map((x) => x.id));
      for (const act of v.stage.actors) {
        if (act.removedAt !== undefined) n.removed++;
        for (const x of act.attach) {
          if (!x.parent) continue;
          n.attached++;
          if (ids.has(x.parent)) n.attachedToStage++;
        }
        n.timed += act.timedEvents.length;
        const anim = act.partSets.events.filter((e) => e.anim !== undefined);
        n.animPartSets += anim.length;
        if (act.removedAt !== undefined || act.attach.length || anim.length) n.files.add(a.id);
        h.update(JSON.stringify([a.id, act.id, act.removedAt ?? null, act.attach, anim, act.timedEvents.map((e) => [e.time, e.id])]));
      }
    }
    expect({ ...n, files: n.files.size }).toEqual({ removed: 65, attached: 88, attachedToStage: 88, timed: 3137, animPartSets: 50, files: 114 });
    expect(h.digest('hex')).toMatchSnapshot();
  });
});
