// How the sprite particles are drawn (render/particles3d.ts) and the floor the particles land on (level/floor.ts).
// src: spriteparticle.c:particle_drawSpriteParticle; quadparticle.c:particle_setCombineMode, gEffectRenderModes;
//      objectlist.c:effect_drawObjectGroup; probe.c:collision_probeFloorSet0.

import { describe, expect, it } from 'vitest';
import { SCREEN_HEIGHT, SCREEN_WIDTH, SPRITE_WORLD_X, SPRITE_WORLD_Y, combineWords, drawOrder, spriteOtherModes } from '../src/render/particles3d.ts';
import { decodeCombine, decodeOtherModeH } from '../src/n64/gbi.ts';
import { renderState } from '../src/n64/combiner.ts';
import type { DlMaterial } from '../src/n64/dl.ts';
import { ParticleWorld } from '../src/runtime/particles/world.ts';
import { emptyDesc } from '../src/runtime/particles/sprite.ts';
import { floorUnder } from '../src/formats/level/floor.ts';

describe('particle_setCombineMode', () => {
  it("packs gCombineModes as the GCC macros do: the dust's combiner 0x44 is TEXEL0 times ENVIRONMENT", () => {
    const { w0, w1 } = combineWords(0x44);
    const [c0, c1] = decodeCombine(w0, w1);
    for (const c of [c0, c1]) {
      // (TEXEL0 - 0) * ENVIRONMENT + 0, for colour and alpha
      expect([c.a, c.c, c.d]).toEqual([1, 5, 7]);
      expect(c.b).toBeGreaterThanOrEqual(8);
      expect([c.aa, c.ab, c.ac, c.ad]).toEqual([1, 7, 5, 7]);
    }
  });
});

describe('the sprite particle other modes', () => {
  it('draws render mode 1 blended over the frame, compared with the z-buffer but not written to it, in one cycle', () => {
    const om = spriteOtherModes(0x4401, 0);
    expect(om.l & 4).toBe(4); // G_ZS_PRIM: one depth for the rectangle
    expect(decodeOtherModeH(om.h).cycleType).toBe(0);
    expect(decodeOtherModeH(spriteOtherModes(0x4401, 0x100).h).cycleType).toBe(1);
    const st = renderState({ otherModeH: om.h, otherModeL: om.l, geometryMode: 0 } as DlMaterial);
    expect(st.blend).toEqual({ src: 'srcAlpha', dst: 'oneMinusSrcAlpha' });
    expect([st.depthTest, st.depthWrite]).toEqual([true, false]);
  });

  it('turns the size into world units at the depth of the centre, whatever the FOV', () => {
    // 16.949 * tan(30.3 deg) / (146 + 5) and 16.949 * tan(25 deg) / (108 + 5): the 292 x 216 screen of boot_initScreen
    expect([SCREEN_WIDTH, SCREEN_HEIGHT]).toEqual([292, 216]);
    expect(SPRITE_WORLD_X).toBeCloseTo((16.949 * Math.tan((30.3 * Math.PI) / 180)) / 151, 6);
    expect(SPRITE_WORLD_Y).toBeCloseTo((16.949 * Math.tan((25 * Math.PI) / 180)) / 113, 6);
    expect(SPRITE_WORLD_X).toBeCloseTo(0.06559, 5);
    expect(SPRITE_WORLD_Y).toBeCloseTo(0.06994, 5);
  });
});

describe('effect_drawObjectGroup order', () => {
  it('draws group 1, then group 0, then group 2; in each, list 0 then list 1, types ascending, newest first', () => {
    const w = new ParticleWorld({ actorBones: () => undefined, floorUnder: () => null });
    const add = (kind: number, list: number) => w.newSpriteParticle(emptyDesc(), kind, null, 0, list);
    const a = add(1, 1); // type 0x52: group 2
    const b = add(0, 1); // type 0x2B: group 0
    const c = add(2, 0); // type 0x47: group 1
    const d = add(0, 0); // type 0x2B, list 0
    const e = add(0, 0); // newer: the head of the list
    expect(drawOrder(w)).toEqual([c, e, d, b, a]);
    w.destroy(d);
    expect(drawOrder(w)).toEqual([c, e, b, a]);
  });
});

describe('floorUnder', () => {
  const map = { triangles: new Float32Array([-100, 10, -100, 100, 10, -100, 0, 10, 100, -100, 50, -100, 100, 50, -100, 0, 50, 100]), materials: null };
  it('finds the highest triangle at or below the point (collision_probeFloorSet0), with the triangle', () => {
    expect(floorUnder(map, [0, 100, 0])).toEqual({ height: 50, tri: [-100, 50, -100, 100, 50, -100, 0, 50, 100] });
    expect(floorUnder(map, [0, 40, 0])?.height).toBe(10);
    expect(floorUnder(map, [0, 5, 0])).toBeNull();
    expect(floorUnder(map, [500, 40, 0])).toBeNull();
  });
});
