import { describe, expect, it } from 'vitest';
import { readSoundTable, readSpawnPaths, readSpawnRecord } from '../src/formats/spawn/decode.ts';
import type { SpawnPathsValue, SpawnRecordsValue } from '../src/formats/spawn/index.ts';
import { checkAll } from './fullcover.ts';
import { ALL, explorer, hasRom } from './roms.ts';

describe('spawn decoders', () => {
  it('reads a SpawnRecord at the header offsets', () => {
    const b = new Uint8Array(0x30);
    const dv = new DataView(b.buffer);
    dv.setUint16(0, 0x20);
    b[3] = 2; // interaction_state: ACTOR_TYPE_COMMON
    b[4] = 0; // type: MODEL_CONKER
    dv.setInt16(6, -100);
    dv.setInt16(8, 50);
    dv.setInt16(10, 1234);
    b[0xc] = 0x40;
    dv.setUint32(0x18, 0x80000001);
    dv.setFloat32(0x20, 1.5);
    b[0x28] = 7;
    dv.setUint16(0x2a, 300);
    const r = readSpawnRecord(b, 0, 0);
    expect(r).toMatchObject({ flags: 0x20, interaction_state: 2, interactionName: 'ACTOR_TYPE_COMMON', type: 0, typeName: 'MODEL_CONKER', x: -100, y: 50, z: 1234, angle: 0x40, angleDeg: 90, objFlags: 0x80000001, xz_scale: 1.5, unique_id: 7, cullRadius: 300 });
  });

  it('reads a path table: entries, centre and waypoints, records without a path', () => {
    const b = new Uint8Array(0x28);
    const dv = new DataView(b.buffer);
    dv.setInt32(0, 0x10); dv.setInt32(4, 2); // record 0: 2 points at 0x10
    dv.setInt32(8, 0); dv.setInt32(12, 0); // record 1: none
    dv.setInt16(0x10, 10); dv.setUint16(0x16, 4);
    dv.setInt16(0x18, 20); dv.setUint16(0x1e, 9);
    const used: boolean[] = new Array(b.length).fill(false);
    const w: string[] = [];
    const t = readSpawnPaths(b, 2, used, w);
    expect(w).toEqual([]);
    expect(t.withPath).toBe(1);
    expect(t.paths[0].points).toEqual([{ x: 10, y: 0, z: 0, param: 4 }, { x: 20, y: 0, z: 0, param: 9 }]);
    expect(t.paths[1]).toMatchObject({ offset: 0, count: 0, points: [] });
    expect(used.filter(Boolean).length).toBe(0x20);
  });

  it('splits sound commands as event_resolveSoundCommand does', () => {
    const s = readSoundTable(new Uint8Array([0xff, 0x22, 0x04, 0x6c, 0, 0, 0, 0]));
    expect(s[0]).toMatchObject({ eventId: 2000, sound: 0x46c, variants: 2, skipIfBusy: true, chance: 255 });
    expect(s[1]).toMatchObject({ eventId: 2001, raw: 0 });
  });
});

for (const v of ALL) {
  describe.skipIf(!hasRom(v))(`spawn banks on ${v}`, () => {
    it('decodes every spawn record, spawn path and sound table with full coverage', async () => {
      const ex = await explorer(v);
      const counts = await checkAll(ex, ['spawnrecords', 'spawnpaths', 'spawnsounds']);
      expect(counts).toEqual({ spawnrecords: 69, spawnpaths: 69, spawnsounds: 17 });
    });

    it('has one path table entry per level record (the first path follows the table)', async () => {
      const ex = await explorer(v);
      for (const a of ex.assets.values()) {
        if (a.format !== 'spawnpaths') continue;
        const p = (await ex.decode(a)).value as SpawnPathsValue;
        const offs = p.paths.map((x) => x.offset).filter((o) => o);
        if (offs.length) expect(Math.min(...offs), a.id).toBe(p.entries * 8);
        expect(p.entries, a.id).toBe(p.records?.length ?? 0);
        // records may share a path (same offset); a shared path keeps its point count
        const byOff = new Map<number, number>();
        for (const x of p.paths) if (x.offset) expect(byOff.set(x.offset, byOff.get(x.offset) ?? x.count).get(x.offset), a.id).toBe(x.count);
      }
    });

    it('model types index CharacterType; sound tables exist only for types < 0xBB', async () => {
      const ex = await explorer(v);
      for (const a of ex.assets.values()) {
        if (a.format !== 'spawnrecords') continue;
        const r = (await ex.decode(a)).value as SpawnRecordsValue;
        for (const t of r.types) if (t.soundTable) expect(t.type).toBeLessThan(0xbb);
      }
    });
  });
}
