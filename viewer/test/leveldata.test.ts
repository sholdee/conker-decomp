// Level data formats (banks 0x05, 0x0B, 0x0C, 0x0D, 0x15): every asset of them decodes on every local ROM, with no
// warnings and every byte accounted for.

import { describe, expect, it } from 'vitest';
import { rangeBytes } from '../src/core/bytes.ts';
import { LEVELDATA_FORMATS, loadLevelData } from '../src/formats/leveldata/index.ts';
import { levelDataTables } from '../src/formats/leveldata/datatables.ts';
import { decodePvs, pvsStride } from '../src/formats/leveldata/pvs.ts';
import { newParts } from '../src/formats/leveldata/structs.ts';
import { zoneShape } from '../src/formats/leveldata/plot.ts';
import { ALL, explorer, hasRom } from './roms.ts';

const IDS = new Set(LEVELDATA_FORMATS.map((f) => f.id));
const BANKS = [0x05, 0x0b, 0x0c, 0x0d, 0x15];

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
      for (const a of ex.assets.values()) {
        if (!IDS.has(a.format)) continue;
        counts[a.format] = (counts[a.format] ?? 0) + 1;
        const d = await ex.decode(a);
        const len = ex.unpacked(a).length;
        const cov = rangeBytes([...d.covered, ...(d.padding ?? [])]);
        if (cov !== len) problems.push(`${a.id}: covers ${cov} of ${len}`);
        if (rangeBytes(d.covered) + rangeBytes(d.padding ?? []) !== cov) problems.push(`${a.id}: covered and padding overlap`);
        for (const w of d.warnings ?? []) problems.push(`${a.id}: ${w}`);
        for (const l of d.links ?? []) if (!ex.asset(l.id)) problems.push(`${a.id}: link to missing ${l.id}`);
      }
      expect(problems).toEqual([]);
      if (v === 'ects') {
        // ECTS banks are shifted and some layouts differ: not claimed yet.
        expect(counts).toEqual({});
        return;
      }
      if (v === 'us' || v === 'eu') expect(counts).toEqual(US_COUNTS);
      else expect(Object.keys(counts).sort()).toEqual(Object.keys(US_COUNTS).sort());
    });

    if (v !== 'ects') {
      it('claims every non-empty entry of banks 05, 0B, 0C, 0D and 15', async () => {
        const ex = await explorer(v);
        const raw = [...ex.assets.values()].filter((a) => a.path && BANKS.includes(a.path[0]) && !IDS.has(a.format)).map((a) => a.id);
        expect(raw).toEqual([]);
      });

      it('exports a whole level as JSON', async () => {
        const ex = await explorer(v);
        const files = await ex.export('t/21/6/0', 'level-json');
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
        expect(t.skyTextureSets?.length).toBe(7);
        expect(t.levelAssetLists?.length).toBe(5);
      });

      it('agrees with the C on counts and cross references', async () => {
        const ex = await explorer(v);
        for (let level = 0; level < 69; level++) {
          const d = await loadLevelData(ex, level);
          expect(d.warnings, `level ${level}`).toEqual([]);
          if (!d.header) continue;
          // gLevelTaskIds holds LevelHeader.taskCount ids (collision_loadMapSettings).
          expect(d.taskIds.length, `level ${level} tasks`).toBe(d.header.taskCount);
          // Link group members of kind 2 index the grouped objects, kind 3 the aim points.
          for (const g of d.linkGroups)
            for (const m of g.members) {
              if (m.kind === 2) expect(m.index, `level ${level} link`).toBeLessThan(d.groupedObjects.length);
              if (m.kind === 3) expect(m.index, `level ${level} link`).toBeLessThan(d.aimPoints.length);
            }
          // Spawn point links stay inside the table.
          for (const s of d.spawnPoints) expect(s.link, `level ${level} spawn link`).toBeLessThan(d.spawnPoints.length);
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
