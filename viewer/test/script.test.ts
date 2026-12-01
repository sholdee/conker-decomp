import { readFileSync } from 'node:fs';
import { resolve } from 'node:path';
import { describe, expect, it } from 'vitest';
import { SCRIPT_OP, SCRIPT_OPCODE_ENUMS } from '../src/gen/scriptops.ts';
import { disassemble, listing } from '../src/formats/script/disasm.ts';
import { taskManifest } from '../src/formats/script/manifest.ts';
import { readTaskTable } from '../src/formats/script/tasktable.ts';
import { CLASSES, decodeInsn, opcodeName, OPERAND_SLOTS, OPCODES, operandText } from '../src/formats/script/vm.ts';
import { checkAll } from './fullcover.ts';
import { ALL, explorer, hasRom } from './roms.ts';
import { parseVersionMacros, resolveVersionConditionals, VERSION_IDS } from '../scripts/versioncond.ts';

const be16 = (...xs: number[]) => xs.flatMap((x) => [(x >> 8) & 0xff, x & 0xff]);

describe('script VM', () => {
  it('has one mnemonic per gScriptOperandSlots entry', () => {
    expect(OPCODES.length).toBe(OPERAND_SLOTS.length);
  });

  it('decodes operand modes, 16-bit and long immediates', () => {
    // push #0x7fffffff: mode 4, bit 6 = 32-bit immediate (0x8058 7fff ffff)
    let b = new Uint8Array([0x80, 0x58, 0x7f, 0xff, 0xff, 0xff]);
    let i = decodeInsn(b, 0, b.length);
    expect(i.op).toBe(24);
    expect(i.len).toBe(6);
    expect(i.ops[0]).toMatchObject({ kind: 'imm', value: 0x7fffffff, size: 4 });
    // mov local_8, result: op 14, op1 mode 0, op2 mode 5 (takes an ignored halfword)
    b = new Uint8Array(be16(0x140e, 0xfff8, 0x0000));
    i = decodeInsn(b, 0, b.length);
    expect(i.len).toBe(6);
    expect(i.ops.map((o) => o.kind)).toEqual(['local', 'result']);
    expect(operandText(i.ops[0], i.op, new Map())).toBe('local_8');
    // mul local_c, local_4, local_8: three operands
    b = new Uint8Array(be16(0x0003, 0xfff4, 0xfffc, 0xfff8));
    i = decodeInsn(b, 0, b.length);
    expect(i.ops.map((o) => o.value)).toEqual([-12, -4, -8]);
    // only the first immediate is long: add d, #imm32, #imm16
    b = new Uint8Array([...be16(0x0001 | (4 << 10) | (4 << 7) | 0x40, 0xfffc), 0x00, 0x01, 0x00, 0x00, ...be16(5)]);
    i = decodeInsn(b, 0, b.length);
    expect(i.ops.map((o) => [o.value, o.size])).toEqual([[-4, 2], [0x10000, 4], [5, 2]]);
    // arguments are at fp+8 upwards
    expect(operandText({ mode: 0, kind: 'local', value: 12, at: 0, size: 2 }, 14, new Map())).toBe('arg_1');
  });

  it('throws when an instruction runs past the code', () => {
    expect(() => decodeInsn(new Uint8Array(be16(0x0001, 0)), 0, 4)).toThrow();
  });

  it('disassembles a task: entries, labels, command calls and data strings', () => {
    const code = [
      // start: enter #0; ret
      ...be16(0x801b, 0, 0x001c),
      // init (0x26): enter #4; push #0; push #0x4026; call command; jz local_4, L_44; push data[0]; call alwaysTrue2; L_44: ret
      ...be16(0x801b, 4, 0x8018, 0, 0x8018, 0x4026, 0xc019, 6, 0x0c10, 0xfffc, 0x44, 0x4018, 0, 0xc019, 2, 0x001c),
    ];
    const dataAt = 0x20 + code.length;
    const str = [...'Hi\n'].map((c) => c.charCodeAt(0));
    const size = dataAt + str.length + 1 + 2;
    const hdr = be16(0x1000, 0, size, 4, dataAt, 0, 0, 0x26, 0x26, 0x26, 0x26, 0, 0, 0, 0, 0);
    const b = new Uint8Array([...hdr, ...code, ...str, 0, 0, 0]);
    const d = disassemble(b, 'us');
    expect(d.warnings).toEqual([]);
    expect(d.flags).toEqual(['PURGE_BETWEEN_SECTIONS']);
    expect(d.functions).toBe(2);
    const cmd = d.insns.find((i) => i.call?.name === 'command')!.call!;
    expect(cmd).toMatchObject({ className: 'zone', id: 0x26, opcode: 0, handler: 'script_zoneCommand' });
    expect(d.insns.find((i) => i.call?.name === 'alwaysTrue2')!.call!.args).toEqual([JSON.stringify('Hi\n')]);
    expect(d.labels.map(([, n]) => n)).toContain('L_44');
    expect(d.data).toEqual([{ off: dataAt, dataOff: 0, len: 4, kind: 'string', text: 'Hi\n', pad: 2 }]);
  });

  it('names the opcodes of command and query calls from the generated table, with the number', () => {
    // start: enter #0; push #0; push #0x4026; call command; push #22; push #0x3026; call query; ret
    const code = be16(0x801b, 0, 0x8018, 0, 0x8018, 0x4026, 0xc019, 6, 0x8018, 22, 0x8018, 0x3026, 0xc019, 5, 0x001c);
    const size = 0x20 + code.length;
    const b = new Uint8Array([...be16(0, 0, size, 0, 0, 0, 0, 0x20, 0x20, 0x20, 0x20, 0, 0, 0, 0, 0), ...code]);
    const d = disassemble(b, 'us');
    expect(d.warnings).toEqual([]);
    const [cmd, query] = d.insns.filter((i) => i.call).map((i) => i.call!);
    const opEnum = (cls: number, kind: string) => SCRIPT_OPCODE_ENUMS.find((e) => e.cls === cls && e.kind === kind)!;
    // zone command 0 has a name in the table; object query 22 has none, so it stays a number
    expect(cmd).toMatchObject({ className: 'zone', opcode: 0, opcodeName: opEnum(4, 'command').names[0] });
    expect(opEnum(3, 'query').names[22]).toBeUndefined();
    expect(query).toMatchObject({ className: 'object', opcode: 22 });
    expect(query.opcodeName).toBeUndefined();
    const txt = listing(d, []);
    expect(txt).toContain(`; zone#0x026 ${opEnum(4, 'command').names[0]} (op 0) -> script_zoneCommand(`);
    expect(txt).toContain('; object#0x026 op 22 -> script_worldObjectQuery(');
  });

  it('has one opcode enum per handler, and every name is a case of its handler in every version (read the C)', () => {
    const conker = resolve(import.meta.dirname, '../../conker');
    const macros = parseVersionMacros(readFileSync(resolve(conker, 'include/version.h'), 'utf8'));
    for (const v of VERSION_IDS) {
      for (const e of SCRIPT_OPCODE_ENUMS) {
        const where = `${e.enumName} (${e.handler}, ${v})`;
        expect(CLASSES[e.cls][e.kind], where).toBe(e.handler);
        // the handler as the compiler of version v reads it (its #if VERSION blocks resolved)
        const src = resolveVersionConditionals(readFileSync(resolve(conker, e.file), 'utf8'), macros, v, e.file);
        const labels = opcodeLabels(src, e.handler);
        const table = e.byVersion?.[v] ?? e.names;
        const names = new Set(Object.values(table));
        // every name is a case label (or an `opcode ==` test) of the handler's `switch (opcode)`
        for (const n of names) expect(labels.includes(n), `${where}: ${n}`).toBe(true);
        // the cases that stay numbers are the values without a name; no name is unknown to the enum
        for (const l of labels) {
          if (/^-?(0x[0-9a-f]+|\d+)$/i.test(l)) expect(table[Number(l)], `${where}: case ${l} has a name`).toBeUndefined();
          else expect(names.has(l), `${where}: ${l}`).toBe(true);
        }
        for (const [x, n] of Object.entries(table)) expect(opcodeName(e.cls, e.kind, Number(x), v)).toBe(n);
      }
    }
    // no two enums for one handler
    expect(new Set(SCRIPT_OPCODE_ENUMS.map((e) => `${e.cls}:${e.kind}`)).size).toBe(SCRIPT_OPCODE_ENUMS.length);
  });

  it('names an opcode by the ROM version: misc query 20 is the spring value in US, the character count in EU', () => {
    // src: include/conker/script.h:MiscQuery (#if VERSION ...) and src/game/Script/MiscCmd/misccmd.c:script_miscQuery
    const misc = CLASSES.findIndex((c) => c.name === 'misc');
    expect(opcodeName(misc, 'query', 20, 'us')).toBe('MISC_QUERY_SPRING_VALUE');
    expect(opcodeName(misc, 'query', 22, 'us')).toBeUndefined();
    expect(opcodeName(misc, 'query', 19, 'us')).toBe('MISC_QUERY_OBJECT_Y');
    expect(opcodeName(misc, 'query', 20, 'eu')).toBe('MISC_QUERY_CHARACTER_COUNT');
    expect(opcodeName(misc, 'query', 22, 'eu')).toBe('MISC_QUERY_SPRING_VALUE');
    // debug has no object queries 18 and 19: its jump table sends 18 and 19 to the spring-value body
    expect(opcodeName(misc, 'query', 18, 'debug')).toBe('MISC_QUERY_SPRING_VALUE');
    expect(opcodeName(misc, 'query', 19, 'debug')).toBeUndefined();
    expect(opcodeName(misc, 'query', 20, 'debug')).toBeUndefined();
    // a name whose value differs between versions, or that a version lacks, is not in the one-value table
    expect('MISC_QUERY_SPRING_VALUE' in SCRIPT_OP).toBe(false);
    expect('MISC_QUERY_OBJECT_Y' in SCRIPT_OP).toBe(false);
    // the disassembly names the call by the version it is given: push #20; push #0xF000; call query
    const code = be16(0x801b, 0, 0x8018, 20, 0x8018, 0xf000, 0xc019, 5, 0x001c);
    const b = new Uint8Array([...be16(0, 0, 0x20 + code.length, 0, 0, 0, 0, 0x20, 0x20, 0x20, 0x20, 0, 0, 0, 0, 0), ...code]);
    const call = (v: 'us' | 'eu') => disassemble(b, v).insns.find((i) => i.call)!.call!;
    expect(call('us')).toMatchObject({ className: 'misc', opcode: 20, opcodeName: 'MISC_QUERY_SPRING_VALUE' });
    expect(call('eu')).toMatchObject({ className: 'misc', opcode: 20, opcodeName: 'MISC_QUERY_CHARACTER_COUNT' });
  });

  it('reads a task table: title, fixups, start task and score', () => {
    // 2 entries: [0] title at 0x10 (4 bytes), [1] block at 0x18 (0x14 bytes, last entry)
    const b = new Uint8Array(0x30);
    const dv = new DataView(b.buffer);
    dv.setInt32(0, 0x10); dv.setUint32(4, 4);
    dv.setInt32(8, 0x18); dv.setUint32(12, 0x80000014);
    b.set([0x41, 0x42, 0x43, 0], 0x10);
    dv.setInt32(0x18, 0x10); dv.setUint32(0x1c, 2);
    dv.setInt32(0x20, 0x12); dv.setUint32(0x24, 0x80000002);
    dv.setInt16(0x28, 1234); dv.setInt16(0x2a, 77);
    const t = readTaskTable(b, 3);
    expect(t.warnings).toEqual([]);
    expect(t.title).toBe('ABC');
    expect(t.scenes).toHaveLength(1);
    expect(t.scenes[0]).toMatchObject({ slot: 1, unk0: [1234], dependencies: [77] });
    expect(t.padding).toEqual([{ start: 0x14, end: 0x18 }, { start: 0x2c, end: 0x30 }]);
  });
});

for (const v of ALL) {
  describe.skipIf(!hasRom(v))(`scripts on ${v}`, () => {
    it('decodes every task script and task table with full coverage and no warnings', async () => {
      const ex = await explorer(v);
      const counts = await checkAll(ex, ['taskscript', 'tasktable']);
      const want = { us: [203, 9], eu: [203, 9], debug: [201, 9], ects: [180, 9] }[v];
      expect([counts.taskscript, counts.tasktable]).toEqual(want);
    });

    it('every command call has a known builtin and every opcode is in the table', async () => {
      const ex = await explorer(v);
      for (const a of ex.assets.values()) {
        if (a.format !== 'taskscript') continue;
        const d = (await ex.decode(a)).value as ReturnType<typeof disassemble>;
        // every entry point is a function (enter ... ret)
        for (const e of d.entries) expect(d.insns.find((i) => i.off === e.off)?.mnem, `${a.id} ${e.name}`).toBe('enter');
        for (const i of d.insns) {
          expect(i.op, `${a.id} 0x${i.off.toString(16)}`).toBeGreaterThan(0);
          expect(i.op).toBeLessThan(OPCODES.length);
          if (i.call) expect(i.call.name.startsWith('builtin_') || i.call.name === '.null', `${a.id} ${i.call.name}`).toBe(false);
        }
      }
    });

    it('finds gTaskManifest and it agrees with the task bank', async () => {
      const ex = await explorer(v);
      const m = taskManifest(ex)!;
      expect(m).toBeDefined();
      expect(m.tasks.length).toBe({ us: 204, eu: 204, debug: 202, ects: 180 }[v]);
      // ECTS: 0x1C-byte records; its game code loads the manifest address with lui/addiu (see manifest.ts)
      if (v === 'ects') expect(m.vram).toBe(0x8006d40c);
      const tasks = [...ex.assets.values()].filter((a) => a.format === 'taskscript').length;
      for (const t of m.tasks) {
        expect(t.levelId).toBeLessThan(69);
        for (const d of [...t.dependencies, ...t.relatedDependencies]) expect(d).toBeLessThan(m.tasks.length);
      }
      expect(m.tasks.length).toBeGreaterThanOrEqual(tasks);
    });

    it('links every constant cutscene command (opcodes 1-5) and task command/query to its asset', async () => {
      const ex = await explorer(v);
      let cut = 0, cutLinked = 0, task = 0, taskLinked = 0;
      for (const a of ex.assets.values()) {
        if (a.format !== 'taskscript') continue;
        const d = (await ex.decode(a)).value as ReturnType<typeof disassemble>;
        for (const i of d.insns) {
          const c = i.call;
          if (!c || c.id === undefined) continue;
          if (c.name === 'command' && c.className === 'cutscene' && c.opcode !== undefined && c.opcode >= 1 && c.opcode <= 5) {
            // a non-constant a[0] (3 words, opcodes 1 and 2) or a[2] (5 words, opcode 3) names the level only at run time
            const lvlArg = c.values.length === 3 && c.opcode <= 2 ? c.values[2] : c.values.length === 5 && c.opcode === 3 ? c.values[4] : 0;
            if (lvlArg === null) continue;
            cut++;
            if (c.link) cutLinked++;
          }
          if ((c.name === 'command' || c.name === 'query') && c.className === 'task') {
            task++;
            if (c.link) taskLinked++;
          }
        }
      }
      expect(cut).toBeGreaterThan(0);
      expect(task).toBeGreaterThan(0);
      // An id past the level's cutscene table (or a task id past the bank) has no asset to link.
      expect(cutLinked / cut, `${cutLinked}/${cut}`).toBeGreaterThan(0.95);
      expect(taskLinked / task, `${taskLinked}/${task}`).toBeGreaterThan(0.95);
      console.log(v, `cutscene ${cutLinked}/${cut}`, `task ${taskLinked}/${task}`);
    });

    it('task tables: two one-halfword fixups per scene; the row counts match gMenuListCategorySizes (frontend.c)', async () => {
      const ex = await explorer(v);
      // src: src/game/Save/FrontEnd/frontend.c:gMenuListCategorySizes - rows per category, the title slot included
      const rows = [4, 9, 10, 9, 5, 10, 5, 14, 5];
      for (const a of ex.assets.values()) {
        if (a.format !== 'tasktable') continue;
        const t = (await ex.decode(a)).value as { category: number; slots: number; scenes: { dependencies: number[]; pairs: { size: number }[] }[] };
        if (v !== 'ects') expect(t.slots, a.id).toBe(rows[t.category]);
        // every block: two fixups (unk0, dependencies) of one halfword each; ECTS has a scene name first
        for (const s of t.scenes) expect(s.pairs.slice(v === 'ects' ? 1 : 0).map((p) => p.size), a.id).toEqual([2, 2]);
      }
    });
  });
}

/**
 * The case labels of the `switch (opcode)` of C function `fn` (not those of a nested switch on another value), and
 * the right sides of its `opcode == X` tests.
 */
function opcodeLabels(src: string, fn: string): string[] {
  const start = new RegExp(`^s32 ${fn}\\([^)]*\\)\\s*\\{`, 'm').exec(src);
  if (!start) throw new Error(`${fn} not found`);
  const out: string[] = [];
  const switches: { depth: number; opcode: boolean }[] = [];
  let depth = 0;
  const tok = /\/\/[^\n]*|\/\*[\s\S]*?\*\/|"(?:\\.|[^"\\])*"|switch\s*\(([^{]*)\)\s*\{|case\s+([-\w]+)\s*:|\bopcode\s*==\s*(\w+)|[{}]/g;
  tok.lastIndex = start.index + start[0].length - 1;
  for (let m = tok.exec(src); m; m = tok.exec(src)) {
    if (m[1] !== undefined) {
      switches.push({ depth: ++depth, opcode: m[1].trim() === 'opcode' });
    } else if (m[2] !== undefined) {
      if (switches.at(-1)?.opcode) out.push(m[2]);
    } else if (m[3] !== undefined) {
      out.push(m[3]);
    } else if (m[0] === '{') {
      depth++;
    } else if (m[0] === '}') {
      if (switches.at(-1)?.depth === depth) switches.pop();
      if (--depth === 0) return out;
    }
  }
  throw new Error(`${fn}: no end`);
}
