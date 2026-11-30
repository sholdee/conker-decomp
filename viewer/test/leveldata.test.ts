// Level data formats (banks 0x05, 0x0B, 0x0C, 0x0D, 0x15): every asset of them decodes on every local ROM, with no
// warnings and every byte accounted for.

import { describe, expect, it } from 'vitest';
import { rangeBytes } from '../src/core/bytes.ts';
import { LEVELDATA_FORMATS, loadLevelData, unfilteredLinks } from '../src/formats/leveldata/index.ts';
import { levelDataTables } from '../src/formats/leveldata/datatables.ts';
import { decodePvs, pvsStride } from '../src/formats/leveldata/pvs.ts';
import { newParts, readObjectSpawns } from '../src/formats/leveldata/structs.ts';
import { zoneShape } from '../src/formats/leveldata/plot.ts';
import { ALL, explorer, hasRom } from './roms.ts';

const IDS = new Set(LEVELDATA_FORMATS.map((f) => f.id));
const BANKS = [0x05, 0x0b, 0x0c, 0x0d, 0x15];

/**
 * Required link targets that the retail and debug ROMs lack (docs/formats/leveldata.md, "Missing targets"):
 * levels 17 and 62 have bank 0x0B spawns of level models (displayList 1/2) but no level model table or header, and
 * level 28 has a bitmap code table (5/57) without its bitmap (5/56), which collision_loadQuadNodeBitmap then never uses.
 */
const KNOWN_MISSING = [
  't/5/57: links to t/5/56 (bitmap), which this ROM does not have',
  't/11/17: links to t/4/17 (level models), which this ROM does not have',
  't/11/62: links to t/4/62 (level models), which this ROM does not have',
];
/** ECTS (banks one higher): the same bitmap code table without its bitmap; levels 17 and 62 have their geometry. */
const KNOWN_MISSING_ECTS = ['t/6/57: links to t/6/56 (bitmap), which this ROM does not have'];
const knownMissing = (v: string) => (v === 'ects' ? KNOWN_MISSING_ECTS : KNOWN_MISSING);

/** ECTS asset counts: its own data, with placement index 0 in three levels (docs/formats/proto.md). */
const ECTS_COUNTS: Record<string, number> = {
  levelheader: 69,
  leveltasks: 56,
  objectspawns: 89,
  aimpoints: 21,
  placement7: 44,
  placement0: 3,
  linkgroups: 39,
  zones: 60,
  spawnpoints: 65,
  camposes: 31,
  cylindersets: 21,
  particleslots: 65,
  skydata: 9,
  quadpvs: 18,
  quadpvscodes: 19,
};

/** Expected asset counts per format (US; EU and debug differ only where noted). */
const US_COUNTS: Record<string, number> = {
  levelheader: 67,
  leveltasks: 54,
  objectspawns: 54 + 48,
  aimpoints: 25,
  placement7: 10,
  linkgroups: 48,
  zones: 60,
  spawnpoints: 65,
  camposes: 37,
  cylindersets: 24,
  particleslots: 65,
  skydata: 7,
  quadpvs: 19,
  quadpvscodes: 20,
};

describe('pvs helpers', () => {
  it('stride rounds the node bytes up to 16', () => {
    expect(pvsStride(1)).toBe(16);
    expect(pvsStride(128)).toBe(16);
    expect(pvsStride(129)).toBe(32);
    expect(pvsStride(549)).toBe(80);
  });

  it('decodes a synthetic stream', () => {
    // Codes: byte 0 -> "1", byte 0xFF -> "01", byte 0x0F -> "00". Rows of 16 bytes, 4 leaves (5 nodes).
    const codes = new Uint8Array(0x808);
    const dv = new DataView(codes.buffer);
    dv.setUint32(0, 5 * 6);
    dv.setUint32(4 + 0 * 8, 1);
    dv.setUint32(8 + 0 * 8, 1);
    dv.setUint32(4 + 0xff * 8, 1);
    dv.setUint32(8 + 0xff * 8, 2);
    dv.setUint32(4 + 0x0f * 8, 0);
    dv.setUint32(8 + 0x0f * 8, 2);
    // 4 rows x 16 symbols; row r starts with byte 0x0F (bits "00") then fifteen 0x00 ("1" each).
    let bits = '';
    for (let r = 0; r < 4; r++) bits += '00' + '1'.repeat(15);
    while (bits.length % 8) bits += '0';
    const stream = new Uint8Array(bits.length / 8 + 3);
    for (let i = 0; i < bits.length; i++) if (bits[i] === '1') stream[i >> 3] |= 0x80 >> (i & 7);
    const p = newParts();
    const m = decodePvs(stream, codes, p, 4);
    expect(p.warnings).toEqual([]);
    expect(m.nodeCount).toBe(5);
    expect(m.stride).toBe(16);
    expect(m.rowSetCounts).toEqual([4, 4, 4, 4]);
    expect(m.rowBits).toEqual([0, 17, 34, 51]);
  });
});

describe('object spawn settings', () => {
  // Two 0x44-byte spawns: model 1, displayList NULL; the first with behavior 0x28.
  const spawns = (behaviors: number[]) => {
    const b = new Uint8Array(behaviors.length * 0x44);
    const dv = new DataView(b.buffer);
    behaviors.forEach((beh, i) => {
      dv.setInt32(i * 0x44 + 0x10, 1);
      dv.setUint32(i * 0x44 + 0x14, beh);
      b[i * 0x44 + 0x2f] = 0x12; // cullRadiusXZ in the record
      b[i * 0x44 + 0x3c] = 0x09; // state
      b[i * 0x44 + 0x3f] = 0x05; // effectFlags
    });
    return b;
  };
  const defaults = [0, 1].map((m) => ({ hasShadow: m, shadowSize: 7, cullRadiusY: 30, cullRadiusXZ: 40, drawDistance: 900, flags: 0x21, state: 0x09, effectFlags: 0x100 }));

  it('ungrouped spawns use the record (effectFlags 0 for object models)', () => {
    const p = newParts();
    const [a, b] = readObjectSpawns(spawns([0x28, 3]), p, 'test');
    expect([a.settingsFrom, a.cullRadiusXZ, a.state, a.effectFlags]).toEqual(['record', 0x12, 0x05, 0]);
    expect(b.state).toBe(0x01);
    expect(a.unread).toEqual({ effectFlags: '0005' });
  });

  it('grouped spawns use gGroupedObjectDefaults, with the sticky state bit 2', () => {
    const p = newParts();
    const [a, b] = readObjectSpawns(spawns([3, 3]), p, 'test', { defaults, stateBit2: false });
    expect([a.settingsFrom, a.hasShadow, a.cullRadiusXZ, a.cullRadiusY, a.drawDistance, a.flags, a.state, a.effectFlags]).toEqual([
      'gGroupedObjectDefaults', 1, 40, 30, 900, 0x21, 0x01, 0x100,
    ]);
    expect(b.state).toBe(0x01);
    expect(a.unread).toEqual({ cullRadiusXZ: '0012', state: '09', effectFlags: '0005' });
    const [c] = readObjectSpawns(spawns([3]), newParts(), 'test', { defaults, stateBit2: true });
    expect(c.state).toBe(0x05);
    const [d] = readObjectSpawns(spawns([3]), newParts(), 'test', { defaults: undefined, stateBit2: false });
    expect(d.cullRadiusXZ).toBeNull();
  });
});

describe('zone footprints', () => {
  const base = { index: 0, x: 100, y: 0, z: 200, xSize: 50, ySize: 10, zSize: 20, pitch: 0, inactive: 0, kind: 0, type: 0, typeName: '', areaTypeName: '', flags: 0, subTypeData: 0, data1: 0, data2: 0, data3: 0 };
  it('rotates boxes by yaw like zone_isOutside', () => {
    const s = zoneShape({ ...base, areaType: 2, yaw: 90 });
    expect(s.kind).toBe('poly');
    // lx = dx cos - dz sin with yaw 90: lx = -dz, so the box's x half extent (50) lies along world z.
    const pts = (s as { pts: [number, number][] }).pts.map(([x, z]) => [Math.round(x - 100), Math.round(z - 200)]);
    expect(pts.map((p) => Math.abs(p[1]))).toEqual([50, 50, 50, 50]);
    expect(pts.map((p) => Math.abs(p[0]))).toEqual([20, 20, 20, 20]);
  });
});

for (const v of ALL) {
  describe.skipIf(!hasRom(v))(`level data on ${v}`, () => {
    it('decodes every asset with full coverage and no warnings', async () => {
      const ex = await explorer(v);
      const counts: Record<string, number> = {};
      const problems: string[] = [];
      const missingAll: string[] = [];
      for (const a of ex.assets.values()) {
        if (!IDS.has(a.format)) continue;
        counts[a.format] = (counts[a.format] ?? 0) + 1;
        const d = await ex.decode(a);
        const len = ex.unpacked(a).length;
        const cov = rangeBytes([...d.covered, ...(d.padding ?? [])]);
        if (cov !== len) problems.push(`${a.id}: covers ${cov} of ${len}`);
        if (rangeBytes(d.covered) + rangeBytes(d.padding ?? []) !== cov) problems.push(`${a.id}: covered and padding overlap`);
        const missing: string[] = [];
        for (const w of d.warnings ?? []) (w.startsWith('links to ') ? missing : problems).push(`${a.id}: ${w}`);
        for (const l of d.links ?? []) if (!ex.asset(l.id)) problems.push(`${a.id}: kept a link to missing ${l.id}`);
        // The unfiltered links: every absent target is optional by design or one of the known, warned cases.
        for (const l of await unfilteredLinks(ex, a.id))
          if (!ex.asset(l.id) && !l.optional && !missing.includes(`${a.id}: links to ${l.id} (${l.rel}), which this ROM does not have`))
            problems.push(`${a.id}: silently dropped required link ${l.id}`);
        missingAll.push(...missing);
      }
      expect(problems).toEqual([]);
      expect(missingAll.sort()).toEqual([...knownMissing(v)].sort());
      if (v === 'ects') expect(counts).toEqual(ECTS_COUNTS);
      else if (v === 'us' || v === 'eu') expect(counts).toEqual(US_COUNTS);
      else expect(Object.keys(counts).sort()).toEqual(Object.keys(US_COUNTS).sort());
    });

    {
      it('claims every non-empty entry of retail banks 05, 0B, 0C, 0D and 15', async () => {
        const ex = await explorer(v);
        const raw = [...ex.assets.values()].filter((a) => typeof a.bank === 'number' && BANKS.includes(a.bank) && !IDS.has(a.format)).map((a) => a.id);
        expect(raw).toEqual([]);
      });

      it('exports a whole level as JSON', async () => {
        const ex = await explorer(v);
        const files = await ex.export(ex.retailId([0x15, 6, 0])!, 'level-json');
        expect(files.length).toBe(1);
        const d = JSON.parse(files[0].data as string);
        expect(d.level).toBe(6);
        expect(d.zones.length).toBeGreaterThan(0);
        expect(d.pvs.tree.cells.length).toBe(d.pvs.leafCount);
      });

      it('finds the .data tables', async () => {
        const ex = await explorer(v);
        const t = levelDataTables(ex);
        expect(t.warnings).toEqual([]);
        expect(t.skyTextureSets?.length).toBe(v === 'ects' ? 9 : 7); // ECTS has nine sky sets (datatables.ts)
        // ECTS: no LevelHeader.assetList and no gLevelAssetLists (structs.ts, layout 'ects').
        expect(t.levelAssetLists?.length).toBe(v === 'ects' ? undefined : 5);
        // The prototypes' tables are shorter (datatables.ts groupedDefaultsCount).
        expect(t.groupedObjectDefaults?.length).toBe({ us: 114, eu: 114, debug: 113, ects: 104 }[v]);
        // Read at the address versions.ts records (found with findTable from the US table, test/versions.test.ts).
        expect(t.at.gGroupedObjectDefaults).toBe(ex.version.symbols.gGroupedObjectDefaults);
        expect(t.at.gSkyTextureSets).toBe(ex.version.symbols.gSkyTextureSets);
        if (v === 'eu' && hasRom('us')) expect(t.groupedObjectDefaults).toEqual(levelDataTables(await explorer('us')).groupedObjectDefaults);
      });

      it('agrees with the C on counts and cross references', async () => {
        const ex = await explorer(v);
        for (let level = 0; level < 69; level++) {
          const d = await loadLevelData(ex, level);
          expect(d.warnings.filter((w) => !knownMissing(v).includes(w)), `level ${level}`).toEqual([]);
          if (!d.header) continue;
          // gLevelTaskIds holds LevelHeader.taskCount ids (collision_loadMapSettings).
          expect(d.taskIds.length, `level ${level} tasks`).toBe(d.header.taskCount);
          // Link group members of kind 2 index the grouped objects, kind 3 the aim points.
          for (const g of d.linkGroups)
            for (const m of g.members) {
              if (m.kind === 2) expect(m.index, `level ${level} link`).toBeLessThan(d.groupedObjects.length);
              if (m.kind === 3) expect(m.index, `level ${level} link`).toBeLessThan(d.aimPoints.length);
            }
          // Grouped spawns with displayList NULL take their settings from gGroupedObjectDefaults[modelId]
          // (level_spawnObjects); everything else from the record.
          const defaults = levelDataTables(ex).groupedObjectDefaults!;
          for (const o of d.groupedObjects) {
            if (o.displayList !== 0) {
              expect(o.settingsFrom).toBe('record');
              continue;
            }
            const g = defaults[o.modelId];
            expect(o.settingsFrom, `level ${level} grouped ${o.index}`).toBe('gGroupedObjectDefaults');
            expect([o.hasShadow, o.shadowSize, o.cullRadiusXZ, o.cullRadiusY, o.flags, o.effectFlags, o.drawDistance]).toEqual([
              g.hasShadow, g.shadowSize, g.cullRadiusXZ, g.cullRadiusY, g.flags, g.effectFlags, g.drawDistance,
            ]);
            expect((o.state! & ~4) >>> 0).toBe(g.state & ~8 & ~4);
          }
          for (const o of d.objects) expect(o.settingsFrom).toBe('record');
          // zone_loadObjects clears data3 of sound and tune channel zones.
          for (const z of d.zones) if (z.type === 2 || z.type === 7) expect(z.data3).toBe(0);
          // Spawn point links stay inside the table (the ECTS layout has no link).
          for (const s of d.spawnPoints) if (s.link !== null) expect(s.link, `level ${level} spawn link`).toBeLessThan(d.spawnPoints.length);
          // Textured skies have their sky data.
          if (d.header.skyMode === 4) expect(d.sky, `level ${level} sky`).not.toBeNull();
          // The bitmap's decoding tree fits the size the code table asks for.
          if (d.pvsCodes) expect(d.pvsCodes.treeNodes * 6).toBe(d.pvsCodes.treeBytes);
          // The quadtree rebuilt from the level geometry has exactly as many leaves and nodes as the bitmap has
          // rows and columns (the counts the bitmap decode infers from its stream).
          if (d.pvs) {
            expect(d.pvs.tree, `level ${level} quadtree`).not.toBeNull();
            expect(d.pvs.tree!.cells.length, `level ${level} leaves`).toBe(d.pvs.leafCount);
            expect(d.pvs.tree!.nodes.length, `level ${level} nodes`).toBe(d.pvs.nodeCount);
          }
        }
      });
    }
  });
}
