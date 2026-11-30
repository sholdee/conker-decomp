// The point lights at run time: the effects that change a light every frame (the light callbacks of the zone
// lights, the swaying lab lights), and light_pickLights, which gives each draw the lights nearest to it.
// docs/formats/runtime.md, "Lights".
//
// src: src/game/Lighting/PointLight/pointlight.c:light_pickLights, light_fillGfxLight
// src: src/game/Lighting/LevelLights/levellights.c:light_applyZone, light_runCallback (gLightCallbacks)
// src: src/game/Effects/Light/light.c (the creators and the updates of gLightEffectUpdates)
// src: src/game/Level/LevelSetupLab/levelsetuplab.c:level_setupLab, src/game/Effects/SwayObject/swayobject.c
// The lights that follow a world object, a lamp or the disco ball: runtime/lightattach.ts.
//
// The effects draw from the game's random generator (math_random, math_randomFloat). The viewer runs its own
// copy from the initial gRandomState, so a light that jitters or flickers does it as the game does, but not at
// the same moments as in a given game session.

import { LAB_LIGHTS, LIGHT_CALLBACKS, LIGHT_TABLES, type LightCallbackDef } from '../gen/lighttables.ts';
import { createAttachFx, discoRotation, initialObject, randomFloat, stepAttachFx, stepObject, toS16, toU8, wrapRadians, type AttachFx, type ObjectRecord, type Vec3 } from './lightattach.ts';
import type { LevelLightSetup, LevelPointLight, Rgb } from './lights.ts';
import type { GameRandom } from './random.ts';

export type { Vec3 } from './lightattach.ts';
export { randomFloat } from './lightattach.ts';

const f = Math.fround;

// ---- the effects -------------------------------------------------------------------------------------------------

/** The payload of one light effect (LightEffectData) that the viewer runs. */
export type LightFx =
  | { kind: 'pulse'; base: number; amplitude: number; phase: number; speed: number }
  | { kind: 'jitter'; mid: number; low: number; high: number; target: number; timer: number; interval: number; smoothing: number; level: number }
  | { kind: 'flicker'; level: number; rate: number; delay: number; peak: number; count: number; sound: boolean }
  | { kind: 'cycle'; high: number; low: number; range: number; time: number; riseStart: number; riseEnd: number; fallStart: number; period: number; invRamp: number }
  | { kind: 'lightning'; level: number; decay: number; waitTimer: number; flashes: number; flashTimer: number; waitMin: number; waitRange: number; flashGapMin: number; flashGapRange: number; flashMin: number; flashesMin: number; flashesRange: number; flashRange: number }
  | { kind: 'flash'; level: number }
  /** light_updateColourAnimFollow: radius = base + scale * the blend of its colour animation (type 0 static, 1 a sine). */
  | { kind: 'follow'; base: number; scale: number; animType: number; animRate: number; blend: number; phase: number }
  /** level_setupLab: the light hangs under a swaying model (effect_updateSway on the model, effect_placeSwayLight on the light). */
  | { kind: 'sway'; pivot: Vec3; phaseX: number; phaseZ: number; amplitudeX: number; amplitudeZ: number; speedX: number; speedZ: number; rotX: number; rotZ: number }
  /** A light that follows a world object, a lamp or the disco ball (runtime/lightattach.ts). */
  | AttachFx;

/** What the viewer does with a light's callback or effect. */
export interface LightFxInfo {
  /** The callback (or setup routine) and the creator it calls. */
  fn: string;
  /** 'ported': the viewer runs it; 'static': the effect has no update (an event turns it on later); 'not ported': see `note`. */
  status: 'ported' | 'static' | 'not ported';
  note: string;
}

const T = LIGHT_TABLES;

/** light_createPulse and its fixed-parameter twins (func_1516127C, func_15161494, func_15161540). */
function newPulse(base: number, amplitude: number, phase: number | 'random', speed: number, rng: GameRandom): LightFx {
  return { kind: 'pulse', base: f(base), amplitude: f(amplitude), phase: phase === 'random' ? f(randomFloat(rng) * f(6.283185482)) : f(phase), speed: f(speed) };
}

/**
 * Creates the effect light callback `id` attaches to a zone light (light_runCallback), drawing what its creator
 * draws from the random generator. Returns null and a note for the callbacks the viewer does not run.
 */
export function createCallbackFx(id: number, rng: GameRandom): { fx: LightFx | null; info: LightFxInfo } {
  const def: LightCallbackDef | null | undefined = id > 0 && id < 89 ? LIGHT_CALLBACKS[id] : undefined;
  if (!def) return { fx: null, info: { fn: `callback ${id}`, status: 'static', note: 'no callback (light_runCallback takes 1 to 88)' } };
  const fn = `${def.fn} (${def.call})`;
  const ported = (fx: LightFx, note: string) => ({ fx, info: { fn, status: 'ported' as const, note } });
  switch (def.effect) {
    case 'pulse': {
      // src: light.c:light_createPulse (kind indexes gLightPulseBases/Amplitudes/Speeds, random phase), light_applyPulse
      if ('pulse' in def) return ported(newPulse(def.pulse.base, def.pulse.amplitude, def.pulse.phase, def.pulse.speed, rng), 'radius = base + amplitude * sin(phase)');
      const k = def.kind;
      if (k >= 14) break;
      return ported(newPulse(T.gLightPulseBases[k], T.gLightPulseAmplitudes[k], 'random', T.gLightPulseSpeeds[k], rng), `pulse ${k}: radius = ${T.gLightPulseBases[k]} + ${T.gLightPulseAmplitudes[k]} * sin(phase)`);
    }
    case 'jitter': {
      // src: light.c:light_createJitter (kind indexes gLightJitterMids/Lows/Highs), light_applyJitter
      const j = 'jitter' in def ? def.jitter : def.kind < 24 ? { mid: T.gLightJitterMids[def.kind], low: T.gLightJitterLows[def.kind], high: T.gLightJitterHighs[def.kind] } : undefined;
      if (!j) break;
      return ported(
        { kind: 'jitter', mid: f(j.mid), low: f(j.low), high: f(j.high), target: 1, timer: 0, interval: 10, smoothing: f(0.2488999963), level: 127 },
        `jitter: radius eases from 127 towards random targets between ${j.low} and ${j.mid} (one in four between ${j.mid} and ${j.high})`,
      );
    }
    case 'flicker': {
      // src: light.c:light_createFlicker (kind indexes gLightFlickerPeaks), light_updateFlicker
      if (def.kind >= 9) break;
      const peak = f(T.gLightFlickerPeaks[def.kind]);
      return ported({ kind: 'flicker', level: peak, rate: 0, delay: 0, peak, count: 0, sound: def.call === 'light_createFlicker' && def.fn.includes('Sound') }, `flicker: radius ${peak}, now and then 1 to 5 drops to 0 that ramp back`);
    }
    case 'cycle': {
      // src: light.c:light_createCycle, light_updateCycle (the state callbacks flag a world object: not run)
      const k = def.kind;
      if (k >= 5) break;
      const low = T.gLightCycleLowTimes[k];
      const ramp = T.gLightCycleRampTimes[k];
      const high = T.gLightCycleHighTimes[k];
      return ported(
        { kind: 'cycle', high: T.gLightCycleHighs[k], low: T.gLightCycleLows[k], range: T.gLightCycleHighs[k] - T.gLightCycleLows[k], time: T.gLightCycleStartTimes[k], riseStart: low, riseEnd: low + ramp, fallStart: low + ramp + high, period: low + ramp + high + ramp, invRamp: f(1 / ramp) },
        `cycle ${k}: radius ${T.gLightCycleLows[k]} to ${T.gLightCycleHighs[k]} and back (its callbacks flag a world object; not run)`,
      );
    }
    case 'lightning': {
      // src: light.c:light_createLightning, light_updateLightning
      const k = def.kind;
      if (k >= 3) break;
      return ported(
        {
          kind: 'lightning', level: 0, decay: f(T.gLightningDecays[k]), waitTimer: 0, flashes: 0, flashTimer: 0, waitMin: T.gLightningWaitMins[k], waitRange: T.gLightningWaitRanges[k],
          flashGapMin: T.gLightningFlashGapMins[k], flashGapRange: T.gLightningFlashGapRanges[k], flashMin: T.gLightningFlashMins[k], flashesMin: T.gLightningFlashesMins[k], flashesRange: T.gLightningFlashesRanges[k], flashRange: T.gLightningFlashRanges[k],
        },
        'lightning: dark, with bursts of flashes (the thunder is not played)',
      );
    }
    case 'flash':
      // src: light.c:light_createFlash, light_updateFlash: the level starts at 0 and only event 0x33 relights it
      return ported({ kind: 'flash', level: 0 }, 'flash: radius 0 until an event relights it (events are not sent)');
    case 'follow': {
      // src: levellights.c (func_15009BD0 and the like: LightFollow with effect_newColorAnim), light.c:light_updateColourAnimFollow,
      //      src/game/Effects/ColorAnim/coloranim.c (a new slot starts with blend 0 and phase 0)
      const w = def.follow;
      if (w.animType !== 0 && w.animType !== 1) break;
      return ported(
        { kind: 'follow', base: f(w.base), scale: f(w.scale), animType: w.animType, animRate: f(w.animRate), blend: 0, phase: 0 },
        w.animType === 0
          ? `radius ${w.base} + ${w.scale} * a static colour animation whose blend starts at 0 (effect_setColorAnimBlend is not run)`
          : `radius ${w.base} + ${w.scale} * (sin + 1) / 2 of a colour animation (rate ${w.animRate})`,
      );
    }
    case 'colourCycle':
    case 'effect':
      if (def.update === -1) return { fx: null, info: { fn, status: 'static', note: 'the effect has no update until an event starts it (events are not sent)' } };
      return { fx: null, info: { fn, status: 'not ported', note: def.update === 23 ? 'the light swings with a world object (light_updateSwing; needs the level\'s objects)' : `update ${def.update}` } };
    case 'other':
      break;
  }
  // (with the level's objects, runtime/lights.ts:levelLightSetup gives these lights an `attach` that pointlights.ts runs)
  const notes: Record<string, string> = {
    light_createMounted: 'the light hangs under world object 249 (light_updateMounted; needs the level\'s objects)',
    light_spawnLampParticle: 'the light follows a lamp particle (needs the level)',
    light_spawnSwingingLamps: 'the light follows swinging lamp models (needs the level)',
    light_createSizedEffect: 'the radius follows a colour animation (light_updateColourAnimFollow)',
  };
  return { fx: null, info: { fn, status: 'not ported', note: notes[def.call] ?? 'not ported' } };
}

/** One light effect update (light_updateEffect calls gLightEffectUpdates[update] once a game frame). */
function stepFx(fx: LightFx, l: LightRecord, frameTicks: number, rng: GameRandom, st: LightsState, setup: LevelLightSetup | undefined) {
  const delta = f(frameTicks * 0.5); // gFrameDelta: half the ticks of the frame (src: src/game/Actor/Movement/movement.c)
  switch (fx.kind) {
    case 'mount':
    case 'swing':
    case 'lamp':
    case 'swingLamp':
    case 'disco':
      stepAttachFx(fx, l, frameTicks, st.objects ?? [], (i) => setup?.objects?.[i].pos ?? [0, 0, 0], setup?.rayTris);
      return;
    case 'pulse':
      // src: light.c:light_applyPulse
      l.radius = toU8(f(fx.base + f(fx.amplitude * f(Math.sin(fx.phase)))));
      fx.phase = wrapRadians(f(fx.phase + f(fx.speed * delta)));
      return;
    case 'jitter':
      // src: light.c:light_applyJitter
      fx.timer = f(fx.timer - delta);
      if (fx.timer < 0) {
        fx.timer = f(randomFloat(rng) * fx.interval);
        if ((rng.next() & 3) !== 0) fx.target = f(f(randomFloat(rng) * f(fx.mid - fx.low)) + fx.low);
        else fx.target = f(f(randomFloat(rng) * f(fx.high - fx.mid)) + fx.mid);
      }
      fx.level = f(fx.level + f(f(fx.target - fx.level) * fx.smoothing));
      l.radius = toU8(fx.level);
      return;
    case 'flicker': {
      // src: light.c:light_updateFlicker, light_startFlicker
      const start = () => {
        fx.level = 0;
        fx.rate = f(fx.peak / f(f(randomFloat(rng) * 12) + 8));
        fx.delay = f(f(randomFloat(rng) * 28) + 1);
        if (fx.sound) rng.next(); // light_playRandomSound: sounds[math_random() % 10]
      };
      if (fx.count !== 0) {
        if (fx.delay < 0) {
          fx.level = f(fx.level + f(fx.rate * delta));
          if (fx.peak < fx.level) {
            fx.level = fx.peak;
            fx.count--;
            if (fx.count !== 0) start();
          }
        } else fx.delay = f(fx.delay - delta);
      } else if (randomFloat(rng) < f(0.005000000354)) {
        fx.count = (rng.next() % 5) + 1;
        start();
      }
      l.radius = toU8(fx.level);
      return;
    }
    case 'cycle': {
      // src: light.c:light_updateCycle
      if (fx.time < fx.riseStart) l.radius = toU8(fx.low);
      else if (fx.time < fx.riseEnd) l.radius = toU8(f(fx.low + f(fx.range * f(f(fx.time - fx.riseStart) * fx.invRamp))));
      else if (fx.time < fx.fallStart) l.radius = toU8(fx.high);
      else l.radius = toU8(f(fx.low + f(fx.range * f(1 - f(f(fx.time - fx.fallStart) * fx.invRamp)))));
      fx.time = f(fx.time + delta);
      while (fx.period < fx.time) fx.time = f(fx.time - fx.period);
      return;
    }
    case 'lightning': {
      // src: light.c:light_updateLightning (math_rand for the thunder's pan is another generator: not drawn)
      if (l.disabled) return;
      l.radius = toU8(fx.level);
      for (let i = frameTicks; i !== 0; i--) fx.level = f(fx.level - f(fx.level * fx.decay));
      if (fx.flashes > 0) {
        fx.flashTimer = f(fx.flashTimer - delta);
        if (fx.flashTimer < 0) {
          fx.level = f(f(randomFloat(rng) * fx.flashRange) + fx.flashMin);
          fx.flashTimer = f(f(randomFloat(rng) * fx.flashGapRange) + fx.flashGapMin);
          fx.flashes--;
        }
      } else {
        fx.waitTimer = f(fx.waitTimer - delta);
        if (fx.waitTimer < 0) {
          fx.flashes = (rng.next() % (fx.flashesRange + 1)) + fx.flashesMin;
          fx.flashTimer = 0;
          fx.waitTimer = f(f(randomFloat(rng) * fx.waitRange) + fx.waitMin);
        }
      }
      return;
    }
    case 'flash':
      // src: light.c:light_updateFlash
      l.radius = toU8(fx.level);
      fx.level = f(fx.level - f(fx.level * f(0.7000000477)));
      return;
    case 'follow':
      // src: coloranim.c:effect_updateColorAnims (COLOR_ANIM_PULSE), then light.c:light_updateColourAnimFollow
      if (fx.animType === 1) {
        fx.blend = f(f(f(Math.sin(fx.phase)) + 1) * 0.5);
        fx.phase = f(f(fx.animRate * delta) + fx.phase);
        if (fx.phase >= f(6.283185482)) fx.phase = f(fx.phase - f(6.283185482));
      }
      l.radius = toU8(f(fx.base + f(fx.scale * fx.blend)));
      return;
    case 'sway': {
      // The model: src: swayobject.c:effect_updateSway (the model particle's update 0x10, modelparticle.c).
      fx.rotX = f(fx.amplitudeX * f(Math.sin(fx.phaseX)));
      fx.rotZ = f(fx.amplitudeZ * f(Math.sin(fx.phaseZ)));
      fx.phaseX = wrapRadians(f(fx.phaseX + f(fx.speedX * delta)));
      fx.phaseZ = wrapRadians(f(fx.phaseZ + f(fx.speedZ * delta)));
      l.pos = swayLightPos(fx);
      return;
    }
  }
}

/**
 * src: swayobject.c:effect_placeSwayLight: the point (0, hang, 0) of math_mtxRotateRPYF(rotX * 3, 0, rotZ * 3)
 * (src/game/Math/MtxRotateRPYF/mtxrotaterpyf.s, degrees, rows: with no y rotation row 1 is (-cos x sin z,
 * cos x cos z, sin x)), moved to the model.
 */
function swayLightPos(fx: Extract<LightFx, { kind: 'sway' }>): Vec3 {
  const d2r = f(0.017453292);
  const ax = f(f(fx.rotX * LAB_LIGHTS.angleScale[0]) * d2r);
  const az = f(f(fx.rotZ * LAB_LIGHTS.angleScale[1]) * d2r);
  const sa = Math.sin(ax);
  const ca = Math.cos(ax);
  const sc = Math.sin(az);
  const cc = Math.cos(az);
  const h = LAB_LIGHTS.hang;
  return [toS16(fx.pivot[0] + h * f(-ca * sc)), toS16(fx.pivot[1] + h * f(ca * cc)), toS16(fx.pivot[2] + h * sa)];
}

// ---- the lights ----------------------------------------------------------------------------------------------------

/** The PointLight fields that change at run time. */
export interface LightRecord {
  /** PointLight.x/y/z (s16). */
  pos: Vec3;
  /** PointLight.radius (u8). */
  radius: number;
  colour: Rgb;
  disabled: boolean;
}

/** The point lights of a level as the clock leaves them: one record and one effect per LevelLightSetup.points entry. */
export interface LightsState {
  lights: LightRecord[];
  fx: (LightFx | null)[];
  /** The world objects the lights follow (LevelLightSetup.objects): their rotations as the moveProcs leave them. */
  objects?: ObjectRecord[];
}

/** What drives each light of the level (for the panel and the docs). */
export function lightDrivers(setup: LevelLightSetup): LightFxInfo[] {
  return setup.points.map((p) => p.driver ?? { fn: 'no callback', status: 'static', note: '' });
}

/**
 * The lights at level start: light_applyZone makes each zone light and runs its callback (zone order), then the
 * level setup routine adds its own (level_setupLab). Then one effect update, the one before the first frame is drawn.
 */
export function initialLights(setup: LevelLightSetup, rng: GameRandom, frameTicks = 2): LightsState {
  const lights: LightRecord[] = [];
  const fx: (LightFx | null)[] = [];
  const disco = new Map<number, Vec3>();
  for (const p of setup.points) {
    if (p.attach) {
      lights.push({ pos: [...p.pos], radius: p.radius, colour: [...p.colour], disabled: p.disabled });
      // the disco ball draws its start rotation once, before its six lights (level_spawnDiscoBallZone)
      const a = p.attach;
      if (a.kind === 'disco' && !disco.has(a.zone)) disco.set(a.zone, discoRotation(rng));
      fx.push(createAttachFx(a, rng, a.kind === 'disco' ? disco.get(a.zone) : undefined));
      continue;
    }
    lights.push({ pos: [...p.pos], radius: p.radius, colour: [...p.colour], disabled: p.disabled });
    if (p.sway) {
      // src: levelsetuplab.c:level_setupLab: six draws of (osGetCount() * math_random()) & 0xFFFF per model, in the
      // order phaseX, phaseZ, amplitudeX, amplitudeZ, speedX, speedZ (osGetCount is the CPU clock: the viewer's own
      // generator stands for the product).
      const v: Record<string, number> = {};
      for (const w of LAB_LIGHTS.sway) v[w.field] = f(f(f((rng.next() & 0xffff) * f(1.525902189e-5)) * f(w.scale)) + f(w.offset));
      fx.push({ kind: 'sway', pivot: [...p.sway.pivot], phaseX: v.phaseX, phaseZ: v.phaseZ, amplitudeX: v.amplitudeX, amplitudeZ: v.amplitudeZ, speedX: v.speedX, speedZ: v.speedZ, rotX: 0, rotZ: 0 });
    } else fx.push(p.callback ? createCallbackFx(p.callback, rng).fx : null);
  }
  const st: LightsState = { lights, fx, objects: setup.objects?.map(initialObject) };
  stepLights(st, frameTicks, rng, setup);
  return st;
}

/**
 * One game frame: the world objects' moveProcs (gfx_runObjectUpdates), then the light effects (effect_updateObjects).
 * `setup` gives the objects and the collision map of the lights that follow something. Mutates and returns `st`.
 * src: src/game/Game/MainLoop/mainloop.c:game_updateFrame
 */
export function stepLights(st: LightsState, frameTicks: number, rng: GameRandom, setup?: LevelLightSetup): LightsState {
  if (st.objects && setup?.objects) st.objects.forEach((r, i) => stepObject(setup.objects![i], r, frameTicks, rng));
  st.fx.forEach((x, i) => x && stepFx(x, st.lights[i], frameTicks, rng, st, setup));
  return st;
}

export function cloneLights(st: LightsState): LightsState {
  return {
    lights: st.lights.map((l) => ({ pos: [...l.pos], radius: l.radius, colour: [...l.colour], disabled: l.disabled })),
    fx: st.fx.map((x) => (x ? (structuredClone(x) as LightFx) : null)),
    objects: st.objects?.map((o) => ({ ...o })),
  };
}

/** The lights level_setupLab adds (LevelHeader.setupCallback names level_setupLab). */
export function labLights(): LevelPointLight[] {
  const L = LAB_LIGHTS;
  const out: LevelPointLight[] = [];
  L.positions.forEach((p, i) => {
    if (!L.lit[i]) return;
    // src: levelsetuplab.c: light_createWithEffect(&header, &header2 (the model's position), 0xC, 0xFF, 0xFF, 0xFF, 0xFF, 0, ...)
    out.push({
      pos: [toS16(p[0]), toS16(p[1]), toS16(p[2])], radius: L.radius, colour: [...L.colour], mask: L.mask, disabled: L.disabled !== 0, callback: 0,
      source: `level_setupLab, model ${i}`, sway: { pivot: [...p] },
      driver: { fn: 'level_setupLab (effect_placeSwayLight)', status: 'ported', note: `hangs ${-L.hang} units under the model and swings with it` },
    });
  });
  return out;
}

// ---- light_pickLights ------------------------------------------------------------------------------------------------

/** A camera as light_pickLights reads it (Camera.eye and Camera.target), in world units. */
export interface PickCamera {
  eye: Vec3;
  target: Vec3;
}

export interface PickOptions {
  /** The caller's light mask (1: the world pick, 2: actors). */
  mask: number;
  /** 1: measure from 1000 units in front of the camera; 2: actor (directional colour, per-light direction); 4: no radius cut; 0x20: take lights not picked by the world pick. */
  flags: number;
  /** maxLights: the draw takes maxLights - 1 point lights. */
  maxLights: number;
  camera?: PickCamera;
  /** The lights the world pick took this frame (PointLight.pickedPlayers bit 0): an actor gets a light of mask bit 0 only then. */
  worldPicked?: ReadonlySet<number>;
}

/**
 * light_pickLights: the indices of the lights a draw at (x, y, z) gets, nearest first. The position and the
 * squared distances are the C's s16 and s32 integers (a distance past 2^31 wraps, as on the console).
 * src: src/game/Lighting/PointLight/pointlight.c:light_pickLights
 */
export function pickLights(setup: LevelLightSetup, st: LightsState, x: number, y: number, z: number, o: PickOptions): number[] {
  const pos: Vec3 = [toS16(x), toS16(y), toS16(z)];
  if (o.flags & 1 && o.camera) {
    const dir = [f(o.camera.target[0] - o.camera.eye[0]), f(o.camera.target[1] - o.camera.eye[1]), f(o.camera.target[2] - o.camera.eye[2])];
    let scale = f(Math.sqrt(f(f(f(dir[0] * dir[0]) + f(dir[1] * dir[1])) + f(dir[2] * dir[2]))));
    if (scale !== 0) {
      scale = f(1000 / scale);
      // x, y, z are the s32 arguments (the camera eye truncated)
      for (let k = 0; k < 3; k++) pos[k] = toS16(f(f(dir[k] * scale) + Math.trunc([x, y, z][k])));
    }
  }
  const n = o.maxLights - 1;
  const nearest: number[] = [];
  const nearestDist: number[] = [];
  let dist = 0x7fffffff;
  setup.points.forEach((p, i) => {
    const l = st.lights[i];
    const pickedBefore = o.worldPicked?.has(i) ?? false;
    if (!((pickedBefore || o.flags & 0x20 || !(p.mask & 1)) && p.mask & o.mask && !l.disabled)) return;
    // PointLight.unk4 is 0 for every light (light_createPointLight): the distance is always measured.
    const dx = pos[0] - l.pos[0];
    const dy = pos[1] - l.pos[1];
    const dz = pos[2] - l.pos[2];
    dist = (Math.imul(dx, dx) + Math.imul(dy, dy) + Math.imul(dz, dz)) | 0;
    if (!(o.flags & 4) && l.radius << 17 < dist) dist = 0x7fffffff;
    for (let k = 0; k < n; k++) {
      if (dist < (nearestDist[k] ?? 0x7fffffff)) {
        nearest.splice(k, 0, i);
        nearestDist.splice(k, 0, dist);
        nearest.length = Math.min(nearest.length, n);
        nearestDist.length = Math.min(nearestDist.length, n);
        break;
      }
    }
  });
  return nearest;
}

/** The world pick of view_buildWorldDisplayList: mask 1, flags 0x25, gViewGfxLightMax 11, from the camera eye. */
export function worldPick(setup: LevelLightSetup, st: LightsState, camera: PickCamera): number[] {
  // src: src/game/View/Projection/projection.c:view_buildWorldDisplayList, src/game/Audio/LevelMusic/levelmusic.c (gViewGfxLightMax = 0xB)
  return pickLights(setup, st, camera.eye[0], camera.eye[1], camera.eye[2], { mask: 1, flags: 0x25, maxLights: 11, camera });
}

/**
 * An actor's pick (actor_emitModel): mask 2, flags 2, Actor.maxLights from its spawn record (0: 5 for player 0,
 * 3 for the others; src: src/game/Collision/Spawn/spawn.c:collision_allocActorLights).
 * src: src/game/Actor/ObjectUpdate/objectupdate.c:actor_emitModel
 */
export function actorPick(setup: LevelLightSetup, st: LightsState, pos: Vec3, maxLights: number, worldPicked: ReadonlySet<number>): number[] {
  return pickLights(setup, st, Math.trunc(pos[0]), Math.trunc(pos[1]), Math.trunc(pos[2]), { mask: 2, flags: 2, maxLights, worldPicked });
}

/** A picked light as the renderer takes it (render/scene.ts:ScenePointLight): world position, colour 0-1, PointLightGfx.dir. */
export interface PickedLight {
  pos: Vec3;
  radius: number;
  color: Vec3;
  dir: Vec3;
}

/**
 * light_fillGfxLight for the picked lights: with flags & 2 (an actor at `at`) the direction is the unit vector from
 * the actor to the light times 127 (truncated), else (0, 0, 127).
 */
export function pickedLights(st: LightsState, picked: readonly number[], at?: Vec3): PickedLight[] {
  return picked.map((i) => {
    const l = st.lights[i];
    let dir: Vec3 = [0, 0, 127];
    if (at) {
      let dx = f(l.pos[0] - Math.trunc(at[0]));
      let dy = f(l.pos[1] - Math.trunc(at[1]));
      let dz = f(l.pos[2] - Math.trunc(at[2]));
      let s = f(Math.sqrt(f(f(f(dx * dx) + f(dy * dy)) + f(dz * dz))));
      if (s) {
        s = f(127 / s);
        dx = f(dx * s);
        dy = f(dy * s);
        dz = f(dz * s);
      } else {
        dx = 127;
        dy = dz = 0;
      }
      dir = [Math.trunc(dx), Math.trunc(dy), Math.trunc(dz)];
    }
    return { pos: [...l.pos], radius: l.radius, color: [l.colour[0] / 255, l.colour[1] / 255, l.colour[2] / 255], dir };
  });
}
