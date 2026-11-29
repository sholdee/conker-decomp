// The spawn banks:
//   0x0E  spawn records: SpawnRecord[] per level, appended to the base records by level_loadSpawnTable
//   0x10  spawn paths: one PathTableEntry per level record, then the PathPoint arrays (level_allocSpawnPaths)
//   0x12  spawn table data: per model type, the sound-command table gSpawnModelData (level_collectSpawnModelTypes)
// src: src/game/Level/SpawnTable/spawntable.c. Layouts: include/structs.h:SpawnRecord, PathPoint; the C's
// PathTableEntry {s32 offset; s32 count;} (spawntable.c).

import type { FormatModule } from '../../core/format.ts';
import { CHARACTER_TYPE, LEVEL_ID } from '../../gen/names.ts';
import { prettyEnum } from '../../core/banks.ts';
import { bankAssetId, entryIndex, inBank } from '../datakit/bank.ts';
import { baseName, csvFile, jsonFile, objFile } from '../datakit/export.ts';
import {
  readSoundTable,
  readSpawnPaths,
  readSpawnRecords,
  SPAWN_RECORD_SIZE,
  type SoundCommand,
  type SpawnPathTable,
  type SpawnRecord,
} from './decode.ts';

export type { SpawnRecord, SpawnPathTable, SoundCommand } from './decode.ts';

const levelLabel = (i: number) => (LEVEL_ID[i] ? prettyEnum(LEVEL_ID[i]) : `level ${i}`);

export interface SpawnRecordsValue {
  level: number;
  levelName?: string;
  records: SpawnRecord[];
  /** Model types used, with the bank 0x12 sound table each one loads (if any). */
  types: { type: number; name?: string; count: number; soundTable?: string }[];
  /** The level's spawn paths (bank 0x10), by record, for the plot. */
  paths?: SpawnPathTable;
}

// src: src/game/Level/SpawnTable/spawntable.c:level_loadSpawnTable - rom_loadPathInto(..., 2, 0xE, levelId)
export const spawnRecords: FormatModule<SpawnRecordsValue> = {
  id: 'spawnrecords',
  label: 'Level spawn records (SpawnRecord[])',
  category: 'levels',
  match: (a, ex) => inBank(a, ex, 0x0e, 1),
  describe: (a) => ({ label: `Spawn records · ${levelLabel(entryIndex(a))}`, name: LEVEL_ID[entryIndex(a)] }),
  decode(b, a, ex) {
    const level = entryIndex(a);
    const warnings: string[] = [];
    const { records, rest } = readSpawnRecords(b);
    if (rest) warnings.push(`${rest} bytes after the last SpawnRecord`);
    const by = new Map<number, number>();
    for (const r of records) by.set(r.type, (by.get(r.type) ?? 0) + 1);
    const types = [...by]
      .sort((x, y) => x[0] - y[0])
      .map(([type, count]) => ({
        type,
        name: CHARACTER_TYPE[type],
        count,
        // src: spawntable.c:level_collectSpawnModelTypes - only ids < 0xBB load a table
        soundTable: type < 0xbb ? bankAssetId(ex, 0x12, type) : undefined,
      }));
    let paths: SpawnPathTable | undefined;
    const pid = bankAssetId(ex, 0x10, level);
    if (pid) {
      try {
        paths = readSpawnPaths(ex.unpacked(pid), records.length, [], []);
      } catch (e) {
        warnings.push(`spawn paths: ${(e as Error).message}`);
      }
    }
    const links: { id: string; rel: string }[] = [];
    if (pid) links.push({ id: pid, rel: 'spawn paths (bank 0x10)' });
    const geo = bankAssetId(ex, 0x04, level);
    if (geo) links.push({ id: geo, rel: 'level geometry' });
    const graph = bankAssetId(ex, 0x19, level);
    if (graph) links.push({ id: graph, rel: 'path graph' });
    for (const t of types) {
      const m = bankAssetId(ex, 0x01, t.type);
      if (m) links.push({ id: m, rel: `model ${t.name ? prettyEnum(t.name) : t.type}` });
      if (t.soundTable) links.push({ id: t.soundTable, rel: `sounds of ${t.name ? prettyEnum(t.name) : t.type}` });
    }
    return {
      value: { level, levelName: LEVEL_ID[level], records, types, paths },
      covered: [{ start: 0, end: records.length * SPAWN_RECORD_SIZE }],
      warnings: warnings.length ? warnings : undefined,
      links,
    };
  },
  exporters: [
    { id: 'json', label: 'JSON', run: (v, a) => [jsonFile(`${baseName(a)}_spawn_records.json`, { ...v, paths: undefined })] },
    { id: 'csv', label: 'CSV', run: (v, a) => [csvFile(`${baseName(a)}_spawn_records.csv`, v.records as unknown as Record<string, unknown>[])] },
    {
      id: 'obj',
      label: 'OBJ points',
      run: (v, a) => [objFile(`${baseName(a)}_spawn_records.obj`, v.records.map((r) => [r.x, r.y, r.z]), [], `spawn records of ${v.levelName ?? v.level}`)],
    },
  ],
};

export interface SpawnPathsValue extends SpawnPathTable {
  level: number;
  levelName?: string;
  /** Records of bank 0x0E for the same level (positions, for the plot). */
  records?: { index: number; x: number; z: number; type: number; typeName?: string; unique_id: number }[];
}

// src: src/game/Level/SpawnTable/spawntable.c:level_allocSpawnPaths - rom_loadPathTo(&table, 2, 0x10, levelId)
export const spawnPaths: FormatModule<SpawnPathsValue> = {
  id: 'spawnpaths',
  label: 'Level spawn paths (PathTableEntry[] + PathPoint[])',
  category: 'levels',
  match: (a, ex) => inBank(a, ex, 0x10, 1),
  describe: (a) => ({ label: `Spawn paths · ${levelLabel(entryIndex(a))}`, name: LEVEL_ID[entryIndex(a)] }),
  decode(b, a, ex) {
    const level = entryIndex(a);
    const warnings: string[] = [];
    let count: number | undefined;
    let recs: SpawnRecord[] | undefined;
    const rid = bankAssetId(ex, 0x0e, level);
    if (rid) {
      recs = readSpawnRecords(ex.unpacked(rid)).records;
      count = recs.length;
    } else warnings.push('no spawn records for this level; table length taken from the first path offset');
    const used: boolean[] = new Array(b.length).fill(false);
    const t = readSpawnPaths(b, count, used, warnings);
    const covered = runs(used);
    // Padding is only the zero fill after the last referenced byte, shorter than 16 bytes and ending at the
    // file end (the files are padded to 16 bytes). Any other unreferenced range, zero or not, is a warning.
    let last = used.lastIndexOf(true) + 1;
    const padding: { start: number; end: number }[] = [];
    if (last > 0 && b.length - last < 16 && b.subarray(last).every((x) => x === 0)) {
      if (last < b.length) padding.push({ start: last, end: b.length });
    } else last = b.length;
    const gaps = runs(used.slice(0, last).map((u) => !u));
    if (gaps.length)
      warnings.push(
        `${gaps.reduce((n, g) => n + g.end - g.start, 0)} unreferenced bytes (not tail padding): ` +
          gaps.slice(0, 8).map((g) => `0x${g.start.toString(16)}-0x${g.end.toString(16)}`).join(', ') +
          (gaps.length > 8 ? ', ...' : ''),
      );
    const links = rid ? [{ id: rid, rel: 'spawn records (bank 0x0E)' }] : [];
    return {
      value: {
        level,
        levelName: LEVEL_ID[level],
        ...t,
        records: recs?.map((r) => ({ index: r.index, x: r.x, z: r.z, type: r.type, typeName: r.typeName, unique_id: r.unique_id })),
      },
      covered,
      padding,
      warnings: warnings.length ? warnings : undefined,
      links,
    };
  },
  exporters: [
    { id: 'json', label: 'JSON', run: (v, a) => [jsonFile(`${baseName(a)}_spawn_paths.json`, { ...v, records: undefined })] },
    {
      id: 'csv',
      label: 'CSV',
      run: (v, a) => [
        csvFile(
          `${baseName(a)}_spawn_paths.csv`,
          v.paths.flatMap((p) => p.points.map((q, k) => ({ record: p.record, point: k, x: q.x, y: q.y, z: q.z, param: q.param }))),
          ['record', 'point', 'x', 'y', 'z', 'param'],
        ),
      ],
    },
    {
      id: 'obj',
      label: 'OBJ lines',
      run: (v, a) => {
        const verts: [number, number, number][] = [];
        const lines: number[][] = [];
        for (const p of v.paths) {
          // point 0 is the centre; the waypoints form the route
          const l: number[] = [];
          for (const q of p.points.slice(1)) l.push(verts.push([q.x, q.y, q.z]) - 1);
          if (l.length) lines.push(l);
        }
        return [objFile(`${baseName(a)}_spawn_paths.obj`, verts, lines, `spawn paths of ${v.levelName ?? v.level} (waypoints, centres omitted)`)];
      },
    },
  ],
};

export interface SoundTableValue {
  type: number;
  typeName?: string;
  sounds: SoundCommand[];
}

// src: src/game/Level/SpawnTable/spawntable.c:level_collectSpawnModelTypes - rom_loadPathTo(&data, 2, 0x12, id)
export const spawnSounds: FormatModule<SoundTableValue> = {
  id: 'spawnsounds',
  label: 'Model sound table (gSpawnModelData)',
  category: 'data',
  match: (a, ex) => inBank(a, ex, 0x12, 1),
  describe: (a) => {
    const t = entryIndex(a);
    return { label: `Model sound table · ${CHARACTER_TYPE[t] ? prettyEnum(CHARACTER_TYPE[t]) : t}`, name: CHARACTER_TYPE[t] };
  },
  decode(b, a, ex) {
    const type = entryIndex(a);
    const sounds = readSoundTable(b);
    const m = bankAssetId(ex, 0x01, type);
    return {
      value: { type, typeName: CHARACTER_TYPE[type], sounds },
      covered: [{ start: 0, end: sounds.length * 4 }],
      warnings: b.length % 4 ? [`${b.length % 4} bytes after the last word`] : undefined,
      links: m ? [{ id: m, rel: 'model' }] : undefined,
    };
  },
  exporters: [
    { id: 'json', label: 'JSON', run: (v, a) => [jsonFile(`${baseName(a)}_sounds.json`, v)] },
    { id: 'csv', label: 'CSV', run: (v, a) => [csvFile(`${baseName(a)}_sounds.csv`, v.sounds as unknown as Record<string, unknown>[])] },
  ],
};

function runs(used: boolean[]): { start: number; end: number }[] {
  const out: { start: number; end: number }[] = [];
  for (let i = 0; i < used.length; ) {
    if (!used[i]) {
      i++;
      continue;
    }
    let j = i;
    while (j < used.length && used[j]) j++;
    out.push({ start: i, end: j });
    i = j;
  }
  return out;
}
