// Motion trails: the effect objects (types 0x22, 0x4D) whose points leave the spawn point one a frame and fly with the
// trail's velocity and gravity, drawn as a ribbon. The splashes of the liquids are motion trails.
// docs/formats/runtime.md, "Particles".
//
// src: src/game/Effects/EffectObj/effectobj.c (effect_newEffectObj, effect_updateEffectObj)
// src: src/game/Effects/Trail/MotionTrail/motiontrail.c (trail_createMotionTrail, trail_updateMotionTrail,
//      trail_moveAndAppendPoint, trail_movePoints, trail_movePointsGroundTest, trail_dropNewestPoint)

import type { MotionTrail, SplashBurst, TrailMotion, TrailRender, Vec3 } from './objects.ts';
import { newFloorHit, probeFloor, type FloorHit } from './collision.ts';
import type { ParticleWorld } from './world.ts';

const f = Math.fround;

/** EffectTemplate: what effect_newEffectObj copies into the object. */
export interface EffectTemplate {
  itemCount: number;
  pos: Vec3;
  /** s16. */
  life: number;
  /** 1: the life counts down; 0x40: type 0x4D (draw group 1) in place of 0x22. */
  flags: number;
  material: number;
}

/** gMotionTrailStateProcs indices. */
export const TRAIL_STATE = { MOVE_AND_APPEND: 1, MOVE: 2, MOVE_GROUND_TEST: 3, DROP_NEWEST: 4 } as const;

/**
 * trail_createMotionTrail on effect_newEffectObj (update kind 1, draw kind 1): a trail of `spawn.itemCount` point slots
 * with the motion, the state and handler indices and the render settings. `hit` is the ground it starts with
 * (CollisionHit copy), or none (flags 0).
 */
export function createMotionTrail(
  w: ParticleWorld,
  spawn: EffectTemplate,
  motion: TrailMotion,
  state: number,
  updateFn: number,
  hitFn: number,
  hitKind3Fn: number,
  maxLights: number,
  lightMask: number,
  render: TrailRender,
  hit: FloorHit | null,
  burst: SplashBurst | null,
  owner: number,
  list: number,
): MotionTrail {
  return w.link<MotionTrail>({
    kind: 'trail',
    type: spawn.flags & 0x40 ? 0x4d : 0x22,
    list,
    owner,
    dead: false,
    serial: 0,
    tmpl: { pos: [spawn.pos[0], spawn.pos[1], spawn.pos[2]], itemCount: spawn.itemCount, life: spawn.life, flags: spawn.flags, material: spawn.material },
    items: Array.from({ length: spawn.itemCount }, () => ({ pos: [0, 0, 0] as Vec3, velocityY: 0, phase: 0 })),
    count: 0,
    start: 0,
    end: 0,
    motion: { ...motion, velocity: [motion.velocity[0], motion.velocity[1], motion.velocity[2]] },
    state,
    updateFn,
    hitFn,
    hitKind3Fn,
    render: { ...render },
    collision: hit ? { ...hit, tri: hit.tri && hit.tri.slice() } : newFloorHit(),
    maxLights,
    lightMask,
    modelPos: [0, 0, 0],
    burst: burst && { ...burst },
  });
}

/**
 * effect_updateEffectObj for a motion trail: the life counts down by gFrameTicks (flag 1) and below 0 the trail goes;
 * else trail_updateMotionTrail runs. (Update kind 2 is 0 and shape kind -1 for the trails the playback makes.) Returns
 * true when the trail is destroyed.
 */
export function updateEffectObj(w: ParticleWorld, t: MotionTrail): boolean {
  let dead = false;
  if (t.tmpl.flags & 1) {
    t.tmpl.life = (t.tmpl.life - w.ticks) << 16 >> 16;
    if (t.tmpl.life < 0) dead = true;
  }
  if (!dead && !updateMotionTrail(w, t)) dead = true;
  return dead;
}

/**
 * trail_updateMotionTrail: the state handler, then the update handler (none are ported: counted), then the fade of the
 * alpha (flag 0x40: life times fadeRate once the life is below fadeStart). modelPos becomes the oldest point. False
 * when the trail ends.
 */
export function updateMotionTrail(w: ParticleWorld, t: MotionTrail): boolean {
  let done = false;
  if (t.state !== 0 && !stateProc(w, t)) done = true;
  if (t.updateFn !== 0 && !done) w.notPorted(`gMotionTrailUpdateProcs[${t.updateFn}]`);
  if (t.motion.flags & 0x40 && !done) {
    const life = t.tmpl.life;
    if (life < t.motion.fadeStart) {
      const fade = life * t.motion.fadeRate;
      if (fade < t.motion.alpha) t.motion.alpha = fade & 0xff;
    }
  }
  const p = t.count > 0 ? t.items[t.start].pos : null;
  t.modelPos = p ? [p[0], p[1], p[2]] : [0, 0, 0];
  return !done;
}

function stateProc(w: ParticleWorld, t: MotionTrail): boolean {
  switch (t.state) {
    case TRAIL_STATE.MOVE_AND_APPEND:
      return moveAndAppendPoint(w, t);
    case TRAIL_STATE.MOVE:
      return movePoints(w, t);
    case TRAIL_STATE.MOVE_GROUND_TEST:
      return movePointsGroundTest(w, t);
    case TRAIL_STATE.DROP_NEWEST:
      return dropNewestPoint(t);
    default:
      w.notPorted(`gMotionTrailStateProcs[${t.state}]`);
      return true;
  }
}

/** One point's step: velocityY -= gravity * gFrameDelta, then the position moves by (velocity.x, velocityY, velocity.z) * gFrameDelta. */
function movePoint(w: ParticleWorld, t: MotionTrail, i: number) {
  const p = t.items[i];
  const m = t.motion;
  p.velocityY = f(p.velocityY - f(m.gravity * w.delta));
  p.pos[0] = f(p.pos[0] + f(m.velocity[0] * w.delta));
  p.pos[1] = f(p.pos[1] + f(p.velocityY * w.delta));
  p.pos[2] = f(p.pos[2] + f(m.velocity[2] * w.delta));
}

/** The phases of the points from the oldest: 0 up by 0x1000 / count, or (flag 0x20) 0x1000 down. */
function spacePhases(t: MotionTrail, step: number) {
  const down = (t.motion.flags & 0x20) !== 0;
  let phase = down ? 0x1000 : 0;
  for (let i = t.start; i !== t.end; i = i + 1 === t.tmpl.itemCount ? 0 : i + 1) {
    t.items[i].phase = phase;
    phase = (down ? phase - step : phase + step) & 0xffff;
  }
}

/**
 * trail_moveAndAppendPoint: every point moves (oldest first); while the ring has room (count < itemCount - 1) a new
 * point starts at the spawn position with velocity.y, and the phases are spaced again. When it is full the trail goes to
 * state 3 (flags & 0x17: it tests the ground) or 2.
 */
export function moveAndAppendPoint(w: ParticleWorld, t: MotionTrail): boolean {
  for (let i = t.start; i !== t.end; i = i + 1 === t.tmpl.itemCount ? 0 : i + 1) movePoint(w, t, i);
  const count = t.count;
  if (count < t.tmpl.itemCount - 1) {
    // u16 0x1000 / count; with count 0 the C leaves it unset, and the single point's phase does not use it.
    const step = count !== 0 ? Math.trunc(0x1000 / count) & 0xffff : 0;
    t.count = count + 1;
    const p = t.items[t.end];
    p.pos = [t.tmpl.pos[0], t.tmpl.pos[1], t.tmpl.pos[2]];
    p.velocityY = t.motion.velocity[1];
    t.end++;
    if (t.end === t.tmpl.itemCount) t.end = 0;
    spacePhases(t, step);
  } else if (t.motion.flags & 0x17) t.state = TRAIL_STATE.MOVE_GROUND_TEST;
  else t.state = TRAIL_STATE.MOVE;
  return true;
}

/** trail_movePoints: every point moves, newest first. */
export function movePoints(w: ParticleWorld, t: MotionTrail): boolean {
  let i = t.end;
  do {
    i--;
    if (i < 0) i = t.tmpl.itemCount - 1;
    movePoint(w, t, i);
  } while (i !== t.start);
  return true;
}

/**
 * trail_movePointsGroundTest: trail_movePoints, then when the oldest point fell, a floor probe
 * (collision_probeFloorSurfABSet0Cached) from its new x and z at its old height down to its new height. On a hit the
 * hit handler runs (hitKind3Fn for a hit of collision set 3, hitFn otherwise) with the old position and the floor; a
 * handler that returns false ends the trail.
 */
export function movePointsGroundTest(w: ParticleWorld, t: MotionTrail): boolean {
  const oldest = t.items[t.start].pos;
  const old: Vec3 = [oldest[0], oldest[1], oldest[2]];
  movePoints(w, t);
  if (!(t.motion.flags & 0x17)) return true;
  const now = t.items[t.start].pos;
  if (!(now[1] < old[1])) return true;
  if (!probeFloor(w.host, [now[0], old[1], now[2]], now[1], t.collision)) return true;
  const fn = t.collision.source === 3 ? t.hitKind3Fn : t.hitFn;
  if (fn === 0) return true;
  return w.trailHit(t, t.collision.source === 3, fn, old, t.collision.height);
}

/** trail_dropNewestPoint: with 3 points or more the newest goes and the phases are spaced again; else the trail ends. */
export function dropNewestPoint(t: MotionTrail): boolean {
  if (t.count < 3) return false;
  t.count--;
  const step = Math.trunc(0x1000 / t.count) & 0xffff;
  t.end--;
  if (t.end < 0) t.end = t.tmpl.itemCount - 1;
  spacePhases(t, step);
  return true;
}
