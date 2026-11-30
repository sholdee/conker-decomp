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
import { printCalls, valueReader, type IconLeaf, type PrintCall } from './iconargs.ts';
import { pairProto, type ProtoPairing } from './protopair.ts';
import { explorer, hasRom } from './roms.ts';
import { stateWriters, type StateAccess } from './statewriters.ts';

const hex = (n: number) => `0x${(n >>> 0).toString(16).toUpperCase()}`;

/** The state the '#' arguments read, per ROM: gPauseConfirm (one byte) and gRoster (16 bytes). */
const STATE: Record<ProtoId, { pauseConfirm: number; roster: number; rosterOpenStores: number[]; rosterEscapes: number }> = {
  debug: { pauseConfirm: 0x80068d94, roster: 0x80068e40, rosterOpenStores: [0x151e2ff0, 0x151e4764], rosterEscapes: 5 },
  ects: { pauseConfirm: 0x800770f0, roster: 0x800771dc, rosterOpenStores: [0x151c683c, 0x151c7ef4], rosterEscapes: 4 },
};

/** ECTS: the strings in .data that start with "#define", and the %hi/%lo pairs that build the address of one. */
const ECTS_DEFINE_STRINGS = [23, 23];

/** The bounds of the loads that this file proves: gPauseConfirm is 0 or 1. */
const leafBound = (v: ProtoId) => (leaf: IconLeaf): [number, number] | undefined => (leaf.addr === STATE[v].pauseConfirm && /\blb /.test(leaf.insn) ? [0, 1] : undefined);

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
      expect(hashes.map(({ c, h }) => [c.call, c.callee === 'text_print' ? 'p' : 'a', h.fail ? undefined : h.lo, h.fail ? undefined : h.hi])).toEqual(p.hashCalls.map((x) => x.slice(0, 4)));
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
      expect([p.hashCalls.length, bounded.length, open.length]).toEqual(v === 'debug' ? [52, 43, 9] : [33, 28, 5]);
      for (const [at, , lo, hi] of bounded) expect(lo! >= 1 && hi! <= icons.count, `${hex(at)}: ${lo}..${hi}`).toBe(true);
      expect(Math.max(...bounded.map((x) => x[3]!))).toBe(v === 'debug' ? 88 : 51);
      // the open calls and the open formats keep the bound at every record a u8 reaches
      expect(p.iconOpen.length).toBeGreaterThan(0);
      expect(protoIconIndexMax(p)).toBe(ICON_INDEX_MAX);
      // protoIconIndexMax: the largest icon - 1 only when every call is bounded from 0 up and nothing is open
      const closed: ProtoCensus = { ...p, hashCalls: bounded, iconOpen: [] };
      expect(protoIconIndexMax(closed)).toBe((v === 'debug' ? 88 : 51) - 1);
      expect(protoIconIndexMax({ ...closed, iconOpen: ['x'] })).toBe(ICON_INDEX_MAX);
      expect(protoIconIndexMax({ ...closed, hashCalls: [...bounded, open[0]] })).toBe(ICON_INDEX_MAX);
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

    it('gRoster: what its stores store, and what is not read yet', () => {
      // Open (protocensus.ts iconOpen): this is the reading so far, not a bound. The roster is 16 signed bytes; the
      // '#' calls pass a byte + 1 when it is not negative. Every store that the code makes through a pointer into
      // the roster, with its value over every path when the loads of roster bytes are taken as -2..3:
      const at = STATE[v].roster;
      const d = ex.game.data!, dv = ex.game.dataVram!;
      const w = stateWriters(pp.view, { bytes: d, vram: dv }, { base: at, size: 16, margin: 8 });
      const inside = (x: StateAccess) => x.indexed || x.offsets.some((o) => o >= 0 && o < 16);
      const stores = w.stores.filter(inside);
      const loads = new Map(w.loads.filter(inside).map((l) => [l.at, l]));
      const read = valueReader(pp.view, ex);
      const open: number[] = [];
      for (const s of stores) {
        expect(s.insn, hex(s.at)).toMatch(/^sb /);
        const x = read(s.at, decode(pp.code.words[(s.at - pp.code.vram) >> 2], s.at).rt, (leaf) => (loads.has(leaf.at) && /\blb /.test(leaf.insn) ? [-2, 3] : undefined));
        if (x.fail || x.lo! < -2 || x.hi! > 3) open.push(s.at);
      }
      expect(stores.length).toBe(v === 'debug' ? 25 : 24);
      // the two that store a loop counter (US frontend.c: gRoster[j] = i, a controller number)
      expect(open).toEqual(STATE[v].rosterOpenStores);
      // calls and returns that leave a register which can hold a pointer into the roster
      expect(w.escapes.length).toBe(STATE[v].rosterEscapes);
      // it starts as 0, -1 x 15, and no .data word holds an address inside it
      expect([...d.subarray(at - dv, at - dv + 16)]).toEqual([0, ...new Array(15).fill(0xff)]);
      for (let o = 0; o + 4 <= d.length; o += 4) expect(u32(d, o) >= at && u32(d, o) < at + 16, `.data word ${hex(dv + o)}`).toBe(false);
      // the '#' calls that read it stay open
      const rosterCalls = p.hashCalls.filter((x) => /gRoster/.test(x[4]));
      expect(rosterCalls.length).toBe(2);
      for (const x of rosterCalls) expect(x[2]).toBeUndefined();
    });
  });
}
