// The particle playback's simulation core (src/runtime/particles/): the object walk, sprite particles and the dust
// emitter, against what the C does. src: objectlist.c:effect_updateObjects; timedeffect.c:effect_updateTimedEffect;
// spriteparticle.c:particle_updateSpriteParticle; dustemitter.c; rand64.s:math_randomFloat.

import { describe, expect, it } from 'vitest';
import { GameRandom, RANDOM_FLOAT_SCALE, randomFloat } from '../src/runtime/random.ts';
import { cosBinAngle } from '../src/runtime/tables.ts';
import { ParticleWorld } from '../src/runtime/particles/world.ts';
import type { DustData, MotionTrail, ParticleHost, QuadSprite, SpriteParticle, TimedEffect, Vec3 } from '../src/runtime/particles/objects.ts';
import { PARTICLE, emptyDesc, spritePrimColor, spriteEnvColor, stepSpriteDesc } from '../src/runtime/particles/sprite.ts';
import { dustPreset, spawnDustParticle, startObjDustEmitter } from '../src/runtime/particles/dust.ts';
import { pickKindSplatTexture, pickKindTexture } from '../src/runtime/particles/kinds.ts';
import { CHARACTER_TYPE } from '../src/gen/names.ts';
import type { CutsceneValue } from '../src/formats/cutscene/index.ts';
import { CutsceneParticles } from '../src/formats/cutscene/particles.ts';
import { gameTables } from '../src/formats/model/runtime.ts';
import { explorer, hasRom } from './roms.ts';

const typeId = (name: string) => Number(Object.entries(CHARACTER_TYPE).find(([, v]) => v === name)![0]);
const COW = typeId('MODEL_COW');
const CONKER = typeId('MODEL_CONKER');

/** A flat floor triangle at height y around the origin (x and z within 1000). */
const flatTri = (y: number) => [-1000, y, -1000, 1000, y, -1000, 0, y, 1000];

/** A host with one actor (id 7, or o.id) whose bones are identity matrices moved to (0, 100, 0), and a flat floor at y 0. */
function host(o: { alive?: () => boolean; bones?: () => boolean; floor?: number | null; id?: number } = {}): ParticleHost {
  const m = new Float32Array(16 * 20);
  for (let b = 0; b < 20; b++) {
    m.set([1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 100, 0, 1], b * 16);
  }
  return {
    actorBones: (id) => (id !== (o.id ?? 7) || !(o.alive?.() ?? true) ? undefined : (o.bones?.() ?? true) ? m : null),
    floorUnder: (p: Vec3) => {
      const y = o.floor === undefined ? 0 : o.floor;
      return y !== null && y <= p[1] && Math.abs(p[0]) < 400 && Math.abs(p[2]) < 400 ? { height: y, tri: flatTri(y) } : null;
    },
  };
}

const sprites = (w: ParticleWorld) => [...w.objects()].filter((o): o is SpriteParticle => o.kind === 'sprite');
const timed = (w: ParticleWorld) => [...w.objects()].filter((o): o is TimedEffect => o.kind === 'timed');

describe('math_randomFloat', () => {
  it('is the low 16 bits of the next state times 1/65535, in [0, 1]', () => {
    const a = new GameRandom(0xab8d9f7781280783n);
    const b = a.clone();
    for (let i = 0; i < 1000; i++) {
      const x = randomFloat(a);
      expect(x).toBe(Math.fround((b.next() & 0xffff) * RANDOM_FLOAT_SCALE));
      expect(x).toBeGreaterThanOrEqual(0);
      expect(x).toBeLessThanOrEqual(1);
    }
    // gRandomFloatScale is the f32 0x37800080 (rand64.s .rodata).
    expect(RANDOM_FLOAT_SCALE).toBe(new Float32Array(new Uint32Array([0x37800080]).buffer)[0]);
    expect(Math.fround(0xffff * RANDOM_FLOAT_SCALE)).toBeCloseTo(1, 6);
  });
});

describe('math_cosBinAngleMasked', () => {
  it('agrees with math_cosBinAngle on every binary angle', () => {
    const cosTable = Array.from({ length: 65 }, (_, i) => Math.fround(Math.cos((i * Math.PI) / 128)));
    const w = new ParticleWorld(host(), { cosTable });
    // The two differ only in the sign of gCosTable[64] (a quarter turn), which is 0.
    for (let a = 0; a < 256; a++) expect(w.cosBin(a)).toBeCloseTo(cosBinAngle({ cosTable }, a), 12);
  });
});

describe('particle_updateSpriteParticle', () => {
  it('counts the timer down, falls with gravity, moves, fades below fadeStart and dies below 0', () => {
    const d = emptyDesc();
    d.flags = PARTICLE.LIFETIME | PARTICLE.GRAVITY | PARTICLE.MOVE | PARTICLE.FADE;
    d.timer = 22;
    d.fadeStart = 18;
    d.fadeRate = 14;
    d.alpha = 255;
    d.gravity = -0.5;
    d.vel = [1, 0, 0];
    const prev: Vec3 = [0, 0, 0];
    expect(stepSpriteDesc(d, 2, 1, 1, prev)).toBe(false);
    // timer 20: no fade yet; vel.y -0.5 before the move
    expect([d.timer, d.alpha, d.vel[1], d.pos[0], d.pos[1]]).toEqual([20, 255, -0.5, 1, -0.5]);
    stepSpriteDesc(d, 2, 1, 1, prev);
    // timer 18: still not below fadeStart
    expect(d.alpha).toBe(255);
    stepSpriteDesc(d, 2, 1, 1, prev);
    // timer 16: alpha = 16 * 14 = 224
    expect([d.timer, d.alpha]).toEqual([16, 224]);
    expect(prev[1]).toBe(-1.5);
    for (let i = 0; i < 7; i++) expect(stepSpriteDesc(d, 2, 1, 1, prev)).toBe(false);
    // timer 2, then 0 (alive), then -2 (dead)
    expect(d.timer).toBe(2);
    expect(stepSpriteDesc(d, 2, 1, 1, prev)).toBe(false);
    expect(stepSpriteDesc(d, 2, 1, 1, prev)).toBe(true);
  });

  it('wraps or kills the 16.16 animation frame at the end of the texture frames', () => {
    const d = emptyDesc();
    d.frameRate = 0x8000;
    const prev: Vec3 = [0, 0, 0];
    for (let i = 0; i < 4; i++) stepSpriteDesc(d, 2, 1, 3, prev);
    // 4 frames of 2 ticks at half a frame a tick: 4.0 frames, wrapped once past 3 frames (maxFrame = 3 << 16 - 1)
    expect(d.frame).toBe((4 << 16) - ((3 << 16) - 1));
    d.flags = PARTICLE.ANIM_END_KILLS;
    d.frame = (3 << 16) - 2;
    expect(stepSpriteDesc(d, 2, 1, 3, prev)).toBe(true);
  });

  it('picks prim and env colours by mode', () => {
    const d = emptyDesc();
    Object.assign(d, { r: 200, g: 100, b: 50, a: 128, alpha: 255, brightness: 128, r2: 1, g2: 2, b2: 3 });
    d.primColorMode = 2;
    expect(spritePrimColor(d)).toEqual([200, 100, 50, 127]);
    d.primColorMode = 6;
    expect(spritePrimColor(d)).toEqual([0, 0, 0, 0]);
    d.envColorMode = 8;
    expect(spriteEnvColor(d)).toEqual([0, 0, 0, 255]);
    d.envColorMode = 0;
    expect(spriteEnvColor(d)).toEqual([128, 128, 128, 127]);
  });
});

describe('effect_updateObjects', () => {
  it('updates a particle that a timed effect spawns in the same frame, and destroys the effect when its timer runs out', () => {
    const w = new ParticleWorld(host({ floor: -1000 }), { seed: 5n });
    // A large rate: one particle each frame (accum goes above 1 at once).
    const e = startObjDustEmitter(w, 7, COW, 6, 0xff, 1)!;
    e.data.rateBase = 1.5;
    e.data.rateRandom = 0;
    w.step(2);
    const ps = sprites(w);
    expect(ps.length).toBe(1);
    // Spawned with timer lifetime + 18 by the emitter (type 35), then updated once by the type 0x52 walk.
    expect(ps[0].type).toBe(0x52);
    // The cow's lifetime is 50 + random % 31: the timer starts at lifetime + 18 and has lost one frame's 2 ticks.
    expect(ps[0].desc.timer).toBeGreaterThanOrEqual(50 + 18 - 2);
    expect(ps[0].desc.timer).toBeLessThanOrEqual(80 + 18 - 2);
    expect(ps[0].desc.vel[1]).toBeLessThan(0);
    // 6 ticks: alive after 2 and 4, gone once the timer is below 0 (after the third frame's tick).
    w.step(2);
    expect(timed(w).length).toBe(1);
    w.step(2);
    expect(timed(w).length).toBe(1);
    w.step(2);
    expect(timed(w).length).toBe(0);
  });

  it('runs the same with the same seed, and a clone continues the same way', () => {
    const run = (w: ParticleWorld, n: number) => {
      for (let i = 0; i < n; i++) w.step(2);
      return sprites(w).map((p) => [p.serial, p.desc.pos, p.desc.width, p.desc.alpha, p.desc.texture]);
    };
    const a = new ParticleWorld(host(), { seed: 99n });
    const b = new ParticleWorld(host(), { seed: 99n });
    startObjDustEmitter(a, 7, COW, 200, 0xff, 1);
    startObjDustEmitter(b, 7, COW, 200, 0xff, 1);
    expect(run(a, 40)).toEqual(run(b, 40));
    const c = a.clone();
    expect(run(c, 30)).toEqual(run(a, 30));
    expect(run(a, 0).length).toBeGreaterThan(0);
  });
});

describe('the dust emitter (dustemitter.c)', () => {
  it('maps the character types to their presets', () => {
    expect(dustPreset(CONKER)).toBe(0);
    expect(dustPreset(typeId('MODEL_ROCKMAN'))).toBe(1);
    expect(dustPreset(typeId('MODEL_SHC_SOLDIER'))).toBe(2);
    expect(dustPreset(COW)).toBe(3);
    expect(dustPreset(typeId('MODEL_BERRI'))).toBe(-1);
    const w = new ParticleWorld(host());
    expect(startObjDustEmitter(w, 7, typeId('MODEL_BERRI'), 50, 0xff, 1)).toBeNull();
  });

  it("drops the cow's poop at its rate from bone 2's offset, with the kind 2 texture", () => {
    const w = new ParticleWorld(host({ floor: -1000 }), { seed: 1234n });
    startObjDustEmitter(w, 7, COW, 2000, 0xff, 1);
    let spawned = 0;
    const seen = new Set<number>();
    for (let i = 0; i < 1000; i++) {
      w.step(2);
      for (const p of sprites(w)) if (!seen.has(p.serial)) seen.add(p.serial) && spawned++;
    }
    // (0.11055 + 0.35678 / 2) per frame unit at gFrameDelta 1: about 289 in 1000 frames.
    expect(spawned).toBeGreaterThan(250);
    expect(spawned).toBeLessThan(330);
    for (const p of sprites(w)) {
      expect(p.desc.texture).toBe(29);
      expect(p.desc.flags & PARTICLE.LIT).toBeTruthy();
      expect(p.desc.renderMode).toBe(0x4401);
    }
  });

  it('starts each particle at the bone matrix applied to the offset', () => {
    const w = new ParticleWorld(host({ floor: -1000 }), { seed: 3n });
    const e = startObjDustEmitter(w, 7, COW, 10, 0xff, 1)!;
    e.data.rateBase = 2;
    w.step(2);
    const p = sprites(w)[0];
    // offset (0, 0, -91) through identity rows at (0, 100, 0); then one frame of motion from rest
    expect(p.desc.pos[0]).toBe(0);
    expect(p.desc.pos[2]).toBe(-91);
    expect(p.desc.pos[1]).toBeCloseTo(100 + p.desc.vel[1], 4);
  });

  it('stops with its owner, and drops nothing while the owner has no bone matrices', () => {
    let alive = true;
    let bones = false;
    const w = new ParticleWorld(host({ alive: () => alive, bones: () => bones }), { seed: 8n });
    const e = startObjDustEmitter(w, 7, COW, 1000, 0xff, 1)!;
    e.data.rateBase = 2;
    for (let i = 0; i < 10; i++) w.step(2);
    expect(sprites(w).length).toBe(0);
    expect(e.data.accum).toBeLessThanOrEqual(1);
    bones = true;
    w.step(2);
    expect(sprites(w).length).toBe(2);
    alive = false;
    w.step(2);
    expect(timed(w).length).toBe(0);
  });

  it('lands below its floor: a mark on the floor triangle and a splash, 2 units above the floor, with the random numbers in order', () => {
    const w = new ParticleWorld(host({ floor: 50 }), { seed: 2n });
    const p = spawnDustParticle(w, [0, 60, 0], [0, -20, 0], 0, 100, 200, 255, 120, 50, flatTri(50), 2, 0xff, 1)!;
    const before = w.rng.clone();
    w.step(2);
    // particle_spawnKindEmitter: the kind 2 mark texture (1 draw), the angle and the two flip bits; then
    // particle_landDust's 4 floats and 2 integers for the splash: 10 steps of the generator.
    for (let i = 0; i < 10; i++) before.next();
    expect(w.rng.state).toBe(before.state);
    expect(p.dead).toBe(true);
    expect(w.unportedSpawns()).toEqual([]);
    const mark = [...w.objects()].find((o): o is QuadSprite => o.kind === 'quadSprite')!;
    const splash = [...w.objects()].find((o): o is MotionTrail => o.kind === 'trail')!;
    // The mark: type 0x1B in the particle's list, laid flat 2 units above the floor, half size 120 * 0.08308.
    expect([mark.type, mark.list, mark.owner]).toEqual([0x1b, 1, 0xff]);
    expect([29, 30]).toContain(mark.def.texture);
    expect([mark.def.lifetime, mark.def.alpha, mark.def.renderModes, mark.maxLights, mark.pos]).toEqual([100, 200, 0x3b0003, 3, [0, 52, 0]]);
    for (let k = 0; k < 4; k++) {
      expect(mark.vtx[k * 3 + 1]).toBe(52);
      expect(Math.hypot(mark.vtx[k * 3], mark.vtx[k * 3 + 2])).toBeCloseTo(Math.SQRT2 * 120 * 0.08308, -0.3);
    }
    // The splash: a motion trail of kind 2 (trail texture 9) from the same point, no ground test (flags 0x80 | 0x40 | 8).
    expect([splash.type, splash.list, splash.motion.texture, splash.motion.flags, splash.burst?.kind]).toEqual([0x22, 1, 9, 0xc8, 2]);
    expect(splash.tmpl.pos).toEqual([0, 52, 0]);
    expect(splash.tmpl.life).toBeGreaterThanOrEqual(35 + 16);
    expect(splash.tmpl.life).toBeLessThanOrEqual(55 + 16);
    expect(splash.tmpl.itemCount).toBeGreaterThanOrEqual(5);
    expect(splash.tmpl.itemCount).toBeLessThanOrEqual(11);
    expect(splash.motion.halfWidth).toBeCloseTo(120 * 0.02495, 5);
    expect(splash.motion.alpha).toBe(200);
    // Speed 5.336 to 8.893, pitched up by 0.207 to 1.207 radians.
    const v = splash.motion.velocity;
    expect(Math.hypot(...v)).toBeGreaterThan(5.3);
    expect(Math.hypot(...v)).toBeLessThan(8.9);
    expect(v[1]).toBeGreaterThan(0);
  });

  it('keeps its floor probe between frames: a particle spawned over the cached triangle gets it without a search', () => {
    let searches = 0;
    const h = host({ floor: 0 });
    const counting: ParticleHost = { ...h, floorUnder: (p) => (searches++, h.floorUnder(p)) };
    const w = new ParticleWorld(counting, { seed: 4n });
    const e = startObjDustEmitter(w, 7, COW, 1000, 0xff, 1)!;
    e.data.rateBase = 2;
    for (let i = 0; i < 5; i++) w.step(2);
    expect(searches).toBe(1);
    expect(e.data.floor.flags & 7).toBe(7);
    const dust = sprites(w);
    expect(dust.length).toBeGreaterThan(0);
    for (const p of dust) expect((p.data as DustData).floor).toEqual(flatTri(0));
  });

  it('pulses the size around the base by up to 0.45 of it', () => {
    const w = new ParticleWorld(host({ floor: -1e6 }), { seed: 6n });
    const p = spawnDustParticle(w, [0, 0, 0], [0, 0, 0], 0, 1000, 200, 255, 100, -1e6, null, 2, 0xff, 1)!;
    let lo = Infinity;
    let hi = -Infinity;
    for (let i = 0; i < 200; i++) {
      w.step(2);
      lo = Math.min(lo, p.desc.width, p.desc.height);
      hi = Math.max(hi, p.desc.width, p.desc.height);
    }
    expect(lo).toBeGreaterThanOrEqual(55);
    expect(hi).toBeLessThanOrEqual(145);
    expect(hi - lo).toBeGreaterThan(40);
  });
});

describe('gKindParticleTexturePickers', () => {
  it('gives each kind its textures', () => {
    let r = 0;
    const seq = () => r++;
    expect(pickKindTexture(2, seq)).toBe(29);
    expect([pickKindTexture(3, () => 0), pickKindTexture(3, () => 1)]).toEqual([147, 17]);
    expect([pickKindTexture(4, () => 0), pickKindTexture(4, () => 1)]).toEqual([91, 90]);
    expect([0, 1, 2].map((k) => pickKindTexture(0, () => k))).toEqual([88, 64, 62]);
    expect(pickKindTexture(8, seq)).toBe(149);
    expect(pickKindTexture(13, seq)).toBeUndefined();
    // gKindSplatTexturePickers: the landing marks
    expect([pickKindSplatTexture(2, () => 0), pickKindSplatTexture(2, () => 1)]).toEqual([29, 30]);
    expect(pickKindSplatTexture(10, seq)).toBe(179);
    expect([0, 1, 2, 3, 4, 5, 6].map((k) => pickKindSplatTexture(0, () => k))).toEqual([0, 1, 2, 58, 59, 60, 61]);
  });
});

describe.skipIf(!hasRom('us'))('the cutscene particle playback (formats/cutscene/particles.ts)', () => {
  it("runs the cow's dust emitter spans of W1 Bull Paddock / 4, and a seek gives the same state as playing", async () => {
    const ex = await explorer('us');
    const v = (await ex.decode(ex.asset('t/6/0/4')!)).value as CutsceneValue;
    const dust = v.stage.effects.filter((e) => e.spawn === 'particle_startObjDustEmitter');
    const cow = v.stage.actors.find((a) => a.id === dust[0].actor)!;
    expect(cow.typeName).toBe('MODEL_COW');
    const tables = gameTables(ex);
    const opts = { seed: tables.seed, cosTable: tables.cosTable };
    // By default the playback starts from the ROM's gRandomState (CutsceneStage.randomSeed).
    expect(new CutsceneParticles(v, () => host()).at(v.timeline.startTime).rng.state).toBe(new ParticleWorld(host(), opts).rng.state);
    const play = new CutsceneParticles(v, () => host({ floor: -1000, id: cow.id }), opts);
    const count = (w: ParticleWorld) => [timed(w).length, sprites(w).length];
    const first = dust[0];
    expect(count(play.at(first.time - 2))).toEqual([0, 0]);
    // The frame at the event's tick starts the emitter; it runs to the end event.
    expect(count(play.at(first.time))[0]).toBe(1);
    expect(sprites(play.at(first.end! - 2)).length).toBeGreaterThan(5);
    expect(timed(play.at(first.end! + 2)).length).toBe(0);
    const forward = sprites(play.at(first.end! + 20)).map((p) => [p.serial, p.desc.pos]);
    // A seek back and forth again, and a fresh playback, agree with playing through.
    play.at(10);
    expect(sprites(play.at(first.end! + 20)).map((p) => [p.serial, p.desc.pos])).toEqual(forward);
    const fresh = new CutsceneParticles(v, () => host({ floor: -1000, id: cow.id }), opts);
    expect(sprites(fresh.at(first.end! + 20)).map((p) => [p.serial, p.desc.pos])).toEqual(forward);
    // Without the cow (removed, or no such actor) nothing starts.
    const gone = new CutsceneParticles(v, () => host({ floor: -1000, id: -1 }), opts);
    expect(count(gone.at(first.end! - 2))).toEqual([0, 0]);
    // Both spawn functions of the scene are ported (the 0x24 splashes in test/particlethrow.test.ts).
    expect(play.at(first.end!).unportedSpawns()).toEqual([]);
  });
});
