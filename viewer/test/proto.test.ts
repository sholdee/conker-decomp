// The prototype-only banks (before00, after17) and record layouts (docs/formats/proto.md): every asset decodes on every
// local ROM with full coverage and no warnings, and the ROM evidence the layouts rest on still holds.

import { describe, expect, it } from 'vitest';
import { newParts, readEctsPlacement0, readSpawnPoints } from '../src/formats/leveldata/structs.ts';
import { BUTTONS, DEMO_RECORDS, type ProtoInputValue, type ProtoViewsValue } from '../src/formats/proto/index.ts';
import { checkAll } from './fullcover.ts';
import { ALL, explorer, hasRom } from './roms.ts';

describe('prototype record readers', () => {
  it('reads an ECTS spawn point (0x10 bytes) and a placement 0 record (0x24 bytes)', () => {
    const b = new Uint8Array(0x10);
    const dv = new DataView(b.buffer);
    dv.setInt16(0, -310);
    dv.setInt16(2, 3);
    dv.setInt16(4, -250);
    dv.setInt16(6, -674);
    dv.setInt16(8, 290);
    dv.setInt16(10, -783);
    b.set([0x05, 0x38, 0x1e, 0x00], 12);
    const p = newParts();
    const [s] = readSpawnPoints(b, p, 'ects');
    expect(s).toMatchObject({ pos: [-310, 3, -250], cameraEye: { x: -674, y: 290, z: -783 }, tilt: 5, facing: 0x38, doorWalkTime: 30, unk14: null, link: null });
    expect(p.covered).toEqual([{ start: 0, end: 0x0f }]);
    expect(p.padding).toEqual([{ start: 0x0f, end: 0x10 }]);
    const q = new Uint8Array(0x24);
    new DataView(q.buffer).setInt16(0, -2677);
    q[6] = 1;
    const p2 = newParts();
    expect(readEctsPlacement0(q, p2)[0]).toMatchObject({ pos: [-2677, 0, 0], unk6: 1 });
    expect(p2.warnings).toEqual([]);
    q[0x20] = 9;
    const p3 = newParts();
    readEctsPlacement0(q, p3);
    expect(p3.warnings.length).toBe(1);
  });
});

for (const v of ALL) {
  describe.skipIf(!hasRom(v))(`prototype banks on ${v}`, () => {
    it('decodes every asset with full coverage and no warnings', async () => {
      const ex = await explorer(v);
      const unread = (id: string) => ex.assets.get(id)?.format === 'protoinput' && ex.assets.get(id)!.path![1] < 3;
      // after17 files 0-2 store records the replay never reads; they are checked in their own test below.
      const counts = await checkAll(ex, ['protoviews', 'protoinput', 'placement0'], {
        allowWarnings: (id, w) => unread(id) && w === `100 more records after the ${DEMO_RECORDS} that os_playDemoInput reads (left uncovered)`,
        uncovered: (id) => (unread(id) ? 600 : 0),
      });
      expect(counts).toEqual({ us: {}, eu: {}, debug: { protoinput: 6 }, ects: { protoviews: 71, protoinput: 6, placement0: 3 } }[v]);
      // Every file of the prototype banks is claimed.
      expect([...ex.assets.values()].filter((a) => typeof a.bank === 'string' && a.format === 'raw').map((a) => a.id)).toEqual([]);
    });

    it.skipIf(v !== 'ects')('before00: four view records per file, the one-player one as view_setupView sets it', async () => {
      const ex = await explorer(v);
      const views = [...ex.assets.values()].filter((a) => a.format === 'protoviews');
      const distinct = new Set<string>();
      for (const a of views) {
        const val = (await ex.decode(a)).value as ProtoViewsValue;
        expect(val.sections.map((s) => [s.offset, s.size, s.last])).toEqual([[0x20, 0x1e, false], [0x40, 0, false], [0x40, 0x40, false], [0x80, 0, true]]);
        expect(val.words.length).toBe(15);
        expect(val.views.length).toBe(4);
        // src: src/game/View/Views/views.c:view_setupView (fovX 60.6, fovY 50.0 for one player)
        expect([val.views[0].fovX, val.views[0].fovY]).toEqual([60.6, 50]);
        distinct.add(JSON.stringify(val.words));
      }
      expect(distinct.size).toBe(2);
    });

    it.skipIf(v !== 'debug' && v !== 'ects')('after17: struct DemoInput records, 500 read by os_playDemoInput', async () => {
      const ex = await explorer(v);
      const known = BUTTONS.reduce((m, [x]) => m | x, 0);
      const out: [number, number, number, number, number][] = [];
      for (let i = 0; i < 6; i++) {
        const a = ex.retailId(['after17', i])!;
        const d = await ex.decode(a);
        const val = d.value as ProtoInputValue;
        for (const s of val.records) {
          expect(s.buttons & ~known).toBe(0);
          expect(Math.abs(s.x)).toBeLessThanOrEqual(80);
          expect(Math.abs(s.y)).toBeLessThanOrEqual(80);
          // src: eepromwrite.c:os_playDemoInput sets gFrameTicks = time
          expect(s.time).toBeGreaterThan(0);
          expect(s.time).toBeLessThanOrEqual(8);
        }
        const cov = d.covered.reduce((n, r) => n + r.end - r.start, 0);
        const pad = (d.padding ?? []).reduce((n, r) => n + r.end - r.start, 0);
        out.push([val.records.length, val.unread.length, val.totalTicks, cov, pad]);
      }
      // src: eepromwrite.c:os_playDemoInput (gDemoInputIndex capped at 0x1F3: records 0-499)
      expect(out).toEqual([
        [500, 100, 1498, 3000, 0],
        [500, 100, 1911, 3000, 0],
        [500, 100, 2100, 3000, 0],
        [500, 0, 1754, 3000, 8],
        [500, 0, 1969, 3000, 8],
        [500, 0, 1505, 3000, 8],
      ]);
    });
  });
}
