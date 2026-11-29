// Cutscene playback (src/formats/cutscene/stage.ts, playback.ts, skin.ts, gltf.ts): the clock maps game
// frames to ticks as the C does, the stage resolves every actor and object, track sampling at the key times
// gives the keys' values, and every cutscene builds a playable stage headless (models, clips, poses, the
// level backdrop) on the local ROMs. No game data is stored: everything is read from the ROMs at run time.

import { describe, expect, it } from 'vitest';
import type { Asset } from '../src/core/asset.ts';
import type { Explorer } from '../src/core/explorer.ts';
import { pathId } from '../src/core/romtable.ts';
import type { AnimClipValue } from '../src/formats/anim/index.ts';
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
  levelVisibilityAt,
  projection,
  sampleFrame,
  secondsAt,
  shotAt,
  tickAt,
  tickOfFrame,
  worldAt,
  type Clock,
} from '../src/formats/cutscene/playback.ts';
import { animSchedule, framePlaying, type StageAnim } from '../src/formats/cutscene/stage.ts';
import { baseCharacterType } from '../src/formats/anim/index.ts';
import { baseSpawnRecords, playerCharacterType } from '../src/formats/level/assemble.ts';
import { rootOffsetYOf } from '../src/formats/modeldef/index.ts';
import { bindPose, bindTranslations, skin } from '../src/formats/cutscene/skin.ts';
import type { TrackState } from '../src/formats/cutscene/evaluate.ts';
import type { RawEvent } from '../src/formats/cutscene/seqfile.ts';
import { timeEvents } from '../src/formats/cutscene/timeline.ts';
import type { DecodedModel } from '../src/formats/model/common.ts';
import type { LevelScene } from '../src/formats/level/types.ts';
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

describe('spawn animation (cutscene_spawnTrackActor: actor_playAnim(obj, 0, 0.0f, ...))', () => {
  it('holds anim 0 at frame 0 before the first event and blends from it', () => {
    const list = timeEvents([...HDR, ev(9, 100, 0), ev(2, 0, 1, 0, 0, 4)]);
    const initial: StageAnim = { track: -1, index: -1, start: 0, end: 600, anim: 0, clip: 'c0', numFrames: 30, rate: 0, hold: true, startFrame: 0, blendStep: 0, spawn: true };
    const s = animSchedule([{ track: 0, list }], 600, 0, (anim) => ({ clip: `c${anim}`, numFrames: 40 }), initial);
    expect(s.map((a) => [a.anim, a.start, !!a.spawn, a.blendStep])).toEqual([
      [0, 0, true, 0],
      [1, 100, false, 166],
    ]);
    expect(framePlaying(s[0], 99)).toBe(0);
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
    // actor_emitModel: mtx[3][1] = ypos + scale_y * rootOffsetY.
    expect(actorRoot({ pos: [1, 2, 3], pitch: 0, theta: 0, lean: 0, scaleXZ: 1, scaleY: 0.5, rootOffsetY: 43 })[13]).toBe(2 + 0.5 * 43);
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
      let actors = 0, resolved = 0, keys = 0, shots = 0, noShot = 0, firstOnly = 0, noCamera = 0, lifted = 0;
      for (const a of list) {
        const v = (await ex.decode(a)).value as CutsceneValue;
        const st = v.stage;
        expect(st, a.id).toBeDefined();
        const clock = clockOf(v);
        for (const x of st.actors) {
          if (x.type !== undefined) expect(x.rootOffsetY, `${a.id} actor ${x.id}`).toBe(rootOffsetYOf(ex, x.type));
          if (x.rootOffsetY) lifted++;
          // level_loadSpawnTable: record 0 is the player.
          if (x.spawn?.index === 0 && x.spawn.base) expect(x.type, `${a.id} player`).toBe(playerCharacterType(st.level));
          // The clips come from bank 02 [baseCharacterType] (Actor.animBankTable), the table from the group leader.
          if (x.type !== undefined) for (const s of x.anims) if (s.clip) expect(s.clip.startsWith(`${pathId(ex.physicalPath([0x02, baseCharacterType(x.type)])!)}/`), `${a.id} actor ${x.id} clip ${s.clip}`).toBe(true);
        }
        // shotAt does not depend on what was asked before (a seek back gives the same shot as playing to it).
        {
          const mid = tickOfFrame(clock, Math.floor(frameCount(clock) / 2));
          const late = shotAt(v, clock.end, clock);
          const s1 = shotAt(v, mid, clock);
          const fresh = { ...v } as CutsceneValue;
          const s2 = shotAt(fresh, mid, clock);
          expect(s1.shot, `${a.id} shotAt`).toEqual(s2.shot);
          expect(s1.source).toBe(s2.source);
          expect(late.source === 'none' || late.shot).toBeTruthy();
          const s0 = shotAt(v, clock.start, clock);
          if (s0.source === 'first') firstOnly++;
          if (s0.source === 'none') noCamera++;
          if (sampleFrame(v, clock.start).camera) expect(s0.source).toBe('frame');
        }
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
      console.log(`${ver}: ${list.length} cutscenes, ${actors} actors (${resolved} with a model), ${keys} keys checked, ${shots} shots, ${noShot} frames without a camera shot, ${firstOnly} scenes opening before their first shot, ${noCamera} scenes with no cutscene camera, ${lifted} actors with a rootOffsetY`);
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
      const otherSkeleton = new Set<string>();
      let posed = 0, withAnim = 0, mismatched = 0, skinned = 0, objectModels = 0, conkers = 0;
      const backdrops = new Set<string>();
      const partsOf = new Map<string, Set<number>>();
      for (const a of cutscenes(ex)) {
        const v = (await ex.decode(a)).value as CutsceneValue;
        if (v.stage.backdrop) backdrops.add(v.stage.backdrop);
        const clock = clockOf(v);
        const clips = new Map<string, AnimClipValue>();
        for (const x of v.stage.actors) for (const s of x.anims) if (s.clip && !clips.has(s.clip)) clips.set(s.clip, await clip(s.clip));
        const sine = [...clips.values()][0]?.sine ?? undefined;
        // The start, the middle, the end and the start of every animation stretch.
        const times = new Set([clock.start, tickOfFrame(clock, Math.floor(frameCount(clock) / 2)), clock.end, ...v.stage.actors.flatMap((x) => x.anims.map((s) => s.start))]);
        for (const t of times) {
          const fr = sampleFrame(v, t);
          fr.actors.forEach((af, i) => {
            const sa = v.stage.actors[i];
            if (sa.type === undefined || !sa.model) return;
            const m = model(sa.model);
            if (!m) return;
            // The bone layout the view (stage3d ActorModel) poses with: the decoded model's bones.
            const bones = m.bones.map((b) => ({ parent: b.parent, matrix: b.matrix, channel: b.channel, pos: b.offset }));
            const pose = actorPose(af, bones, (id) => clips.get(id), sine);
            const c = af.anim?.seg.clip ? clips.get(af.anim.seg.clip) : undefined;
            // A clip for another skeleton gets no pose. On US and EU only the beehive's anim 0 (4 bones, a
            // 1-bone model) does this, and only as the spawn animation (no event plays it). The debug ROM
            // has a few event clips like this too (its data is older than its code).
            if (c && c.header.numBones !== bones.length) {
              const what = `${a.id} actor ${sa.id} ${sa.typeName} @${t}: clip ${af.anim!.seg.clip} bones ${c.header.numBones}, model bones ${bones.length}`;
              if (ver === 'debug') otherSkeleton.add(what);
              else expect(af.anim!.seg.spawn, what).toBe(true);
              mismatched++;
            }
            const animated = !!c && c.header.numBones === bones.length;
            if (animated) withAnim++;
            if (pose) {
              expect(finite(pose), `${a.id} actor ${sa.id} @${t}`).toBe(true);
              posed++;
            } else expect(animated, `${a.id} actor ${sa.id} @${t}: an animation but no pose`).toBe(false);
            const root = actorRoot(af);
            // actor_emitModel: the root sits rootOffsetY * scale_y above the actor's position.
            expect(root[13]).toBeCloseTo(af.pos[1] + af.scaleY * sa.rootOffsetY, 3);
            if (sa.type === 0 && sa.rootOffsetY === 43) conkers++;
            const bind = bindTranslations(m.bones);
            const out = new Float32Array(m.mesh.positions.length), nrm = new Float32Array(m.mesh.normals.length);
            skin({ positions: m.mesh.positions, normals: m.mesh.normals, matrixIds: m.mesh.matrixIds, bind }, pose ?? bindPose(bind, root), root, out, nrm);
            expect(finite(out), `${a.id} actor ${sa.id} skin`).toBe(true);
            skinned++;
          });
        }
        // Every world-object model decodes; a level part exists in the backdrop's model table.
        for (const o of v.stage.objects) {
          if (!o.model) continue;
          if (o.part !== undefined) {
            let parts = partsOf.get(o.model);
            if (!parts) {
              // Not kept in the model cache: the level model tables are large.
              const la = ex.asset(o.model)!;
              parts = new Set((ex.format(la.format)!.decode(ex.unpacked(la), la, ex) as { value: DecodedModel }).value.parts.map((p) => p.index));
              partsOf.set(o.model, parts);
            }
            expect(parts.has(o.part), `${a.id} object ${o.id} level part ${o.part}`).toBe(true);
          } else expect(model(o.model)!.mesh.vertexCount, `${a.id} object ${o.id}`).toBeGreaterThan(0);
          objectModels++;
        }
      }
      let levels = 0;
      for (const id of backdrops) {
        // The backdrop is the level scene; its geometry decodes (not kept in the caches: both are large).
        const b = ex.asset(id) as Asset;
        expect(b.format, id).toBe('levelscene');
        const sc = ((await ex.format(b.format)!.decode(ex.unpacked(b), b, ex)) as { value: LevelScene }).value;
        expect(sc.geometry, id).toBeTruthy();
        const g = ex.asset(sc.geometry!) as Asset;
        const d = ex.format(g.format)!.decode(ex.unpacked(g), g, ex) as { value: DecodedModel };
        expect(d.value.mesh.vertexCount, id).toBeGreaterThan(0);
        levels++;
      }
      console.log(`${ver}: ${posed} actor poses of ${withAnim} with an animation (${mismatched} spawn clips for another skeleton), ${skinned} skinned actor frames, ${conkers} Conker frames lifted 43, ${models.size} models, ${objectModels} object models, ${levels} backdrops`);
      if (otherSkeleton.size) console.log(`${ver}: clips for another skeleton:\n  ${[...otherSkeleton].join('\n  ')}`);
      expect(posed).toBe(withAnim);
      expect(posed).toBeGreaterThan(2000);
      expect(conkers).toBeGreaterThan(100);
      expect(levels).toBeGreaterThan(40);
    }, 900_000);

    it.skipIf(ver !== 'us')('hides the level copies of the characters and objects the cutscene draws itself', async () => {
      const ex = await explorer(ver);
      const scenes = new Map<string, LevelScene>();
      let actorCopies = 0, objectCopies = 0, unboundShown = 0, scenesWithLevel = 0;
      for (const a of cutscenes(ex)) {
        const v = (await ex.decode(a)).value as CutsceneValue;
        const st = v.stage;
        if (!st.backdrop) continue;
        scenesWithLevel++;
        let sc = scenes.get(st.backdrop);
        if (!sc) {
          const b = ex.asset(st.backdrop) as Asset;
          sc = ((await ex.format(b.format)!.decode(ex.unpacked(b), b, ex)) as { value: LevelScene }).value;
          scenes.set(st.backdrop, sc);
        }
        const vis = levelVisibilityAt(st, worldAt(st, v.timeline.startTime));
        for (const x of st.actors) {
          if (!x.spawn || !x.model) continue;
          // The level scene's character of the same spawn record has the track's unique_id (the two id spaces agree).
          const nBase = baseSpawnRecords(ex, st.level).records.length;
          const copy = sc.characters.find((c) => (c.record >= 0 ? nBase + c.record : c.base) === x.spawn!.index);
          if (copy) expect(copy.uniqueId, `${a.id} actor ${x.id} slot ${x.spawn.index}`).toBe(x.id);
          for (const c of sc.characters.filter((c) => c.uniqueId === x.id)) {
            expect(vis.character(c), `${a.id} actor ${x.id}: level copy shown`).toBe(false);
            actorCopies++;
          }
        }
        for (const o of st.objects) {
          if (!o.model) continue;
          for (const p of sc.objects.filter((p) => p.id === o.id)) {
            expect(vis.object(p), `${a.id} object ${o.id}: level copy shown`).toBe(false);
            objectCopies++;
          }
        }
        if (st.world.showUnboundActors.some((s) => s.value)) unboundShown++;
      }
      console.log(`${ver}: ${scenesWithLevel} scenes in a level scene, ${actorCopies} level characters and ${objectCopies} level objects replaced by the stage's, ${unboundShown} scenes show unbound actors (command 8)`);
      expect(actorCopies).toBeGreaterThan(100);
      expect(objectCopies).toBeGreaterThan(0);
    }, 900_000);

    it.skipIf(ver === 'ects')('loads the base spawn set level_loadSpawnTable picks for the level', async () => {
      const ex = await explorer(ver);
      const sp = baseSpawnRecords(ex, 1).records;
      const mp = baseSpawnRecords(ex, 26).records; // LEVEL_WMP_HEIST
      expect(sp.length).toBe(5);
      expect(mp.length).toBe(16);
      expect(mp.map((r) => r.unique_id)).toEqual(Array.from({ length: 16 }, (_, i) => i + 1));
    });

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
