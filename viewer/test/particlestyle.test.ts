// The sprite emitters and style particles (runtime/particles/style.ts), their draw (render/particles3d.ts) and their
// texture table (gEffectAnimTextures), against what the C does.
// src: styleparticle.c (particle_newSpriteEmitter, particle_updateSpriteEmitter, particle_newStyleParticle,
// particle_updateStyleParticle, particle_updateStyleTint, particle_spawnEmitterFollowingPos, particle_drawStyleParticle);
// spritedraw.c (sprite_drawWorld, sprite_place); objectlist.c:gEffectAnimTextures; seqevents.c (command 0x1B case 0);
// timedevent.c:event_spawnThrottledEmitterIfCameraAboveLimit; heightcheck.c:level_isCameraAboveLimit.

import { describe, expect, it } from 'vitest';
import { ParticleWorld } from '../src/runtime/particles/world.ts';
import type { ParticleHost, SpriteEmitter, StyleParticle, Vec3 } from '../src/runtime/particles/objects.ts';
import { STYLE_UPDATE, cosBinAngle, spawnEmitterFollowingPos } from '../src/runtime/particles/style.ts';
import { SPRITE_WORLD_X, STYLE_WORLD_X, STYLE_WORLD_Y, drawOrder, styleCombine, styleOtherModes } from '../src/render/particles3d.ts';
import { decodeCombine, decodeOtherModeH } from '../src/n64/gbi.ts';
import { renderState } from '../src/n64/combiner.ts';
import type { DlMaterial } from '../src/n64/dl.ts';
import { EFFECT_ANIM_TEXTURES } from '../src/gen/particles.ts';
import { readEffectAnimTextures } from '../src/runtime/particles/textures.ts';
import { effectAnimTextures } from '../src/formats/effecttextures/index.ts';
import { gameTables } from '../src/formats/model/runtime.ts';
import { newParts, readLevelHeader } from '../src/formats/leveldata/structs.ts';
import { headerLayout } from '../src/formats/leveldata/index.ts';
import type { CutsceneValue } from '../src/formats/cutscene/index.ts';
import { CutsceneParticles } from '../src/formats/cutscene/particles.ts';
import { ALL, explorer, hasRom } from './roms.ts';

/** A host whose followed point is `at` (changed by the test). */
const following = (at: { p: Vec3 | undefined }): ParticleHost => ({ actorBones: () => undefined, floorUnder: () => null, point: () => at.p });
const styles = (w: ParticleWorld) => [...w.objects()].filter((o): o is StyleParticle => o.kind === 'style');
const emitters = (w: ParticleWorld) => [...w.objects()].filter((o): o is SpriteEmitter => o.kind === 'spriteEmitter');
const SEED = (0x51n * 0x9e3779b97f4a7c15n) & 0xffffffffffffffffn;

describe('particle_spawnEmitterFollowingPos', () => {
  it('makes one particle every 4 ticks for the duration, each with 4 random numbers, then ends', () => {
    const at = { p: [100, 50, -20] as Vec3 };
    const w = new ParticleWorld(following(at), { seed: SEED });
    const e = spawnEmitterFollowingPos(w, { track: 3 }, 30, 0, 7, 0);
    expect([e.type, e.list, e.owner, e.flags, e.timer, e.initialTimer, e.interval, e.burst, e.object]).toEqual([0x11, 0, 7, 0x21, 30, 30, 4, 1, 0xff]);
    const counts: number[] = [];
    for (let i = 0; i < 16; i++) {
      const r = w.rng.clone();
      const before = styles(w).length;
      w.step(2);
      const made = styles(w).length - before + [...w.lists[0][0x12]].filter((o) => o.dead).length;
      counts.push(made);
      for (let k = 0; k < made * 4; k++) r.next();
      expect(w.rng.state).toBe(r.state);
    }
    // countdown 0 - 2 < 0: a particle, countdown 2; then 0: none; then -2: a particle; ... for 30 ticks (15 frames)
    expect(counts).toEqual([1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0]);
    expect(e.dead).toBe(true);
    expect(emitters(w).length).toBe(0);
  });

  it('starts each particle within 30 across of the followed point (y as an s16), kind 4, scale 0x155 to 0x2A9, rising', () => {
    const at = { p: [1000.7, -40.6, 300.2] as Vec3 };
    const w = new ParticleWorld(following(at), { seed: SEED });
    spawnEmitterFollowingPos(w, { actor: 1 }, 400, 45, 0, 0);
    const seen: StyleParticle[] = [];
    for (let i = 0; i < 100; i++) {
      w.step(2);
      for (const p of styles(w)) if (!seen.includes(p)) seen.push(p);
      if (i === 60) at.p = [-500, 10, 10];
    }
    expect(seen.length).toBe(50);
    for (const p of seen) {
      expect([p.type, p.texture, p.update, p.envR, p.envG, p.envB]).toEqual([0x12, 45, STYLE_UPDATE.TINT, 0, 0, 0]);
      expect(p.scaleX).toBe(p.scaleY);
    }
    // the first particle, one frame after its spawn
    const first = seen[0];
    expect(Math.hypot(first.x - 1000, first.z - 300)).toBeLessThanOrEqual(30.5);
    // the later ones follow the point
    expect(Math.hypot(seen[45].x + 500, seen[45].z - 10)).toBeLessThanOrEqual(30.5);
  });

  it('makes nothing while the host does not know the followed point', () => {
    const at = { p: undefined as Vec3 | undefined };
    const w = new ParticleWorld(following(at), { seed: SEED });
    spawnEmitterFollowingPos(w, { actor: 9 }, 20, 0, 0, 0);
    for (let i = 0; i < 5; i++) w.step(2);
    expect(styles(w).length).toBe(0);
  });
});

describe('particle_updateStyleTint', () => {
  it('fades in by 16 a tick, grows by 8, blends black to white, rises by velocityY; after 40 ticks fades by 2 a tick and ends', () => {
    const at = { p: [0, 0, 0] as Vec3 };
    const w = new ParticleWorld(following(at), { seed: SEED });
    spawnEmitterFollowingPos(w, { track: 0 }, 2, 0, 0, 0);
    w.step(2);
    const [p] = styles(w);
    // spawned and updated in the same frame (type 0x12 after the emitter's 0x11)
    const scale0 = p.scaleX - 16;
    expect(scale0).toBeGreaterThanOrEqual(0x155);
    expect(scale0).toBeLessThan(0x2aa);
    expect([p.lifetime, p.alpha, p.u[6], p.r]).toEqual([38, 32, 2, (255 * 4) >> 8]);
    const vy = p.velocityY;
    expect(vy).toBeGreaterThanOrEqual(0x168);
    expect(vy).toBeLessThan(0x180);
    let y = (p.y << 8) + p.yFraction;
    let frames = 1;
    while (!p.dead) {
      const a = p.alpha;
      w.step(2);
      frames++;
      if (p.dead) {
        expect(a).toBeLessThanOrEqual(4);
        break;
      }
      y += vy * 2;
      expect((p.y << 8) + p.yFraction).toBe(y);
      expect(p.alpha).toBe(p.lifetime > 0 ? Math.min(255, a + 32) : Math.max(0, a - 4));
      expect(p.scaleX).toBe(scale0 + 16 * frames);
    }
    expect([p.r, p.g, p.b]).toEqual([253, 253, 253]);
    // the lifetime runs out in frame 20, which already fades: 64 frames of 4 from 255 end it in frame 83
    expect(frames).toBe(19 + 64);
  });
});

describe('math_cosBinAngle', () => {
  it('builds the cosine from the quarter table by symmetry', () => {
    const w = new ParticleWorld(following({ p: undefined }));
    for (let a = 0; a < 256; a += 7) expect(cosBinAngle(w, a)).toBeCloseTo(Math.cos((a * Math.PI) / 128), 6);
  });
});

describe('particle_drawStyleParticle', () => {
  it('combines (PRIM - ENV) * TEXEL0 + ENV with the alpha PRIM * TEXEL0, blended over the frame without a z write', () => {
    const [c0, c1] = decodeCombine(styleCombine(false).w0, styleCombine(false).w1);
    for (const c of [c0, c1]) {
      expect([c.a, c.b, c.c, c.d]).toEqual([3, 5, 1, 5]);
      expect([c.aa, c.ab, c.ac, c.ad]).toEqual([3, 7, 1, 7]);
    }
    const [d0, d1] = decodeCombine(styleCombine(true).w0, styleCombine(true).w1);
    expect([d0.aa, d0.ab, d0.ac, d0.ad]).toEqual([3, 7, 2, 7]);
    expect([d1.d, d1.ad]).toEqual([0, 0]);
    const om = styleOtherModes(false);
    expect(om.l & 4).toBe(4);
    expect(decodeOtherModeH(om.h).cycleType).toBe(0);
    expect(decodeOtherModeH(styleOtherModes(true).h).cycleType).toBe(1);
    const st = renderState({ otherModeH: om.h, otherModeL: om.l, geometryMode: 0 } as DlMaterial);
    expect(st.blend).toEqual({ src: 'srcAlpha', dst: 'oneMinusSrcAlpha' });
    expect([st.depthTest, st.depthWrite]).toEqual([true, false]);
  });

  it('sizes a texel at scale 1 as tan(30.3 deg) / 151 across and tan(25 deg) / 113 up (halfWidth and halfHeight + 5)', () => {
    expect(STYLE_WORLD_X).toBeCloseTo(Math.tan((30.3 * Math.PI) / 180) / 151, 8);
    expect(STYLE_WORLD_Y).toBeCloseTo(Math.tan((25 * Math.PI) / 180) / 113, 8);
    expect(SPRITE_WORLD_X / STYLE_WORLD_X).toBeCloseTo(16.949, 3);
  });

  it('draws the particles (group 0) but not the emitters', () => {
    const w = new ParticleWorld(following({ p: [0, 0, 0] }), { seed: SEED });
    const e = spawnEmitterFollowingPos(w, { track: 0 }, 10, 0, 0, 0);
    w.step(2);
    const order = drawOrder(w);
    expect(order.length).toBe(1);
    expect(order[0].kind).toBe('style');
    expect(order).not.toContain(e);
  });
});

describe('gEffectAnimTextures', () => {
  it('names 70 TextureDescs of texturetables.c, NULL at 14 and 28 to 31', () => {
    expect(EFFECT_ANIM_TEXTURES.length).toBe(70);
    expect(EFFECT_ANIM_TEXTURES.flatMap((v, i) => (v ? [] : [i]))).toEqual([14, 28, 29, 30, 31]);
  });

  it.skipIf(!hasRom('us'))('reads and decodes every entry in US', async () => {
    const ex = await explorer('us');
    const d = readEffectAnimTextures(gameTables(ex), ex.game.dataVram)!;
    // texturetables.c: D_8009053C = { D_80090538, 1, 0, 32, 32, 3, 1 }
    expect([d[0]!.frameCount, d[0]!.width, d[0]!.height, d[0]!.fmt, d[0]!.siz]).toEqual([1, 32, 32, 3, 1]);
    const anims = effectAnimTextures(ex);
    for (const [i, e] of anims.entries()) {
      if (!EFFECT_ANIM_TEXTURES[i]) expect(e).toBeNull();
      else expect(e!.images.every((img) => img && img.w === e!.width && img.h === e!.height)).toBe(true);
    }
  });
});

describe.skipIf(!hasRom('us'))('command 0x1B case 0 in the cutscene playback', () => {
  it('follows the event position of t/6/2/2 with style particles', async () => {
    const ex = await explorer('us');
    const v = (await ex.decode(ex.asset('t/6/2/2')!)).value as CutsceneValue;
    const ev = v.stage.effects.filter((e) => e.spawn === 'particle_spawnEmitterFollowingPos');
    expect(ev.length).toBeGreaterThan(0);
    const host: ParticleHost = { actorBones: () => undefined, floorUnder: () => null };
    const play = new CutsceneParticles(v, () => host);
    const e0 = ev[0];
    const tick = v.timeline.startTime + Math.ceil((e0.time - v.timeline.startTime) / 2) * 2;
    const w = play.at(tick);
    expect(emitters(w).length).toBeGreaterThan(0);
    const ps = styles(w);
    expect(ps.length).toBe(1);
    const pos = play.eventPos(e0, tick + 2)!;
    // the emitter reads the point after the frame's tracks are applied; the actor moves little in a frame
    expect(Math.hypot(ps[0].x - pos[0], ps[0].z - pos[2])).toBeLessThan(40);
    expect(w.unportedSpawns().map((u) => u.fn)).not.toContain('particle_spawnEmitterFollowingPos');
  });
});

describe('the foot dust (anim timed event 51)', () => {
  // event_spawnThrottledEmitterIfCameraAboveLimit spawns only when level_isCameraAboveLimit: hasCameraLimit == 1 and the
  // camera eye above cameraLimitY. No level header of any version sets hasCameraLimit to 1, so it never spawns.
  for (const ver of ALL)
    it.skipIf(!hasRom(ver))(`never spawns in ${ver}: no level header sets hasCameraLimit to 1`, async () => {
      const ex = await explorer(ver);
      let headers = 0;
      for (let level = 0; level < 128; level++) {
        const hdr = ex.retailAsset([0x15, level, 0]);
        if (!hdr) continue;
        headers++;
        expect(readLevelHeader(ex.unpacked(hdr), newParts(), headerLayout(ex)).hasCameraLimit).not.toBe(1);
      }
      expect(headers).toBeGreaterThan(60);
    });
});
