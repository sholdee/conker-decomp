// The level streams (trail_startStream, command 0x6C case 6): falling columns of liquid that an effect zone of the level
// describes. At level start each stream zone gets a spawner task; trail_startStream sends the tasks a message, and the
// spawner of that id makes its stream emitter: an effect object whose particles leave the top of the zone, sway, fall
// and end at its floor, drawn as a ribbon that faces the camera. docs/formats/runtime.md, "Particles".
//
// src: src/game/Level/ZoneSpawn/zonespawn.c (level_spawnEffectZone, gEffectZoneSpawnHandlers[10] level_spawnStreamZone)
// src: src/game/Effects/Trail/LevelStream/levelstream.c (trail_createStreamTask, trail_startStream, trail_stopStream,
//      trail_onStreamTaskEvent, trail_createStreamEmitter, trail_moveStreamParticles, trail_spawnStreamParticles,
//      trail_fadeStreamEnds, trail_stopStreamEmitter, trail_destroyStreamEmitter)
// src: src/game/Effects/ObjectList/objectlist.c:effect_sendEventToTypes; timedeffect.c:effect_sendEventToTimedEffects
// src: src/game/Math/MathUtil/mathutil.c:math_wrapRadians

import type { LevelStream, StreamParticle, StreamSpawnerData, TimedEffect, Vec3 } from './objects.ts';
import { sinf } from '../gamemath.ts';
import type { ParticleWorld } from './world.ts';

const f = Math.fround;

/** A stream zone (ZONE_TYPE_EFFECT with subTypeData 10): the TriggerZone fields the stream reads. */
export interface StreamSource {
  x: number;
  y: number;
  z: number;
  xSize: number;
  ySize: number;
  /** data1: the stream id (trail_startStream's argument). */
  id: number;
  /** data2 as a u8: gStreamTextures index. */
  textureIndex: number;
}

/** The callback set of a stream task (its message handler trail_onStreamTaskEvent). */
export const STREAM_TASK_SET = 0x1e;
/** The stream events (STREAM_EVENT_START, STREAM_EVENT_STOP, STREAM_EVENT_ENDED). */
export const STREAM_EVENT = { START: 0, STOP: 1, ENDED: 2 } as const;
/** LevelStream flags (head.tmpl.flags). */
export const STREAM_FLAG = { EMITTING: 2, STOPPED: 8, SHAPE: 0x10 } as const;
/** gStreamTextures: the gEffectTextures index of each textureIndex. */
export const STREAM_TEXTURES = [25, 26, 192];

/**
 * trail_createStreamTask (level_spawnStreamZone, owner 0xFF, list 1): a timed effect of timer 300 that never counts down
 * (flags 0) and has no tick, whose message handler (callback set 0x1E) is trail_onStreamTaskEvent.
 */
export function createStreamTask(w: ParticleWorld, source: StreamSource, owner: number, list: number): TimedEffect<StreamSpawnerData> {
  const data: StreamSpawnerData = { source: { ...source }, id: source.id | 0, emitter: null, textureIndex: source.textureIndex & 0xff };
  return w.newTimedEffect(0x12c, -1, 0, STREAM_TASK_SET, data, owner, list) as TimedEffect<StreamSpawnerData>;
}

/** level_spawnZones: the zones in table order, each stream zone making its task. */
export function spawnStreamTasks(w: ParticleWorld, sources: readonly StreamSource[]): void {
  for (const s of sources) createStreamTask(w, s, 0xff, 1);
}

/**
 * effect_sendEventToTimedEffects: each timed effect of types 0x23 then 0x5F, list 0 then 1, from its head, gets the
 * message; the stream tasks take it in trail_onStreamTaskEvent (the other handlers are not ported: none of them knows
 * the stream events).
 */
function sendStreamEvent(w: ParticleWorld, id: number, event: number): void {
  for (const type of [0x23, 0x5f])
    for (let list = 0; list < 2; list++)
      for (const o of w.lists[list][type].slice()) if (!o.dead && o.kind === 'timed' && o.callbackSet === STREAM_TASK_SET) onStreamTaskEvent(w, o as TimedEffect<StreamSpawnerData>, id, event);
}

/** trail_onStreamTaskEvent. START: a spawner of this id without an emitter makes one. STOP: its emitter stops. ENDED:
 *  it forgets its emitter (any spawner of the id: the C compares the id only). */
function onStreamTaskEvent(w: ParticleWorld, task: TimedEffect<StreamSpawnerData>, id: number, event: number): void {
  const s = task.data;
  if (s.id !== id) return;
  if (event === STREAM_EVENT.START) {
    if (s.emitter === null) s.emitter = createStreamEmitter(w, s.source, s.textureIndex, s.id, task.owner, task.list).serial;
  } else if (event === STREAM_EVENT.STOP) {
    if (s.emitter !== null) {
      const e = findStream(w, s.emitter);
      if (e) stopStreamEmitter(e);
    }
  } else if (event === STREAM_EVENT.ENDED) s.emitter = null;
}

const findStream = (w: ParticleWorld, serial: number): LevelStream | undefined => {
  for (const o of w.lists[1][0x22].concat(w.lists[0][0x22])) if (o.kind === 'stream' && o.serial === serial && !o.dead) return o;
  return undefined;
};

/** trail_startStream: STREAM_EVENT_START to the timed effects, for an id of 0 to 3. */
export function startStream(w: ParticleWorld, id: number): void {
  if (id >= 0 && id < 4) sendStreamEvent(w, id, STREAM_EVENT.START);
}

/** trail_stopStream: STREAM_EVENT_STOP, for an id of 0 to 3. */
export function stopStream(w: ParticleWorld, id: number): void {
  if (id >= 0 && id < 4) sendStreamEvent(w, id, STREAM_EVENT.STOP);
}

/**
 * trail_createStreamEmitter (US and EU): an effect object (type 0x22: flags 0x34, kind 0xB, shape kind 7, update kinds 9
 * and 9, draw kind 9, no lights) with 35 particle slots, at the zone's centre top (x, y + ySize, z). Its floor is the
 * zone's y. The sway amplitudes are xSize / 8 at rates 0.03 and 0.04 radians per gFrameDelta; the width xSize * 0.875
 * wobbles by xSize / 16 at 0.055; the texture t starts at -16384. (The rates here are per unit of gFrameDelta, that is
 * per frame of 2 ticks.)
 */
export function createStreamEmitter(w: ParticleWorld, src: StreamSource, textureIndex: number, id: number, owner: number, list: number): LevelStream {
  const size = src.xSize;
  const pos: Vec3 = [src.x, f(src.y + src.ySize), src.z];
  const baseWidth = f(size * f(0.875));
  return w.link<LevelStream>({
    kind: 'stream',
    type: 0x22,
    list,
    owner,
    dead: false,
    serial: 0,
    pos,
    life: 0x12c,
    flags: 0x34,
    itemCount: 0x23,
    items: Array.from({ length: 0x23 }, () => ({ pos: [0, 0, 0] as Vec3, velocity: 0, width: 0, alpha: 0, tc: 0 })),
    count: 0,
    start: 0,
    end: 0,
    updateKind: 9,
    updateKind2: 9,
    modelPos: [0, 0, 0],
    data: {
      floorY: src.y,
      swayAmpX: f(size * f(0.125)),
      swayAmpZ: f(size * f(0.125)),
      swayPhaseX: 0,
      swayPhaseZ: 0,
      swayRateX: f(0.03000000119),
      swayRateZ: f(0.04000000283),
      spawnPos: [pos[0], pos[2]],
      unk20: 0,
      baseWidth,
      widthAmp: f(size * f(0.0625)),
      widthPhase: 0,
      widthRate: f(0.05500000343),
      width: baseWidth,
      spawnTc: -16384,
      tc: -16384,
      spawnCount: 0,
      id,
      textureIndex: textureIndex & 0xff,
    },
  });
}

/** trail_stopStreamEmitter (US): update kind 2 off (no new particles), EMITTING off, STOPPED on. */
export function stopStreamEmitter(e: LevelStream): void {
  e.updateKind2 = 0;
  e.flags &= ~STREAM_FLAG.EMITTING;
  e.flags |= STREAM_FLAG.STOPPED;
}

/** math_wrapRadians: into [0, 2pi] by steps of 6.2831855. */
function wrapRadians(a: number): number {
  let v = a;
  const tau = f(6.2831855);
  while (tau < v) v = f(v - tau);
  while (v < 0) v = f(v + tau);
  return v;
}

/**
 * effect_updateEffectObj for a stream: no life count (flag 1 is not set); update kind 9 trail_moveStreamParticles, update
 * kind 2 9 trail_spawnStreamParticles (0 once stopped), then shape kind 7 trail_fadeStreamEnds (flag 0x10). Returns true
 * when the stream ends (trail_destroyStreamEmitter: the world then sends STREAM_EVENT_ENDED).
 */
export function updateStream(w: ParticleWorld, e: LevelStream): boolean {
  let dead = false;
  if (e.updateKind !== 0 && !moveStreamParticles(w, e)) dead = true;
  if (e.updateKind2 !== 0 && !dead && !spawnStreamParticles(w, e)) dead = true;
  if (e.flags & STREAM_FLAG.SHAPE && !dead) fadeStreamEnds(e);
  return dead;
}

/** trail_destroyStreamEmitter: STREAM_EVENT_ENDED with the stream's id to the timed effects. */
export function streamEnded(w: ParticleWorld, e: LevelStream): void {
  sendStreamEvent(w, e.data.id, STREAM_EVENT.ENDED);
}

/**
 * trail_moveStreamParticles: 0 once a stopped stream has fewer than 2 particles. Else from the newest particle back to
 * the oldest (dt = gFrameDelta): y += v * dt - 0.1275 * dt^2 and v -= 0.255 * dt; a particle below the floor drops itself and every older
 * one, and the oldest left sits at the floor. modelPos takes the emitter's position.
 */
export function moveStreamParticles(w: ParticleWorld, e: LevelStream): boolean {
  const d = e.data;
  const items = e.items;
  if (e.count < 2 && e.flags & STREAM_FLAG.STOPPED) return false;
  const gravity = f(-0.25500003);
  const halfGravity = f(-0.12750001);
  let i = e.end;
  while (i !== e.start) {
    i--;
    if (i < 0) i = e.itemCount - 1;
    const p = items[i];
    const velocity = p.velocity;
    const dt = w.delta;
    const travel = f(velocity * dt);
    const dtSquared = f(dt * dt);
    p.pos[1] = f(p.pos[1] + f(travel + f(halfGravity * dtSquared)));
    p.velocity = f(velocity + f(gravity * w.delta));
    if (p.pos[1] < d.floorY) {
      while (i !== e.start) {
        e.start++;
        if (e.start === e.itemCount) e.start = 0;
        e.count--;
      }
      items[e.start].pos[1] = d.floorY;
    }
  }
  e.modelPos = [e.pos[0], e.pos[1], e.pos[2]];
  return true;
}

/**
 * trail_spawnStreamParticles: the sway and width phases advance (wrapped to [0, 2pi]), the particles owed grow by 0.273
 * * gFrameDelta, and the texture t by (10220 to 19654) * 0.01 * gFrameDelta, kept below 16384 (one random number a
 * frame). For each
 * whole particle owed, a particle at the top: its x and z, width and t step from the last spawn's towards the new
 * sway point (x + sin(swayPhaseX) * swayAmpX, z + sin(swayPhaseZ) * swayAmpZ), width (baseWidth + sin(widthPhase) *
 * widthAmp) and t, falling at -3.772 and moved by one frame of the fall; a full ring drops its oldest particle.
 */
export function spawnStreamParticles(w: ParticleWorld, e: LevelStream): boolean {
  const d = e.data;
  const dt = w.delta;
  d.swayPhaseX = f(d.swayPhaseX + f(d.swayRateX * dt));
  d.swayPhaseZ = f(d.swayPhaseZ + f(d.swayRateZ * dt));
  d.swayPhaseX = wrapRadians(d.swayPhaseX);
  d.swayPhaseZ = wrapRadians(d.swayPhaseZ);
  d.widthPhase = f(d.widthPhase + f(d.widthRate * dt));
  d.widthPhase = wrapRadians(d.widthPhase);
  d.spawnCount = f(d.spawnCount + f(f(0.2730129957) * dt));
  d.tc = f(d.tc + f(f(f(10220 + f(w.randomFloat() * 9434)) * f(0.01)) * dt));
  while (d.tc >= 16384) d.tc = f(d.tc - 16384);
  if (d.spawnCount > 1) {
    const step = f(1 / d.spawnCount);
    let unk20 = f(d.unk20 + dt);
    const unk20Step = f(-f(unk20 * step));
    const pos: [number, number] = [d.spawnPos[0], d.spawnPos[1]];
    const dx = f(f(e.pos[0] + f(sinf(d.swayPhaseX) * d.swayAmpX)) - d.spawnPos[0]);
    const dz = f(f(e.pos[2] + f(sinf(d.swayPhaseZ) * d.swayAmpZ)) - d.spawnPos[1]);
    const dWidth = f(f(d.baseWidth + f(sinf(d.widthPhase) * d.widthAmp)) - d.width);
    const dTc = f(d.tc - d.spawnTc);
    let width = d.width;
    let tc = d.tc;
    const gravity = f(-0.255000025);
    const halfGravity = f(-0.1275000125);
    const velocity = f(-3.772);
    while (d.spawnCount > 1) {
      const p: StreamParticle = e.items[e.end];
      p.pos = [pos[0], e.pos[1], pos[1]];
      p.velocity = velocity;
      p.width = width;
      p.alpha = 0xff;
      p.tc = tc;
      p.pos[1] = f(p.pos[1] + f(f(velocity * dt) + f(halfGravity * f(dt * dt))));
      p.velocity = f(velocity + f(gravity * dt));
      e.end++;
      if (e.end === e.itemCount) e.end = 0;
      const tail = e.start;
      e.count++;
      if (tail === e.end) {
        e.start = tail + 1;
        if (e.start === e.itemCount) e.start = 0;
        e.count--;
      }
      pos[0] = f(pos[0] + f(dx * step));
      pos[1] = f(pos[1] + f(dz * step));
      width = f(width + f(dWidth * step));
      tc = f(tc + f(dTc * step));
      unk20 = f(unk20 + unk20Step);
      d.spawnCount = f(d.spawnCount - 1);
    }
    d.spawnPos = pos;
    d.width = width;
    d.spawnTc = tc;
    d.unk20 = unk20;
  }
  return true;
}

/**
 * trail_fadeStreamEnds: over the height from the oldest particle to the newest, the alpha ramps from 0 up over the
 * lowest 19.7% and down to 0 over the top 10%; 255 between (u8 conversions of the C).
 */
export function fadeStreamEnds(e: LevelStream): void {
  const items = e.items;
  if (e.count <= 0) return;
  let i = e.end - 1;
  if (i < 0) i = e.itemCount - 1;
  const oldest = items[e.start];
  const height = f(Math.abs(f(items[i].pos[1] - oldest.pos[1])));
  if (height === 0) return;
  const invHeight = f(1 / height);
  const fadeOutScale = f(invHeight * 10);
  i = e.start;
  do {
    const p = items[i];
    const rise = f(p.pos[1] - oldest.pos[1]);
    p.alpha = 0xff;
    if (rise < f(height * f(0.1970000118))) {
      const fadeInScale = f(invHeight * f(5.076141834));
      p.alpha = Math.trunc(f(f(rise * fadeInScale) * 255)) & 0xff;
    } else if (f(height - f(height * f(0.1))) < rise) p.alpha = Math.trunc(f(f(f(height - rise) * fadeOutScale) * 255)) & 0xff;
    i++;
    if (i >= e.itemCount) i = 0;
  } while (i !== e.end);
}
