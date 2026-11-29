// Cutscene playback (src/formats/cutscene/stage.ts, playback.ts, skin.ts, gltf.ts): the clock maps game
// frames to ticks as the C does, the stage resolves every actor and object, track sampling at the key times
// gives the keys' values, and every cutscene builds a playable stage headless (models, clips, poses, the
// level backdrop) on the local ROMs. No game data is stored: everything is read from the ROMs at run time.

import { describe, expect, it } from 'vitest';
import type { Asset } from '../src/core/asset.ts';
import type { Explorer } from '../src/core/explorer.ts';
import type { AnimClipValue } from '../src/formats/anim/index.ts';
import { characterSkeleton } from '../src/formats/anim/skeleton.ts';
import { CHANNEL_FIELDS } from '../src/formats/cutscene/commands.ts';
import { cutsceneGlb } from '../src/formats/cutscene/gltf.ts';
import type { CutsceneValue } from '../src/formats/cutscene/index.ts';
import {
  actorPose,
  actorRoot,
  cameraShot,
  clockOf,
  frameCount,
  frameOf,
  letterboxBars,
  projection,
  sampleFrame,
  secondsAt,
  tickAt,
  tickOfFrame,
  type Clock,
} from '../src/formats/cutscene/playback.ts';
import { animSchedule, framePlaying, type StageAnim } from '../src/formats/cutscene/stage.ts';
import { bindPose, bindTranslations, skin } from '../src/formats/cutscene/skin.ts';
import type { TrackState } from '../src/formats/cutscene/evaluate.ts';
import type { RawEvent } from '../src/formats/cutscene/seqfile.ts';
import { timeEvents } from '../src/formats/cutscene/timeline.ts';
import type { DecodedModel } from '../src/formats/model/common.ts';
import { ALL, explorer, hasRom } from './roms.ts';

const ev = (type: number, delta: number, value: number, a4 = 0, a5 = 0, a6 = 0): RawEvent => ({ type, delta, value, a4, a5, a6 });
const HDR = [ev(0, 0, 0), ev(-1, 0, 600), ev(-2, 0, -9999), ev(-3, 0, 0)];

describe('clock (cutscene_advanceTime: gRawFrameTicks per game frame)', () => {
  const c: Clock = { ticksPerSecond: 60, ticksPerFrame: 2, start: 100, end: 400 };
  it('steps in whole game frames from gCutsceneStartTime and stops at the end time', () => {
    expect(tickAt(c, 0)).toBe(100);
    expect(tickAt(c, 1 / 30)).toBe(102);
    expect(tickAt(c, 1 / 30 - 1e-4)).toBe(100);
    expect(tickAt(c, 1)).toBe(160);
    expect(tickAt(c, 4.999)).toBe(398);
    expect(tickAt(c, 99)).toBe(400);
    expect(secondsAt(c, 160)).toBe(1);
    expect(frameOf(c, 160)).toBe(30);
    expect(tickOfFrame(c, 30)).toBe(160);
    expect(tickOfFrame(c, 1000)).toBe(400);
    expect(frameCount(c)).toBe(151);
    // 3 ticks a frame (20 frames a second): 1 s is 20 frames, 60 ticks.
    expect(tickAt({ ...c, ticksPerFrame: 3 }, 1)).toBe(160);
    expect(tickAt({ ...c, ticksPerFrame: 3 }, 0.99)).toBe(157);
  });
});

describe('animation schedule (cutscene_handleEvent3 type 2, anim_advance)', () => {
  const frames = (anim: number) => ({ clip: `c${anim}`, numFrames: 40 + anim });
  it('fits each clip to its span, holds or wraps as flag8000 says, and blends by 500 / frames', () => {
    // anim 1 at 0 (blend 0 at the start time), anim 2 at 100 (blend unk6 - 1 = 3), end marker unk5 0 at 300, anim 3 at 400.
    const list = timeEvents([...HDR, ev(2, 100, 1), ev(2, 200, 2, 0, 0, 4), ev(2, 100, 0, 1, 0), ev(2, 0, 3, 0, 1)]);
    const s = animSchedule([{ track: 0, list }], 600, 0, frames);
    expect(s.map((a) => [a.anim, a.start, a.end, a.hold, a.blendStep])).toEqual([
      [1, 0, 100, true, 0],
      [2, 100, 300, false, 166],
      [3, 400, 600, true, 100],
    ]);
    // speed = numFrames / duration * 2, times gFrameDelta = ticks * 0.5: numFrames over the span.
    expect(s[0].rate).toBeCloseTo(41 / 100, 9);
    expect(s[1].rate).toBeCloseTo(42 / 200, 9);
    // unk5 != 0: speed 0, the clip holds its first frame.
    expect(s[2].rate).toBe(0);
    // flag8000 holds the last frame; without it the frame wraps.
    expect(framePlaying(s[0], 100)).toBe(40);
    expect(framePlaying(s[0], 50)).toBeCloseTo(20.5, 9);
    expect(framePlaying(s[1], 300)).toBe(0);
    expect(framePlaying(s[1], 350)).toBeCloseTo(10.5, 9);
  });
  it('wraps by numFrames without flag8000 and restarts the same clip with it', () => {
    const list = timeEvents([...HDR, ev(2, 50, 1), ev(2, 50, 0, 1, 0), ev(2, 0, 1)]);
    const s = animSchedule([{ track: 0, list }], 600, 0, frames);
    expect(s.length).toBe(2);
    expect(s[0].hold).toBe(false);
    // The second event plays the same clip: not a change, but flag8000 (no later event) resets the frame.
    expect(s[1].startFrame).toBe(0);
    expect(s[1].blendStep).toBe(0);
    const a: StageAnim = { ...s[0], end: 600 };
    expect(framePlaying(a, 50 + 75)).toBeCloseTo((75 * 41) / 50 - 41, 9);
  });
});

describe('camera, letterbox, projection and skinning', () => {
  const st = (o: Partial<TrackState>): TrackState => ({
    x: 0, y: 0, z: 0, pitch: 0, yaw: 0, roll: 0, unk18: -9999, unk1C: -9999, unk20: -9999, unk24: 0, unk28: 0, unk2C: 0, unk30: -9999,
    unk34: -9999, yOffset: 0, unk3C: -9999, unk40: -9999, pathPercent: 0, ...o,
  });
  const v = (targetId: number, refId = 0) =>
    ({ file: { infos: [{ type: 1, targetId, refId, yOffset: 10, unk6: 0 }, { type: 2, targetId: 5, refId: 0, yOffset: 0, unk6: 0 }], channels: [[{}], [{}]], paths: [[{}], [{}]] } }) as unknown as CutsceneValue;
  const none = { actor: () => undefined, object: () => undefined };
  it('aims by the track angles from the focus offset (0, 0, -400), FOV 60.6 x 50 plus the tilts and the FOV channel', () => {
    const s = cameraShot(v(0), [st({ x: 1, y: 2, z: 3, yOffset: 5, unk34: 10, unk3C: 4, unk40: 99 })], 0, none)!;
    expect(s.mode).toBe(1);
    expect(s.eye).toEqual([1, 7, 3]);
    expect(s.focus.map((x) => Math.round(x))).toEqual([1, 7, -397]);
    expect([s.fovX, s.fovY]).toEqual([60.6 + 4 + 10, 50 + 40 + 10]);
    const q = cameraShot(v(0), [st({ yaw: 90, roll: 12 })], 0, none)!;
    expect(q.focus.map((x) => Math.round(x) + 0)).toEqual([-400, 0, 0]);
    expect(q.roll).toBe(-12);
  });
  it('looks at another track, at an actor (with both y offsets) or skips the shot', () => {
    const a = cameraShot(v(1, 1), [st({ yOffset: 3 }), st({ x: 50, y: 60, z: 70 })], 0, none)!;
    expect(a.focus).toEqual([50, 73, 70]);
    expect(cameraShot(v(2, 9), [st({}), st({})], 0, none)).toBeNull();
    expect(cameraShot(v(2, 9), [st({}), st({ yOffset: 99 })], 0, { actor: () => [1, 2, 3], object: () => undefined })!.focus).toEqual([1, 12, 3]);
  });
  it('draws the letterbox as screen_drawLetterbox does and builds Rare\'s guPerspectiveF', () => {
    expect(letterboxBars(0)).toEqual([0, 0]);
    const [t, b] = letterboxBars(1);
    expect(t + b).toBeCloseTo(1, 9);
    const m = projection({ fovX: 90, fovY: 90 }, 10, 1000);
    expect(m[0]).toBeCloseTo(1, 9);
    expect(m[5]).toBeCloseTo(1, 9);
    expect(m[11]).toBe(-1);
  });
  it('skins the bind pose back to the decoded positions', () => {
    const bones = [{ matrix: 0, world: [0, 10, 0] as [number, number, number] }, { matrix: 1, world: [5, 20, 0] as [number, number, number] }];
    const bind = bindTranslations(bones);
    const src = { positions: new Float32Array([0, 10, 1, 5, 21, 0, 7, 7, 7]), normals: new Float32Array([0, 1, 0, 0, 0, 1, 0, 0, 0]), matrixIds: new Int16Array([0, 1, -1]), bind };
    const id = actorRoot({ pos: [0, 0, 0], pitch: 0, theta: 0, lean: 0, scaleXZ: 1, scaleY: 1 });
    const pos = new Float32Array(9), nrm = new Float32Array(9);
    skin(src, bindPose(bind, id), id, pos, nrm);
    expect([...pos]).toEqual([...src.positions]);
    // Turned 90 degrees about y and moved: the root moves every vertex.
    const r = actorRoot({ pos: [100, 0, 0], pitch: 0, theta: 90, lean: 0, scaleXZ: 1, scaleY: 1 });
    skin(src, bindPose(bind, r), r, pos, nrm);
    expect([...pos.subarray(0, 3)].map((x) => Math.round(x * 1000) / 1000)).toEqual([101, 10, 0]);
  });
});

const cutscenes = (ex: Explorer) => [...ex.assets.values()].filter((a) => a.format === 'cutscene');
const finite = (xs: ArrayLike<number>) => Array.from(xs).every(Number.isFinite);

for (const ver of ALL) {
  describe.skipIf(!hasRom(ver))(`cutscene playback ${ver}`, () => {
    it('builds a stage and samples every cutscene at its key times and camera cuts', async () => {
      const ex = await explorer(ver);
      const list = cutscenes(ex);
      expect(list.length).toBeGreaterThan(ver === 'ects' ? 300 : 400);
      let actors = 0, resolved = 0, keys = 0, shots = 0, noShot = 0;
      for (const a of list) {
        const v = (await ex.decode(a)).value as CutsceneValue;
        const st = v.stage;
        expect(st, a.id).toBeDefined();
        const clock = clockOf(v);
        actors += st.actors.length;
        resolved += st.actors.filter((x) => x.model).length;
        // The decoder's keys: at a key's time the track state holds the key's value (cutscene_evalTracks).
        v.file.channels.forEach((list, track) => {
          if (!list || track >= v.file.numTracks) return;
          for (const k of list) {
            if (k.channel === 10 || k.channel === 7 || k.channel >= 15) continue;
            if (list.some((o) => o !== k && o.channel === k.channel && o.time === k.time)) continue;
            const s = sampleFrame(v, k.time).states[track];
            const got = s[CHANNEL_FIELDS[k.channel] as keyof TrackState];
            expect(Math.abs(got - k.value), `${a.id} track ${track} channel ${k.channel} @${k.time}`).toBeLessThanOrEqual(Math.max(1e-3, Math.abs(k.value) * 1e-5));
            keys++;
          }
        });
        const times = new Set([clock.start, (clock.start + clock.end) >> 1, clock.end, ...v.timeline.cameraCuts.map((c) => c.time)]);
        for (const t of times) {
          const fr = sampleFrame(v, t);
          for (const x of fr.actors) {
            expect(finite([...x.pos, x.theta, x.pitch, x.lean, x.scaleXZ, x.scaleY]), `${a.id} actor ${x.id} @${t}`).toBe(true);
            if (x.anim) {
              expect(x.anim.frame).toBeGreaterThanOrEqual(0);
              expect(x.anim.frame).toBeLessThan(Math.max(1, x.anim.seg.numFrames));
            }
          }
          if (fr.camera) {
            shots++;
            expect(finite([...fr.camera.eye, ...fr.camera.focus, fr.camera.roll, fr.camera.fovX, fr.camera.fovY]), `${a.id} camera @${t}`).toBe(true);
          } else noShot++;
        }
      }
      console.log(`${ver}: ${list.length} cutscenes, ${actors} actors (${resolved} with a model), ${keys} keys checked, ${shots} shots, ${noShot} frames without a camera shot`);
      expect(keys).toBeGreaterThan(ver === 'ects' ? 0 : 10000);
      if (ver !== 'ects') {
        expect(resolved / actors).toBeGreaterThan(0.99);
        expect(shots).toBeGreaterThan(noShot * 10);
      }
    });

    it.skipIf(ver === 'ects')('poses and skins every actor and loads every backdrop (headless)', async () => {
      const ex = await explorer(ver);
      const models = new Map<string, DecodedModel | null>();
      const model = (id: string) => {
        if (!models.has(id)) {
          const a = ex.asset(id)!;
          // Straight through the format (not ex.decode): the decoded models are not kept in the explorer's cache.
          const d = ex.format(a.format)!.decode(ex.unpacked(a), a, ex) as { value: DecodedModel };
          models.set(id, d.value);
        }
        return models.get(id)!;
      };
      const clip = (id: string) => ex.decode(id).then((d) => d.value as AnimClipValue);
      let posed = 0, skinned = 0;
      const backdrops = new Set<string>();
      for (const a of cutscenes(ex)) {
        const v = (await ex.decode(a)).value as CutsceneValue;
        if (v.stage.backdrop) backdrops.add(v.stage.backdrop);
        const clock = clockOf(v);
        const clips = new Map<string, AnimClipValue>();
        for (const x of v.stage.actors) for (const s of x.anims) if (s.clip && !clips.has(s.clip)) clips.set(s.clip, await clip(s.clip));
        const sine = [...clips.values()][0]?.sine ?? undefined;
        const t = tickOfFrame(clock, Math.floor(frameCount(clock) / 2));
        const fr = sampleFrame(v, t);
        fr.actors.forEach((af, i) => {
          const sa = v.stage.actors[i];
          if (sa.type === undefined || !sa.model) return;
          const bones = characterSkeleton(ex, sa.type)!.bones;
          const pose = actorPose(af, bones, (id) => clips.get(id), sine);
          if (pose) {
            expect(finite(pose), `${a.id} actor ${sa.id}`).toBe(true);
            posed++;
          }
          const m = model(sa.model);
          if (!m) return;
          const bind = bindTranslations(m.bones);
          const root = actorRoot(af);
          const out = new Float32Array(m.mesh.positions.length), nrm = new Float32Array(m.mesh.normals.length);
          skin({ positions: m.mesh.positions, normals: m.mesh.normals, matrixIds: m.mesh.matrixIds, bind }, pose ?? bindPose(bind, root), root, out, nrm);
          expect(finite(out), `${a.id} actor ${sa.id} skin`).toBe(true);
          skinned++;
        });
      }
      let levels = 0;
      for (const id of backdrops) {
        const b = ex.asset(id) as Asset;
        const d = ex.format(b.format)!.decode(ex.unpacked(b), b, ex) as { value: DecodedModel };
        expect(d.value.mesh.vertexCount, id).toBeGreaterThan(0);
        levels++;
      }
      console.log(`${ver}: ${posed} actor poses, ${skinned} skinned actors, ${models.size} actor models, ${levels} backdrops`);
      expect(posed).toBeGreaterThan(500);
      expect(levels).toBeGreaterThan(40);
    }, 900_000);

    it.skipIf(ver === 'ects')('exports the camera and actor motion as a .glb', async () => {
      const ex = await explorer(ver);
      const list = cutscenes(ex);
      for (const a of [list[0], list[Math.floor(list.length / 2)], list[list.length - 1]]) {
        const v = (await ex.decode(a)).value as CutsceneValue;
        const [f] = await cutsceneGlb(v, a, ex);
        const b = f.data as Uint8Array;
        const dv = new DataView(b.buffer, b.byteOffset, b.byteLength);
        expect(dv.getUint32(0, true)).toBe(0x46546c67);
        expect(dv.getUint32(8, true)).toBe(b.length);
        const json = JSON.parse(new TextDecoder().decode(b.subarray(20, 20 + dv.getUint32(12, true))));
        expect(json.nodes[0].camera).toBe(0);
        expect(json.animations[0].channels.length).toBe(3 * (1 + v.stage.actors.length + json.nodes.filter((n: { name: string }) => n.name.startsWith('bone')).length));
        expect(json.accessors[0].count).toBe(frameCount(clockOf(v)));
      }
    });
  });
}
