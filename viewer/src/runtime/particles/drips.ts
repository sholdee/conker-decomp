// The drip emitters (command 0x65 sub-command 9, particle_newDripEmitter): drops that hang on the bones of an actor,
// wobble, and after a while fall, to splash on the floor. docs/formats/runtime.md, "Particles".
//
// src: src/game/Particle/Drips/drips.c (particle_newDripEmitter, particle_destroyDripEmitter, particle_updateDripEmitter,
//      particle_wobbleDrip, particle_buildDripQuad, particle_releaseDrips, particle_fallDrip, particle_fadeDrip,
//      particle_retryDripEmitter, particle_onDripEmitterMsg, particle_onDripRetryMsg, particle_sendDripMsg)
// src: src/game/Particle/DripData/dripdata.c (gDropKinds, gDripEmitterKinds and their bone points)
// src: src/game/Particle/Steam/steam.c (particle_getContextEffectKind); src/game/Level/EffectKind/effectkind.c
//      (level_getEffectKind)
// src: src/game/Particle/QuadParticle/quadparticle.c (particle_newQuadParticleWhite, particle_setQuadParticleFuncs)

import type { DripEmitter, DripLink, DripMotion, QuadParticle, TimedEffect, Vec3 } from './objects.ts';
import { DRIP_EMITTER_KINDS, DROP_KINDS, KIND_FLAG_B, KIND_SPRITE_TEXTURES } from '../../gen/particles.ts';
import { newFloorHit, probeFloor } from './collision.ts';
import { inWorldBounds, transformOffset } from './dust.ts';
import { newQuadParticle } from './quad.ts';
import { spawnKindEmitter } from './steam.ts';
import { spawnSquash } from './splash.ts';
import { cosf, sinf } from '../gamemath.ts';
import type { ParticleWorld } from './world.ts';

const f = Math.fround;
const s16 = (x: number) => (x << 16) >> 16;

/** DRIP_SLOT_COUNT. */
const SLOTS = 60;
/** The quad particle handlers of a drop (gQuadParticleUpdate1Funcs, gQuadParticleUpdate2Funcs, gQuadParticleVertexFuncs). */
export const DRIP = { WOBBLE: 12, FALL: 13, FADE: 18, VERTEX: 13 } as const;
/** gTimedEffectTickFuncs[13]: particle_retryDripEmitter; its callback set 8. */
export const DRIP_RETRY_TICK = 13;
const DRIP_RETRY_SET = 8;

/**
 * level_getEffectKind: 2 (poop) in W1 Bull Paddock, W1 Poo Cabin and W1 U-Bend, 6 in W2 Tank Tunnel, else 5.
 * particle_getContextEffectKind gives 10 (prune juice) in W1 Bull Paddock while player 0 is in zone 0x1C: the playback
 * does not know the player's zones and takes the level's kind.
 */
export function levelEffectKind(level: number): number {
  if (level === 0 || level === 44 || level === 55) return 2;
  if (level === 40) return 6;
  return 5;
}

/**
 * particle_newDripEmitter (US): particle_sendDripMsg(MSG_0E) first, which destroys the drip emitters and retry tasks of the
 * same actor (a destroyed emitter lets its drops fall), then an object of type 0x20 with the link, no drops and the
 * effect kind of the context.
 */
export function newDripEmitter(w: ParticleWorld, link: DripLink, effectKind: number, owner: number, list: number): DripEmitter {
  sendDripRemove(w, link.actorId);
  return w.link<DripEmitter>({
    kind: 'drip',
    type: 0x20,
    list,
    owner,
    dead: false,
    serial: 0,
    link: { ...link },
    spawnAccum: 0,
    dropCount: 0,
    slots: Array.from({ length: SLOTS }, () => ({ drop: null, timer: 0 })),
    effectKind,
  });
}

/** particle_sendDripMsg(MSG_0E): the timed effects (types 0x23, 0x5F), then the objects of type 0x20, list 0 then 1. */
function sendDripRemove(w: ParticleWorld, actorId: number): void {
  for (const type of [0x23, 0x5f])
    for (let list = 0; list < 2; list++)
      for (const o of w.lists[list][type].slice())
        if (!o.dead && o.kind === 'timed' && o.callbackSet === DRIP_RETRY_SET && (o.data as DripLink).actorId === actorId) w.destroy(o);
  for (let list = 0; list < 2; list++)
    for (const o of w.lists[list][0x20].slice()) if (!o.dead && o.kind === 'drip' && o.link.actorId === actorId) destroyDripEmitter(w, o);
}

/** particle_destroyDripEmitter: the drops it holds fall (particle_releaseDrips), then the object goes. */
export function destroyDripEmitter(w: ParticleWorld, e: DripEmitter): void {
  releaseDrips(w, e);
  w.destroy(e);
}

/** The drop's falling handlers (13, 18, expire 0, vertex 13), a lifetime of the drop kind and flag 1 (it counts down). */
function letGo(w: ParticleWorld, q: QuadParticle): void {
  const k = DROP_KINDS[q.drip!.dropKind];
  q.updateFn1 = DRIP.FALL;
  q.updateFn2 = DRIP.FADE;
  q.expireFn = 0;
  q.vertexFn = DRIP.VERTEX;
  q.def.lifetime = s16((w.random() % (k.lifeRange + 1)) + k.lifeMin);
  q.def.flags |= 1;
}

/** particle_releaseDrips: every drop still held falls straight down (velocity 0); the slots are cleared. */
export function releaseDrips(w: ParticleWorld, e: DripEmitter): void {
  e.spawnAccum = 0;
  e.dropCount = 0;
  for (const s of e.slots)
    if (s.drop) {
      s.drop.drip!.vel = [0, 0, 0];
      letGo(w, s.drop);
    }
  for (const s of e.slots) {
    s.drop = null;
    s.timer = 0;
  }
}

/**
 * particle_updateDripEmitter (type 0x20). The link's timer counts down by gFrameTicks (flag 1); below 0, or with the
 * actor gone, the emitter is destroyed. With the actor's bone matrices: each held drop moves to its bone point (rot keeps
 * where it was) and its hold timer counts down; below 0 it falls with the sideways speed it had (rot to pos over
 * gFrameDelta, y 0). The free mounts make a ring (the last free one first); with any free, the accumulator takes
 * rate * gFrameDelta and above 1 spawns drops at random free mounts until it is below 1, none is free or maxDrops hang.
 * Without matrices the emitter becomes a retry task (tick 13) that keeps its link.
 */
export function updateDripEmitter(w: ParticleWorld, e: DripEmitter): void {
  let done = false;
  if (e.link.flags & 1) {
    e.link.timer = s16(e.link.timer - w.ticks);
    if (e.link.timer < 0) done = true;
  }
  const bones = done ? undefined : w.host.actorBones(e.link.actorId);
  if (!done && bones === undefined) done = true;
  if (!done && bones) {
    const kind = DRIP_EMITTER_KINDS[e.link.kind];
    let head = -1;
    let tail = -1;
    const next = new Array<number>(SLOTS).fill(-1);
    let freeCount = 0;
    for (let i = 0; i < kind.numMounts; i++) {
      const slot = e.slots[i];
      let isFree: boolean;
      if (slot.drop) {
        const d = slot.drop.def;
        d.rot = [d.pos[0], d.pos[1], d.pos[2]];
        const m = kind.mounts[i];
        d.pos = transformOffset([m[0], m[1], m[2]], bones, m[3] * 16);
        slot.timer = (slot.timer - w.ticks) | 0;
        if (slot.timer < 0) {
          const fall = slot.drop.drip!;
          const inv = f(1 / w.delta);
          fall.vel = [f(f(d.pos[0] - d.rot![0]) * inv), 0, f(f(d.pos[2] - d.rot![2]) * inv)];
          letGo(w, slot.drop);
          slot.drop = null;
          e.dropCount--;
          isFree = true;
        } else isFree = false;
      } else isFree = true;
      if (isFree) {
        freeCount++;
        if (tail < 0) tail = i;
        next[i] = head;
        head = i;
      }
    }
    if (freeCount !== 0) {
      e.spawnAccum = f(e.spawnAccum + f(f(kind.rate) * w.delta));
      if (e.spawnAccum > 1) {
        const drop = DROP_KINDS[kind.dropKind];
        next[tail] = head;
        do {
          let skip = w.random() % freeCount;
          while (skip--) {
            tail = head;
            head = next[head];
          }
          const index = head;
          const alpha = ((w.random() % 101) + 100) & 0xff;
          const phaseSpeed: [number, number] = [(w.random() % 5) + 4, 0];
          phaseSpeed[1] = (w.random() % 5) + 4;
          const m = kind.mounts[index];
          const pos = transformOffset([m[0], m[1], m[2]], bones, m[3] * 16);
          // The actor's waterHeight: the stage has none (-10000, no water), so every drop is made.
          const waterHeight = -10000;
          if (waterHeight < f(f(pos[1] - drop.baseHeight) - drop.wobbleHeight)) {
            // the random flip bit is always 0 (% 1), but the number is still drawn
            const flip = (w.random() % 1 ? 1 : 0) | (KIND_FLAG_B[e.effectKind] ? 0 : 2);
            const motion: DripMotion = {
              vel: [0, 0, 0],
              gravity: -1,
              drag: f(0.2),
              fadeStart: 15,
              fadeRate: 17,
              trail: 0,
              stretch: f(0.2),
              dropKind: kind.dropKind,
              phase: [0, 0],
              phaseSpeed,
              baseSize: [drop.baseWidth, drop.baseHeight],
              wobble: [drop.wobbleWidth, drop.wobbleHeight],
              // collision_initHitFromObject copies the actor's floor triangle: the stage has none, the first probe searches.
              ground: newFloorHit(),
              kind: e.effectKind,
            };
            const q = newQuadParticle(
              w,
              {
                texture: KIND_SPRITE_TEXTURES[e.effectKind] ?? 0,
                renderModes: 0x1001,
                lifetime: 300,
                frame: 0,
                frameSpeed: 0,
                rgba: [0, 0, 0, 0xff],
                width: 0,
                height: 0,
                pos,
                rot: [pos[0], pos[1], pos[2]],
                scale: [1, 1, 1],
                flags: 0,
                alpha,
                colorLevel: 0xff,
                // left unset by the C (no flag reads them)
                primMode: 0,
                envMode: 0,
                viewportMask: 0,
                material: 0,
                fadeStart: 0,
                fadeRate: 0,
              },
              DRIP.WOBBLE,
              0,
              0,
              DRIP.VERTEX,
              flip,
              0,
              0,
              null,
              0xff,
              0,
            );
            q.drip = motion;
            e.slots[index].drop = q;
            e.slots[index].timer = (w.random() % (kind.holdRange + 1)) + kind.holdMin;
            freeCount--;
            head = next[head];
            next[tail] = head;
            e.dropCount++;
          }
          e.spawnAccum = f(e.spawnAccum - 1);
        } while (e.spawnAccum > 1 && freeCount !== 0 && e.dropCount < kind.maxDrops);
      }
    }
  } else if (!done) {
    done = true;
    const hasTimer = e.link.flags & 1 ? 1 : 0;
    const timer = hasTimer ? e.link.timer : 300;
    w.newTimedEffect(timer, DRIP_RETRY_TICK, hasTimer, DRIP_RETRY_SET, { ...e.link }, 0xff, 0);
  }
  if (done) destroyDripEmitter(w, e);
}

/** particle_retryDripEmitter (tick 13): the actor gone ends the task; once it has bone matrices the emitter is made again
 *  (with the task's timer when it counts down, else 300) in the task's list. */
export function retryDripEmitter(w: ParticleWorld, t: TimedEffect): void {
  const link = t.data as DripLink;
  const bones = w.host.actorBones(link.actorId);
  let done = bones === undefined;
  if (!done && bones) {
    if (t.flags & 1) {
      link.timer = t.state;
      link.flags |= 1;
    } else link.timer = 300;
    done = true;
    newDripEmitter(w, link, levelKindOf(w), t.owner, t.list);
  }
  if (done) w.destroy(t);
}

const levelKindOf = (w: ParticleWorld) => levelEffectKind(w.level ?? -1);

/** particle_wobbleDrip (quad update 1 function 12): the size eases halfway to base + wobble * cos(phase - 0x40). */
export function wobbleDrip(w: ParticleWorld, q: QuadParticle): boolean {
  const m = q.drip!;
  m.phase[0] = (m.phase[0] + m.phaseSpeed[0] * w.ticks) & 0xff;
  m.phase[1] = (m.phase[1] + m.phaseSpeed[1] * w.ticks) & 0xff;
  const widthWave = w.cosBin(m.phase[0] - 0x40);
  const heightWave = w.cosBin(m.phase[1] - 0x40);
  const d = q.def;
  d.width = f(d.width + f(f(f(m.baseSize[0] + f(m.wobble[0] * widthWave)) - d.width) * 0.5));
  d.height = f(d.height + f(f(f(m.baseSize[1] + f(m.wobble[1] * heightWave)) - d.height) * 0.5));
  return true;
}

/**
 * particle_fallDrip (quad update 1 function 13): x and z velocities times drag * gFrameDelta (the move takes the mean of
 * the old and new), y falls with gravity -1; rot follows pos (trail 0). It probes the floor from its old height minus
 * its height down to its new; on a hit it dies there and leaves, by a random bit, a mark of its kind
 * (particle_spawnKindEmitter: half size width * height * 0.15, 80 to 120 ticks, render mode 2, lit) or a squash
 * (width * height * 0.05, lit). On collision set 3 it would make a kind mark (particle_spawnKindMark): the playback has
 * no set 3. Outside the world bounds it dies.
 */
export function fallDrip(w: ParticleWorld, q: QuadParticle): boolean {
  const d = q.def;
  const m = q.drip!;
  const dt = w.delta;
  const oldY = d.pos[1];
  const oldVx = m.vel[0];
  const oldVz = m.vel[2];
  m.vel[0] = f(m.vel[0] * f(m.drag * dt));
  m.vel[2] = f(m.vel[2] * f(m.drag * dt));
  const dx = f(f(f(m.vel[0] + oldVx) * 0.5) * dt);
  const dy = f(f(m.vel[1] * dt) + f(f(f(m.gravity * dt) * dt) * 0.5));
  const dz = f(f(f(m.vel[2] + oldVz) * 0.5) * dt);
  m.vel[1] = f(m.vel[1] + f(m.gravity * dt));
  const rot = d.rot!;
  d.pos = [f(d.pos[0] + dx), f(d.pos[1] + dy), f(d.pos[2] + dz)];
  rot[0] = f(rot[0] + dx);
  rot[1] = f(rot[1] + dy);
  rot[2] = f(rot[2] + dz);
  for (let i = 0; i < 3; i++) rot[i] = f(d.pos[i] + f(f(rot[i] - d.pos[i]) * m.trail));
  const probe: Vec3 = [d.pos[0], f(oldY - d.height), d.pos[2]];
  if (!inWorldBounds(probe)) return false;
  if (probeFloor(w.host, probe, f(d.pos[1] - d.height), m.ground)) {
    probe[1] = m.ground.height;
    const area = f(d.width * d.height);
    if (w.random() & 1) spawnKindEmitter(w, m.kind, f(area * f(0.150000006)), d.alpha, m.ground.tri, probe, (w.random() % 41) + 80, 1, 1, q.owner, q.list);
    else spawnSquash(w, m.kind, f(area * f(0.05000000075)), d.alpha, probe, 1, q.owner, q.list);
    return false;
  }
  return true;
}

/** particle_fadeDrip (quad update 2 function 18): below fadeStart ticks the alpha falls to lifetime * fadeRate. */
export function fadeDrip(q: QuadParticle): boolean {
  const m = q.drip!;
  const lifetime = q.def.lifetime;
  if (lifetime < m.fadeStart) {
    const alpha = lifetime * m.fadeRate;
    if (alpha < q.def.alpha) q.def.alpha = alpha & 0xff;
  }
  return true;
}

/**
 * particle_buildDripQuad (vertex function 13): a quad hanging down from pos, width 2 * size.width and height size.height,
 * across the view (gCameraAngleCosines, gCameraAngleSines: cos and sin), tilted by sqrt(sideways speed on the screen) *
 * stretch (at most pi / 2) against the motion from rot to pos over gFrameDelta. The four s16 positions, vertex 0 to 3.
 */
export function dripQuad(q: QuadParticle, sinV: number, cosV: number, delta: number): number[] {
  const d = q.def;
  const rot = d.rot ?? d.pos;
  let sign = -1;
  let speed = f(f(f(cosV * f(rot[0] - d.pos[0])) - f(sinV * f(rot[2] - d.pos[2]))) * f(1 / delta));
  if (speed < 0) {
    sign = 1;
    speed = -speed;
  }
  let angle = f(f(Math.sqrt(speed)) * q.drip!.stretch);
  if (angle > f(1.570796371)) angle = f(1.570796371);
  angle = f(angle * sign);
  const sinA = sinf(angle);
  const cosA = cosf(angle);
  const hwc = f(d.width * cosA);
  const hws = f(d.width * sinA);
  const hc = f(d.height * cosA);
  const hs = f(d.height * sinA);
  const [x, y, z] = d.pos;
  const v = (a: number, py: number) => [s16(Math.trunc(f(f(cosV * a) + x))), s16(Math.trunc(py)), s16(Math.trunc(f(z - f(sinV * a))))];
  return [
    ...v(f(-hwc), f(y + hws)),
    ...v(hwc, f(y - hws)),
    ...v(f(hwc - hs), f(f(y - hws) - hc)),
    ...v(f(-f(hwc + hs)), f(f(y + hws) - hc)),
  ];
}

/**
 * The cutscene command 0x65 sub-command 9 on an object track: an DripLink with the span as its timer (flag 1), kind 1
 * for the money bag and the brown sack, 3 for Conker in the matrix outfit, else 0; owner sceneTag, list 1.
 */
export function cutsceneDripEmitter(w: ParticleWorld, actorId: number, characterTypeName: string | undefined, duration: number, owner: number): DripEmitter {
  const kind = characterTypeName === 'MODEL_MONEY_BAG' || characterTypeName === 'MODEL_BROWN_SACK' ? 1 : characterTypeName === 'MODEL_CONKER_MATRIX_OUTFIT' ? 3 : 0;
  return newDripEmitter(w, { actorId, timer: s16(duration), flags: 1, kind }, levelKindOf(w), owner, 1);
}
