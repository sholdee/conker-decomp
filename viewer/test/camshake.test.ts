import { describe, expect, it } from 'vitest';
import type { Asset } from '../src/core/asset.ts';
import type { Explorer } from '../src/core/explorer.ts';
import { camshake, type CamShake } from '../src/formats/camshake/index.ts';
import { checkAll } from './fullcover.ts';
import { ALL, explorer, hasRom } from './roms.ts';

describe('camera shake decoder', () => {
  it('reads CamOffset {Vec3f pos; Vec3f rot;}', async () => {
    const b = new Uint8Array(0x30);
    const dv = new DataView(b.buffer);
    [1, 2, 3, 4, 5, 6].forEach((x, i) => dv.setFloat32(i * 4, x));
    dv.setFloat32(0x18 + 20, -0.5);
    const d = await camshake.decode(b, { id: 't/27/2', path: [0x1b, 2] } as Asset, {} as Explorer);
    expect(d.value.index).toBe(2);
    expect(d.value.frames[0]).toEqual({ pos: { x: 1, y: 2, z: 3 }, rot: { x: 4, y: 5, z: 6 } });
    expect(d.value.frames[1].rot.z).toBe(-0.5);
    expect(d.covered).toEqual([{ start: 0, end: 0x30 }]);
    // actoractions.c starts tables 0 and 1 only.
    expect(d.value.startedBy).toEqual([]);
    const d0 = await camshake.decode(b, { id: 't/27/0', path: [0x1b, 0] } as Asset, {} as Explorer);
    expect(d0.value.startedBy.length).toBe(2);
  });
});

for (const v of ALL) {
  describe.skipIf(!hasRom(v))(`camera shake tables on ${v}`, () => {
    it('decodes the four tables with full coverage; each fits the u8 frame index', async () => {
      const ex = await explorer(v);
      expect(await checkAll(ex, ['camshake'])).toEqual({ camshake: 4 });
      for (const a of ex.assets.values()) {
        if (a.format !== 'camshake') continue;
        const s = (await ex.decode(a)).value as CamShake;
        expect(s.frames.length).toBeGreaterThan(0);
        expect(s.frames.length).toBeLessThanOrEqual(256);
        for (const f of s.frames) for (const x of [f.pos.x, f.pos.y, f.pos.z, f.rot.x, f.rot.y, f.rot.z]) expect(Number.isFinite(x)).toBe(true);
      }
    });
  });
}
