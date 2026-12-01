// The task script virtual machine, read from its interpreter. Disassembly only: nothing here executes.
//
// src: src/game/Script/ScriptInterp/scriptinterp.s:script_runTask (hand-written)
//   registers: s0 = the task (IdRecord), s1 = pc, s2 = BSS (task + BssOffset), s3 = data (task + DataOffset),
//              s4 = frame pointer, s5 = stack pointer (stack gScriptStack, top at +0x17FC, grows down)
//   entry:     pc = task + 0x20 (TASK_ENTRY_START) or + InitOffset / RunOffset / PurgeOffset / DoneOffset (jtbl_800885C0)
//   loop:      w = *(u16 *)pc; pc += 2; op = w & 0x3F; n = gScriptOperandSlots[op] (1 + operand count)
//              operand k (k = 0..n-2) takes its addressing mode from w bits 13-15 / 10-12 / 7-9
//              bit 6 makes the first immediate operand 32-bit (lwl/lwr), every other operand is 16-bit
//              handler = gScriptOpHandlers[op]; every handler but CALL/RET jumps back to the loop
// src: src/game/Math/RotateAroundY/rotatearoundy.c:gScriptOperandSlots (the operand-count table)

import type { VersionId } from '../../core/versions.ts';
import { SCRIPT_OPCODE_ENUMS } from '../../gen/scriptops.ts';

/** gScriptOperandSlots: 1 + the number of operands, per opcode (31 opcodes; the rest of the 40 bytes are 0). */
export const OPERAND_SLOTS = [1, 4, 4, 4, 4, 4, 3, 3, 3, 4, 4, 4, 4, 4, 3, 2, 3, 3, 4, 4, 4, 4, 4, 4, 2, 2, 2, 2, 1, 4, 4];

/** Mnemonics, named after the handlers of gScriptOpHandlers (labels .L150ADE24 ...). `d` is operand 1, `a`/`b` 2 and 3. */
export const OPCODES: { mnem: string; what: string }[] = [
  { mnem: '.null', what: 'no handler (gScriptOpHandlers[0] is 0)' },
  { mnem: 'add', what: 'd = a + b' },
  { mnem: 'sub', what: 'd = a - b' },
  { mnem: 'mul', what: 'd = a * b' },
  { mnem: 'div', what: 'd = a / b' },
  { mnem: 'mod', what: 'd = a % b' },
  { mnem: 'neg', what: 'd = -a' },
  { mnem: 'lnot', what: 'd = (a == 0)' },
  { mnem: 'not', what: 'd = ~a' },
  { mnem: 'and', what: 'd = a & b' },
  { mnem: 'or', what: 'd = a | b' },
  { mnem: 'xor', what: 'd = a ^ b' },
  { mnem: 'shl', what: 'd = a << b' },
  { mnem: 'sar', what: 'd = a >> b (arithmetic)' },
  { mnem: 'mov', what: 'd = a' },
  { mnem: 'jmp', what: 'pc = task + d' },
  { mnem: 'jz', what: 'if (d == 0) pc = task + a' },
  { mnem: 'jnz', what: 'if (d != 0) pc = task + a' },
  { mnem: 'slt', what: 'd = (a < b)' },
  { mnem: 'sgt', what: 'd = (a > b)' },
  { mnem: 'sle', what: 'd = (a <= b)' },
  { mnem: 'sge', what: 'd = (a >= b)' },
  { mnem: 'seq', what: 'd = (a == b)' },
  { mnem: 'sne', what: 'd = (a != b)' },
  { mnem: 'push', what: 'push d (its address for a data operand); argument count + 1' },
  { mnem: 'call', what: 'builtin operand: result = builtin(args); else push pc, pc = task + d' },
  { mnem: 'retv', what: 'result = d, then ret' },
  { mnem: 'enter', what: 'push fp; fp = sp; sp -= d (locals)' },
  { mnem: 'ret', what: 'sp = fp; pop fp; pop pc; leaves the interpreter when the stack is empty' },
  { mnem: 'ldx', what: 'd = (&a)[b] (word index)' },
  { mnem: 'stx', what: '(&a)[b] = d (word index)' },
];

export const OP = { JMP: 15, JZ: 16, JNZ: 17, PUSH: 24, CALL: 25, RETV: 26, ENTER: 27, RET: 28 } as const;

/**
 * Addressing modes (jtbl_800885D4 / jtbl_800885F0 / jtbl_8008860C, one per operand position).
 *   0 local:   s16 offset from the frame pointer (locals below, the return pc at +4, arguments from +8)
 *   1 bss:     s16 offset into the task's BSS
 *   2 data:    s16 offset into the task's data (task + DataOffset); the value is the offset itself, `push` pushes
 *              the address. As operand 3 the interpreter does not read the halfword (it uses a stale register).
 *   3, 4, 6:   immediate, s16 or (bit 6, first immediate only) s32. The interpreter treats them alike; the
 *              compiler used 3 for code offsets (jump and call targets), 4 for numbers, 6 for builtin ids.
 *   5 result:  the result register gScriptResult (the last builtin or retv value); takes a halfword that is ignored.
 *              As operand 1 it is a destination only: .L150ADC58 sets the address (a2 = &gScriptResult) and skips
 *              the halfword but never loads the value (t2), so as a source there (push, retv, jmp, jz/jnz) it
 *              would read a stale register. Only operands 2 and 3 (.L150ADD04 / .L150ADDB4) load it. No file
 *              uses that.
 */
export type ModeKind = 'local' | 'bss' | 'data' | 'code' | 'imm' | 'result' | 'builtin' | 'bad';
export const MODE_KIND: ModeKind[] = ['local', 'bss', 'data', 'code', 'imm', 'result', 'builtin', 'bad'];

/**
 * The builtins of `call` with a mode-6 operand (gScriptBuiltins). The callee gets a0 = the stack pointer: args[0] is
 * the last word pushed.
 */
export const BUILTINS: { name: string; what: string; src: string }[] = [
  { name: 'alwaysTrue0', what: 'returns 1 (a stub; scripts pass it debug strings)', src: 'src/game/Script/SwarmCmd/swarmcmd.c:script_alwaysTrue0' },
  { name: 'alwaysTrue1', what: 'returns 1 (a stub)', src: 'src/game/Script/SwarmCmd/swarmcmd.c:script_alwaysTrue1' },
  { name: 'alwaysTrue2', what: 'returns 1 (a stub)', src: 'src/game/Script/SwarmCmd/swarmcmd.c:script_alwaysTrue2' },
  { name: 'start', what: 'gScriptStartHandlers[class](id, args)', src: 'src/game/Script/ScriptInterp/scriptinterp.s:script_callStartHandler' },
  { name: 'end', what: 'gScriptEndHandlers[class](id, args)', src: 'src/game/Script/ScriptInterp/scriptinterp.s:.L150AE108' },
  { name: 'query', what: 'gScriptQueryHandlers[class](id, args[1], args)', src: 'src/game/Script/ScriptInterp/scriptinterp.s:.L150AE118' },
  { name: 'command', what: 'gScriptCommandHandlers[class](id, args[1], args)', src: 'src/game/Script/ScriptInterp/scriptinterp.s:.L150AE12C' },
  { name: 'random', what: 'math_random() % args[0]', src: 'src/game/Script/ScriptInterp/scriptinterp.s:script_builtinRandom' },
  { name: 'frameSteps', what: 'gFrameSteps', src: 'src/game/Script/ScriptInterp/scriptinterp.s:script_builtinFrameSteps' },
  { name: 'countUp', what: 't = args[0] + gFrameSteps: 0 when it crosses from below 0; 1 when args[0] is 0; else t', src: 'src/game/Script/ScriptInterp/scriptinterp.s:script_builtinCountUp' },
  { name: 'countDown', what: 't = args[0] - gFrameSteps: 1 when it falls below 2 from 2 or more; 0 when args[0] is 1; else t', src: 'src/game/Script/ScriptInterp/scriptinterp.s:script_builtinCountDown' },
  { name: 'fixMul', what: '(args[0] * args[1]) >> 16 (16.16)', src: 'src/game/Script/ScriptInterp/scriptinterp.s:script_builtinFixMul' },
  { name: 'fixDiv', what: '(args[0] << 16) / args[1] (16.16)', src: 'src/game/Script/ScriptInterp/scriptinterp.s:script_builtinFixDiv' },
  { name: 'alwaysTrue13', what: 'returns 1 (a stub)', src: 'src/game/Script/SwarmCmd/swarmcmd.c:script_alwaysTrue13' },
  { name: '.null', what: 'no function (gScriptBuiltins[14] is 0)', src: 'src/game/Script/ScriptInterp/scriptinterp.s:gScriptBuiltins' },
];
export const BUILTIN = { START: 3, END: 4, QUERY: 5, COMMAND: 6 } as const;

/**
 * Command classes: bits 12-15 of a command word (args[0]), table entry class - 1 (cmdtables.c). The name is
 * the handler file's subject. src: src/game/Script/CmdTables/cmdtables.c
 */
export const CLASSES: { name: string; start?: string; end?: string; query?: string; command?: string }[] = [
  { name: 'none' },
  { name: 'cutscene', query: 'script_cutsceneQuery', command: 'script_cutsceneCommand' },
  { name: 'actor', start: 'script_spawnActor', end: 'script_removeActor', query: 'script_actorQuery', command: 'script_actorCommand' },
  { name: 'object', query: 'script_worldObjectQuery', command: 'script_worldObjectCommand' },
  { name: 'zone', query: 'script_zoneQuery', command: 'script_zoneCommand' },
  { name: 'task', query: 'script_taskQuery', command: 'script_taskCommand' },
  { name: 'stream', query: 'script_streamQuery', command: 'script_streamCommand' },
  { name: 'sound', start: 'script_playSound', end: 'script_stopSound', query: 'script_soundQuery', command: 'script_actorSoundCommand' },
  { name: 'swarm', start: 'script_spawnSwarm', end: 'script_destroySwarm', query: 'script_swarmQuery', command: 'script_swarmCommand' },
  { name: 'camera', query: 'script_cameraQuery', command: 'script_cameraCommand' },
  { name: 'music', query: 'script_musicQuery', command: 'script_musicCommand' },
  { name: 'timer', start: 'script_startTimer', query: 'script_timerQuery', command: 'script_timerCommand' },
  { name: 'trap', query: 'script_emptyQuery12', command: 'script_trapCommand12' },
  { name: 'class13' },
  { name: 'effect', start: 'script_startEffect', end: 'script_endEffect', query: 'script_effectQuery', command: 'script_effectCommand' },
  { name: 'misc', start: 'script_initSpringValue', end: 'script_emptyMiscEnd', query: 'script_miscQuery', command: 'script_miscCommand' },
];

const OPCODE_ENUMS = new Map(SCRIPT_OPCODE_ENUMS.map((e) => [`${e.cls}:${e.kind}`, e]));

/**
 * The name of opcode `opcode` of the query or command handler of class `cls` in ROM version `version`, or undefined
 * when it has none. The names are the opcode enums of conker/include/conker/script.h (one per handler,
 * src/gen/scriptops.ts), as the compiler of that version reads them: an enum can differ between versions under
 * #if VERSION (MiscQuery: EU's query 20 counts actors, and its spring-value query is 22).
 */
export function opcodeName(cls: number, kind: 'query' | 'command', opcode: number, version: VersionId): string | undefined {
  const e = OPCODE_ENUMS.get(`${cls}:${kind}`);
  return (e?.byVersion?.[version] ?? e?.names)?.[opcode];
}

export interface Operand {
  mode: number;
  kind: ModeKind;
  /** The operand halfword (sign-extended) or the 32-bit immediate. */
  value: number;
  /** Byte offset of the operand in the file. */
  at: number;
  size: 2 | 4;
}

export interface Insn {
  off: number;
  len: number;
  word: number;
  op: number;
  ops: Operand[];
}

const s16 = (b: Uint8Array, o: number) => ((b[o] << 24) >> 16) | b[o + 1];
const s32 = (b: Uint8Array, o: number) => (b[o] << 24) | (b[o + 1] << 16) | (b[o + 2] << 8) | b[o + 3];

/** Decodes one instruction at `off`. Throws when it would run past `end`. */
export function decodeInsn(b: Uint8Array, off: number, end: number): Insn {
  if (off + 2 > end) throw new Error(`instruction at 0x${off.toString(16)} runs past 0x${end.toString(16)}`);
  const word = (b[off] << 8) | b[off + 1];
  const op = word & 0x3f;
  // Opcodes past the table read 0 from gScriptOperandSlots and decode three operands (n is neither 1, 2 nor 3).
  const slots = OPERAND_SLOTS[op] ?? 0;
  const count = slots === 0 ? 3 : slots - 1;
  let long = (word & 0x40) !== 0;
  let pc = off + 2;
  const ops: Operand[] = [];
  const shifts = [13, 10, 7];
  for (let k = 0; k < count; k++) {
    const mode = (word >> shifts[k]) & 7;
    const kind = MODE_KIND[mode];
    const imm = mode === 3 || mode === 4 || mode === 6;
    if (imm && long) {
      if (pc + 4 > end) throw new Error(`operand at 0x${pc.toString(16)} runs past 0x${end.toString(16)}`);
      ops.push({ mode, kind, value: s32(b, pc), at: pc, size: 4 });
      pc += 4;
      long = false;
    } else {
      if (pc + 2 > end) throw new Error(`operand at 0x${pc.toString(16)} runs past 0x${end.toString(16)}`);
      ops.push({ mode, kind, value: s16(b, pc), at: pc, size: 2 });
      pc += 2;
    }
  }
  return { off, len: pc - off, word, op, ops };
}

/** Operand text: local_4 / arg_0, bss[0x10], data[0x12], L_0084, #5, result, builtin name. */
export function operandText(o: Operand, op: number, labels: Map<number, string>): string {
  const h = (n: number) => (n < 0 ? '-0x' + (-n).toString(16) : '0x' + n.toString(16));
  switch (o.kind) {
    case 'local':
      // fp+0 holds the caller's fp, fp+4 the return pc, arguments start at fp+8 (args[0] = the last pushed).
      return o.value >= 8 && o.value % 4 === 0 ? `arg_${(o.value - 8) / 4}` : o.value < 0 ? `local_${(-o.value).toString(16)}` : `fp[${h(o.value)}]`;
    case 'bss':
      return `bss[${h(o.value)}]`;
    case 'data':
      return `data[${h(o.value)}]`;
    case 'code':
      return labels.get(o.value) ?? h(o.value & 0xffff);
    case 'imm':
      return Math.abs(o.value) < 10 ? `#${o.value}` : `#${h(o.value)}`;
    case 'result':
      return 'result';
    case 'builtin':
      return op === OP.CALL ? BUILTINS[o.value]?.name ?? `builtin_${o.value}` : `#${h(o.value)}`;
    default:
      return `?mode7(${h(o.value)})`;
  }
}
