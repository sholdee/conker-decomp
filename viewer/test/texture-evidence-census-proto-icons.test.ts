// The gHudIcons index of the prototypes (debug, ECTS), read from their own code: the tables hashCalls and
// variableFormats of src/formats/texture/evidence/protocensus.ts, derived again from the local ROMs
// (docs/formats/textures.md "Load census of the prototypes", docs/formats/open-questions.md T6).
//
// The icon of a queued text node is the argument word that a '#' of a format takes (text_parseFormat). So:
//  - text_parseFormat has two callers, text_printAt and text_print, and nothing else calls or names the three;
//  - every call of the two is listed with its format (test/iconargs.ts printCalls). A constant format is parsed as
//    the game parses it; every '#' found is the format "#", and its argument is evaluated over every path;
//  - a load in an argument is bounded only by a reading of this ROM's code that this file repeats: gPauseConfirm
//    (test/statewriters.ts finds every store to it). The other state is listed as open, with what was found.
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
import { deadCopyReader, defReader, liveReader, printCalls, valueReader, type IconLeaf, type PrintCall } from './iconargs.ts';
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
  ects: { calls: [33, 31, 2], largest: 51, indexMax: 254 },
};

/** The '#' calls that the interval reading leaves open and a test below reads apart: the call and its icons. */
const APART: Record<ProtoId, Record<number, [number, number]>> = {
  debug: { [SLOT_LOOP.debug.call]: [1, 4] },
  ects: { [SLOT_LOOP.ects.call]: [1, 4] },
};

/** ECTS: the strings in .data that start with "#define", and the %hi/%lo pairs that build the address of one. */
const ECTS_DEFINE_STRINGS = [23, 23];

/** The bounds of the loads that this file proves: gPauseConfirm is 0 or 1; a roster byte behind its sign branch is 0 to 3. */
const leafBound = (v: ProtoId) => (leaf: IconLeaf): [number, number] | undefined => {
  if (leaf.addr === STATE[v].pauseConfirm && /\blb /.test(leaf.insn)) return [0, 1];
  if (STATE[v].rosterLoads.includes(leaf.at) && /\blb /.test(leaf.insn)) return [0, ROSTER_RANGE[1]];
  return undefined;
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
      // stores that can reach it are the option menu's steps of the selected setting (fn_151C88F0): not read yet.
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
  });
}
