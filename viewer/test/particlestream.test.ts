// The level streams (runtime/particles/stream.ts) and their ribbon (render/particles3d.ts), against what the C does.
// src: levelstream.c (trail_createStreamTask, trail_startStream, trail_stopStream, trail_onStreamTaskEvent,
// trail_createStreamEmitter, trail_moveStreamParticles, trail_spawnStreamParticles, trail_fadeStreamEnds,
// trail_stopStreamEmitter, trail_destroyStreamEmitter, trail_drawStream); zonespawn.c (level_spawnStreamZone);
// seqevents.c (0x6C cases 6 and 18).

import { describe, expect, it } from 'vitest';
import * as THREE from 'three';
import { ParticleWorld } from '../src/runtime/particles/world.ts';
import type { LevelStream, ParticleHost, StreamSpawnerData, TimedEffect } from '../src/runtime/particles/objects.ts';
import { STREAM_FLAG, spawnStreamTasks, startStream, stopStream, type StreamSource } from '../src/runtime/particles/stream.ts';
import { ParticleLayer, drawOrder } from '../src/render/particles3d.ts';
import type { EffectTextureEntry } from '../src/formats/effecttextures/index.ts';
import type { CutsceneValue } from '../src/formats/cutscene/index.ts';
import { CutsceneParticles } from '../src/formats/cutscene/particles.ts';
import { explorer, hasRom } from './roms.ts';

const host: ParticleHost = { actorBones: () => undefined, floorUnder: () => null };
const streams = (w: ParticleWorld) => [...w.objects()].filter((o) => o.kind === 'stream') as LevelStream[];
const tasks = (w: ParticleWorld) => [...w.objects()].filter((o) => o.kind === 'timed') as TimedEffect<StreamSpawnerData>[];
const f = Math.fround;
const zone = (id: number, x = 0): StreamSource => ({ x, y: 0, z: 0, xSize: 100, ySize: 400, id, textureIndex: 1 });

describe('the stream tasks', () => {
  it('make one never-ending task each in list 1 (owner 0xFF), and start the emitter of each zone of the id once', () => {
    const w = new ParticleWorld(host);
    spawnStreamTasks(w, [zone(0), zone(1), zone(0, 500)]);
    const ts = tasks(w);
    expect(ts.map((t) => [t.type, t.list, t.owner, t.flags, t.state, t.callbackSet, t.tickCallback])).toEqual(Array(3).fill([35, 1, 0xff, 0, 300, 0x1e, -1]));
    startStream(w, 4);
    startStream(w, -1);
    expect(streams(w).length).toBe(0);
    startStream(w, 0);
    startStream(w, 0);
    const s = streams(w);
    expect(s.length).toBe(2);
    // the tasks hear the message from the head of the list: the last zone's task first
    expect(s.map((e) => e.pos)).toEqual([
      [0, 400, 0],
      [500, 400, 0],
    ]);
    expect([s[0].type, s[0].list, s[0].owner, s[0].flags, s[0].itemCount, s[0].data.floorY, s[0].data.width]).toEqual([0x22, 1, 0xff, 0x34, 35, 0, 87.5]);
    for (let i = 0; i < 100; i++) w.step(2);
    expect(tasks(w).length).toBe(3);
  });

  it('stop: no new particles; the stream ends below 2 particles, its spawners forget it and a start makes a new one', () => {
    const w = new ParticleWorld(host);
    spawnStreamTasks(w, [zone(2)]);
    startStream(w, 2);
    const [e] = streams(w);
    for (let i = 0; i < 20; i++) w.step(2);
    stopStream(w, 2);
    expect([e.updateKind2, e.flags & (STREAM_FLAG.EMITTING | STREAM_FLAG.STOPPED)]).toEqual([0, STREAM_FLAG.STOPPED]);
    const r = w.rng.state;
    let frames = 0;
    while (!e.dead && frames < 500) {
      w.step(2);
      frames++;
    }
    expect(e.dead).toBe(true);
    // no more random numbers once it stops
    expect(w.rng.state).toBe(r);
    expect(tasks(w)[0].data.emitter).toBeNull();
    startStream(w, 2);
    expect(streams(w).length).toBe(1);
  });
});

describe('trail_spawnStreamParticles and trail_moveStreamParticles', () => {
  it('spawn 0.273 * gFrameDelta particles a frame at the top, falling from -3.772 under 0.255 * gFrameDelta, and drop those below the floor', () => {
    const w = new ParticleWorld(host, { seed: 3n });
    spawnStreamTasks(w, [zone(0)]);
    startStream(w, 0);
    const [e] = streams(w);
    for (let i = 0; i < 3; i++) w.step(2);
    expect(e.count).toBe(0);
    expect(e.data.spawnCount).toBe(f(f(f(0.2730129957) * 2) + f(0.2730129957)));
    w.step(2);
    expect(e.count).toBe(1);
    const p = e.items[0];
    // spawned with one frame of the fall
    expect(p.velocity).toBe(f(f(-3.772) + f(f(-0.255000025) * 1)));
    expect(p.pos[1]).toBe(f(400 + f(f(-3.772) + f(-0.1275000125))));
    expect(p.width).toBeCloseTo(87.5, 0);
    for (let i = 0; i < 60; i++) w.step(2);
    // the 400 unit fall takes about 44 frames (12 particles): the column reaches the floor and its oldest particle sits on it
    const oldest = e.items[e.start];
    expect(oldest.pos[1]).toBe(0);
    expect(e.count).toBeGreaterThanOrEqual(11);
    expect(e.count).toBeLessThanOrEqual(14);
    for (let k = 0, i = e.start; k < e.count; k++, i = (i + 1) % 35) expect(e.items[i].pos[1]).toBeGreaterThanOrEqual(0);
  });

  it('fade the ends: 0 at the bottom, 255 in the middle and low again at the top', () => {
    const w = new ParticleWorld(host, { seed: 5n });
    spawnStreamTasks(w, [zone(0)]);
    startStream(w, 0);
    const [e] = streams(w);
    for (let i = 0; i < 80; i++) w.step(2);
    const order: number[] = [];
    for (let k = 0, i = e.start; k < e.count; k++, i = (i + 1) % 35) order.push(e.items[i].alpha);
    expect(order[0]).toBe(0);
    expect(order).toContain(255);
    expect(order[order.length - 1]).toBeLessThan(255);
  });
});

describe('trail_drawStream', () => {
  it('draws a quad for each neighbouring pair, from the newest back to the oldest, facing the camera heading', () => {
    const w = new ParticleWorld(host, { seed: 7n });
    spawnStreamTasks(w, [zone(0)]);
    startStream(w, 0);
    const [e] = streams(w);
    for (let i = 0; i < 30; i++) w.step(2);
    expect(drawOrder(w)).toEqual([e]);
    const img = { w: 32, h: 32, rgba: new Uint8Array(32 * 32 * 4).fill(255) };
    const entries = Array.from({ length: 30 }, () => ({ frameCount: 1, images: [img] }) as unknown as EffectTextureEntry);
    const layer = new ParticleLayer({ entries, trails: [] });
    const cam = new THREE.PerspectiveCamera(50, 1, 10, 10000);
    // looking along -z: heading 0, sin 0 and cos 1: the ribbon is across x
    cam.position.set(0, 200, 1000);
    cam.lookAt(0, 200, 0);
    layer.update(w, cam, () => () => [0, 0, 0]);
    const g = layer.mesh.geometry;
    const pos = g.getAttribute('position');
    expect(g.getIndex()!.count).toBe(6 * (e.count - 1));
    expect(pos.count).toBeGreaterThanOrEqual(2 * e.count);
    let i = e.end - 1;
    if (i < 0) i = 34;
    const p = e.items[i];
    expect([pos.getX(0), pos.getY(0), pos.getZ(0)]).toEqual([Math.trunc(p.pos[0] + p.width), Math.trunc(p.pos[1]), Math.trunc(p.pos[2])]);
    expect(pos.getX(1)).toBe(Math.trunc(p.pos[0] - p.width));
  });
});

describe.skipIf(!hasRom('us'))('0x6C cases 6 and 18 in the cutscene playback', () => {
  it('starts and stops the stream of the level zone (W1 Bull Paddock: id 0, texture 26)', async () => {
    const ex = await explorer('us');
    const v = (await ex.decode(ex.asset('t/6/0/2')!)).value as CutsceneValue;
    expect(v.stage.streams).toEqual([{ x: 1611, y: -70, z: -1764, xSize: 105, ySize: 1543, id: 0, textureIndex: 1 }]);
    const [ev] = v.stage.effects.filter((e) => e.spawn === 'trail_startStream');
    expect([ev.time, ev.a5]).toEqual([15, 0]);
    const play = new CutsceneParticles(v, () => host);
    expect(streams(play.at(14)).length).toBe(0);
    const w = play.at(16);
    expect(streams(w).length).toBe(1);
    expect(w.unportedSpawns().map((u) => u.fn)).not.toContain('trail_startStream');
    expect(streams(play.at(300))[0].count).toBeGreaterThan(10);
    // 0x6C case 18 at tick 752 stops it; the column drains and the stream ends before the scene does
    expect(streams(play.at(754))[0].flags & STREAM_FLAG.STOPPED).toBe(STREAM_FLAG.STOPPED);
    expect(streams(play.at(v.timeline.endTime)).length).toBe(0);
  });
});
