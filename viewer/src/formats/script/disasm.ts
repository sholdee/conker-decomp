// Disassembler for one task file of bank 0x14 (an IdRecord header, the script code and its data).
// See vm.ts for the instruction set and docs/formats/script.md for the file layout.

import { u16, u32 } from '../../core/bytes.ts';
import type { VersionId } from '../../core/versions.ts';
import { BUILTIN, BUILTINS, CLASSES, decodeInsn, OP, OPCODES, opcodeName, operandText, type Insn, type Operand } from './vm.ts';

// src: include/structs.h:IdRecord (0x20 bytes) and the TaskID flag defines next to it
export const TASK_FLAG_NAMES: [number, string][] = [
  [0x0400, 'RUN_INIT_ONCE_ONLY'],
  [0x0800, 'DO_NOT_CLEAR_BSS'],
  [0x1000, 'PURGE_BETWEEN_SECTIONS'],
  [0x2000, 'SUSPEND_BETWEEN_SECTIONS'],
  [0x4000, 'TASK_INIT_PENDING'],
  [0x8000, 'TASK_FINISHED'],
];

export interface TaskHeader {
  TaskID: number;
  LoadSection: number;
  TaskSize: number;
  BSSSize: number;
  DataOffset: number;
  BssOffset: number;
  unkC: number;
  InitOffset: number;
  RunOffset: number;
  PurgeOffset: number;
  DoneOffset: number;
  unk16: number;
  NextTaskPtr: number;
  PrevTaskPtr: number;
}

export interface OperandRow {
  text: string;
  kind: Operand['kind'];
  value: number;
  /** Code offset a code operand refers to. */
  target?: number;
}

/** A builtin call with the words pushed for it (args[0] = the last push). */
export interface CallInfo {
  builtin: number;
  name: string;
  args: string[];
  /** Constant argument values (null when the argument is not a constant). */
  values: (number | null)[];
  /** Command class (bits 12-15 of args[0]) and id (bits 0-11), when args[0] is a constant. */
  cls?: number;
  className?: string;
  id?: number;
  /** args[1], the handler's opcode, when constant. */
  opcode?: number;
  /** The opcode's name (vm.ts opcodeName), when it has one. */
  opcodeName?: string;
  handler?: string;
  /** Asset this command refers to (a task, a voice stream, a cutscene). */
  link?: { id: string; rel: string };
}

export interface InsnRow {
  off: number;
  len: number;
  /** The instruction's bytes as hex. */
  hex: string;
  op: number;
  mnem: string;
  ops: OperandRow[];
  call?: CallInfo;
  /** Function (enter) or entry this instruction starts. */
  label?: string;
}

export interface DataItem {
  /** File offset and offset from the data start (the operand value). */
  off: number;
  dataOff: number;
  len: number;
  kind: 'string' | 'words' | 'bytes';
  text?: string;
  words?: number[];
  /** Zero bytes after the string's terminator (alignment). */
  pad: number;
}

export interface Disassembly {
  header: TaskHeader;
  flags: string[];
  entries: { name: string; off: number }[];
  insns: InsnRow[];
  labels: [number, string][];
  data: DataItem[];
  codeEnd: number;
  functions: number;
  /** Builtin calls by name, and command classes used. */
  stats: Record<string, number>;
  warnings: string[];
}

export function readHeader(b: Uint8Array): TaskHeader {
  return {
    TaskID: u16(b, 0),
    LoadSection: u16(b, 2),
    TaskSize: u16(b, 4),
    BSSSize: u16(b, 6),
    DataOffset: u16(b, 8),
    BssOffset: u16(b, 0xa),
    unkC: u16(b, 0xc),
    InitOffset: u16(b, 0xe),
    RunOffset: u16(b, 0x10),
    PurgeOffset: u16(b, 0x12),
    DoneOffset: u16(b, 0x14),
    unk16: u16(b, 0x16),
    NextTaskPtr: u32(b, 0x18),
    PrevTaskPtr: u32(b, 0x1c),
  };
}

const hexOf = (b: Uint8Array, s: number, e: number) => [...b.subarray(s, e)].map((x) => x.toString(16).padStart(2, '0')).join('');

/**
 * Linear sweep from 0x20 to the data start (DataOffset, or the file end when it is 0): the code is one run
 * of instructions, every entry point lands on an instruction boundary (the tests check this on every ROM).
 * `version` is the ROM version, for the opcode names (vm.ts opcodeName). `link` maps a command to an asset id (or undefined).
 */
export function disassemble(b: Uint8Array, version: VersionId, link?: (c: CallInfo) => CallInfo['link']): Disassembly {
  const warnings: string[] = [];
  if (b.length < 0x20) throw new Error(`task file of ${b.length} bytes is shorter than its 0x20-byte header`);
  const header = readHeader(b);
  const flags = TASK_FLAG_NAMES.filter(([m]) => header.TaskID & m).map(([, n]) => n);
  if (header.TaskID & 0x3ff) warnings.push(`TaskID id bits are 0x${(header.TaskID & 0x3ff).toString(16)} (script_loadTask ORs the id in)`);
  if (header.TaskSize !== b.length) warnings.push(`TaskSize 0x${header.TaskSize.toString(16)} differs from the file size 0x${b.length.toString(16)}`);
  const codeEnd = header.DataOffset || b.length;
  if (codeEnd > b.length || codeEnd < 0x20) throw new Error(`DataOffset 0x${header.DataOffset.toString(16)} is outside the file`);

  // src: scriptinterp.s:script_runTask, jtbl_800885C0 - the five entry points
  const entries = [
    { name: 'start', off: 0x20 },
    { name: 'init', off: header.InitOffset },
    { name: 'run', off: header.RunOffset },
    { name: 'purge', off: header.PurgeOffset },
    { name: 'done', off: header.DoneOffset },
  ];

  const raw: Insn[] = [];
  for (let pc = 0x20; pc < codeEnd; ) {
    const i = decodeInsn(b, pc, codeEnd);
    raw.push(i);
    pc += i.len;
  }
  const starts = new Set(raw.map((i) => i.off));
  for (const e of entries) if (!starts.has(e.off)) warnings.push(`entry ${e.name} at 0x${e.off.toString(16)} is not on an instruction`);

  // Labels: entries, call targets (fn_), jump targets (L_).
  const labels = new Map<number, string>();
  for (const i of raw) {
    if (i.op === OP.CALL && i.ops[0].kind === 'code') labels.set(i.ops[0].value, `fn_${i.ops[0].value.toString(16)}`);
  }
  for (const i of raw) {
    const t = i.op === OP.JMP ? i.ops[0] : i.op === OP.JZ || i.op === OP.JNZ ? i.ops[1] : undefined;
    if (t && t.kind === 'code' && !labels.has(t.value)) labels.set(t.value, `L_${t.value.toString(16)}`);
  }
  for (const e of entries) labels.set(e.off, e.name);
  for (const [off, name] of labels) if (!starts.has(off)) warnings.push(`${name}: target 0x${off.toString(16)} is not on an instruction`);

  const dataRefs = new Set<number>();
  for (const i of raw) for (const o of i.ops) if (o.kind === 'data') dataRefs.add(o.value);
  const data = dataItems(b, codeEnd, dataRefs, warnings);
  const strings = new Map(data.filter((x) => x.kind === 'string').map((x) => [x.dataOff, x.text!]));
  const stats: Record<string, number> = {};
  const insns: InsnRow[] = [];
  let pushes: Operand[] = [];
  let functions = 0;
  for (const i of raw) {
    const ops: OperandRow[] = i.ops.map((o) => ({
      text: operandText(o, i.op, labels),
      kind: o.kind,
      value: o.value,
      target: o.kind === 'code' ? o.value : undefined,
    }));
    if (i.op > 30) warnings.push(`unknown opcode ${i.op} at 0x${i.off.toString(16)}`);
    if (i.ops.some((o) => o.kind === 'bad')) warnings.push(`addressing mode 7 at 0x${i.off.toString(16)}`);
    const row: InsnRow = { off: i.off, len: i.len, hex: hexOf(b, i.off, i.off + i.len), op: i.op, mnem: OPCODES[i.op]?.mnem ?? `.op${i.op}`, ops };
    if (i.op === OP.ENTER) {
      functions++;
      pushes = [];
    }
    if (i.op === OP.PUSH) pushes.push(i.ops[0]);
    if (i.op === OP.CALL) {
      const target = i.ops[0];
      if (target.kind === 'builtin') {
        const call = describeCall(target.value, pushes, labels, strings, version);
        call.link = link?.(call);
        row.call = call;
        stats[call.name] = (stats[call.name] ?? 0) + 1;
        if (call.className) stats[`${call.name}:${call.className}`] = (stats[`${call.name}:${call.className}`] ?? 0) + 1;
      } else stats.subroutine = (stats.subroutine ?? 0) + 1;
      // src: scriptinterp.s:.L150ADFBC - the argument count gScriptPushCount resets at every call
      pushes = [];
    }
    if (i.op === OP.RET || i.op === OP.RETV) pushes = [];
    const lab = labels.get(i.off);
    if (lab) row.label = lab;
    insns.push(row);
  }

  return { header, flags, entries, insns, labels: [...labels].sort((x, y) => x[0] - y[0]), data, codeEnd, functions, stats, warnings };
}

function describeCall(builtin: number, pushes: Operand[], labels: Map<number, string>, strings: Map<number, string>, version: VersionId): CallInfo {
  const args = pushes.slice().reverse();
  const text = (a: Operand) => (a.kind === 'data' && strings.has(a.value) ? JSON.stringify(strings.get(a.value)) : operandText(a, OP.PUSH, labels));
  const call: CallInfo = { builtin, name: BUILTINS[builtin]?.name ?? `builtin_${builtin}`, args: args.map(text), values: args.map((a) => (isConst(a) ? a.value : null)) };
  if (builtin >= BUILTIN.START && builtin <= BUILTIN.COMMAND && args[0] && isConst(args[0])) {
    // src: scriptinterp.s:.L150AE140 - class = (args[0] & 0xF000) >> 12, 0 returns 0; the handler gets args[0] & 0xFFFF0FFF
    const w = args[0].value;
    const cls = (w & 0xf000) >> 12;
    call.cls = cls;
    call.className = CLASSES[cls]?.name;
    call.id = w & 0xfff;
    const kind = builtin === BUILTIN.START ? 'start' : builtin === BUILTIN.END ? 'end' : builtin === BUILTIN.QUERY ? 'query' : 'command';
    call.handler = cls ? CLASSES[cls]?.[kind] ?? '(null handler)' : '(class 0: returns 0)';
    if (builtin >= BUILTIN.QUERY && args[1] && isConst(args[1])) {
      call.opcode = args[1].value;
      call.opcodeName = opcodeName(cls, builtin === BUILTIN.QUERY ? 'query' : 'command', call.opcode, version);
    }
  }
  return call;
}

/** The opcode of a command or query call: its name with the number (`ZONE_CMD_ENABLE (op 0)`), or `op 8`. */
export function opcodeText(c: CallInfo): string | undefined {
  if (c.opcode === undefined) return undefined;
  return c.opcodeName ? `${c.opcodeName} (op ${c.opcode})` : `op ${c.opcode}`;
}

const isConst = (o: Operand) => o.kind === 'imm' || o.kind === 'code' || o.kind === 'builtin';

// Debug strings use ANSI colour escapes (ESC [ .. m), so ESC counts as text.
const printable = (c: number) => (c >= 0x20 && c < 0x7f) || c === 0x0a || c === 0x09 || c === 0x1b;

/** Splits the data region at the offsets operands refer to; NUL-terminated text becomes a string item. */
function dataItems(b: Uint8Array, start: number, refs: Set<number>, warnings: string[]): DataItem[] {
  const end = b.length;
  if (start >= end) return [];
  const cuts = [...new Set([0, ...refs])].filter((r) => r >= 0 && start + r < end).sort((x, y) => x - y);
  for (const r of refs) if (start + r >= end || r < 0) warnings.push(`data operand 0x${r.toString(16)} is outside the data`);
  const out: DataItem[] = [];
  for (let k = 0; k < cuts.length; k++) {
    const s = start + cuts[k];
    const e = k + 1 < cuts.length ? start + cuts[k + 1] : end;
    let n = s;
    while (n < e && b[n] !== 0 && printable(b[n])) n++;
    if (n > s && n < e && b[n] === 0) {
      let p = n + 1;
      while (p < e && b[p] === 0) p++;
      if (p === e) {
        out.push({ off: s, dataOff: cuts[k], len: n + 1 - s, kind: 'string', text: String.fromCharCode(...b.subarray(s, n)), pad: e - n - 1 });
        continue;
      }
    }
    if ((e - s) % 4 === 0 && s % 2 === 0) {
      const words: number[] = [];
      for (let o = s; o < e; o += 4) words.push(u32(b, o));
      out.push({ off: s, dataOff: cuts[k], len: e - s, kind: 'words', words, pad: 0 });
    } else out.push({ off: s, dataOff: cuts[k], len: e - s, kind: 'bytes', words: [...b.subarray(s, e)], pad: 0 });
  }
  return out;
}

/** The .txt listing. */
export function listing(d: Disassembly, title: string[]): string {
  const h = (n: number, w = 4) => n.toString(16).padStart(w, '0');
  const out: string[] = title.map((t) => `; ${t}`);
  const hd = d.header;
  out.push(`; TaskID 0x${h(hd.TaskID)} (${d.flags.join(' | ') || 'no flags'})  TaskSize 0x${h(hd.TaskSize)}  BSSSize 0x${h(hd.BSSSize)}  DataOffset 0x${h(hd.DataOffset)}`);
  out.push(`; entries: ${d.entries.map((e) => `${e.name} 0x${h(e.off)}`).join(', ')}`);
  out.push('');
  for (const i of d.insns) {
    if (i.label) out.push(`${i.op === OP.ENTER ? '\n' : ''}${i.label}:`);
    let line = `  ${h(i.off)}  ${i.hex.padEnd(16)} ${i.mnem.padEnd(6)} ${i.ops.map((o) => o.text).join(', ')}`;
    if (i.call) {
      const c = i.call;
      const op = opcodeText(c);
      const what = c.className !== undefined ? `${c.className}#0x${h(c.id!, 3)}${op ? ` ${op}` : ''} -> ${c.handler}` : c.name;
      line = line.padEnd(64) + `; ${what}(${c.args.join(', ')})`;
    }
    out.push(line);
  }
  if (d.data.length) {
    out.push('', '; data');
    for (const x of d.data) {
      const at = `  ${h(x.off)}  data[0x${h(x.dataOff, 0)}]`;
      if (x.kind === 'string') out.push(`${at}  .asciz ${JSON.stringify(x.text)}${x.pad ? `  ; + ${x.pad} zero bytes` : ''}`);
      else if (x.kind === 'words') out.push(`${at}  .word ${x.words!.map((w) => '0x' + h(w, 8)).join(', ')}`);
      else out.push(`${at}  .byte ${x.words!.map((w) => '0x' + h(w, 2)).join(', ')}`);
    }
  }
  return out.join('\n') + '\n';
}
