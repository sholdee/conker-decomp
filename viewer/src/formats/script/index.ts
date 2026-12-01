// The script banks:
//   0x14  task scripts: one task per id (script_loadTask: rom_loadPath(&size, 2, 20, id)), disassembled
//   0x08  task tables: the front end's scene lists (script_loadResourceTable)
// See vm.ts (the instruction set), disasm.ts (the task file), tasktable.ts and docs/formats/script.md.

import type { FormatModule } from '../../core/format.ts';
import type { Explorer } from '../../core/explorer.ts';
import type { Range } from '../../core/bytes.ts';
import { LEVEL_ID } from '../../gen/names.ts';
import { SCRIPT_OP } from '../../gen/scriptops.ts';
import { prettyEnum } from '../../core/banks.ts';
import { bankAssetId, entryIndex, inBank } from '../datakit/bank.ts';
import { baseName, jsonFile } from '../datakit/export.ts';
import { disassemble, listing, type CallInfo, type Disassembly } from './disasm.ts';
import { taskManifest, type TaskInfo } from './manifest.ts';
import { readTaskTable, type TaskTableFile } from './tasktable.ts';

export type { Disassembly, InsnRow, CallInfo, DataItem } from './disasm.ts';
export type { TaskInfo } from './manifest.ts';

const LEVEL_GENERIC_CUTSCENES = 0x25;

export interface TaskRef {
  index: number;
  name?: string;
  levelId?: number;
  levelName?: string;
  spawnPoint?: number;
  asset?: string;
}

function taskRef(ex: Explorer, index: number): TaskRef {
  const t = taskManifest(ex)?.tasks[index];
  return {
    index,
    name: t?.name,
    levelId: t?.levelId,
    levelName: t ? LEVEL_ID[t.levelId] : undefined,
    spawnPoint: t?.spawnPoint,
    asset: bankAssetId(ex, 0x14, index),
  };
}

export interface TaskScriptValue extends Disassembly {
  task: number;
  info?: TaskInfo;
  levelName?: string;
  dependencies: TaskRef[];
  related: TaskRef[];
}

/** Asset a command refers to, by its class and opcode (see the handlers named in vm.ts CLASSES). */
function commandLink(ex: Explorer, level: number | undefined, c: CallInfo): CallInfo['link'] {
  if (c.id === undefined || (c.name !== 'command' && c.name !== 'query')) return undefined;
  // src: src/game/Script/TaskCmd/taskcmd.c:script_taskCommand, script_taskQuery - `id` is a task id
  // (script_findTask(id), ID_FLAG_BYTE(id))
  if (c.className === 'task') {
    const id = bankAssetId(ex, 0x14, c.id);
    return id ? { id, rel: `task ${c.id}` } : undefined;
  }
  if (c.name !== 'command') return undefined;
  // src: src/game/Script/MusicCmd/musiccmd.c:script_streamCommand - STREAM_CMD_START: mp3_startTrack(track) = bank 0x16 entry
  if (c.className === 'stream' && c.opcode === SCRIPT_OP.STREAM_CMD_START) {
    const id = bankAssetId(ex, 0x16, c.id);
    return id ? { id, rel: `voice stream ${c.id}` } : undefined;
  }
  // src: src/game/Script/CutsceneCmd/cutscenecmd.c:script_cutsceneCommand - every opcode but SET_NO_SKIP names cutscene `id`:
  //   START                cutscene_start(level, id): a[0] overrides the level when there are 3 words and a[0] is
  //                        not an object (0x2000)
  //   CHAIN                gNextCutscene = id + 1, gNextCutsceneMap = level (sequence.c starts gNextCutscene - 1);
  //                        the same a[0] override
  //   START_WITH_CALLBACK  cutscene_start(level, id, callback a[0], a[1]): a[2] overrides the level when there are 5 words
  //   START_GENERIC        cutscene_start(LEVEL_GENERIC_CUTSCENES, id)
  //   CHAIN_GENERIC        gNextCutscene = id + 1, gNextCutsceneMap = LEVEL_GENERIC_CUTSCENES
  // values[] holds the whole command: [packed id, opcode, a[0], a[1], ...]; gScriptCmdWordCount = values.length.
  const op = c.opcode;
  const generic = op === SCRIPT_OP.CUTSCENE_CMD_START_GENERIC || op === SCRIPT_OP.CUTSCENE_CMD_CHAIN_GENERIC;
  const chain = op === SCRIPT_OP.CUTSCENE_CMD_CHAIN || op === SCRIPT_OP.CUTSCENE_CMD_CHAIN_GENERIC;
  const start = op === SCRIPT_OP.CUTSCENE_CMD_START || op === SCRIPT_OP.CUTSCENE_CMD_START_WITH_CALLBACK;
  if (c.className === 'cutscene' && (generic || chain || start)) {
    let lvl: number | null | undefined = generic ? LEVEL_GENERIC_CUTSCENES : level;
    if (op === SCRIPT_OP.CUTSCENE_CMD_START || op === SCRIPT_OP.CUTSCENE_CMD_CHAIN) {
      const a0 = c.values[2];
      if (c.values.length === 3) {
        if (a0 === null) lvl = undefined; // not constant: the level (or the anchor object) is only known at run time
        else if ((a0 & 0xf000) !== 0x2000) lvl = a0;
      }
    } else if (op === SCRIPT_OP.CUTSCENE_CMD_START_WITH_CALLBACK && c.values.length === 5) {
      lvl = c.values[4];
    }
    if (lvl === undefined || lvl === null) return undefined;
    // ECTS keeps each cutscene as a table of files one level deeper: link its first file.
    const file = bankAssetId(ex, 0x06, lvl, c.id);
    const id = file ?? bankAssetId(ex, 0x06, lvl, c.id, 0);
    const verb = chain ? 'chains cutscene' : 'cutscene';
    const rel = `${verb} ${LEVEL_ID[lvl] ? prettyEnum(LEVEL_ID[lvl]) : lvl} / ${c.id}${file ? '' : ' (first file)'}`;
    return id ? { id, rel } : undefined;
  }
  return undefined;
}

export const taskScript: FormatModule<TaskScriptValue> = {
  id: 'taskscript',
  label: 'Task script (IdRecord + bytecode)',
  category: 'scripts',
  match: (a, ex) => inBank(a, ex, 0x14, 1),
  describe(a, ex) {
    const i = entryIndex(a);
    const t = taskManifest(ex)?.tasks[i];
    const lvl = t ? LEVEL_ID[t.levelId] : undefined;
    return {
      label: `Task ${i}${t?.name ? ` · ${t.name}` : ''}${lvl ? ` (${prettyEnum(lvl)})` : ''}`,
      name: `task ${i}`,
    };
  },
  decode(b, a, ex) {
    const task = entryIndex(a);
    const info = taskManifest(ex)?.tasks[task];
    if (b.length === 0) {
      return {
        value: emptyValue(task, info, ex),
        covered: [],
        warnings: ['empty file: the task id has no script (script_loadTask would get no data)'],
      };
    }
    let d: Disassembly;
    try {
      d = disassemble(b, ex.version.id, (c) => commandLink(ex, info?.levelId, c));
    } catch (e) {
      // A layout this decoder does not know (another version): report it, cover nothing.
      return { value: emptyValue(task, info, ex), covered: [], warnings: [`not a task file this decoder knows: ${(e as Error).message}`] };
    }
    const covered: Range[] = [{ start: 0, end: d.codeEnd }];
    const padding: Range[] = [];
    for (const x of d.data) {
      covered.push({ start: x.off, end: x.off + x.len });
      if (x.pad) padding.push({ start: x.off + x.len, end: x.off + x.len + x.pad });
    }
    const links: { id: string; rel: string }[] = [];
    const seen = new Set<string>();
    const add = (id: string | undefined, rel: string) => {
      if (id && !seen.has(id)) {
        seen.add(id);
        links.push({ id, rel });
      }
    };
    const dependencies = (info?.dependencies ?? []).map((x) => taskRef(ex, x));
    const related = (info?.relatedDependencies ?? []).map((x) => taskRef(ex, x));
    for (const r of dependencies) add(r.asset, `needs task ${r.index}${r.name ? ` (${r.name})` : ''}`);
    for (const r of related) add(r.asset, `marks task ${r.index}${r.name ? ` (${r.name})` : ''}`);
    for (const i of d.insns) if (i.call?.link) add(i.call.link.id, i.call.link.rel);
    if (info) {
      add(bankAssetId(ex, 0x04, info.levelId), 'level geometry');
      add(bankAssetId(ex, 0x0e, info.levelId), 'level spawn records');
    }
    return {
      value: { ...d, task, info, levelName: info ? LEVEL_ID[info.levelId] : undefined, dependencies, related },
      covered,
      padding,
      warnings: d.warnings.length ? d.warnings : undefined,
      links,
    };
  },
  exporters: [
    { id: 'json', label: 'JSON', run: (v, a) => [jsonFile(`${baseName(a)}_task.json`, v)] },
    {
      id: 'txt',
      label: 'Listing (.txt)',
      run: (v, a) => {
        if (!v.insns.length) return [{ name: `${baseName(a)}_task.txt`, mime: 'text/plain', data: `; task ${v.task}: empty file\n` }];
        const title = [`task ${v.task}${v.info?.name ? ` "${v.info.name}"` : ''}${v.levelName ? ` level ${v.levelName}` : ''}`, `asset ${a.id}`];
        return [{ name: `${baseName(a)}_task.txt`, mime: 'text/plain', data: listing(v, title) }];
      },
    },
  ],
};

function emptyValue(task: number, info: TaskInfo | undefined, ex: Explorer): TaskScriptValue {
  return {
    header: { TaskID: 0, LoadSection: 0, TaskSize: 0, BSSSize: 0, DataOffset: 0, BssOffset: 0, unkC: 0, InitOffset: 0, RunOffset: 0, PurgeOffset: 0, DoneOffset: 0, unk16: 0, NextTaskPtr: 0, PrevTaskPtr: 0 },
    flags: [],
    entries: [],
    insns: [],
    labels: [],
    data: [],
    codeEnd: 0,
    functions: 0,
    stats: {},
    warnings: [],
    task,
    info,
    levelName: info ? LEVEL_ID[info.levelId] : undefined,
    dependencies: (info?.dependencies ?? []).map((x) => taskRef(ex, x)),
    related: (info?.relatedDependencies ?? []).map((x) => taskRef(ex, x)),
  };
}

export interface TaskTableValue extends Omit<TaskTableFile, 'covered' | 'padding' | 'warnings'> {
  scenes: (TaskTableFile['scenes'][number] & { startScore?: number; tasks: TaskRef[] })[];
}

export const taskTable: FormatModule<TaskTableValue> = {
  id: 'tasktable',
  label: 'Task table (scene list)',
  category: 'scripts',
  match: (a, ex) => inBank(a, ex, 0x08, 2),
  describe: (a) => ({ label: `Task tables · category ${a.path![2]}`, name: `gMenuListCategory ${a.path![2]}` }),
  decode(b, a, ex) {
    let t: TaskTableFile;
    try {
      t = readTaskTable(b, a.path![2]);
    } catch (e) {
      return { value: { category: a.path![2], slots: 0, scenes: [] }, covered: [], warnings: [(e as Error).message] };
    }
    const scenes = t.scenes.map((s) => ({ ...s, startScore: s.unk0[0], tasks: s.dependencies.map((x) => taskRef(ex, x)) }));
    const links: { id: string; rel: string }[] = [];
    const seen = new Set<string>();
    for (const s of scenes)
      for (const r of s.tasks)
        if (r.asset && !seen.has(r.asset)) {
          seen.add(r.asset);
          links.push({ id: r.asset, rel: `task ${r.index}${r.name ? ` (${r.name})` : ''}` });
        }
    return {
      value: { category: t.category, title: t.title, slots: t.slots, scenes },
      covered: t.covered,
      padding: t.padding,
      warnings: t.warnings.length ? t.warnings : undefined,
      links,
    };
  },
  exporters: [{ id: 'json', label: 'JSON', run: (v, a) => [jsonFile(`${baseName(a)}_task_table.json`, v)] }],
};
