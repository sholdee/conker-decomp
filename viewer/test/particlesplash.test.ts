// The landing marks and the splashes of the particle playback (runtime/particles/quad.ts, trail.ts, steam.ts,
// collision.ts) and how they are drawn (render/particles3d.ts), against what the C does.
// src: quadparticle.c (particle_layQuadSpriteOnSurface, particle_updateQuadSprite, particle_setQuadTexCoords);
//      motiontrail.c (trail_moveAndAppendPoint, trail_movePoints, trail_movePointsGroundTest, trail_drawMotionTrail);
//      effectobj.c:effect_updateEffectObj; steam.c (particle_spawnKindEmitter, particle_spawnSplash); probe.c.

import { describe, expect, it } from 'vitest';
import * as THREE from 'three';
import { ParticleWorld } from '../src/runtime/particles/world.ts';
import type { MotionTrail, ParticleHost, Vec3 } from '../src/runtime/particles/objects.ts';
import { newFloorHit, probeFloor, triEdges } from '../src/runtime/particles/collision.ts';
import { emptySpriteDef, quadTexCoords, spawnSurfaceQuadSprite } from '../src/runtime/particles/quad.ts';
import { spawnKindEmitter, spawnSplash } from '../src/runtime/particles/steam.ts';
import { ParticleLayer, drawOrder, pickEnvColour, pickPrimColour } from '../src/render/particles3d.ts';
import type { EffectTextureEntry } from '../src/formats/effecttextures/index.ts';

const flat = (y: number) => [-1000, y, -1000, 1000, y, -1000, 0, y, 1000];
const floorHost = (tris: number[][], calls?: { n: number }): ParticleHost => ({
  actorBones: () => undefined,
  floorUnder: (p: Vec3) => {
    if (calls) calls.n++;
    let best: { height: number; tri: number[] } | null = null;
    for (const t of tris) {
      // these test triangles are flat
      if (t[1] <= p[1] && Math.abs(p[0]) < 400 && Math.abs(p[2]) < 400 && (!best || t[1] > best.height)) best = { height: t[1], tri: t };
    }
    return best;
  },
});

describe('the cached floor probe (collision_probeFloorSurfABSet0Cached)', () => {
  it('searches once, then measures only the cached triangle while the point stays over it', () => {
    const calls = { n: 0 };
    const h = floorHost([flat(0), flat(-200)], calls);
    const hit = newFloorHit();
    expect(probeFloor(h, [0, 100, 0], -50, hit)).toBe(true);
    expect([hit.height, hit.flags & 7, hit.source, calls.n]).toEqual([0, 7, 1, 1]);
    // Over the cached triangle but outside [bottom, y]: a miss without a search, though another floor lies lower.
    expect(probeFloor(h, [10, -10, 0], -500, hit)).toBe(false);
    expect(calls.n).toBe(1);
    // Off the cached triangle's ground plan: a new search.
    expect(probeFloor(h, [0, 100, 2000], -500, hit)).toBe(false);
    expect([hit.height, calls.n]).toEqual([-10000, 2]);
  });

  it('caches the highest triangle under the point even when it is below the bottom (a miss)', () => {
    const hit = newFloorHit();
    expect(probeFloor(floorHost([flat(-300)]), [0, 0, 0], -100, hit)).toBe(false);
    expect([hit.height, hit.flags & 7]).toEqual([-300, 5]);
  });
});

describe('the quad sprite marks (particle_spawnKindEmitter, particle_spawnSurfaceQuadSprite)', () => {
  it('lays the quad in the plane of the floor triangle, turned by the angle', () => {
    const w = new ParticleWorld(floorHost([]));
    // A slope that rises 1 in z for 1 in x... a plane through (0,0,0), (100,100,0) and (0,0,100).
    const tri = [100, 100, 0, 0, 0, 0, 0, 0, 100];
    const s = spawnSurfaceQuadSprite(w, emptySpriteDef(), 0, 0, tri, 0, 0, 0, 10, 10, 0x20, 0, null, 0, 1)!;
    const n = triEdges(tri)!.normal;
    for (let k = 0; k < 4; k++) {
      const v = [s.vtx[k * 3], s.vtx[k * 3 + 1], s.vtx[k * 3 + 2]];
      // In the plane (within the s16 truncation), and sqrt(2) * 10 from the centre.
      expect(Math.abs(v[0] * n[0] + v[1] * n[1] + v[2] * n[2]) / Math.hypot(...n)).toBeLessThan(1.5);
      expect(Math.hypot(...v)).toBeGreaterThan(12);
      expect(Math.hypot(...v)).toBeLessThan(15);
    }
    // A degenerate triangle: the sprite is destroyed at once.
    expect(spawnSurfaceQuadSprite(w, emptySpriteDef(), 0, 0, [0, 0, 0, 0, 0, 0, 1, 0, 1], 0, 0, 0, 10, 10, 0, 0, null, 0, 1)).toBeNull();
    expect(spawnSurfaceQuadSprite(w, emptySpriteDef(), 0, 0, null, 0, 0, 0, 10, 10, 0, 0, null, 0, 1)).toBeNull();
    expect([...w.objects()]).toEqual([s]);
  });

  it('lives 100 ticks and fades over the last 32 (alpha = lifetime * 7)', () => {
    const w = new ParticleWorld(floorHost([]), { seed: 3n });
    const m = spawnKindEmitter(w, 2, 10, 200, flat(0), [0, 2, 0], 100, 0, 1, 0, 1)!;
    const alphas: number[] = [];
    let frames = 0;
    while (!m.dead && frames < 100) {
      w.step(2);
      frames++;
      alphas.push(m.def.alpha);
    }
    // lifetime 100 - 2 * frames; it goes on the frame that takes it below 0.
    expect(frames).toBe(51);
    expect(alphas[33]).toBe(200); // lifetime 32: not below fadeStart
    expect(alphas[34]).toBe(200); // lifetime 30: 210 is not below 200
    expect(alphas[35]).toBe(28 * 7);
    expect(alphas[49]).toBe(0);
  });

  it('gives the texture coordinates of particle_setQuadTexCoords, swapped by the flip', () => {
    expect(quadTexCoords(32, 16, 0)).toEqual([
      [0, 0],
      [31 << 6, 0],
      [31 << 6, 15 << 6],
      [0, 15 << 6],
    ]);
    expect(quadTexCoords(32, 16, 3)[0]).toEqual([31 << 6, 15 << 6]);
  });
});

describe('the splashes (particle_spawnSplash, motion trails)', () => {
  const splash = (w: ParticleWorld, hitsFloor: number, items = 6, y = 100) =>
    spawnSplash(w, [0, y, 0], [1, 4, 0], 0.5, 40, 200, 3, items, hitsFloor, 1, 1, 1, 2, null, 0x10, 0xf, 0, 0, 1);

  it('lets a point leave the spawn point each frame until the ring is full, then moves them all', () => {
    const w = new ParticleWorld(floorHost([]));
    const t = splash(w, 0);
    expect([t.type, t.tmpl.life, t.state]).toEqual([0x22, 56, 1]);
    w.step(2);
    expect(t.count).toBe(1);
    expect(t.items[0].pos).toEqual([0, 100, 0]);
    w.step(2);
    // the first point moved one frame: x + 1, velocityY 4 - 0.5, y + 3.5
    expect(t.items[0].pos).toEqual([1, 103.5, 0]);
    expect(t.items[1].pos).toEqual([0, 100, 0]);
    expect(t.items.slice(0, 2).map((p) => p.phase)).toEqual([0, 0x1000]);
    for (let i = 0; i < 3; i++) w.step(2);
    // 6 slots hold 5 points; the next frame finds it full and it goes to state 2 (no ground test).
    expect(t.count).toBe(5);
    expect(t.items.slice(0, 5).map((p) => p.phase)).toEqual([0, 0x400, 0x800, 0xc00, 0x1000]);
    w.step(2);
    expect([t.count, t.state]).toEqual([5, 2]);
    expect(t.modelPos).toEqual(t.items[t.start].pos);
  });

  it('fades over its last 16 ticks and goes when its life is below 0', () => {
    const w = new ParticleWorld(floorHost([]));
    const t = splash(w, 0);
    let frames = 0;
    let alpha = 0;
    while (!t.dead) {
      // the fade of the frame that took the life to 10
      if (t.tmpl.life === 10) alpha = t.motion.alpha;
      w.step(2);
      frames++;
    }
    // life 56: 28 frames to 0, the 29th takes it below 0
    expect(frames).toBe(29);
    expect(alpha).toBe(10 * 15);
  });

  it('tests the ground once full: the oldest point falling through the floor runs the hit handler', () => {
    const w = new ParticleWorld(floorHost([flat(0)]));
    const t = splash(w, 1, 4, 20);
    expect([t.motion.flags & 3, t.hitFn, t.hitKind3Fn]).toEqual([3, 7, 4]);
    for (let i = 0; i < 4; i++) w.step(2);
    expect(t.state).toBe(3);
    let before = 0;
    while (!t.dead && t.state === 3) {
      before = t.items[t.start].pos[1];
      w.step(2);
    }
    // The frame that took the oldest point from above the floor to below it ran particle_splashBurst (state 4).
    expect(t.state).toBe(4);
    expect(before).toBeGreaterThanOrEqual(0);
    expect(t.items[t.start].pos[1]).toBeLessThan(0);
    expect(w.unportedSpawns()).toEqual([]);
    expect(t.collision.height).toBe(0);
  });
});

describe('drawing the marks and the splashes', () => {
  it('draws group 0 types (the marks 0x1B, the splashes 0x22) before the dust (0x52)', () => {
    const w = new ParticleWorld(floorHost([]), { seed: 5n });
    const m = spawnKindEmitter(w, 2, 10, 200, flat(0), [0, 2, 0], 100, 0, 1, 0, 1)!;
    const t = spawnSplash(w, [0, 2, 0], [0, 1, 0], 0.2, 40, 200, 3, 6, 0, 1, 1, 1, 2, null, 0x10, 0xf, 0, 0, 1);
    expect(drawOrder(w)).toEqual([m, t]);
  });

  it('picks the colours as math_pickPrimColour and math_pickEnvColour do', () => {
    // the mark: prim mode 0, env mode 7 (alpha only)
    expect(pickPrimColour([0, 0, 0, 255], [255, 255, 255, 200], 255, 0)).toEqual([0, 0, 0, 0]);
    expect(pickEnvColour([0, 0, 0, 255], [255, 255, 255, 200], 255, 7)).toEqual([0, 0, 0, 200]);
    // the splash: env mode 12 (alpha only)
    expect(pickEnvColour([0, 0, 0, 0], [0, 0, 0, 120], 255, 12)).toEqual([0, 0, 0, 120]);
    expect(pickPrimColour([10, 20, 30, 0], [0, 0, 0, 0], 128, 3)).toEqual([5, 10, 15, 0]);
  });

  it('builds a quad for a mark and a camera-facing ribbon for a splash, lit by the point lights', () => {
    const w = new ParticleWorld(floorHost([]), { seed: 5n });
    const img = (n: number, h: number) => ({ w: n, h, rgba: new Uint8Array(n * h * 4).fill(255) });
    const entries = Array.from({ length: 31 }, (_, i) => ({ index: i, frameCount: 1, width: 32, height: 32, images: [img(32, 32)] }) as unknown as EffectTextureEntry);
    const layer = new ParticleLayer({ entries, trails: Array.from({ length: 16 }, () => img(16, 64)) });
    spawnKindEmitter(w, 2, 10, 200, flat(0), [0, 2, 0], 100, 0, 1, 0, 1);
    const t: MotionTrail = spawnSplash(w, [0, 50, 0], [0, 4, 0], 0.2, 40, 200, 3, 6, 0, 1, 1, 1, 2, null, 0x10, 0xf, 0, 0, 1);
    for (let i = 0; i < 4; i++) w.step(2);
    expect(t.count).toBe(4);
    const cam = new THREE.PerspectiveCamera(50, 1, 10, 10000);
    cam.position.set(0, 50, 500);
    cam.lookAt(0, 50, 0);
    const picks: number[] = [];
    layer.update(w, cam, (_pick, max) => (picks.push(max), () => [128, 64, 255]));
    const g = layer.mesh.geometry;
    // 4 vertices for the mark, 2 for each of the 4 trail points; 2 triangles each for the quad and the 3 segments.
    expect(g.getAttribute('position').count).toBe(4 + 8);
    expect(g.getIndex()!.count).toBe(6 + 3 * 6);
    expect(picks).toEqual([3, 2]);
    const shade = g.getAttribute('shade');
    expect([shade.getX(0), shade.getY(0), shade.getZ(0)]).toEqual([128 / 256, 64 / 256, 255 / 256]);
    // The ribbon faces the camera: a vertical trail seen from +z spreads along x by the half width 3.
    const p = g.getAttribute('position');
    expect(Math.abs(p.getX(4) - p.getX(5))).toBe(6);
    expect(p.getZ(4)).toBe(p.getZ(5));
    // s across: texels 15 and 0 of the 16-wide trail texture
    const uv = g.getAttribute('uv');
    expect([uv.getX(4), uv.getX(5)]).toEqual([15.5 / 16, 0.5 / 16]);
    layer.dispose();
  });
});
