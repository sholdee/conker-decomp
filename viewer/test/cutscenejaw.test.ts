// Jaw bones: most speaking characters other than Conker open and close their mouth by a bone command on a "level"
// channel. Cutscene commands 0x17 / 0x16 set the mode (closed, open, random walk), bone_addLevelCommands turns the
// level into a rotation of the model's level channel each frame.
// src: src/game/Bone/BoneChannels/bonechannels.c:bone_addLevelCommands, bone_lowerBones;
//      src/game/Cutscene/SeqEvents/seqevents.c:cutscene_handleEvent1 (0x16, 0x17); modelload.c:model_getLevelChannel

import { describe, expect, it } from 'vitest';
import type { CutsceneValue } from '../src/formats/cutscene/index.ts';
import { actorPose, jawAt, sampleFrame } from '../src/formats/cutscene/playback.ts';
import { jawCommandOps, jawSchedule, levelChannelsOf, type JawOp } from '../src/formats/cutscene/stage.ts';
import type { TimedEvent } from '../src/formats/cutscene/timeline.ts';
import type { AnimClipValue } from '../src/formats/anim/index.ts';
import { characterSkeleton } from '../src/formats/anim/skeleton.ts';
import { addLevelCommands, levelChannel, levelCommandEvent, lowerBones, moveMouthForTicks, spawnLevel } from '../src/runtime/jaw.ts';
import { GameRandom } from '../src/runtime/random.ts';
import { explorer, hasRom } from './roms.ts';

const HAYSTACK = 0x0d;
const POPPET = 0x7c;
const SCYTHE = 0x70;
const FLAMETHROWER_IMP = 0x42;
const CATFISH = 0x0a;

describe('bone_addLevelCommands', () => {
  it('opens by 60 a frame in mode 2 and closes by 60 in mode 0, turning the channel by up to 45 degrees', () => {
    const s = spawnLevel();
    levelCommandEvent(s, false, 0, 1, 0); // mode 2, range 0
    const rng = new GameRandom(1n);
    const seen: number[] = [];
    for (let i = 0; i < 6; i++) seen.push(addLevelCommands(s, HAYSTACK, 6, 0xff, 2, rng).commands[1]);
    // The command uses the level before the step: 0, 60, 120, 180, 240, 255 of 255 times 8191.875.
    expect(seen).toEqual([0, 1927, 3855, 5782, 7710, 8191]);
    levelCommandEvent(s, false, 1, 0, 0); // mode 0
    addLevelCommands(s, HAYSTACK, 6, 0xff, 2, rng);
    expect(s.level).toBe(195);
  });
  it('writes the rotation at byte channel * 6 and the jitter at + 2 (the Poppet: + 4 and + 0)', () => {
    const s = { ...spawnLevel(), level: 255, levelJitter: 5, levelRange: 30, levelMode: 2 };
    const c = addLevelCommands(s, HAYSTACK, 6, 0xff, 2, new GameRandom(1n)).commands;
    // levelRange 30: 30 * 182.04 = 5461 at level 255; jitter 5 * 255 / 255 * 65535 / 255 = 1285.
    expect(c).toEqual([36, 5461, 38, 1285]);
    const p = addLevelCommands({ ...s }, POPPET, 6, 0xff, 2, new GameRandom(1n)).commands;
    expect([p[0], p[2]]).toEqual([40, 36]);
  });
  it('walks at random between 0 and 255 in mode 1, with steps of 40-59 (the flamethrower imp 80-119)', () => {
    for (const [type, lo, hi] of [[HAYSTACK, 40, 59], [FLAMETHROWER_IMP, 80, 119]]) {
      const s = spawnLevel();
      levelCommandEvent(s, false, 0, 0, 0);
      const rng = new GameRandom(7n);
      const steps = new Set<number>();
      let ends = 0;
      for (let i = 0; i < 400; i++) {
        addLevelCommands(s, type, 6, 0xff, 2, rng);
        steps.add(Math.abs(s.levelStep));
        if (s.level === 0 || s.level === 255) ends++;
        expect(s.levelJitter).toBeGreaterThanOrEqual(-10);
        expect(s.levelJitter).toBeLessThan(10);
      }
      expect(Math.min(...steps)).toBeGreaterThanOrEqual(lo);
      expect(Math.max(...steps)).toBeLessThanOrEqual(hi);
      expect(ends).toBeGreaterThan(40);
    }
  });
  it('mode 3 talks for levelTimer ticks, then closes', () => {
    const s = spawnLevel();
    moveMouthForTicks(s, 5);
    const rng = new GameRandom(3n);
    addLevelCommands(s, HAYSTACK, 6, 0xff, 2, rng);
    addLevelCommands(s, HAYSTACK, 6, 0xff, 2, rng);
    expect(s.levelMode).toBe(3);
    addLevelCommands(s, HAYSTACK, 6, 0xff, 2, rng);
    expect([s.levelMode, s.levelTimer]).toEqual([0, 0]);
  });
  it('the second channel follows the sign of its range: a negative range walks below 0 and turns the other way', () => {
    const s = spawnLevel();
    levelCommandEvent(s, true, 0, 1, -40); // level2 mode 2, range -40
    const rng = new GameRandom(1n);
    addLevelCommands(s, CATFISH, 0xff, 11, 2, rng);
    expect(s.level2).toBe(-60);
    const c = addLevelCommands(s, CATFISH, 0xff, 11, 2, rng).commands;
    // -(-60 * 40 * 182.04 / 255) at byte 11 * 6.
    expect(c).toEqual([66, 1713]);
  });
  it('the scythe of Gregg emits no command on its first channel but lowers bones 10 and 11 by the level', () => {
    const s = { ...spawnLevel(), level: 255, levelMode: 2 };
    const out = addLevelCommands(s, SCYTHE, 10, 0xff, 2, new GameRandom(1n));
    expect(out.commands).toEqual([]);
    expect(out.lastLevel).toBe(8191);
    const pose = new Float32Array(12 * 16);
    lowerBones(pose, out.lastLevel!, 2, 10, 11);
    expect(pose[10 * 16 + 13]).toBeCloseTo(-12.499, 2);
    expect(pose[11 * 16 + 13]).toBeCloseTo(-12.499, 2);
    expect(pose[9 * 16 + 13]).toBe(0);
  });
  it('model_getLevelChannel: 0xFF past the table', () => {
    expect(levelChannel([6], 0)).toBe(6);
    expect(levelChannel([6], 1)).toBe(0xff);
    expect(levelChannel([], 0)).toBe(0xff);
  });
});

describe('jawSchedule', () => {
  it('applies the commands of each frame, then steps; the frame values index from the start', () => {
    const ops: JawOp[] = [
      { time: 5, kind: 'command', second: false, unk4: 0, unk5: 1, unk6: 0 },
      { time: 11, kind: 'command', second: false, unk4: 1, unk5: 0, unk6: 0 },
    ];
    const [j] = jawSchedule([{ type: HAYSTACK, channels: [6], ops, until: 20 }], 0, 20, 1n);
    expect(j!.ops).toEqual([36, 38]);
    const lv = Array.from({ length: j!.frames }, (_, k) => j!.values[k * 2]);
    // Tick 5 is applied in the frame of tick 6 (opening), tick 11 in the frame of tick 12 (closing).
    expect(lv.map((x) => Math.round((x / 8191.875) * 255))).toEqual([0, 0, 0, 0, 60, 120, 180, 120, 60, 0, 0]);
    expect(jawAt({ jaw: j }, 9)!.commands).toEqual([36, j!.values[8], 38, j!.values[9]]);
    expect(jawAt({ jaw: j }, -1)).toBeUndefined();
  });
  it('an anim timed event moves the mouth from the next frame (anim_advanceObjects runs after the bones)', () => {
    const ops: JawOp[] = [{ time: 4, kind: 'moveMouth', ticks: 6 }];
    const [j] = jawSchedule([{ type: HAYSTACK, channels: [6], ops, until: 20 }], 0, 20, 1n);
    const lv = Array.from({ length: j!.frames }, (_, k) => j!.values[k * 2]);
    // Mode 3 from the end of the frame of tick 4: the frame of tick 6 steps from level 0 (it shows 0), tick 8 shows the
    // first step. The timer (6 ticks) runs out in the frame of tick 12, so from tick 14 the level falls by 60 a frame.
    expect(lv.slice(0, 4)).toEqual([0, 0, 0, 0]);
    expect(lv[4]).toBeGreaterThan(0);
    expect(lv[7]).toBeGreaterThan(lv[6]);
    expect(lv.slice(8).map((x, i) => Math.round(((i === 0 ? lv[7] : lv[7 + i]) - x) / (8191.875 / 255)))).toEqual([60, 60, 60]);
  });
  it('reads commands 0x17 and 0x16 of the tracks', () => {
    const ev = (index: number, time: number, value: number, a4: number, a5: number, a6: number) => ({ index, time, type: 5, value, a4, a5, a6, delta: 1 }) as unknown as TimedEvent;
    const ops = jawCommandOps([{ track: 3, list: [ev(1, 10, 0x17, 0, 0, 20), ev(2, 20, 0x16, 1, 0, 0), ev(3, 30, 0x18, 0, 0, 0)] }]);
    expect(ops).toEqual([
      { time: 10, track: 3, index: 1, kind: 'command', second: false, unk4: 0, unk5: 0, unk6: 20 },
      { time: 20, track: 3, index: 2, kind: 'command', second: true, unk4: 1, unk5: 0, unk6: 0 },
    ]);
  });
});

describe.skipIf(!hasRom('us'))('jaw bones on US', () => {
  it('an actor opens its jaw only after a command puts it in a talking mode, and closes it when told to', async () => {
    const ex = await explorer('us');
    let checked = 0;
    for (const a of ex.assets.values()) {
      if (a.format !== 'cutscene') continue;
      const v = (await ex.decode(a)).value as CutsceneValue;
      for (const act of v.stage.actors) {
        const j = act.jaw;
        if (!j) continue;
        const ops = jawCommandOps(act.tracks.map((t) => ({ track: t, list: v.timeline.tracks[t].events }))).filter((o) => o.kind === 'command' && !o.second);
        if (!ops.length || j.channels[0] === 0xff || j.ops.length < 1 || j.lower) continue;
        const frameOf = (time: number) => Math.max(0, Math.ceil((time - j.start) / j.ticksPerFrame));
        const level = (k: number) => j.values[k * j.ops.length];
        // Closed until the first command that talks (unk4 0) takes effect.
        const first = ops.filter((o) => o.kind === 'command' && o.unk4 === 0).map((o) => frameOf(o.time)).sort((x, y) => x - y)[0];
        if (first === undefined) continue;
        for (let k = 0; k <= Math.min(first, j.frames - 1); k++) expect(level(k)).toBe(0);
        // It moves after it.
        expect(Array.from({ length: Math.min(12, j.frames - first - 1) }, (_, d) => level(first + 1 + d)).some((x) => x !== 0)).toBe(true);
        // A close (unk4 != 0) with no command after it for a long time ends closed: 60 a frame, at most 5 frames.
        for (const o of ops) {
          if (o.kind !== 'command' || o.unk4 === 0) continue;
          const k = frameOf(o.time);
          const next = ops.find((p) => p.time > o.time);
          if (k + 6 >= j.frames || (next && frameOf(next.time) <= k + 6)) continue;
          expect(level(k + 6)).toBe(0);
          checked++;
        }
      }
    }
    expect(checked).toBeGreaterThan(0);
  });

  it('the jaw command turns the level channel bone of the pose', async () => {
    const ex = await explorer('us');
    const v = (await ex.decode('t/6/1/2')).value as CutsceneValue;
    const hay = v.stage.actors.find((x) => x.jaw)!;
    expect(levelChannelsOf(ex, hay.type!)[0]).toBe(hay.jaw!.channels[0]);
    const k = hay.jaw!.values.findIndex((x, i) => i % 2 === 0 && x > 4000) / 2;
    const t = hay.jaw!.start + k * hay.jaw!.ticksPerFrame;
    const fr = sampleFrame(v, t).actors.find((x) => x.id === hay.id)!;
    expect(fr.jaw!.commands[1]).toBeGreaterThan(4000);
    const clips = new Map<string, AnimClipValue>();
    for (const sg of hay.anims) if (sg.clip && !clips.has(sg.clip)) clips.set(sg.clip, (await ex.decode(sg.clip)).value as AnimClipValue);
    const bones = characterSkeleton(ex, hay.type!)!.bones;
    const get = (id: string) => clips.get(id);
    const withJaw = actorPose(fr, bones, get);
    const without = actorPose({ ...fr, jaw: undefined }, bones, get);
    expect(withJaw && without).toBeTruthy();
    const moved = new Set<number>();
    for (let i = 0; i < withJaw!.length; i++) if (Math.abs(withJaw![i] - without![i]) > 1e-3) moved.add(i >> 4);
    expect(moved.size).toBeGreaterThan(0);
    // Only the level channel's bone and the bones under it move.
    expect(moved.size).toBeLessThan(bones.length);
  });
});
