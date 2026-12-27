// Print a US bank-06 inventory. Only coordinates, source references and route IDs leave memory.
import { readdirSync, readFileSync } from 'node:fs';
import { Explorer } from '../../../viewer/src/core/explorer.ts';
import { loadRom } from '../../../viewer/src/core/rom.ts';
import { looksLikeSeqFile, parseSeqFile } from '../../../viewer/src/formats/cutscene/seqfile.ts';
import { newParts, readTriggerZones } from '../../../viewer/src/formats/leveldata/structs.ts';
import { BANK, PLACEMENT } from '../../../viewer/src/formats/leveldata/level.ts';
import { taskScript, type TaskScriptValue } from '../../../viewer/src/formats/script/index.ts';

const [rom] = process.argv.slice(2);
if (!rom) throw new Error('usage: node port/oracle/story/index.mts ROM');
const loaded = await loadRom(readFileSync(rom));
if (loaded.version.id !== 'us') throw new Error('expected the US ROM');
const ex = new Explorer(loaded, [taskScript]);
type Entry = {map: number, seq: number, tasks: string[], zones: number[], chains: string[], menu: Set<string>, uses: string[], routes: string[]};
const files = new Map<string, Entry>();
const chains: {map: number, from: number, to: number}[] = [];
for (const asset of ex.assets.values()) {
  if (asset.bank !== 6 || asset.path?.length !== 3) continue;
  const bytes = ex.unpacked(asset.id);
  if (!bytes.length) continue;
  if (!looksLikeSeqFile(bytes)) throw new Error('bad sequence ' + asset.id);
  const parsed = parseSeqFile(bytes);
  if (parsed.warnings.length) throw new Error('bad sequence ' + asset.id);
  const [, map, seq] = asset.path;
  // Command 0x1e chains within the runtime level. For generic files (37) that
  // level is known only during play. The first four event records are headers.
  for (const track of parsed.file.events) {
    for (const event of track?.slice(4) ?? []) {
      if (event.type === 5 && event.value === 0x1e && map !== 37) chains.push({map, from: seq, to: event.a4});
    }
  }
  files.set(asset.id, {map, seq, tasks: [], zones: [], chains: [], menu: new Set(), uses: [], routes: []});
}
const chapters = JSON.parse(readFileSync(new URL('../chapter_select_us.json', import.meta.url), 'utf8'));
const menusByTask = new Map<number, string[]>();
for (const c of chapters.cases) {
  const task = c.launch[2]; // Runtime task observed after a real chapter selection.
  const menus = menusByTask.get(task) ?? [];
  menus.push(c.menu.join('/'));
  menusByTask.set(task, menus);
}
for (const asset of ex.assets.values()) {
  if (asset.format !== 'taskscript') continue;
  const script = (await ex.decode(asset.id)).value as TaskScriptValue;
  for (const i of script.insns) {
    const file = files.get(i.call?.link?.id ?? '');
    if (file) {
      file.tasks.push(`${script.task}@0x${i.off.toString(16)}/${i.call!.opcode}`);
      for (const menu of menusByTask.get(script.task) ?? []) file.menu.add(menu);
    }
  }
}
const byKey = new Map([...files.values()].map(row => [`${row.map}/${row.seq}`, row]));
for (const edge of chains) {
  const row = byKey.get(`${edge.map}/${edge.to}`);
  const source = `${edge.map}/${edge.from}`;
  if (row && !row.chains.includes(source)) row.chains.push(source);
}
function find(map: number, seq: number) {
  const row = byKey.get(`${map}/${seq}`);
  if (!row) throw new Error(`missing sequence file ${map}/${seq}`);
  return row;
}

for (const asset of ex.assets.values()) {
  if (asset.bank !== BANK.placement || asset.path?.length !== 3 || asset.path[2] !== PLACEMENT.zones) continue;
  const parts = newParts();
  for (const zone of readTriggerZones(ex.unpacked(asset.id), parts)) {
    if (zone.typeName === 'ZONE_TYPE_CUTSCENE') byKey.get(`${asset.path[1]}/${zone.data1}`)?.zones.push(zone.index);
  }
  if (parts.warnings.length) throw new Error('bad trigger zones ' + asset.id);
}

// Read the source tables that save_playModeIntro and save_updateResultsScreen use.
const source = readFileSync(new URL('../../../conker/src/game/Save/FrontEnd/frontend.c', import.meta.url), 'utf8');
for (const table of ['gModeIntroCues', 'gModeResultCues']) {
  const rows = source.match(new RegExp(table + '\\[6\\] = \\{([^;]+)\\};'))?.[1];
  const cues = [...(rows ?? '').matchAll(/\{\s*(\d+),\s*(\d+),\s*(\d+)\s*\}/g)];
  if (cues.length !== 6) throw new Error('check the mode cue table ' + table);
  for (const [i, cue] of cues.entries()) {
    for (const id of new Set([cue[2], cue[3]])) find(+cue[1], +id).uses.push(`${table}[${i}]`);
  }
}
find(29, 1).uses.push('save_updateMenuPages');
const catalogFiles = readdirSync(new URL('.', import.meta.url)).filter(name => name.endsWith('.json')).sort();
const routeIds = new Set<string>();
for (const name of catalogFiles) {
  const catalog = JSON.parse(readFileSync(new URL(name, import.meta.url), 'utf8'));
  if (catalog.version !== 1) throw new Error(`${name}: unsupported story measurement version`);
  for (const c of catalog.cases) {
    if (routeIds.has(c.id)) throw new Error(`duplicate story route ${c.id}`);
    routeIds.add(c.id);
    for (const interval of c.intervals) {
      const [map, seq] = interval.file;
      find(map, seq).routes.push(c.id + (interval.finish ? '#natural' : '#open'));
    }
  }
}
const movies = JSON.parse(readFileSync(new URL('movies/catalog.json', import.meta.url), 'utf8'));
if (movies.version !== 1) throw new Error('unsupported movie story catalog version');
for (const c of movies.cases) {
  if (routeIds.has(c.id)) throw new Error(`duplicate story route ${c.id}`);
  routeIds.add(c.id);
  for (const interval of c.intervals) {
    const row = find(...interval.file as [number, number]);
    const witness = `${c.id}@${interval.start.at[0]}#${interval.end_kind}`;
    if (interval.context === 'story') row.routes.push(witness);
    else row.uses.push(`${witness}:${interval.context}`);
  }
}

if (files.size !== 483 || new Set([...files.values()].map(r => r.map)).size !== 50)
  throw new Error('unexpected US bank-06 census');
console.log('file_map\tsequence\treachability\ttask@offset/opcode\tzone_index\tchain_from\tother_trigger\ttask_menu_candidate\tstory_route');
for (const row of [...files.values()].sort((a, b) => a.map - b.map || a.seq - b.seq)) {
  const status = row.routes.length ? 'story-observed' : row.uses.length ? 'non-story-trigger' : 'unresolved';
  console.log([row.map, row.seq, status, row.tasks.join(',') || '-', row.zones.join(',') || '-', row.chains.join(',') || '-',
    row.uses.join(',') || '-', [...row.menu].join(',') || '-', row.routes.join(',') || '-'].join('\t'));
}
