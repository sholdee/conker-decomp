// The gHudIcons index of the prototypes (debug, ECTS), read from their own code: the tables hashCalls and
// variableFormats of src/formats/texture/evidence/protocensus.ts, derived again from the local ROMs
// (docs/formats/textures.md "Load census of the prototypes", docs/formats/open-questions.md T6).
//
// The icon of a queued text node is the argument word that a '#' of a format takes (text_parseFormat). So:
//  - text_parseFormat has two callers, text_printAt and text_print, and nothing else calls or names the three;
//  - every call of the two is listed with its format (test/iconargs.ts printCalls). A constant format is parsed as
//    the game parses it; every '#' found is the format "#", and its argument is evaluated over every path;
//  - a load in an argument is bounded only by a reading of this ROM's code that this file repeats: gPauseConfirm
//    (test/statewriters.ts finds every store to it), the roster, the slot counter, and on ECTS the settings that the
//    option menu shows as an icon (test/mipsrun.ts runs the ECTS code that stores them). The other state is listed as
//    open, with what was found.
// While a call is open, the census counts every record a u8 index reaches (protoIconIndexMax). Holds no game data:
// addresses, instruction text and counts.

import { beforeAll, describe, expect, it } from 'vitest';
import { u32 } from '../src/core/bytes.ts';
import { addressRefs, callSites, maskCode } from '../src/core/codesig.ts';
import type { Explorer } from '../src/core/explorer.ts';
import { codeSpace } from '../src/formats/code/space.ts';
import { ICON_INDEX_MAX, PROTO_CENSUS, protoIconIndexMax, type ProtoCensus, type ProtoId } from '../src/formats/texture/evidence/protocensus.ts';
import { findHudIcons } from '../src/formats/texture/hudtex.ts';
import { decode, formatInsn } from '../src/n64/mips.ts';
import { deadCopyReader, defReader, liveReader, printCalls, valueReader, type CodeView, type IconLeaf, type PrintCall } from './iconargs.ts';
import { Machine, clobberCall, floatToBits } from './mipsrun.ts';
import { pairProto, type ProtoPairing } from './protopair.ts';
import { explorer, hasRom } from './roms.ts';
import { stateWriters, unexplainedEscapes, type StateAccess } from './statewriters.ts';

const hex = (n: number) => `0x${(n >>> 0).toString(16).toUpperCase()}`;

/**
 * The state the '#' arguments read, per ROM: gPauseConfirm (one byte) and gRoster (16 bytes). `rosterLoads` are the
 * loads of a roster byte that a '#' argument reads: each is followed by a branch on its sign, and only the path with
 * a byte that is not negative reaches the call (checked below).
 */
const STATE: Record<ProtoId, { pauseConfirm: number; roster: number; rosterLoads: number[]; rosterLoopStores: number[]; rosterEscapes: number }> = {
  debug: { pauseConfirm: 0x80068d94, roster: 0x80068e40, rosterLoads: [0x151e36d0, 0x151e415c], rosterLoopStores: [0x151e2ff0, 0x151e4764], rosterEscapes: 5 },
  ects: { pauseConfirm: 0x800770f0, roster: 0x800771dc, rosterLoads: [0x151c6f1c, 0x151c7964], rosterLoopStores: [0x151c683c, 0x151c7ef4], rosterEscapes: 4 },
};

/** A roster byte: -2 (an extra slot), -1 (unused) or a controller number 0 to 3 (the gRoster test below). */
const ROSTER_RANGE: [number, number] = [-2, 3];

/**
 * The slot loop of hud_drawModeMenuOverlay, whose '#' call passes the slot counter + 1. The interval reading does
 * not follow it (the counter is copied back from the incremented register), so the test reads it apart: `read` is
 * `addiu $s0, $s1, 1`, the counter $s1 starts at `zero` and is set to $s0 at `move`, and the loop goes on at
 * `branch` while $s0 differs from the slot count, a byte of the frame (`countSlot`) that is stored as 2 or 4.
 */
const SLOT_LOOP: Record<ProtoId, { call: number; read: number; zero: number; move: number; branch: number; head: number; countSlot: number }> = {
  debug: { call: 0x151ee8a0, read: 0x151ee88c, zero: 0x151ee5bc, move: 0x151ee928, branch: 0x151ee930, head: 0x151ee5c8, countSlot: 0xf7 },
  ects: { call: 0x151d0f68, read: 0x151d0f54, zero: 0x151d0c9c, move: 0x151d0f74, branch: 0x151d0f7c, head: 0x151d0ca8, countSlot: 0xdf },
};

/**
 * Per ROM: the '#' calls, how many are bounded and how many are open; the largest bounded icon; and the gHudIcons
 * index bound that the census gets (254, every record a u8 reaches, while a call or a format is open).
 */
const TALLY: Record<ProtoId, { calls: [number, number, number]; largest: number; indexMax: number }> = {
  debug: { calls: [52, 46, 6], largest: 88, indexMax: 254 },
  ects: { calls: [33, 32, 1], largest: 51, indexMax: 254 },
};

/** The '#' calls that the interval reading leaves open and a test below reads apart: the call and its icons. */
const APART: Record<ProtoId, Record<number, [number, number]>> = {
  debug: { [SLOT_LOOP.debug.call]: [1, 4] },
  ects: { [SLOT_LOOP.ects.call]: [1, 4] },
};

/** ECTS: the strings in .data that start with "#define", and the %hi/%lo pairs that build the address of one. */
const ECTS_DEFINE_STRINGS = [23, 23];

/**
 * ECTS: the option menu (fn_151C88F0, which lines up with no US function) and what it reads. One loop walks the 22
 * options: `kindLoad` loads the kind byte of the option's descriptor, and for a kind below -1 the call at `call`
 * prints the icon gSettings[i] - kind, with the setting loaded at `settingLoad`. `valueIcons` are the options with
 * such a kind and the kind; `kind` and `setting` are the hulls of the two loads (the tests below derive all four).
 */
const OPTION_MENU = {
  fn: 0x151c88f0,
  loop: 0x151c8cc8,
  loopHead: 0x151c8d0c,
  steps: 0x151c90c0,
  stepsEnd: 0x151c9330,
  kindLoad: 0x151c8d24,
  settingLoad: 0x151c8e48,
  call: 0x151c8e50,
  settings: 0x800d0fa0,
  defaults: 0x800771ec,
  min: 0x80077204,
  max: 0x8007721c,
  descriptors: 0x800912e8,
  advanceCases: 0x800916f0,
  cursor: 0x800771cc,
  scroll: 0x800771d0,
  scrollSpeed: 0x800771d4,
  menuPointer: 0x80077128,
  menuState: 0x800d0ba8,
  ticks: 0x800a6794,
  /** The writes of $f16 in the function: each is `mtc1 $zero, $f16` (0x151C8FE0 is the one in the option loop). */
  f16Zero: [0x151c8978, 0x151c89ac, 0x151c8be4, 0x151c8fe0, 0x151c92c0],
  valueIcons: [[9, -19], [20, -17], [21, -16]] as [number, number][],
  kind: [-19, -16] as [number, number],
  setting: [-1, 3] as [number, number],
};

/** The bounds of the loads that this file proves: gPauseConfirm is 0 or 1; a roster byte behind its sign branch is 0 to 3. */
const leafBound = (v: ProtoId) => (leaf: IconLeaf): [number, number] | undefined => {
  if (leaf.addr === STATE[v].pauseConfirm && /\blb /.test(leaf.insn)) return [0, 1];
  if (STATE[v].rosterLoads.includes(leaf.at) && /\blb /.test(leaf.insn)) return [0, ROSTER_RANGE[1]];
  // ECTS: the kind byte and the setting of the option menu's value icon (the two option menu tests below)
  if (v === 'ects' && leaf.at === OPTION_MENU.kindLoad && /\blb /.test(leaf.insn)) return OPTION_MENU.kind;
  if (v === 'ects' && leaf.at === OPTION_MENU.settingLoad && /\blb /.test(leaf.insn)) return OPTION_MENU.setting;
  return undefined;
};

/** The instruction text at an address of the init or the game code. */
const textAt = (view: CodeView) => (a: number): string => {
  const s = view.segs.find((x) => a >= x.base && a < x.base + x.code.length)!;
  return formatInsn(decode(u32(s.code, a - s.base), a)).replace(/\s+/g, ' ');
};

for (const v of ['debug', 'ects'] as ProtoId[]) {
  const p: ProtoCensus = PROTO_CENSUS[v];
  describe.skipIf(!hasRom(v) || !hasRom('us'))(`the '#' icon calls of ${v}, read from its code`, () => {
    let ex: Explorer, pp: ProtoPairing, calls: PrintCall[];
    beforeAll(async () => {
      ex = await explorer(v);
      pp = pairProto(await explorer('us'), ex);
      calls = printCalls(pp.view, ex, { print: p.textPrint, printAt: p.textPrintAt }, leafBound(v));
    }, 120_000);

    it('finds text_parseFormat and its two callers, and nothing else calls or names them', async () => {
      // text_parseFormat lines up with the US function (not the same instructions: the prototypes' differs)
      const parse = pp.byName('text_parseFormat')!;
      expect(parse.start).toBe(p.textParseFormat);
      // its two calls are in the two functions before it; they are the US text_printAt and text_print, instruction
      // for instruction (168 and 144 bytes)
      const sites = callSites(pp.code, p.textParseFormat);
      expect(sites.map((a) => pp.view.fnAt(a)!.start)).toEqual([p.textPrintAt, p.textPrint]);
      for (const [name, at] of [['text_printAt', p.textPrintAt], ['text_print', p.textPrint]] as const) {
        const f = pp.fnAt(at)!;
        expect(f.start, name).toBe(at);
        expect(f.us?.name, name).toBe(name);
        expect(f.identical, name).toBe(true);
      }
      // no pair builds the address of one of the three, no data word holds it, and no other code region (the init
      // code, the debugger) calls one: no call through a pointer, and no caller outside the game code
      const space = await codeSpace(ex);
      const others: ReturnType<typeof maskCode>[] = [];
      const datas: { vram: number; bytes: Uint8Array }[] = [];
      for (const plan of space.plans.values())
        for (const r of plan.regions) {
          if (r.vram < 0) continue;
          const bytes = plan.bytes.subarray(r.start, r.end);
          if (r.kind === 'mips' && plan.id !== 'game/code') others.push(maskCode(bytes, r.vram));
          if (r.kind === 'data') datas.push({ vram: r.vram, bytes });
        }
      expect(others.length).toBeGreaterThanOrEqual(2);
      for (const target of [p.textParseFormat, p.textPrintAt, p.textPrint]) {
        expect(addressRefs(pp.code, target), hex(target)).toEqual([]);
        for (const r of others) {
          expect(callSites(r, target), hex(target)).toEqual([]);
          expect(addressRefs(r, target), hex(target)).toEqual([]);
        }
        for (const r of datas) for (let o = 0; o + 4 <= r.bytes.length; o += 4) expect(u32(r.bytes, o) === target, `data word ${hex(r.vram + o)}`).toBe(false);
      }
      // text_parseFormat stores node->icon (offset 9) twice: 0 for a new node, and the argument word of a '#'
      const icon: string[] = [];
      for (let a = parse.start; a < parse.end; a += 4) {
        const i = decode(pp.code.words[(a - pp.code.vram) >> 2], a);
        if (i.op === 'sb' && i.simm === 9) icon.push(i.rt === 0 ? 'zero' : 'word');
      }
      expect(icon).toEqual(['zero', 'word']);
    });

    it("lists every call with its format: the '#' calls and the formats that are not constants", () => {
      const hashes = calls.flatMap((c) => c.hashes.map((h) => ({ c, h })));
      // every '#' is the whole format "#": one '#', which takes the first argument word, and zero bytes up to the
      // next word (text_parseFormat skips the character after a '#')
      const d = ex.game.data!, dv = ex.game.dataVram!;
      for (const { c, h } of hashes) {
        expect([h.offset, h.word], hex(c.call)).toEqual([0, 0]);
        expect([...d.subarray(h.format - dv, h.format - dv + 4)], hex(c.call)).toEqual([0x23, 0, 0, 0]);
        expect(c.formats!.length, hex(c.call)).toBe(1);
      }
      // the table of protocensus.ts: the call, the callee, the interval (undefined while a load is not bounded)
      // (a call of APART is open for the interval reading; its icons come from the reading of its loop, below)
      const apart = APART[v];
      for (const { c, h } of hashes) if (apart[c.call]) expect(h.fail, hex(c.call)).toMatch(/depends on itself/);
      expect(Object.keys(apart).map(Number).filter((a) => !hashes.some(({ c }) => c.call === a))).toEqual([]);
      const icons = (call: number, h: { lo?: number; hi?: number; fail?: string }) => (apart[call] ? apart[call] : h.fail ? [undefined, undefined] : [h.lo, h.hi]);
      expect(hashes.map(({ c, h }) => [c.call, c.callee === 'text_print' ? 'p' : 'a', ...icons(c.call, h)])).toEqual(p.hashCalls.map((x) => x.slice(0, 4)));
      const variable = calls.filter((c) => c.variable !== undefined);
      expect(variable.map((c) => [c.call, c.callee === 'text_print' ? 'p' : 'a'])).toEqual(p.variableFormats.map((x) => x.slice(0, 2)));
      variable.forEach((c, k) => expect(c.variable, hex(c.call)).toContain(p.variableFormats[k][2]));
      // every variable format is a word load or a buffer on the stack: none is computed from a constant address
      for (const x of p.variableFormats) expect(/^(lw \$a[03], |addiu \$[as][03], \$sp, )/.test(x[2]), x[2]).toBe(true);
      const plain = calls.filter((c) => c.formats && !c.hashes.length);
      expect(plain.length).toBe(p.plainFormatCalls);
      expect(calls.length).toBe(plain.length + variable.length + new Set(hashes.map(({ c }) => c.call)).size);
      expect(calls.length).toBe(callSites(pp.code, p.textPrint).length + callSites(pp.code, p.textPrintAt).length);
      // a plain format has no '#' at all, wherever the parse starts in it
      for (const c of plain) for (const a of c.formats!) for (let o = a - dv; d[o]; o++) expect(d[o] === 0x23, `${hex(c.call)}: format ${hex(a)}`).toBe(false);
    });

    it('bounds the resolved icons inside the table, and keeps the u8 range while a call is open', () => {
      const ids = new Set((ex.pool?.items ?? []).filter((t) => !t.empty).map((t) => t.index));
      const icons = findHudIcons(ex.game.data!, (id) => ids.has(id))!;
      expect(icons.count).toBe(v === 'debug' ? 92 : 51);
      const bounded = p.hashCalls.filter((x) => x[2] !== undefined);
      const open = p.hashCalls.filter((x) => x[2] === undefined);
      expect([p.hashCalls.length, bounded.length, open.length]).toEqual(TALLY[v].calls);
      for (const [at, , lo, hi] of bounded) expect(lo! >= 1 && hi! <= icons.count, `${hex(at)}: ${lo}..${hi}`).toBe(true);
      const largest = Math.max(...bounded.map((x) => x[3]!));
      expect(largest).toBe(TALLY[v].largest);
      // an open call or an open format keeps the bound at every record a u8 reaches; with none, it is the largest icon - 1
      expect(protoIconIndexMax(p)).toBe(open.length || p.iconOpen.length ? ICON_INDEX_MAX : largest - 1);
      expect(protoIconIndexMax(p)).toBe(TALLY[v].indexMax);
      // protoIconIndexMax: the largest icon - 1 only when every call is bounded from 0 up and nothing is open
      const closed: ProtoCensus = { ...p, hashCalls: bounded, iconOpen: [] };
      expect(protoIconIndexMax(closed)).toBe(largest - 1);
      expect(protoIconIndexMax({ ...closed, iconOpen: ['x'] })).toBe(ICON_INDEX_MAX);
      expect(protoIconIndexMax({ ...closed, hashCalls: [...bounded, [0, 'p', undefined, undefined, 'an open call']] })).toBe(ICON_INDEX_MAX);
      expect(protoIconIndexMax({ ...closed, hashCalls: [...bounded, [0, 'p', -1, 3, 'a negative word is a large u8']] })).toBe(ICON_INDEX_MAX);
      expect(protoIconIndexMax({ ...closed, hashCalls: [] })).toBe(ICON_INDEX_MAX);
    });

    it('sends the strings that start with "#define" to a stub that returns at once, not to a print call', () => {
      // ECTS keeps debug strings such as "#define ..." in its .data. Each pair that builds the address of one stores
      // it to an argument word of the frame for the next call, and that call is to one function, which stores its
      // four argument registers and returns its fifth argument word. (The listing above already shows that no call of
      // text_print or text_printAt gets one as a constant format.)
      const d = ex.game.data!, dv = ex.game.dataVram!;
      const mark = [...'#define'].map((c) => c.charCodeAt(0));
      const strings: number[] = [];
      for (let o = 0; o + mark.length <= d.length; o++) if (mark.every((b, k) => d[o + k] === b)) strings.push(dv + o);
      const refs = [...pp.view.lo].filter(([, a]) => strings.includes(a)).map(([pc]) => pc).sort((a, b) => a - b);
      const insn = (a: number) => decode(pp.code.words[(a - pp.code.vram) >> 2], a);
      const text = (a: number) => formatInsn(insn(a)).replace(/\s+/g, ' ');
      if (v === 'debug') {
        expect([strings.length, refs.length]).toEqual([0, 0]);
        return;
      }
      const STUB = 0x15130ea8;
      expect([strings.length, refs.length]).toEqual(ECTS_DEFINE_STRINGS);
      for (const pc of refs) {
        // straight-line code from the pair to the next call: the register is read once, by `sw rt, N($sp)`
        const rt = insn(pc).rt;
        let call = pc + 4;
        const uses: string[] = [];
        for (; insn(call).flow !== 'call'; call += 4) {
          const i = insn(call);
          expect(i.flow === 'branch' || i.flow === 'jump' || i.flow === 'jr' || i.flow === 'jalr', hex(call)).toBe(false);
          if ((i.pair === 'store' && i.rt === rt) || (i.pair !== 'store' && i.pair !== 'lui' && (i.rs === rt || (i.word >>> 26 === 0 && i.rt === rt)))) uses.push(text(call));
          expect(call - pc, hex(pc)).toBeLessThan(0x40);
        }
        expect(uses.length, `${hex(pc)}: ${uses.join(' ; ')}`).toBe(1);
        expect(uses[0], hex(pc)).toMatch(/^sw \$\w+, 0x1[0-9A-F]\(\$sp\)$/);
        expect(insn(call).target, hex(pc)).toBe(STUB);
      }
      // the whole function: it stores its argument registers, returns its fifth argument word, and calls nothing
      expect([0, 4, 8, 12, 16, 20, 24].map((k) => text(STUB + k))).toEqual(['sw $a0, 0x0($sp)', 'sw $a1, 0x4($sp)', 'sw $a2, 0x8($sp)', 'sw $a3, 0xC($sp)', 'lw $v0, 0x10($sp)', 'jr $ra', 'nop']);
      expect(pp.view.fnAt(STUB)!.end).toBe(STUB + 28);
      expect(pp.view.fnAt(STUB)!.start).toBe(STUB);
      expect([p.textParseFormat, p.textPrintAt, p.textPrint]).not.toContain(STUB);
      for (let o = 0; o + 4 <= d.length; o += 4) expect(strings.includes(u32(d, o)), `.data word ${hex(dv + o)}`).toBe(false);
    });

    it('the menu text files: which hold a 0x23 byte as the game loads them, and what picks the language', () => {
      // A format that is not a constant is, for most calls, an entry of a text pointer table. The loader fills the
      // table with pointers into a menu text file (retail bank 0x1C, [language][file]), so a 0x23 byte in such a file
      // is a '#' of a format. Open (protocensus.ts iconOpen): this is the reading so far.
      const withHash: string[] = [];
      let files = 0;
      for (const a of ex.assets.values()) {
        if (!a.path || a.bank !== 0x1c) continue;
        files++;
        const n = ex.unpacked(a).reduce((s, x) => s + (x === 0x23 ? 1 : 0), 0);
        if (n) withHash.push(`${a.path.slice(1).join('/')}: ${n}`);
      }
      expect(files).toBeGreaterThan(10);
      if (v === 'debug') {
        // debug: no menu text file of any language holds one
        expect(withHash).toEqual([]);
        return;
      }
      // ECTS: the files of language 0 hold none. Files 0 and 2 of languages 1 to 4 are packed twice in this ROM
      // (formats/text decodeMenu), so the game, which unpacks once, reads packed bytes as strings, and 0x23 bytes
      // are among them.
      expect(withHash).toEqual(['1/0: 4', '1/2: 1', '2/0: 4', '2/2: 1', '3/0: 4', '3/2: 1', '4/0: 4', '4/2: 1']);
      const insn = (a: number) => decode(pp.code.words[(a - pp.code.vram) >> 2], a);
      const init = pp.view.segs[0];
      const text = (a: number) => {
        const s = pp.view.segs.find((x) => a >= x.base && a < x.base + x.code.length)!;
        return formatInsn(decode(u32(s.code, a - s.base), a)).replace(/\s+/g, ' ');
      };
      const pins = (rows: [number, string, number?][]) => {
        for (const [a, t, addr] of rows) {
          expect(text(a), hex(a)).toBe(t);
          if (addr !== undefined) expect(pp.view.lo.get(a), hex(a)).toBe(addr);
        }
      };
      // The loader (0x151CB938) takes the language from gSettings[10] (0x800D0FA0 + 10), loads the file with the
      // generic loader, and stores a pointer to each string of the buffer in the table at 0x800D0D40.
      const SETTINGS = 0x800d0fa0;
      pins([
        [0x151cb950, 'lb $v0, 0xFAA($v0)', SETTINGS + 10],
        [0x151cb940, 'addiu $t2, $t2, 0x685B', 0x800a685b],
        [0x151cb968, 'sb $v0, 0x0($t2)'],
        [0x151cba00, 'addiu $a1, $zero, 0x3'],
        [0x151cba04, 'addiu $a2, $zero, 0x1E'],
        [0x151cba14, 'jal 0x150280D4'],
        [0x151cba18, 'lbu $a3, 0x0($t2)'],
        [0x151cba38, 'addiu $a0, $a0, 0xD40', 0x800d0d40],
        [0x151cba40, 'sw $v1, 0x0($a0)'],
        [0x151cba84, 'sw $v1, 0x0($a0)'],
      ]);
      expect(insn(0x151cb950).op).toBe('lb');
      // The language setting: its range in the tables that save_validateSettings (0x151C3888) uses is 0 to 4, and its
      // default is 0.
      pins([
        [0x151c3890, 'lb $t6, 0x7204($t6)', 0x80077204], // the minimums
        [0x151c38b0, 'lb $t7, 0x721C($t7)', 0x8007721c], // the maximums
        [0x151c38c0, 'lb $v0, 0x71EC($v0)', 0x800771ec], // the defaults
      ]);
      const d = ex.game.data!, dv = ex.game.dataVram!;
      expect([d[0x800771ec + 10 - dv], d[0x80077204 + 10 - dv], d[0x8007721c + 10 - dv]]).toEqual([0, 0, 4]);
      // The saved record does not set it: save_readSettings (init code, 0x15006564 on) copies the record into
      // gSettings and then, on every path, fills all 28 bytes with -1 again, restores entry 16 and calls
      // save_validateSettings, which gives every entry its default.
      expect(init.base).toBeLessThan(0x15006518);
      pins([
        [0x1500655c, 'b 0x150065AC'],
        [0x150065a0, 'bne $v0, $a0, 0x1500657C'],
        [0x150065a8, 'addiu $v1, $zero, -0x1'],
        [0x150065b4, 'addiu $a0, $a0, 0xFBC', SETTINGS + 28],
        [0x150065b8, 'addiu $v0, $v0, 0xFA0', SETTINGS],
        [0x150065bc, 'addiu $v0, $v0, 0x4'],
        [0x150065c0, 'sb $v1, -0x4($v0)'],
        [0x150065c4, 'sb $v1, -0x3($v0)'],
        [0x150065c8, 'sb $v1, -0x2($v0)'],
        [0x150065cc, 'bne $v0, $a0, 0x150065BC'],
        [0x150065d0, 'sb $v1, -0x1($v0)'],
        [0x150065d4, 'jal 0x151C3888'],
        [0x150065d8, 'sb $a1, 0x10($a2)'],
      ]);
      // So the language is 0 unless a store of the game's own sets gSettings[10]. Besides the copies of defaults, the
      // stores that can reach it are the option menu's steps of the setting under its cursor (fn_151C88F0). The
      // tests of the option menu below show what those do, and that the cursor's option comes from a mask which the
      // mode index picks: still open.
      const w = stateWriters(pp.view, { bytes: d, vram: dv }, { base: SETTINGS, size: 24 });
      const reach = w.stores.filter((x) => x.indexed || x.offsets.includes(10));
      expect(reach.filter((x) => !x.indexed)).toEqual([]);
      expect([...new Set(reach.map((x) => pp.view.fnAt(x.at)!.start))].sort((a, b) => a - b).map(hex)).toEqual(['0x150064BC', '0x151C3820', '0x151C3888', '0x151C88F0', '0x151C9FEC']);
    });

    it('gPauseConfirm is 0 or 1: every store to it, read from the code', () => {
      const at = STATE[v].pauseConfirm;
      const d = ex.game.data!, dv = ex.game.dataVram!;
      const w = stateWriters(pp.view, { bytes: d, vram: dv }, { base: at, size: 1 });
      // one function names it; two stores; the pointer never leaves; the loads are signed bytes
      expect(w.functions.length).toBe(1);
      expect(w.escapes).toEqual([]);
      expect(w.stores.length).toBe(2);
      expect(w.loads.length).toBe(4);
      for (const l of w.loads) expect(l.insn, hex(l.at)).toMatch(/^lb /);
      // each store's value, over every path, with the loads of the byte itself taken as 0 or 1: inside 0..1
      const read = valueReader(pp.view, ex);
      const self = new Set(w.loads.map((l) => l.at));
      const values = w.stores.map((s) => {
        expect(s.insn, hex(s.at)).toMatch(/^sb /);
        const x = read(s.at, decode(pp.code.words[(s.at - pp.code.vram) >> 2], s.at).rt, (leaf) => (self.has(leaf.at) ? [0, 1] : undefined));
        expect(x.fail, `${hex(s.at)}: ${x.chain.join(' ; ')}`).toBeUndefined();
        return [x.lo, x.hi];
      });
      expect(values).toEqual(v === 'debug' ? [[0, 1], [0, 0]] : [[0, 1], [1, 1]]);
      // it starts as 0 (.data), and no .data word holds its address
      expect(d[at - dv]).toBe(0);
      for (let o = 0; o + 4 <= d.length; o += 4) expect(u32(d, o) === at, `.data word ${hex(dv + o)}`).toBe(false);
      // the two '#' calls that read it
      const reads = calls.flatMap((c) => c.hashes.filter((h) => h.leaves.some((l) => l.addr === at)).map((h) => [h.lo, h.hi]));
      expect(reads).toEqual([[31, 32], [29, 30]]);
    });

    it('gRoster holds -2 to 3: every store to it, read from the code', () => {
      // The roster is 16 signed bytes. Every store that the code makes through a pointer into it, with its value over
      // every path when the loads of roster bytes are taken as -2..3 (an invariant: it holds at the start, and every
      // store keeps it). Not checked: that a load or a store through such a pointer plus an index stays inside the
      // 16 bytes (docs/formats/textures.md, "What is not checked on the prototypes").
      const at = STATE[v].roster;
      const d = ex.game.data!, dv = ex.game.dataVram!;
      const data = { bytes: d, vram: dv };
      const w = stateWriters(pp.view, data, { base: at, size: 16, margin: 8 });
      const inside = (x: StateAccess) => x.indexed || x.offsets.some((o) => o >= 0 && o < 16);
      const stores = w.stores.filter(inside);
      const loads = new Map(w.loads.filter(inside).map((l) => [l.at, l]));
      const read = valueReader(pp.view, ex);
      const loops: number[] = [];
      for (const s of stores) {
        expect(s.insn, hex(s.at)).toMatch(/^sb /);
        const x = read(s.at, decode(pp.code.words[(s.at - pp.code.vram) >> 2], s.at).rt, (leaf) => (loads.has(leaf.at) && /\blb /.test(leaf.insn) ? ROSTER_RANGE : undefined));
        expect(x.fail, `${hex(s.at)}: ${x.chain.join(' ; ')}`).toBeUndefined();
        expect(x.lo! >= ROSTER_RANGE[0] && x.hi! <= ROSTER_RANGE[1], `${hex(s.at)}: ${x.lo}..${x.hi}`).toBe(true);
        // a store of a loop counter (US frontend.c: gRoster[j] = i, a controller number): bounded by the loop's test
        if (x.chain.some((c) => /the loop test/.test(c))) {
          loops.push(s.at);
          expect(x.hi).toBe(3);
          expect(x.chain.filter((c) => /the loop test/.test(c)).every((c) => /below 4 at the reader/.test(c)), x.chain.join(' ; ')).toBe(true);
        }
      }
      expect(stores.length).toBe(v === 'debug' ? 25 : 24);
      expect(loops).toEqual(STATE[v].rosterLoopStores);
      // The calls and returns that leave a register which can hold a pointer into the roster: at each call the callee
      // writes the register before it reads it, and nothing reads $v0 after the return (unexplainedEscapes).
      expect(w.escapes.length).toBe(STATE[v].rosterEscapes);
      expect(unexplainedEscapes(pp.view, data, w.escapes, liveReader(pp.view, ex))).toEqual([]);
      // it starts as 0, -1 x 15, and no .data word holds an address inside it (or just beside it)
      expect([...d.subarray(at - dv, at - dv + 16)]).toEqual([0, ...new Array(15).fill(0xff)]);
      for (let o = 0; o + 4 <= d.length; o += 4) expect(u32(d, o) >= at - 8 && u32(d, o) < at + 24, `.data word ${hex(dv + o)}`).toBe(false);
      // The '#' calls read a roster byte with `lb`, then branch on its sign: only the fall-through of the bltz (or
      // bltzl) reaches the call, with the register unchanged, and no branch of the function enters that code. So the
      // byte is 0 to 3 there, and the icon (the byte + 1) is 1 to 4.
      const insn = (a: number) => decode(pp.code.words[(a - pp.code.vram) >> 2], a);
      const text = (a: number) => formatInsn(insn(a)).replace(/\s+/g, ' ');
      const guarded = calls.flatMap((c) => c.hashes.flatMap((h) => h.leaves.filter((l) => STATE[v].rosterLoads.includes(l.at)).map((l) => ({ c, h, l }))));
      expect(guarded.map((x) => x.l.at)).toEqual(STATE[v].rosterLoads);
      for (const { c, h, l } of guarded) {
        expect(loads.has(l.at), hex(l.at)).toBe(true);
        expect(text(l.at), hex(l.at)).toMatch(/^lb /);
        const rt = insn(l.at).rt;
        let g = l.at + 4;
        while (g < c.call && !/^bltzl? /.test(text(g))) g += 4;
        const br = insn(g);
        expect(br.rs, `${hex(l.at)}: the guard at ${hex(g)}`).toBe(rt);
        expect(br.target! > c.call + 4 || br.target! < l.at, hex(g)).toBe(true);
        for (let k = l.at + 4; k < c.call; k += 4) expect(insn(k).writes === rt, hex(k)).toBe(false);
        const f = pp.view.fnAt(c.call)!;
        for (let k = f.start; k < f.end; k += 4) {
          const i = insn(k);
          if ((i.flow === 'branch' || i.flow === 'jump') && i.target !== undefined) expect(i.target > g + 4 && i.target <= c.call, `a branch into the guarded code at ${hex(k)}`).toBe(false);
        }
        for (let o = 0; o + 4 <= d.length; o += 4) expect(u32(d, o) > g + 4 && u32(d, o) <= c.call, `a switch case in the guarded code: ${hex(dv + o)}`).toBe(false);
        expect([h.lo, h.hi], hex(c.call)).toEqual([1, 4]);
      }
    });

    it('the slot counter of hud_drawModeMenuOverlay is below the slot count, 2 or 4', () => {
      const L = SLOT_LOOP[v];
      const insn = (a: number) => decode(pp.code.words[(a - pp.code.vram) >> 2], a);
      const text = (a: number) => formatInsn(insn(a)).replace(/\s+/g, ' ');
      const defs = defReader(pp.view, ex);
      const f = pp.view.fnAt(L.call)!;
      // the icon: `addiu $s0, $s1, 1` at `read`, stored to 0x10($sp) for the call
      expect(text(L.read)).toBe('addiu $s0, $s1, 0x1');
      expect(text(L.read + 4)).toBe('sw $s0, 0x10($sp)');
      const h = calls.find((c) => c.call === L.call)!.hashes[0];
      expect(h.chain.slice(0, 2).map((c) => c.replace(/^[0-9a-f]+ /, ''))).toEqual(['sw $s0, 0x10($sp)', 'addiu $s0, $s1, 0x1']);
      // the counter $s1 at `read`: 0 before the loop, or $s0 (the counter + 1) from the round before
      expect(text(L.zero)).toBe('move $s1, $zero');
      expect(text(L.move)).toBe('move $s1, $s0');
      const s1 = defs(L.read, 17)!;
      expect(s1.defs).toEqual([L.zero, L.move]);
      expect(defs(L.move, 16)!.defs).toEqual([L.read]);
      expect(defs(L.branch, 16)!.defs).toEqual([L.read]);
      // the loop goes on while $s0 is not the slot count, a signed byte of the frame loaded just before
      const br = insn(L.branch);
      expect(text(L.branch)).toMatch(/^bne \$s0, \$t\d, /);
      expect(br.target).toBe(L.head);
      const count = defs(L.branch, br.rt)!.defs;
      expect(count.length).toBeGreaterThan(0);
      for (const c of count) {
        expect(c > L.read && c < L.branch, hex(c)).toBe(true);
        expect(text(c), hex(c)).toMatch(new RegExp(`^lb \\$t\\d, 0x${L.countSlot.toString(16).toUpperCase()}\\(\\$sp\\)$`));
      }
      const dead = deadCopyReader(pp.view, ex);
      // when the loop ends (the branch falls through), the code does not come back to `read` with the same $s1
      expect(s1.through.has(L.branch + 8)).toBe(false);
      // the slot count: every store to that byte of the frame is before the loop and stores 2 or 4; nothing else
      // stores near it, and its address is never taken
      const read = valueReader(pp.view, ex);
      const values: number[] = [];
      for (let a = f.start; a < f.end; a += 4) {
        const i = insn(a);
        if (i.rs !== 29) continue;
        if (i.pair === 'store' && i.simm > L.countSlot - 8 && i.simm <= L.countSlot) {
          expect(text(a), hex(a)).toMatch(/^sb /);
          expect(i.simm, hex(a)).toBe(L.countSlot);
          expect(a < L.head, hex(a)).toBe(true);
          if (dead(a)) continue; // IDO's copy of a branch-likely's delay slot, which nothing reaches
          const x = read(a, i.rt, () => undefined);
          expect(x.fail, hex(a)).toBeUndefined();
          expect(x.lo).toBe(x.hi);
          values.push(x.lo!);
        }
        if (i.word >>> 26 === 0x09 && i.rt !== 29) expect(i.simm > L.countSlot - 0x40 && i.simm <= L.countSlot, `the address of a local near the count at ${hex(a)}`).toBe(false);
      }
      expect([...new Set(values)].sort()).toEqual([2, 4]);
      // So $s1 is 0 at first and stays below the count: $s0 = $s1 + 1 is at most the count, and the loop goes on only
      // when it is not the count. The icon $s1 + 1 is 1 to 4.
      expect(APART[v][L.call]).toEqual([1, Math.max(...values)]);
    });

    // ---- ECTS: the option menu ----
    // The state of a run of ECTS code (test/mipsrun.ts): the .data of the ROM, and what the test pokes. A load of
    // any other byte (the .bss, the stack) stops the run, and so does a read of a register that the test did not set.
    // A call is not followed: clobberCall makes the registers that the callee may change unknown, and takes the
    // callee to write no memory that the run reads later (test/mipsrun.ts). `calls` counts the calls by site and target.
    const machine = (calls?: Map<string, number>) => {
      const d = ex.game.data!, dv = ex.game.dataVram!;
      return new Machine({
        view: pp.view,
        read: (a) => (a >= dv && a < dv + d.length ? d[a - dv] : undefined),
        call: (target, m) => {
          const k = `${hex(m.pc)} -> ${hex(target)}`;
          calls?.set(k, (calls.get(k) ?? 0) + 1);
          clobberCall(m);
        },
      });
    };
    const SP = 0x803f0000;
    /** Runs on from where the machine is, to the next of `stops` (at least one instruction). */
    const resume = (m: Machine, ...stops: number[]) => {
      let first = true;
      return m.run(m.pc, (pc) => (first ? ((first = false), false) : stops.includes(pc)));
    };
    const table = (at: number, n: number) => {
      const d = ex.game.data!, dv = ex.game.dataVram!;
      return Array.from({ length: n }, (_, k) => (d[at - dv + k] << 24) >> 24);
    };
    /** The option menu from the start of its option loop, with no option enabled (so that it prints nothing). */
    const optionRun = (settings: number[], cursor: number, buttons: number, horizontal: number, scroll: number, calls?: Map<string, number>) => {
      const O = OPTION_MENU;
      const m = machine(calls);
      m.setR(29, SP);
      m.setR(30, 0); // $fp: the option mask
      // $f16 is 0.0: the function writes it only by `mtc1 $zero, $f16` (OPTION_MENU.f16Zero, pinned in the walk test),
      // and the loop sets it again at 0x151C8FE0, after its print call. A path with no option enabled skips that
      // mtc1, so the run starts with the value.
      m.setF(16, 0);
      m.poke(SP + 0x13c, 4, horizontal);
      settings.forEach((x, i) => m.poke(O.settings + i, 1, x & 0xff));
      m.poke(O.cursor, 1, cursor);
      m.poke(O.scroll, 4, floatToBits(scroll));
      m.poke(O.scrollSpeed, 4, 0);
      m.poke(O.menuPointer, 4, O.menuState);
      m.poke(O.menuState + 0x20, 2, buttons);
      m.poke(O.ticks, 4, 1);
      m.pc = O.loop;
      return m;
    };

    it.skipIf(v !== 'ects')('ECTS option menu: the descriptor walk gives three options a value icon, 15 to 22', () => {
      const O = OPTION_MENU;
      const text = textAt(pp.view);
      const insn = (a: number) => decode(pp.code.words[(a - pp.code.vram) >> 2], a);
      const f = pp.view.fnAt(O.call)!;
      expect([f.start, pp.fnAt(O.call)!.identical]).toEqual([O.fn, false]);
      // the print: only a kind below -1 reaches it, and the icon is the setting minus the kind
      const pinned: [number, string, number?][] = [
        [0x151c8d14, 'addiu $t5, $t5, 0x12E8', O.descriptors],
        [0x151c8d1c, 'addu $v1, $s2, $t5'],
        [O.kindLoad, 'lb $s5, 0x1($v1)'],
        [0x151c8cf4, 'addiu $s1, $s1, 0xFA0', O.settings],
        [0x151c8e34, 'bgez $s5, 0x151C8E60'],
        [0x151c8e3c, 'slti $at, $s5, -0x1'],
        [0x151c8e40, 'beqz $at, 0x151C8FD8'],
        [O.settingLoad, 'lb $t4, 0x0($s1)'],
        [O.call, 'jal 0x1503EF3C'],
        [O.call + 4, 'subu $a1, $t4, $s5'],
      ];
      for (const [a, t, addr] of pinned) {
        expect(text(a), hex(a)).toBe(t);
        if (addr !== undefined) expect(pp.view.lo.get(a), hex(a)).toBe(addr);
      }
      const h = calls.find((c) => c.call === O.call)!.hashes[0];
      expect(h.leaves.map((l) => l.at).sort()).toEqual([O.kindLoad, O.settingLoad]);
      // $f16, which the runs start as 0.0 (optionRun): every instruction of the function that writes it is
      // `mtc1 $zero, $f16`; the one in the option loop is at 0x151C8FE0, after the print call at 0x151C8FD0
      const f16: number[] = [];
      for (let a = f.start; a < f.end; a += 4) {
        const t = text(a);
        if (!/^c\./.test(t) && /^(mtc1 \S+, \$f16$|lwc1 \$f16,|\S+\.[sdwl] \$f16,)/.test(t)) f16.push(a);
      }
      expect(f16).toEqual(O.f16Zero);
      for (const a of O.f16Zero) expect(text(a), hex(a)).toBe('mtc1 $zero, $f16');
      expect(text(0x151c8fd0)).toBe('jal 0x1503EF3C');
      // The walk, run on the ECTS code itself with no option enabled: at each option, the setting pointer ($s1) and
      // the kind that the code loads. 22 options, settings 0 to 21 in order.
      const min = table(O.min, 22), max = table(O.max, 22);
      const m = optionRun(table(O.defaults, 22), 0, 0, 0, 0);
      const walk: [number, number][] = [];
      for (resume(m, O.kindLoad + 4, O.steps); m.pc !== O.steps; resume(m, O.kindLoad + 4, O.steps)) walk.push([(m.reg(17) >>> 0) - O.settings, m.reg(21)]);
      expect(walk.map((x) => x[0])).toEqual(Array.from({ length: 22 }, (_, i) => i));
      expect(walk.filter((x) => x[1] < -1)).toEqual(O.valueIcons);
      // The part that prints (skipped in that run) cannot change the walk: in the loop, only these instructions
      // write the setting pointer, the descriptor offset, the kind and the mask, or store to the two frame slots
      // that hold the range pointers; and the only addresses of locals that the function takes are two arrays.
      const writes: Record<number, number[]> = { 17: [], 18: [], 21: [], 30: [] };
      const slots: number[] = [], locals = new Set<number>();
      for (let a = f.start; a < f.end; a += 4) {
        const i = insn(a);
        if (a >= O.loopHead && a < O.steps) {
          if (i.writes in writes) writes[i.writes].push(a);
          if (i.pair === 'store' && i.rs === 29 && i.simm >= 0x4c && i.simm < 0x58) slots.push(a);
        }
        if (i.word >>> 26 === 0x09 && i.rs === 29 && i.rt !== 29) locals.add(i.simm);
      }
      expect(writes).toEqual({ 17: [0x151c90bc], 18: [0x151c901c, 0x151c9038, 0x151c9040, 0x151c9044], 21: [O.kindLoad], 30: [] });
      expect(slots).toEqual([0x151c90ac, 0x151c90b0]);
      expect([...locals].sort((x, y) => x - y)).toEqual([0x8c, 0xc4]);
      // the six cases of the walk's switch are one address inside the loop
      const d = ex.game.data!, dv = ex.game.dataVram!;
      expect(Array.from({ length: 6 }, (_, k) => u32(d, O.advanceCases - dv + 4 * k))).toEqual(new Array(6).fill(0x151c9018));
      // nothing stores to the tables that the walk reads, and no .data word holds an address in them
      for (const [base, size] of [[O.defaults, 0x48], [O.descriptors, 0x3c], [O.advanceCases, 0x18]]) {
        const w = stateWriters(pp.view, { bytes: d, vram: dv }, { base, size });
        expect(w.stores, hex(base)).toEqual([]);
        expect(unexplainedEscapes(pp.view, { bytes: d, vram: dv }, w.escapes, liveReader(pp.view, ex)), hex(base)).toEqual([]);
        for (let o = 0; o + 4 <= d.length; o += 4) expect(u32(d, o) >= base && u32(d, o) < base + size, `.data word ${hex(dv + o)}`).toBe(false);
      }
      // The icon. A setting is within one step of its range when the loop reads it (the next test), so:
      const icons = O.valueIcons.map(([i, kind]) => [min[i] - 1 - kind, max[i] + 1 - kind]);
      expect(icons).toEqual([[18, 22], [16, 19], [15, 17]]);
      expect(O.kind).toEqual([Math.min(...O.valueIcons.map((x) => x[1])), Math.max(...O.valueIcons.map((x) => x[1]))]);
      expect(O.setting).toEqual([Math.min(...O.valueIcons.map(([i]) => min[i] - 1)), Math.max(...O.valueIcons.map(([i]) => max[i] + 1))]);
      const entry = p.hashCalls.find((x) => x[0] === O.call)!;
      expect([entry[2], entry[3]]).toEqual([Math.min(...icons.map((x) => x[0])), Math.max(...icons.map((x) => x[1]))]);
      expect([h.lo, h.hi]).toEqual([entry[2], entry[3]]);
    });

    it.skipIf(v !== 'ects')('ECTS settings stay within one step of their range: every store, run on the ECTS code', () => {
      // The invariant: at every store, settings 9, 20 and 21 (the three with a value icon) are in min - 1 to max + 1.
      // The stores are found by test/statewriters.ts; what each stores is shown by running the code.
      const O = OPTION_MENU;
      const text = textAt(pp.view);
      const d = ex.game.data!, dv = ex.game.dataVram!;
      const data = { bytes: d, vram: dv };
      const min = table(O.min, 22), max = table(O.max, 22), def = table(O.defaults, 22);
      for (let i = 0; i < 22; i++) expect(min[i] <= def[i] && def[i] <= max[i], `setting ${i}`).toBe(true);
      // The start: the settings are .bss, which a cold boot clears, so each is 0 until the first copy of the defaults
      // (2. below). 0 is inside min - 1 .. max + 1 for the three settings with a value icon. A warm boot keeps the
      // .bss (the two clears of the init code are pinned in the test 'ECTS: what picks the option mask'); this test
      // does not cover that start, so the bound holds from a cold boot.
      expect(O.settings >= dv + d.length && O.settings > 0x80017f90 && O.settings + 24 <= 0x800de630).toBe(true);
      for (const [i] of O.valueIcons) expect(min[i] - 1 <= 0 && 0 <= max[i] + 1, `setting ${i} at a cold boot`).toBe(true);
      const settingsOf = (m: Machine) => Array.from({ length: 22 }, (_, i) => (m.load(O.settings + i, 1) << 24) >> 24);
      const inSettings = (m: Machine) => m.stores.filter((s) => s.addr >= O.settings && s.addr < O.settings + 24);
      // 1. The functions that store to the 24 settings, and the pointers that leave them.
      const w = stateWriters(pp.view, data, { base: O.settings, size: 24 });
      const fnOf = (a: number) => pp.view.fnAt(a)!.start;
      const RESET = 0x151c3820, VALIDATE = 0x151c3888, INIT_MENU = 0x151c9fec, READ = 0x150064bc, MODE_PAGE = 0x151c5ce4, APPLY_MODE = 0x151c7ab8;
      expect([...new Set(w.stores.map((s) => fnOf(s.at)))].sort((x, y) => x - y)).toEqual([READ, RESET, VALIDATE, MODE_PAGE, APPLY_MODE, O.fn, INIT_MENU]);
      expect([...new Set(w.stores.filter((s) => s.indexed).map((s) => fnOf(s.at)))].sort((x, y) => x - y)).toEqual([READ, RESET, VALIDATE, O.fn, INIT_MENU]);
      // the stores with a fixed offset reach none of the three (and not the language, setting 10)
      const fixed = new Set(w.stores.filter((s) => !s.indexed).flatMap((s) => s.offsets));
      expect([...fixed].sort((x, y) => x - y)).toEqual([0, 1, 2, 3, 4, 6, 7, 11, 13, 14, 16, 17, 18, 19]);
      // one pointer into the settings is left in $a3 at a call that test/statewriters.ts does not explain: the callee
      // (a switch with seven cases inside it) names $a3 nowhere and calls nothing
      const open = unexplainedEscapes(pp.view, data, w.escapes, liveReader(pp.view, ex));
      expect(open.map((e) => [e.at, e.why])).toEqual([[0x151cabb0, 'the pointer is in $7 at a call']]);
      const callee = pp.view.fnAt(0x150804b0)!;
      expect(text(0x151cabb0)).toBe('jal 0x150804B0');
      expect(callee.start).toBe(0x150804b0);
      let switches = 0;
      for (let a = callee.start; a < callee.end; a += 4) {
        expect(/\$a3\b/.test(text(a)) || /^jalr? /.test(text(a)), hex(a)).toBe(false);
        if (/^jr /.test(text(a)) && text(a) !== 'jr $ra') switches++;
      }
      const cases: number[] = [];
      for (let o = 0; o + 4 <= d.length; o += 4) if (u32(d, o) >= callee.start && u32(d, o) < callee.end) cases.push(u32(d, o));
      expect([switches, cases.length]).toEqual([1, 7]);
      for (let o = 0; o + 4 <= d.length; o += 4) expect(u32(d, o) >= O.settings && u32(d, o) < O.settings + 24, `.data word ${hex(dv + o)}`).toBe(false);
      // 2. save_resetSettings and the start of save_initMenu copy the 22 defaults, each to its own setting.
      for (const [from, to] of [[RESET, 0xffffffff], [INIT_MENU, 0x151ca058]]) {
        const m = machine();
        m.setR(29, SP);
        m.setR(31, -1);
        for (let i = 0; i < 24; i++) m.poke(O.settings + i, 1, 0x55);
        m.run(from, (pc) => pc >>> 0 === to);
        expect(settingsOf(m), hex(from)).toEqual(def);
        expect(inSettings(m).length, hex(from)).toBe(22);
        expect(m.stores.every((s) => (s.addr >= O.settings && s.addr < O.settings + 22) || (s.addr >= SP - 0x40 && s.addr < SP)), hex(from)).toBe(true);
      }
      expect(text(0x151ca058)).toBe('jal 0x151CBB3C');
      // 3. save_validateSettings gives a setting outside its range its default and leaves the others: run for every
      // byte value in every setting, and for mixed settings.
      const validate = (settings: number[]) => {
        const m = machine();
        m.setR(31, -1);
        settings.forEach((x, i) => m.poke(O.settings + i, 1, x & 0xff));
        m.run(VALIDATE, (pc) => pc >>> 0 === 0xffffffff);
        expect(m.stores.every((s) => s.addr >= O.settings && s.addr < O.settings + 22 && (s.value << 24) >> 24 === def[s.addr - O.settings])).toBe(true);
        return settingsOf(m);
      };
      for (let x = -128; x < 128; x++) expect(validate(new Array(22).fill(x)), `all ${x}`).toEqual(def.map((dflt, i) => (x >= min[i] && x <= max[i] ? x : dflt)));
      let seed = 12345;
      const rnd = () => ((seed = (Math.imul(seed, 1103515245) + 12345) | 0), ((seed >>> 16) & 0xff) - 128);
      for (let k = 0; k < 300; k++) {
        const s = Array.from({ length: 22 }, (_, i) => (k % 3 === 0 ? rnd() : min[i] + (((rnd() + 128) % (max[i] - min[i] + 3)) - 1)));
        expect(validate(s)).toEqual(s.map((x, i) => (x >= min[i] && x <= max[i] ? x : def[i])));
      }
      // save_readSettings ends with validate after it filled every setting with -1 (pinned in the menu text test), so
      // it leaves defaults. The two other functions store with fixed offsets only (above).
      // 4. The option menu. Its loop clamps each of the 22 settings to its range, whatever the mask is. Then, when the
      // list does not scroll, the buttons step the setting under the cursor by one, and the setting under the new
      // cursor wraps. Run for every cursor 0 to 21, every combination of the four buttons, both layouts, scrolling or
      // not, from settings inside and outside their ranges. The cursor stays 0 to 21: it starts as 0, and the end of
      // this function stores a cursor of 0 to 21 from one of 0 to 21 (the test 'ECTS: what picks the option mask'
      // below). A larger cursor reads past the 22 settings (from 0x151C92D4), and the run stops there.
      const stepStores = new Set<number>(), clampStores = new Set<number>();
      const calls = new Map<string, number>();
      let runs = 0;
      const patterns: [string, number[]][] = [['min', min], ['max', max], ['default', def], ['low', min.map((_, i) => -128 + i)], ['high', max.map((_, i) => 127 - i)]];
      for (const [name, start] of patterns)
        for (const horizontal of [0, 1])
          for (const scroll of [0, 0.5])
            for (let cursor = 0; cursor < 22; cursor++)
              for (let buttons = 0; buttons < 16; buttons++) {
                const m = optionRun(start, cursor, buttons, horizontal, scroll, calls);
                m.run(O.loop, (pc) => pc === O.steps);
                const clamped = settingsOf(m);
                if (clamped.some((x, i) => x !== Math.min(Math.max(start[i], min[i]), max[i]))) expect(clamped, name).toEqual(start.map((x, i) => Math.min(Math.max(x, min[i]), max[i])));
                for (const s of inSettings(m)) clampStores.add(s.pc);
                const n = m.stores.length;
                m.run(O.steps, (pc) => pc === O.stepsEnd);
                const after = settingsOf(m);
                if (!after.every((x, i) => x >= min[i] - 1 && x <= max[i] + 1)) expect(after, `${name} cursor ${cursor} buttons ${buttons} layout ${horizontal} scroll ${scroll}`).toEqual(clamped);
                // while the list scrolls, no setting changes
                if (scroll > 0 && m.stores.length !== n) expect(m.stores.slice(n), 'a store while the list scrolls').toEqual([]);
                for (const s of m.stores.slice(n)) if (s.addr >= O.settings && s.addr < O.settings + 24) stepStores.add(s.pc);
                runs++;
              }
      expect(runs).toBe(5 * 2 * 2 * 22 * 16);
      // The calls that the sweep did not follow (clobberCall): the callee is taken to write no memory that the run
      // reads later, which is not shown (docs/formats/textures.md, "What is not checked on the prototypes").
      expect([...calls]).toEqual([['0x151C92B8 -> 0x150FBBD4', 3300]]);
      // every store of the function to the settings ran in the sweep; none is after the steps
      const own = w.stores.filter((s) => fnOf(s.at) === O.fn).map((s) => s.at);
      expect([...clampStores, ...stepStores].sort((x, y) => x - y)).toEqual(own);
      expect([...clampStores].sort((x, y) => x - y)).toEqual([0x151c906c, 0x151c9088]);
      expect(own.every((a) => a < O.stepsEnd)).toBe(true);
      // 5. The steps start from clamped settings only if nothing steps a setting between the loop's clamp and the
      // steps. The other stores (2 and 3) store values inside the range. So the question is the option menu itself:
      // no function that its calls can reach calls it. The calls are direct, except in one function of the init code
      // (a formatter) whose calls go through $s4, its first argument: its two callers pass two functions, which the
      // search follows too. No pair and no .data word holds the address of the option menu.
      const jal = (a: number) => {
        const s = pp.view.segs.find((x) => a >= x.base && a < x.base + x.code.length)!;
        const i = decode(u32(s.code, a - s.base), a);
        return i.flow === 'call' ? i.target : undefined;
      };
      const FORMATTER = 0x10001e80, OUTPUTS = [0x10001e20, 0x151d4490];
      const reach = new Set<number>(), indirect: number[] = [];
      const todo = [O.fn];
      while (todo.length) {
        const g = pp.view.fnAt(todo.pop()!)!;
        if (reach.has(g.start)) continue;
        reach.add(g.start);
        for (let a = g.start; a < g.end; a += 4) {
          const t = jal(a);
          if (t !== undefined) todo.push(t);
          if (/^jalr /.test(text(a))) indirect.push(a);
        }
        if (g.start === FORMATTER) todo.push(...OUTPUTS);
      }
      expect([...new Set(indirect.map(fnOf))]).toEqual([FORMATTER]);
      for (const a of indirect) expect(text(a)).toBe('jalr $s4');
      const fm = pp.view.fnAt(FORMATTER)!;
      const s4: string[] = [];
      for (let a = fm.start; a < fm.end; a += 4) {
        const s = pp.view.segs.find((x) => a >= x.base && a < x.base + x.code.length)!;
        if (decode(u32(s.code, a - s.base), a).writes === 20) s4.push(text(a));
      }
      expect(s4).toEqual(['move $s4, $a0', 'lw $s4, 0x28($sp)']);
      const callers: number[] = [];
      for (const seg of pp.view.segs) for (let o = 0; o + 4 <= seg.code.length; o += 4) if (jal(seg.base + o) === FORMATTER) callers.push(seg.base + o);
      expect(callers).toEqual([0x10001e68, 0x151d44dc]);
      // each caller builds $a0 by one pair, in the straight line before its call
      expect([pp.view.lo.get(0x10001e5c), text(0x10001e5c), pp.view.lo.get(0x151d44d0), text(0x151d44d0)]).toEqual([OUTPUTS[0], 'addiu $a0, $a0, 0x1E20', OUTPUTS[1], 'addiu $a0, $a0, 0x4490']);
      for (const [pair, call] of [[0x10001e5c, 0x10001e68], [0x151d44d0, 0x151d44dc]])
        for (let a = pair + 4; a <= call + 4; a += 4) {
          const s = pp.view.segs.find((x) => a >= x.base && a < x.base + x.code.length)!;
          const i = decode(u32(s.code, a - s.base), a);
          expect(i.writes === 4 || (a !== call && i.flow !== undefined && i.flow !== 'none'), hex(a)).toBe(false);
        }
      // (the two functions are starts of functions, and the search above followed them like the others)
      for (const cb of OUTPUTS) expect([pp.view.fnAt(cb)!.start, reach.has(cb)]).toEqual([cb, true]);
      // the search reached the option menu only as its start
      for (const g of reach) for (let a = g; a < pp.view.fnAt(g)!.end; a += 4) expect(jal(a) === O.fn, hex(a)).toBe(false);
      expect(addressRefs(pp.code, O.fn)).toEqual([]);
      for (let o = 0; o + 4 <= d.length; o += 4) expect(u32(d, o) === O.fn, `.data word ${hex(dv + o)}`).toBe(false);
    });

    it.skipIf(v !== 'ects')('ECTS: what picks the option mask, and what the open call and the formats still need', () => {
      // Open (protocensus.ts iconOpen). The language (gSettings[10]) changes only by a step of the option menu with
      // the cursor on option 10, and the cursor rests on an option of the mask. This test pins what decides the mask
      // and lists the state that a proof still has to bound. It proves no bound.
      const O = OPTION_MENU;
      const text = textAt(pp.view);
      const d = ex.game.data!, dv = ex.game.dataVram!;
      const data = { bytes: d, vram: dv };
      const defs = defReader(pp.view, ex);
      const pinned = (rows: [number, string, number?][]) => {
        for (const [a, t, addr] of rows) {
          expect(text(a), hex(a)).toBe(t);
          if (addr !== undefined) expect(pp.view.lo.get(a), hex(a)).toBe(addr);
        }
      };
      expect(callSites(pp.code, O.fn)).toEqual([0x151c4f08, 0x151c63cc]);
      // The first caller passes one of two constants. Neither has bit 10.
      pinned([[0x151c4ed4, 'lui $a0, 0x30'], [0x151c4ed8, 'ori $a0, $a0, 0x200'], [0x151c4ef8, 'lui $a0, 0x30'], [0x151c4efc, 'ori $a0, $a0, 0x8200']]);
      expect(defs(0x151c4f08, 4)!.defs).toEqual([0x151c4ed8, 0x151c4efc]);
      expect([0x300200 & 0x400, 0x308200 & 0x400]).toEqual([0, 0]);
      // The second caller (save_updateOptionsPage) passes a word of the table at 0x800913EC. The index is byte 4 of
      // a mode record (10 bytes, table at 0x80091324), and the record is that of the mode index, a signed byte at
      // offset 0x42 of the menu state.
      const MODES = 0x80091324, MASKS = 0x800913ec;
      pinned([
        [0x151c62dc, 'lb $t7, 0x42($v0)'],
        [0x151c62e8, 'sll $t8, $t7, 2'],
        [0x151c62ec, 'addu $t8, $t8, $t7'],
        [0x151c62f0, 'sll $t8, $t8, 1'],
        [0x151c62f8, 'lb $t9, 0x1328($t9)', MODES + 4],
        [0x151c6304, 'sll $t1, $t9, 2'],
        [0x151c630c, 'lw $t2, 0x13EC($t2)', MASKS],
        [0x151c6318, 'sw $t2, 0x24($sp)'],
        [0x151c63c0, 'lw $a0, 0x24($sp)'],
      ]);
      // With the 13 mode records (0 to 12) no mask has bit 10. The same holds for every mode index from -6 to 14,
      // and fails at -7 and at 15: so the language stays 0 if the mode index stays in -6..14.
      const s8 = (a: number) => (d[a - dv] << 24) >> 24;
      const clear = (mode: number) => (u32(d, MASKS + 4 * s8(MODES + 4 + 10 * mode) - dv) & 0x400) === 0;
      let lo = 0, hi = 0;
      while (clear(lo - 1)) lo--;
      while (clear(hi + 1)) hi++;
      expect([clear(0), lo, hi]).toEqual([true, -6, 14]);
      for (const [base, size] of [[MODES, 0xf0]]) expect(stateWriters(pp.view, data, { base, size }).stores).toEqual([]);
      // The cursor of the option menu: its two stores (0, and the option menu's own at its end).
      expect(stateWriters(pp.view, data, { base: O.cursor, size: 1 }).stores.map((s) => s.at)).toEqual([0x151c4d10, 0x151c9444]);
      pinned([[0x151c4d10, 'sb $zero, 0x71CC($at)', O.cursor], [0x151c90c8, 'move $s2, $a0'], [0x151c9444, 'sb $s2, 0x71CC($at)', O.cursor]]);
      // (the cursor is a byte of .data, loaded at every boot, and it starts as 0; no .data word holds its address)
      expect(O.cursor >= dv && O.cursor < dv + d.length && d[O.cursor - dv] === 0).toBe(true);
      for (let o = 0; o + 4 <= d.length; o += 4) expect(u32(d, o) === O.cursor, `.data word ${hex(dv + o)}`).toBe(false);
      // The end of the option menu, run on the ECTS code from its steps to that store, with each mask of the two
      // callers: from a cursor of 0 to 21 it stores a cursor of 0 to 21 whose option is in the mask, and it steps
      // no setting but the one under the cursor it started with (and setting 3, which it clears).
      const masks = [0x300200, 0x308200, ...Array.from({ length: 10 }, (_, k) => u32(d, MASKS + 4 * k - dv))];
      for (let mode = 0; mode <= 12; mode++) expect(s8(MODES + 4 + 10 * mode) >= 0 && s8(MODES + 4 + 10 * mode) < 10, `mode ${mode}`).toBe(true);
      const min = table(O.min, 22), max = table(O.max, 22);
      let runs = 0;
      for (const mask of masks)
        for (const horizontal of [0, 1])
          for (const [scroll, speed] of [[0, 0], [0.5, 0], [0.99, 0.05], [0.01, -0.05]])
            for (let cursor = 0; cursor < 22; cursor++)
              for (let buttons = 0; buttons < 16; buttons++) {
                const m = optionRun(max.map((x, i) => (buttons & 1 ? x : min[i])), cursor, buttons, horizontal, scroll);
                m.poke(O.scrollSpeed, 4, floatToBits(speed));
                m.poke(SP + 0x140, 4, 0);
                m.setR(30, mask);
                m.setR(4, cursor);
                const before = Array.from({ length: 22 }, (_, i) => m.load(O.settings + i, 1));
                m.run(O.steps, (pc) => pc === 0x151c9448);
                const out = m.load(O.cursor, 1);
                const changed = before.map((x, i) => (m.load(O.settings + i, 1) !== x ? i : -1)).filter((i) => i >= 0 && i !== 3);
                if (!(out < 22 && (mask >>> out) & 1 && changed.every((i) => i === cursor))) expect([out, changed], `mask ${hex(mask)} cursor ${cursor} buttons ${buttons} layout ${horizontal} scroll ${scroll}`).toEqual('a cursor in the mask');
                runs++;
              }
      expect(runs).toBe(12 * 2 * 4 * 22 * 16);
      // The menu state (0x90 bytes behind the pointer at 0x80077128). The stores with a fixed offset to the fields
      // that a proof needs: the mode index (one store: the page cursor plus the first mode of the stop), the page
      // cursor, `menu`, currentStop, displayedStop and stepSpeed.
      const w = stateWriters(pp.view, data, { base: O.menuState, size: 0x90, pointer: O.menuPointer });
      expect(w.pointerStores.map((s) => s.at)).toEqual([0x151ca084]);
      expect(u32(d, O.menuPointer - dv)).toBe(0);
      const at = (off: number) => w.stores.filter((s) => !s.indexed && s.offsets.includes(off)).map((s) => s.at);
      expect(at(0x42)).toEqual([0x151c6014]);
      expect(at(0x41)).toEqual([0x151c4cbc, 0x151c5f44, 0x151c5f80, 0x151c5fb4, 0x151c5fcc, 0x151ca0bc]);
      expect(at(0x3e)).toEqual([0x151c4428, 0x151ca0ac, 0x151ccb24]);
      expect(at(0x2b)).toEqual([0x151c4430, 0x151ca09c, 0x151cbd7c, 0x151cbf94, 0x151cbfc4, 0x151cc010, 0x151cc02c, 0x151cc8f4, 0x151cc994, 0x151cc9d0, 0x151ccadc]);
      expect(at(0x2c)).toEqual([0x151c443c, 0x151ca118, 0x151ccb9c, 0x151ccbc0, 0x151ccbd8, 0x151ccbf4, 0x151ccc28]);
      expect(at(0x04)).toEqual([0x151ca094, 0x151cbd48, 0x151cbd6c, 0x151cbfac, 0x151cbff0]);
      // the end of a camera step adds 1 to currentStop and does not wrap it
      pinned([[0x151cbd74, 'lb $t3, 0x2B($s2)'], [0x151cbd78, 'addiu $t4, $t3, 0x1'], [0x151cbd7c, 'sb $t4, 0x2B($s2)'], [0x151cbd80, 'b 0x151CC034']]);
      // Open: the stores with an index. Those of save_updateMenuPages are in one loop over the four controllers (a
      // short at 0x22 + 2 * i, bytes at 0x2E, 0x32, 0x36 and 0x3A + i); the loop goes on while the counter is not 4.
      const indexed = new Map<number, number>();
      for (const s of w.stores.filter((x) => x.indexed)) indexed.set(pp.view.fnAt(s.at)!.start, (indexed.get(pp.view.fnAt(s.at)!.start) ?? 0) + 1);
      expect([...indexed]).toEqual([[0x151c44e4, 21], [0x151ca408, 1], [0x151cb09c, 5]]);
      pinned([[0x151c467c, 'move $a0, $zero'], [0x151c4680, 'move $a3, $zero'], [0x151c49d0, 'addiu $a0, $a0, 0x1']]);
      pinned([[0x151c49e8, 'addiu $a0, $a0, 0x1'], [0x151c49ec, 'addiu $at, $zero, 0x4'], [0x151c49f0, 'bne $a0, $at, 0x151C4714'], [0x151c49f4, 'addiu $a3, $a3, 0x2']]);
      expect([defs(0x151c4714, 4)!.defs, defs(0x151c4714, 7)!.defs]).toEqual([[0x151c467c, 0x151c49d0, 0x151c49e8], [0x151c4680, 0x151c49f4]]);
      for (const s of w.stores.filter((x) => x.indexed && pp.view.fnAt(x.at)!.start === 0x151c44e4)) expect(s.at >= 0x151c4714 && s.at < 0x151c49f0, hex(s.at)).toBe(true);
      // The five of fn_151CB09C add to the scores of a match (0x45 + i, and shorts at 0x56 to 0x62 + 14 * i). Four
      // use an index that the code tests for 0 or more. The fifth (0x5E + 14 * j, at 0x151CB2B4) uses the index of its
      // second argument in the player array, which has an upper test only.
      pinned([[0x151cb13c, 'bltz $a3, 0x151CB928'], [0x151cb290, 'slt $at, $a1, $t3'], [0x151cb294, 'beqz $at, 0x151CB2B8'], [0x151cb2b4, 'sh $t5, 0x5E($v0)']]);
      // Open: nine places where a pointer to the menu state leaves a function. Two are calls of bzero on the scores.
      const open = unexplainedEscapes(pp.view, data, w.escapes, liveReader(pp.view, ex));
      expect([w.escapes.length, open.length]).toEqual([32, 9]);
      pinned([
        [0x151c7fdc, 'addiu $a1, $zero, 0x38'],
        [0x151c7fe0, 'jal 0x10006870'],
        [0x151c7fe4, 'addiu $a0, $a0, 0x56'],
        [0x151c7ff0, 'addiu $a1, $zero, 0x10'],
        [0x151c7ff4, 'jal 0x10006870'],
        [0x151c7ff8, 'addiu $a0, $a0, 0x45'],
      ]);
      // The start. A cold boot clears all memory from 0x80017F90 with the same function. A warm boot (the reset
      // button) clears from 0x800DE630 only: the menu state and the settings keep what the game last stored, also
      // when the reset came in the middle of a function.
      pinned([
        [0x10001188, 'lw $t6, 0x30C($t6)', 0x8000030c],
        [0x1000118c, 'bnez $t6, 0x100011B0'],
        [0x10001194, 'addiu $a0, $a0, 0x7F90', 0x80017f90],
        [0x100011a0, 'jal 0x10006870'],
        [0x100011b4, 'addiu $a0, $a0, -0x19D0', 0x800de630],
        [0x100011bc, 'jal 0x10006870'],
      ]);
      expect(O.menuState > 0x80017f90 && O.settings + 24 < 0x800de630).toBe(true);
      // The loader of the menu text (0x151CB938): two callers. It stores one pointer for each string of the file, with
      // no test against the size of the table (152 words up to the settings), and 80 pointers for the second file,
      // with no test against the end of that file.
      expect(callSites(pp.code, 0x151cb938)).toEqual([0x151ca264, 0x151ca274]);
      pinned([[0x151cba7c, 'sltu $at, $v1, $a1'], [0x151cba80, 'bnel $at, $zero, 0x151CBA44'], [0x151cbadc, 'addiu $a1, $zero, 0x140'], [0x151cbb24, 'bnel $a0, $a1, 0x151CBAE4']]);
      expect((O.settings - 0x800d0d40) / 4).toBe(152);
    });
  });
}
