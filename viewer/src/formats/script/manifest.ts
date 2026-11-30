// The task manifest gTaskManifest in the game's .data: one ResourceDescriptor per task id (the index into
// bank 0x14). Names are game text: they are shown in the browser, never written to the repository.
//
// src: src/game/Script/CmdTables/cmdtables.c:gTaskManifest, include/conker/script.h:ResourceDescriptor
//      { char *name; s32 packedId; u16 levelId; u16 packedSpawnPoint; u16 *dependencies; u16 *relatedDependencies; }
// src: src/game/Script/TaskTable/tasktable.c - script_getTaskLevel / script_getTaskSpawnPoint (& 0xFFF) /
//      script_findTaskIndex ((packedId & 0x1FFFFFFF) + 1) / script_areTaskDepsDone (lists end in RESOURCE_LIST_END)
// The handler tables gScriptStartHandlers.. follow the manifest directly (cmdtables.c), so the manifest is the
// RESOURCE_COUNT records before gScriptStartHandlers. Each version records the symbol (core/versions.ts; found
// with findHandlerDispatcher); a ROM without one finds the tables by the dispatcher or by their pattern of null
// entries, and the record count by walking back over valid records. The debug ROM has 8 zero bytes between the
// records and the tables.
//
// ECTS (ROM evidence, no C): its records are 0x1C bytes, { name; packedId; u16 levelId; u16 packedSpawnPoint;
// u16 unkC; u16 unkE; u32 unk10; u16 *dependencies; u16 *relatedDependencies; }, and its game .data is stored
// flat in the ROM at VRAM = ROM + 0x7FE59470. Evidence: six lui/addiu pairs in its game code load 0x8006D40C
// = ROM 0x213F9C + 0x7FE59470, where a run of 180 such records starts (its bank 0x15 has 180 tasks); under that
// mapping every list pointer lands on a 0xFFFF-terminated list and every name on a NUL-terminated string, and
// levelId / packedSpawnPoint equal the US record of the same name for 101 of the 107 names both share.

import { u16, u32 } from '../../core/bytes.ts';
import type { Explorer } from '../../core/explorer.ts';

export interface TaskInfo {
  index: number;
  name?: string;
  packedId: number;
  /** (packedId & 0x1FFFFFFF) + 1, the id script_findTaskIndex matches. */
  id: number;
  /** packedId bits 29-31. Bit 31 (4): the debug task menu draws a "." line above the task
   *  (src: game/Debug/TaskMenu/taskmenu.c, the only caller of script_getTaskPackedId). Bits 29-30 are never read. */
  idFlags: number;
  levelId: number;
  packedSpawnPoint: number;
  spawnPoint: number;
  dependencies: number[];
  relatedDependencies: number[];
  /** ECTS only: the record's extra fields at 0xC, 0xE and 0x10 (meaning unknown; unkC is often levelId). */
  unkC?: number;
  unkE?: number;
  unk10?: number;
}

export interface TaskManifest {
  /** VRAM of gTaskManifest and of gScriptStartHandlers (the tables the dispatcher loads). */
  vram: number;
  handlersVram: number;
  tasks: TaskInfo[];
}

/** A ResourceDescriptor layout: record size and the offsets of its two list pointers. */
interface Layout {
  rec: number;
  deps: number;
  related: number;
  /** ECTS: the extra fields unkC (u16), unkE (u16), unk10 (u32). */
  extra?: boolean;
}
// src: include/conker/script.h:ResourceDescriptor (US, EU, debug)
const RETAIL: Layout = { rec: 0x14, deps: 12, related: 16 };
const ECTS: Layout = { rec: 0x1c, deps: 20, related: 24, extra: true };
const RESOURCE_LIST_END = 0xffff;
// Null entries of gScriptStartHandlers, gScriptEndHandlers, gScriptQueryHandlers, gScriptCommandHandlers (cmdtables.c).
const NULLS = [
  '101111001101100',
  '101111001111100',
  '000000000000100',
  '000000000000100',
].join('');

const cache = new WeakMap<Explorer, TaskManifest | null>();

/** The manifest of this ROM, or undefined if this version's .data layout is not known. */
export function taskManifest(ex: Explorer): TaskManifest | undefined {
  if (!cache.has(ex)) {
    let m: TaskManifest | null = null;
    try {
      m = readManifest(ex) ?? null;
    } catch {
      m = null;
    }
    cache.set(ex, m);
  }
  return cache.get(ex) ?? undefined;
}

function readManifest(ex: Explorer): TaskManifest | undefined {
  const d = ex.game.data;
  const raw = ex.version.gameRaw;
  const ects = ex.version.id === 'ects' && raw !== undefined;
  const L = ects ? ECTS : RETAIL;
  const REC = L.rec;
  // ex.game.data is the game's .data in every version (ECTS: split from its flat code block by
  // core/gamecode.ts, VRAM 0x80068F90).
  const base = ex.game.dataVram;
  if (!d || base === undefined) return undefined;
  const inData = (p: number) => p >= base && p < base + d.length;
  const list = (p: number): number[] | undefined => {
    if (!inData(p)) return undefined;
    const out: number[] = [];
    for (let o = p - base; o + 2 <= d.length; o += 2) {
      const v = u16(d, o);
      if (v === RESOURCE_LIST_END) return out;
      out.push(v);
      if (out.length > 1024) return undefined;
    }
    return undefined;
  };
  const valid = (o: number): boolean => {
    const name = u32(d, o);
    // The debug prototype has NULL lists in some records (read here as empty).
    const ok = (p: number) => p === 0 || !!list(p);
    return (name === 0 || inData(name)) && u16(d, o + 8) <= 0xff && ok(u32(d, o + L.deps)) && ok(u32(d, o + L.related));
  };
  const walk = (hAt: number): TaskInfo[] => {
    const tasks: TaskInfo[] = [];
    for (let o = hAt - REC; o >= 0; o -= REC) {
      if (!valid(o)) break;
      const name = u32(d, o);
      const packedId = u32(d, o + 4);
      const sp = u16(d, o + 10);
      tasks.push({
        index: 0,
        name: name ? cstr(d, name - base) : undefined,
        packedId,
        id: (packedId & 0x1fffffff) + 1,
        idFlags: packedId >>> 29,
        levelId: u16(d, o + 8),
        packedSpawnPoint: sp,
        spawnPoint: sp & 0xfff,
        dependencies: list(u32(d, o + L.deps)) ?? [],
        relatedDependencies: list(u32(d, o + L.related)) ?? [],
        ...(L.extra ? { unkC: u16(d, o + 12), unkE: u16(d, o + 14), unk10: u32(d, o + 16) } : {}),
      });
    }
    tasks.reverse();
    tasks.forEach((t, i) => (t.index = i));
    return tasks;
  };
  // The handler tables: the recorded address, else the dispatcher's lui/addiu (findHandlerDispatcher).
  const handlers = ex.version.symbols.gScriptStartHandlers ?? findHandlerDispatcher(ex.game.code)?.[0];
  // The records end where the handler tables start (US, EU) or a few zero words before them (debug: 2). ECTS: the
  // tables do not follow its records (0x124 bytes of other data come between), so only the longest run finds them.
  const fromHandlers = (): number | undefined => {
    if (handlers === undefined) return undefined;
    let best: number | undefined;
    let n = 0;
    for (let k = 0; k <= 4; k++) {
      const at = handlers - base - k * 4;
      if (k && u32(d, at) !== 0) break;
      const len = walk(at).length;
      if (len > n) [best, n] = [at, len];
    }
    return best;
  };
  const tries: (() => number | undefined)[] = ects
    ? [() => findLongestRun(d, valid, REC)]
    : [fromHandlers, () => findHandlerTables(d), () => findLongestRun(d, valid, REC)];
  for (const t of tries) {
    const end = t();
    if (end === undefined) continue;
    const tasks = walk(end);
    if (tasks.length >= 16) return { vram: base + end - tasks.length * REC, handlersVram: handlers ?? base + end, tasks };
    if (handlers !== undefined && !ects) return undefined;
  }
  return undefined;
}

/**
 * Finds script_callStartHandler, the script interpreter's handler dispatch, in the game code and returns the four table
 * addresses its lui/addiu pairs load: gScriptStartHandlers, gScriptEndHandlers, gScriptQueryHandlers,
 * gScriptCommandHandlers. The shape is the same in all four ROMs.
 * src: src/game/Script/ScriptInterp/scriptinterp.s:script_callStartHandler (.L150AE108, .L150AE118, .L150AE12C, .L150AE140)
 */
export function findHandlerDispatcher(code: Uint8Array): [number, number, number, number] | undefined {
  // .L150AE140: or $s7,$ra,$zero; lw $t2,0($a0); andi $t3,$t2,0xF000; srl $t3,$t3,12
  const tail = [0x03e0b825, 0x8c8a0000, 0x314bf000, 0x000b5b02];
  for (let o = 0x48; o + 16 <= code.length; o += 4) {
    if (!tail.every((w, i) => u32(code, o + i * 4) === w)) continue;
    const at = o - 0x48;
    const out: number[] = [];
    // the lui $v1 / addiu $v1,$v1 pairs at words 0, 4, 9 and 14 of the function
    for (const k of [0, 4, 9, 14]) {
      const lui = u32(code, at + k * 4);
      const addiu = u32(code, at + k * 4 + 4);
      if (lui >>> 16 !== 0x3c03 || addiu >>> 16 !== 0x2463) break;
      out.push((((lui & 0xffff) << 16) + ((addiu << 16) >> 16)) >>> 0);
    }
    if (out.length === 4) return out as [number, number, number, number];
  }
  return undefined;
}

function cstr(d: Uint8Array, o: number): string {
  let s = '';
  for (let i = o; i < d.length && d[i] !== 0 && s.length < 256; i++) s += String.fromCharCode(d[i]);
  return s;
}

/** Finds the four 15-entry handler tables by where their null entries are. */
function findHandlerTables(d: Uint8Array): number | undefined {
  outer: for (let at = 0; at + 60 * 4 <= d.length; at += 4) {
    let top = -1;
    for (let k = 0; k < 60; k++) {
      const w = u32(d, at + k * 4);
      const isNull = NULLS[k] === '1';
      if (isNull !== (w === 0)) continue outer;
      if (!isNull) {
        if (w & 3) continue outer;
        if (top === -1) top = w >>> 20;
        else if (w >>> 20 !== top) continue outer;
      }
    }
    return at;
  }
  return undefined;
}

/** Fallback: the end of the longest run of valid records (at least 150), i.e. where the handler tables start. */
function findLongestRun(d: Uint8Array, valid: (o: number) => boolean, REC: number): number | undefined {
  const run = new Map<number, number>();
  let best = 0;
  let bestEnd: number | undefined;
  for (let o = d.length - REC - (d.length % 4); o >= 0; o -= 4) {
    if (!valid(o)) continue;
    const n = 1 + (run.get(o + REC) ?? 0);
    run.set(o, n);
    if (n > best) {
      best = n;
      bestEnd = o + n * REC;
    }
  }
  return best >= 150 ? bestEnd : undefined;
}
