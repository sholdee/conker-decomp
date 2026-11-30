// The gHudIcons index and the HUD menu stop index on EU, read from the EU code (census.ts hudSpriteCalls,
// docs/formats/textures.md "The census on EU"). The functions that make the '#' format calls are not all the US code
// relinked on EU (save_drawOptionMenu, save_updateSettingsAndCodesPage and save_initMenu are recompiled), so the US
// bounds are not carried by function; instead:
//  - every '#' call of the EU code is found (test/iconargs.ts), and its icon is resolved from the EU instructions over
//    every path: a constant, a comparison plus a constant, or a sum with a load;
//  - each load is bounded: gPauseConfirm by its EU stores; the option menu's labels and kinds by its descriptor walk, read
//    from the EU instructions and the EU tables; the other state (gMenuListCategory, gRoster, gTeamColorIds, the mode
//    table, the overlay's slot counter) by the functions that write it, which are the US functions relinked: their few
//    code changes are explained one by one (DiffRules), and the tables they copy from are the US bytes;
//  - the same resolution on the US code is the control: every US icon is within the US table.
// The stop index: save_initMenu maps displayedStop through the same EU table (the instructions are pinned), and the
// other writers of the byte are the US functions relinked. Holds no game data: addresses, instruction text and counts.

import { beforeAll, describe, expect, it } from 'vitest';
import { u32 } from '../src/core/bytes.ts';
import type { Explorer } from '../src/core/explorer.ts';
import { censusId, numTextures } from '../src/formats/texture/evidence/census.ts';
import { findHudIcons } from '../src/formats/texture/hudtex.ts';
import { decode } from '../src/n64/mips.ts';
import { pairCode, unexplainedDiffs, usSymbol, usSymbols, type CodePairing, type DiffRules, type UsSym } from './codepair.ts';
import { iconArgs, liveReader, pairingView, printCalls, type IconArg, type IconLeaf } from './iconargs.ts';
import { Machine } from './mipsrun.ts';
import { stateWriters, unexplainedEscapes } from './statewriters.ts';
import { explorer, hasRom } from './roms.ts';

const hex = (n: number) => `0x${(n >>> 0).toString(16).toUpperCase()}`;
const constant = (a: number) => (a < numTextures('us') ? censusId('eu', a) : a);

/** Where a load of a '#' icon is bounded, per build: [lowest, highest] value and why. */
type Leaves = Record<number, [number, number, string]>;

// The state the icons read, and its bound (src: frontend.c, hudoverlay.c; the US census reads the same in the C):
const PAUSE_CONFIRM = 'gPauseConfirm: its stores are 0 and 1 - gPauseConfirm, and it starts as 0 (checked below)';
const LIST_CATEGORY = 'gMenuListCategory: save_updateListPage wraps it to 0..8, save_startListSelection passes it on (US functions relinked, below)';
const MODE_NAME = 'gModeEntries[].nameText: 22..47 in the 13 records (the US bytes, below); save_updateModeSelectPage indexes inside them (relinked)';
const ROSTER = 'gRoster[i] >= 0 (the call is on the fall-through path of the bltz on it): a controller number, 0..3 (its writers are relinked)';
const TEAM_COLOR = 'gTeamColorIds[i]: the teamColor of a gTeamSetups record (-1, 0..5, 7..9; the US bytes, below), copied by save_updateTeamPage (relinked)';

const US_LEAVES: Leaves = {
  0x151de418: [0, 1, PAUSE_CONFIRM],
  0x151de43c: [0, 1, PAUSE_CONFIRM],
  0x151dfacc: [0, 8, LIST_CATEGORY],
  0x151e0800: [22, 47, MODE_NAME],
  0x151e16a4: [0, 3, ROSTER],
  0x151e2134: [0, 3, ROSTER],
  0x151e4898: [-1, 9, TEAM_COLOR],
};
const EU_LEAVES: Leaves = {
  0x151de8f8: [0, 1, PAUSE_CONFIRM],
  0x151de91c: [0, 1, PAUSE_CONFIRM],
  0x151e0264: [0, 8, LIST_CATEGORY],
  0x151e0f98: [22, 47, MODE_NAME],
  0x151e1e3c: [0, 3, ROSTER],
  0x151e28cc: [0, 3, ROSTER],
  0x151e4ffc: [-1, 9, TEAM_COLOR],
};

/** The '#' calls whose icon depends on a path condition (an interval of the operands would be too wide): checked apart. */
const US_APART: Record<number, string> = {
  0x151e39c0: 'save_drawOptionMenu: -gOptionDescriptors[descOff] (the walk; the US census reads it from the C)',
  0x151e3a90: 'save_drawOptionMenu: value - kind (the walk; the US census reads it from the C)',
  0x151e2040: 'save_updateTeamPage: gTeamColorIds[i] + (< 4 ? 0x59 : 0x4C)',
  0x151ecfb0: 'hud_drawModeMenuOverlay: slot + 1, slot < slotCount (2 or 4)',
};
const EU_APART: Record<number, string> = {
  0x151e4124: 'save_drawOptionMenu: -gOptionDescriptors[descOff], read with the EU walk (below)',
  0x151e41f4: 'save_drawOptionMenu: value - kind, read with the EU walk (below)',
  0x151e27d8: 'save_updateTeamPage: gTeamColorIds[i] + (< 4 ? 0x59 : 0x4C), pinned below',
  0x151ed768: 'hud_drawModeMenuOverlay: slot + 1, slot < slotCount (2 or 4); the function is the US code relinked (no change)',
};

/**
 * The functions that write the state above (every function that names it with a %hi/%lo pair, in both builds), and
 * the explanation of each of their EU code changes. Each reloc is checked below; the PAL immediates are frame counts
 * and rates (60 to 50 frames a second).
 */
const GMENU_PENDING: [number, number] = [0x800e0a96, 0x800e0ec6]; // gMenuPendingPage: hud_drawMenuOverlay's new EU byte makes its address map ambiguous
const WRITERS: Record<string, DiffRules> = {
  save_updateListPage: { reloc: [GMENU_PENDING] },
  save_startListSelection: {},
  save_updateModeSelectPage: { reloc: [GMENU_PENDING] },
  save_updateJoinPage: { reloc: [GMENU_PENDING] },
  save_updateCpuPlayersPage: { reloc: [GMENU_PENDING] },
  // and the low half of a string whose lui is in a branch's delay slot (the same "#" string, checked below)
  save_updateTeamPage: { reloc: [GMENU_PENDING, [0x800ab87c, 0x800abc78]] },
  save_addPartnerPlayers: {},
  hud_drawResultsTable: {},
  hud_drawModeMenuOverlay: {},
  collision_spawnObject: {},
  save_updateResultsScreen: { imm: [[0x961, 0x7d1], [0x2de0, 0x370c]] },
  // the time limit in frames: minutes x 3600 (US) or x 3000 (EU), which IDO builds with shifts (evaluated below)
  save_setupMatch: { only: [{ us: [0x0003c8c0, 0x0019c940, 0x0323c821], eu: [0x0003c880, 0x0323c823, 0x0019c8c0, 0x0323c823, 0x0019c8c0], why: 'minutes x 3000 frames (PAL) instead of x 3600' }] },
  save_updateMenuPages: {
    imm: [[0x3d, 0x33], [0xb5, 0x97], [-0x3c, -0x32], [-0xb4, -0x96], [0x79, 0x65], [0x8c, 0x78], [0x78, 0x64]],
    reloc: [[0x8008fe45, 0x800901e5]], // gRoster + 1
    only: [{ eu: [0x3c018009, 0xa02002a8], why: 'clears the new EU byte 0x800902A8 (hud_drawMenuOverlay skips a stop image while it is set)' }],
  },
};

/** Every call of text_print and text_printAt, and how many have a format that is not a constant: [calls, variable]. */
const US_PRINT_CALLS = [122, 29];
const EU_PRINT_CALLS = [128, 29];

let us: Explorer, eu: Explorer, cp: CodePairing, syms: UsSym[];
const ready = hasRom('us') && hasRom('eu');

/** The functions that name [a, a + n) by a %hi/%lo pair, by name. */
const namers = (lo: Map<number, number>, fnAt: (pc: number) => { f: { name: string } } | undefined, a: number, n: number) =>
  [...new Set([...lo].filter(([, x]) => x >= a && x < a + n).map(([pc]) => fnAt(pc)?.f.name ?? hex(pc)))].sort();

/** The offset of `bytes` in `d`, if it occurs exactly once. */
function findOnce(d: Uint8Array, bytes: number[]): number | undefined {
  let at: number | undefined;
  for (let o = 0; o + bytes.length <= d.length; o++) {
    let k = 0;
    while (k < bytes.length && d[o + k] === (bytes[k] & 0xff)) k++;
    if (k === bytes.length) {
      if (at !== undefined) return undefined;
      at = o;
    }
  }
  return at;
}

describe.skipIf(!ready)('the icon and stop indices on EU, read from the EU code', () => {
  beforeAll(async () => {
    us = await explorer('us');
    eu = await explorer('eu');
    cp = pairCode(us, eu);
    syms = usSymbols();
  }, 120_000);

  const run = (side: 'us' | 'other', leaves: Leaves) => {
    const ex = side === 'us' ? us : eu;
    const t = (n: string) => (side === 'us' ? cp.byName.get(n)!.f.vram : cp.byName.get(n)!.at);
    const used = new Set<number>();
    const r = iconArgs(cp, side, ex, { print: t('text_print'), printAt: t('text_printAt') }, (leaf: IconLeaf) => {
      const b = leaves[leaf.at];
      if (b) used.add(leaf.at);
      return b && [b[0], b[1]];
    });
    return { ...r, used };
  };

  it("resolves every '#' icon of the US code inside the US table (the control)", () => {
    const r = run('us', US_LEAVES);
    expect(r.orphans).toEqual([]);
    // the C has 53 '#' calls (frontend.c 51, hudoverlay.c 2)
    expect(r.args.length).toBe(53);
    const max = findHudIcons(us.game.data!, (id) => id > 0 && id < numTextures('us'))!.count;
    expect(max).toBe(92);
    for (const a of r.args) {
      if (US_APART[a.call]) continue;
      expect(a.fail, `${a.fn} ${hex(a.call)}: ${a.chain.join(' ; ')}`).toBeUndefined();
      expect(a.lo! >= 1 && a.hi! <= max, `${a.fn} ${hex(a.call)}: ${a.lo}..${a.hi}`).toBe(true);
    }
    expect(Object.keys(US_APART).map(Number).filter((c) => !r.args.some((a) => a.call === c))).toEqual([]);
    expect([...r.used].sort()).toEqual(Object.keys(US_LEAVES).map(Number).sort());
  });

  it("resolves every '#' icon of the EU code inside the EU table", () => {
    const r = run('other', EU_LEAVES);
    expect(r.orphans).toEqual([]);
    const max = findHudIcons(eu.game.data!, (id) => id > 0 && id < numTextures('eu'))!.count;
    expect(max).toBe(94);
    const bad: string[] = [];
    for (const a of r.args) {
      if (EU_APART[a.call]) continue;
      if (a.fail || a.lo! < 1 || a.hi! > max) bad.push(`${a.fn} ${hex(a.call)}: ${a.fail ?? `${a.lo}..${a.hi}`}`);
    }
    expect(bad).toEqual([]);
    expect(Object.keys(EU_APART).map(Number).filter((c) => !r.args.some((a) => a.call === c))).toEqual([]);
    expect([...r.used].sort()).toEqual(Object.keys(EU_LEAVES).map(Number).sort());
    // the same calls as on US, function by function, and six more on the EU settings screen, with constant icons
    const count = (xs: IconArg[]) => {
      const m: Record<string, number> = {};
      for (const a of xs) m[a.fn] = (m[a.fn] ?? 0) + 1;
      return m;
    };
    const u = count(run('us', US_LEAVES).args), e = count(r.args);
    expect(e).toEqual({ ...u, save_updateSettingsAndCodesPage: (u.save_updateSettingsAndCodesPage ?? 0) + 6 });
    const settings = r.args.filter((a) => a.fn === 'save_updateSettingsAndCodesPage').map((a) => a.lo).sort((x, y) => x! - y!);
    expect(settings).toEqual([0x10, 0x1a, 0x3b, 0x3c, 0x3e, 0x5d, 0x5e]);
    for (const a of r.args.filter((x) => x.fn === 'save_updateSettingsAndCodesPage')) expect(a.lo).toBe(a.hi);
  });

  it("finds the same '#' calls from the calls backward (printCalls), and lists the formats that are not constants", () => {
    // The control of the reading that the prototypes use (test/texture-evidence-census-proto-icons.test.ts): it starts
    // from every call of text_print and text_printAt and resolves the format register, where iconArgs starts from
    // the "#" strings. On US the C has 53 '#' calls; both readings find them, with the same intervals.
    for (const side of ['us', 'other'] as const) {
      const ex = side === 'us' ? us : eu;
      const leaves = side === 'us' ? US_LEAVES : EU_LEAVES;
      const t = (n: string) => (side === 'us' ? cp.byName.get(n)!.f.vram : cp.byName.get(n)!.at);
      const callees = { print: t('text_print'), printAt: t('text_printAt') };
      const bound = (leaf: IconLeaf): [number, number] | undefined => (leaves[leaf.at] ? [leaves[leaf.at][0], leaves[leaf.at][1]] : undefined);
      const forward = iconArgs(cp, side, ex, callees, bound).args;
      const calls = printCalls(pairingView(cp, side), ex, callees, bound);
      const backward = calls.flatMap((c) => c.hashes.map((h) => ({ c, h })));
      const row = (call: number, lo?: number, hi?: number, fail?: string) => `${hex(call)} ${fail ? 'open' : `${lo}..${hi}`}`;
      expect(backward.map(({ c, h }) => row(c.call, h.lo, h.hi, h.fail)).sort(), side).toEqual(forward.map((a) => row(a.call, a.lo, a.hi, a.fail)).sort());
      expect(backward.length, side).toBe(side === 'us' ? 53 : 59);
      for (const { c, h } of backward) expect([h.offset, h.word], hex(c.call)).toEqual([0, 0]); // the format is "#"
      // The other calls: a constant format without a '#', or a format that is not a constant. Every one of the latter
      // is a word load (a text table entry, a text box line, the text entry buffer) or a buffer on the stack.
      const variable = calls.filter((c) => c.variable !== undefined);
      const d = ex.game.data!, dv = ex.game.dataVram!;
      for (const c of calls.filter((x) => x.formats && !x.hashes.length)) for (const a of c.formats!) for (let o = a - dv; d[o]; o++) expect(d[o] === 0x23, `${side} ${hex(c.call)}`).toBe(false);
      for (const c of variable) expect(/ (lw \$a[03], |addiu \$[as]\d, \$sp, )/.test(c.variable!), `${side} ${hex(c.call)}: ${c.variable}`).toBe(true);
      expect([calls.length, variable.length], side).toEqual(side === 'us' ? US_PRINT_CALLS : EU_PRINT_CALLS);
    }
  });

  it('bounds the loads: gPauseConfirm by its EU stores, the gRoster guards, the copied tables', () => {
    // gPauseConfirm: every %hi/%lo of it is a load, `sb $zero` or `sb (1 - gPauseConfirm)`; its .data byte starts as 0;
    // no .data word holds its address.
    const a = 0x80090138;
    expect([...cp.addrMap.get(usSymbol(syms, 'gPauseConfirm').vram)!]).toEqual([a]);
    const refs = [...cp.otherLo].filter(([, x]) => x === a).map(([pc]) => pc).sort();
    const stores = refs.filter((pc) => decode(cp.word('other', pc), pc).pair === 'store');
    expect(stores.map((pc) => cp.insn('other', pc).replace(/\s+/g, ' '))).toEqual(['sb $t6, 0x138($at)', 'sb $zero, 0x138($at)']);
    for (const pc of refs) if (!stores.includes(pc)) expect(cp.insn('other', pc), hex(pc)).toMatch(/^lb /);
    // sb $t6: $t6 = $t7 - $t9 with $t7 = 1 and $t9 = lb gPauseConfirm, on straight-line code
    const at = stores[0];
    expect([-20, -16, -12, -4].map((k) => cp.insn('other', at + k).replace(/\s+/g, ' '))).toEqual(['lb $t9, 0x138($t9)', 'addiu $t7, $zero, 0x1', 'lui $at, 0x8009', 'subu $t6, $t7, $t9']);
    const d = eu.game.data!, dv = eu.game.dataVram!;
    expect(d[a - dv]).toBe(0);
    for (let o = 0; o + 4 <= d.length; o += 4) expect(u32(d, o) === a, `.data word ${hex(dv + o)}`).toBe(false);
    // gRoster: every leaf of a ROSTER bound is a signed byte load followed by a bltz (or bltzl) on it whose fall-through
    // alone reaches the call (no block start between the branch's delay slot and the call)
    const r = run('other', EU_LEAVES);
    for (const x of r.args)
      for (const l of x.leaves) {
        if (EU_LEAVES[l.at]?.[2] !== ROSTER) continue;
        const rt = decode(cp.word('other', l.at), l.at).rt;
        let g = l.at + 4;
        while (g < x.call && !/^bltzl? /.test(cp.insn('other', g))) g += 4;
        const br = decode(cp.word('other', g), g);
        expect(br.rs, `${hex(l.at)}: the guard at ${hex(g)}`).toBe(rt);
        expect(br.target! > x.call + 4 || br.target! < l.at, hex(g)).toBe(true);
        for (let k = l.at + 4; k < g; k += 4) expect(decode(cp.word('other', k), k).writes === rt, hex(k)).toBe(false);
        const f = cp.otherFuncAt(x.call)!;
        for (let k = f.at; k < f.at + f.size; k += 4) {
          const i = decode(cp.word('other', k), k);
          if ((i.flow === 'branch' || i.flow === 'jump') && i.target !== undefined) expect(i.target > g + 4 && i.target <= x.call, `a branch into the guarded code at ${hex(k)}`).toBe(false);
        }
      }
    // The tables the writers copy from are the US bytes: gModeEntries (13 records of 10 bytes, nameText first) and
    // gTeamSetups (5 records of 12 bytes, teamColor[4] last). src: frontend.c
    const modes = [
      [22, 26, 0, 0, 0, 0, 1, 0], [22, 36, 1, -8, 1, 1, 8, 0], [22, 63, 3, 4, 5, 5, 9, 0], [43, 45, 4, -1, -1, -1, 3, 0], [47, 52, 4, -2, -1, -1, 3, 0],
      [45, 48, 4, -3, -1, -1, 3, 0], [41, 26, 4, -4, -1, -1, 1, 0], [39, 63, 4, -5, -1, -1, 3, 0], [22, 43, 5, 2, 3, 4, 4, 0], [43, 45, 6, 3, 2, 3, 4, 0],
      [45, 48, 7, 3, 4, 2, 4, 0], [35, 51, 8, -6, -1, -2, 11, 0], [37, 51, 9, -6, -1, -2, 11, 0],
    ].flatMap(([n, m, ...b]) => [n >> 8, n, m >> 8, m, ...b]);
    const teams = [
      [4, 0, 8, 2, 0, 4, 1, 0, 0, 1, 2, 3], [2, 4, 8, 2, 4, 4, 2, 0, 0, 1, -1, -1], [2, 0, 12, 8, 0, 12, 8, 2, 9, 5, -1, -1],
      [2, 0, 12, 8, 0, 4, 2, 0, 4, 5, -1, -1], [2, 0, 12, 8, 0, 8, 2, 2, 7, 8, -1, -1],
    ].flat();
    for (const ex of [us, eu]) {
      expect(findOnce(ex.game.data!, modes), `${ex.version.id} gModeEntries`).toBeDefined();
      expect(findOnce(ex.game.data!, teams), `${ex.version.id} gTeamSetups`).toBeDefined();
    }
    const names = Array.from({ length: 13 }, (_, k) => (modes[k * 10] << 8) | modes[k * 10 + 1]);
    expect([Math.min(...names), Math.max(...names)]).toEqual([EU_LEAVES[0x151e0f98][0], EU_LEAVES[0x151e0f98][1]]);
    const colors = Array.from({ length: 20 }, (_, k) => (teams[Math.floor(k / 4) * 12 + 8 + (k % 4)] << 24) >> 24);
    expect([Math.min(...colors), Math.max(...colors)]).toEqual([EU_LEAVES[0x151e4ffc][0], EU_LEAVES[0x151e4ffc][1]]);
  });

  it('the writers of that state are the US functions relinked, each EU change explained', () => {
    const state: [string, number, number][] = [
      ['gMenuListCategory', usSymbol(syms, 'gMenuListCategory').vram, 1],
      ['gRoster', usSymbol(syms, 'gRoster').vram, 16],
      ['gTeamColorIds', usSymbol(syms, 'gTeamColorIds').vram, 4],
    ];
    const fns = new Set<string>();
    for (const [n, a, size] of state) {
      const ea = [...cp.addrMap.get(a)!];
      expect(ea.length, n).toBe(1);
      const u = namers(cp.usLo, cp.usFuncAt, a, size), e = namers(cp.otherLo, cp.otherFuncAt, ea[0], size);
      expect(e, n).toEqual(u);
      for (const f of u) fns.add(f);
    }
    fns.add('save_updateModeSelectPage'); // reads gModeEntries
    fns.add('hud_drawModeMenuOverlay'); // its slot counter
    expect([...fns].sort()).toEqual(Object.keys(WRITERS).sort());
    const left: Record<string, string[]> = {};
    for (const f of fns) {
      const x = unexplainedDiffs(cp, cp.byName.get(f)!, constant, WRITERS[f]);
      if (x.length) left[f] = x.map((y) => y.insn);
    }
    expect(left).toEqual({});
    // The relocations: gMenuPendingPage pairs with its EU address in every function but the recompiled EU settings
    // screen, where the alignment pairs a US read of it with a read of the new EU byte 0x800902A8 (the byte of
    // hud_drawMenuOverlay's new test, EU_CODE_CHANGES); and no other US address pairs with that EU address.
    const other: string[] = [];
    for (const m of cp.funcs)
      for (const p of cp.pairs(m)) {
        if (p.from === undefined || p.to === undefined || cp.usLo.get(p.from) !== GMENU_PENDING[0]) continue;
        const e = cp.otherLo.get(p.to);
        if (e !== GMENU_PENDING[1]) other.push(`${m.f.name} ${e === undefined ? '-' : hex(e)}`);
      }
    expect([...new Set(other)].sort()).toEqual(['save_updateSettingsAndCodesPage 0x800902A8']);
    for (const [a, es] of cp.addrMap) if (es.has(GMENU_PENDING[1])) expect(hex(a)).toBe(hex(GMENU_PENDING[0]));
    // gRoster + 1 is the EU gRoster + 1; the string is the same string ("#") in both builds
    expect([...cp.addrMap.get(usSymbol(syms, 'gRoster').vram)!]).toEqual([0x800901e4]);
    const str = (ex: Explorer, a: number) => {
      const d = ex.game.data!, o = a - ex.game.dataVram!;
      let s = '';
      for (let k = o; d[k]; k++) s += String.fromCharCode(d[k]);
      return s;
    };
    expect(str(us, 0x800ab87c)).toBe('#');
    expect(str(eu, 0x800abc78)).toBe('#');
    // save_setupMatch: the two shift sequences multiply by 3600 and by 3000 (the time limit in frames)
    const mul = (words: number[], seed: number) => {
      const r = new Int32Array(32);
      r[3] = 1; // $v1
      for (const w of words) {
        const rs = (w >>> 21) & 31, rt = (w >>> 16) & 31, rd = (w >>> 11) & 31, sa = (w >>> 6) & 31, fn = w & 0x3f;
        if (fn === 0) r[rd] = r[rt] << sa;
        else if (fn === 0x21) r[rd] = r[rs] + r[rt];
        else if (fn === 0x23) r[rd] = r[rs] - r[rt];
        else throw new Error(hex(w));
      }
      return r[seed];
    };
    // US: sll t9,v1,3; subu t9,t9,v1; sll t9,t9,5; addu t9,t9,v1; sll t9,t9,4. EU: sll 2; subu; sll 4; subu; sll 3; subu; sll 3.
    expect(mul([0x0003c8c0, 0x0323c823, 0x0019c940, 0x0323c821, 0x0019c900], 25)).toBe(3600);
    expect(mul([0x0003c880, 0x0323c823, 0x0019c900, 0x0323c823, 0x0019c8c0, 0x0323c823, 0x0019c8c0], 25)).toBe(3000);
  });

  it('reads the option menu walk from the EU code: every label and value icon is inside the table', () => {
    // The EU save_drawOptionMenu, pinned at the instructions the walk depends on (US: frontend.c save_drawOptionMenu).
    const pins: [number, string, number?][] = [
      [0x151e3fd0, 'addiu $t9, $t9, 0x210', 0x80090210], // gSettingMins, kept at 0x4C($sp) and stepped per option
      [0x151e3fd4, 'addiu $t5, $t5, 0x22C', 0x8009022c], // gSettingMaxes, at 0x50($sp)
      [0x151e3ff0, 'addiu $s5, $s5, 0x1010', 0x800e1010], // gSettings, $s5 stepped per option
      [0x151e400c, 'addiu $t2, $t2, -0x45D4', 0x800aba2c], // gOptionDescriptors
      [0x151e4010, 'addu $v0, $s3, $t2'], // &gOptionDescriptors[descOff] ($s3 = descOff, from 0)
      [0x151e4018, 'lb $t3, 0x1($v0)'], // kind
      [0x151e4024, 'sw $v0, 0x64($sp)'],
      [0x151e402c, 'sw $t3, 0x10C($sp)'],
      [0x151e4034, 'lb $s1, 0x0($s5)'], // value = gSettings[k]
      [0x151e4194, 'lb $s1, 0x8B($sp)'], // or the fade value of the selected option
      [0x151e40cc, 'lw $t5, 0x64($sp)'],
      [0x151e40d0, 'lb $v0, 0x0($t5)'], // the label
      [0x151e40d4, 'bltz $v0, 0x151E40F8'],
      [0x151e40d8, 'slti $at, $v0, -0x1'],
      [0x151e40f8, 'beqz $at, 0x151E4144'], // a label < -1 is an icon
      [0x151e4114, 'lw $t6, 0x64($sp)'],
      [0x151e4120, 'lb $a1, 0x0($t6)'],
      [0x151e4128, 'negu $a1, $a1'], // text_print("#", -label)
      [0x151e41d4, 'lw $t6, 0x10C($sp)'],
      [0x151e41dc, 'bgez $t6, 0x151E4204'],
      [0x151e41e4, 'slti $at, $t6, -0x1'],
      [0x151e41e8, 'beqz $at, 0x151E4360'], // a kind < -1 is an icon base
      [0x151e41f8, 'subu $a1, $s1, $t6'], // text_print("#", value - kind)
      [0x151e4378, 'addiu $t3, $v0, -0x79'], // the advance: kinds 0x79-0x7F through a jump table
      [0x151e437c, 'sltiu $at, $t3, 0x7'],
      [0x151e4390, 'lw $t3, -0x41FC($at)', 0x800abe04],
      [0x151e439c, 'lw $t4, 0x50($sp)'],
      [0x151e43a0, 'addiu $s3, $s3, 0x2'], // descOff += 2
      [0x151e43ac, 'bltz $v0, 0x151E43C8'], // other kinds: < 0, descOff += 2
      [0x151e43b4, 'lw $t7, 0x50($sp)'],
      [0x151e43b8, 'lb $v1, 0x0($t7)'],
      [0x151e43bc, 'addu $s3, $s3, $v1'], // >= 0: descOff += gSettingMaxes[k] + 2
      [0x151e43c4, 'addiu $s3, $s3, 0x2'],
      [0x151e43c8, 'addiu $s3, $s3, 0x2'],
      [0x151e4424, 'slti $at, $s0, 0x1C'], // 28 options
    ];
    for (const [a, text, addr] of pins) {
      expect(cp.insn('other', a).replace(/\s+/g, ' '), hex(a)).toBe(text);
      if (addr !== undefined) expect(cp.otherLo.get(a), hex(a)).toBe(addr);
    }
    expect(cp.otherFuncAt(0x151e4000)!.f.name).toBe('save_drawOptionMenu');
    const d = eu.game.data!, dv = eu.game.dataVram!;
    // the jump table: the seven cases all go to descOff += 2
    for (let k = 0; k < 7; k++) expect(u32(d, 0x800abe04 - dv + k * 4), `case ${0x79 + k}`).toBe(0x151e439c);
    // the tables are .data the code never writes: every %hi/%lo of them is in save_drawOptionMenu (and the copies of
    // save_initMenu, save_resetSettings and save_validateSettings for the settings), and no store names them
    for (const [base, n] of [[0x800aba2c, 0x80], [0x80090210, 28], [0x8009022c, 28]] as const)
      for (const [pc, x] of cp.otherLo) if (x >= base && x < base + n) expect(decode(cp.word('other', pc), pc).pair === 'store', hex(pc)).toBe(false);
    // the walk, as the EU code does it
    const s8 = (a: number) => (d[a - dv] << 24) >> 24;
    let off = 0;
    const icons: [number, number, string][] = [];
    for (let k = 0; k < 28; k++) {
      const label = s8(0x800aba2c + off), kind = s8(0x800aba2c + off + 1), lo = s8(0x80090210 + k), hi = s8(0x8009022c + k);
      if (label < -1) icons.push([-label, -label, `option ${k} label`]);
      if (kind < -1) icons.push([lo - kind, hi - kind, `option ${k} value ${lo}..${hi} - kind ${kind}`]);
      off += kind >= 0x79 ? 2 : kind < 0 ? 2 : hi + 2;
    }
    const max = findHudIcons(d, (id) => id > 0 && id < numTextures('eu'))!.count;
    console.log(`EU option menu icons: ${icons.map(([a, b, w]) => `${a}${b !== a ? `..${b}` : ''} (${w})`).join(', ')}`);
    for (const [a, b, w] of icons) expect(a >= 1 && b <= max, w).toBe(true);
    expect(Math.max(...icons.map((x) => x[1]))).toBe(65);
    // The value bound is the setting's range: the same function clamps each setting to gSettingMins..gSettingMaxes
    // after it draws it (pinned), save_validateSettings checks the saved record, and the fade value is the selected
    // option's value from before its last change. docs/formats/textures.md, "The census on EU", says what is not checked.
    for (const [a, text] of [
      [0x151e43d0, 'lw $t6, 0x4C($sp)'],
      [0x151e43d4, 'lb $v0, 0x0($s5)'],
      [0x151e43dc, 'lb $a0, 0x0($t6)'],
      [0x151e43e8, 'slt $at, $v0, $a0'],
      [0x151e43f4, 'sb $a0, 0x0($s5)'],
      [0x151e4404, 'slt $at, $v1, $v0'],
      [0x151e4410, 'sb $v1, 0x0($s5)'],
    ] as const)
      expect(cp.insn('other', a).replace(/\s+/g, ' '), hex(a)).toBe(text);
  });

  it('gSettings on EU: save_validateSettings resets all 28 entries, and the settings screen stores only to 23, 24, 26 and 27', () => {
    // docs/formats/open-questions.md T8. The option menu's value icon is gSettings[k] - kind; the census takes
    // gSettings[k] within gSettingMins[k]..gSettingMaxes[k]. This reads the two recompiled EU writers of gSettings.
    const SETTINGS = 0x800e1010, MINS = 0x80090210, MAXES = 0x8009022c, DEFAULTS = 0x800901f4;
    const d = eu.game.data!, dv = eu.game.dataVram!;
    const s8 = (a: number) => (d[a - dv] << 24) >> 24;
    const view = pairingView(cp, 'other');
    const w = stateWriters(view, { bytes: d, vram: dv }, { base: SETTINGS, size: 28 });
    // The pass follows the pointers that a pair builds inside the 28 bytes (no margin). Two limits, pinned here so
    // that they stay in view (docs/formats/textures.md, "What is not checked on EU"):
    //  - Other objects lie next to the settings: arrays from 0x800E1030, just past them, and objects at 0x800E1000 to
    //    0x800E100F. A store with an index through a pointer to one of them that leaves its object can reach the
    //    settings, and is not read. With a margin of 0x10 the pass finds such stores in six more functions.
    //  - Two places where a pointer into the settings leaves a function are not explained (unexplainedEscapes).
    const own = new Set(w.stores.map((x) => x.fn));
    const near = stateWriters(view, { bytes: d, vram: dv }, { base: SETTINGS, size: 28, margin: 0x10 });
    expect([...new Set(near.stores.filter((x) => x.indexed).map((x) => x.fn))].filter((f) => !own.has(f)).sort()).toEqual([
      'save_addPartnerPlayers', 'save_updateCpuPlayersPage', 'save_updateJoinPage', 'save_updateMenuPages', 'save_updateResultsScreen', 'save_updateTeamPage',
    ]);
    const open = unexplainedEscapes(view, { bytes: d, vram: dv }, w.escapes, liveReader(view, eu));
    expect(open.map((e) => [e.fn, hex(e.at), e.why])).toEqual([
      ['save_updateSettingsAndCodesPage', '0x151DFD04', 'the pointer is the return value'],
      ['save_checkMatchOver', '0x151E6288', 'the pointer is in $6 at a call'],
    ]);
    const byFn = (fn: string) => w.stores.filter((x) => x.fn === fn);
    // Every EU function that stores to gSettings (no .data word holds an address inside it).
    expect([...new Set(w.stores.map((x) => x.fn))].sort()).toEqual([
      'save_applyModeSettings', 'save_drawOptionMenu', 'save_initMenu', 'save_readSettings', 'save_resetSettings', 'save_setupMatch',
      'save_updateModeSelectPage', 'save_updateSettingsAndCodesPage', 'save_validateSettings',
    ]);
    for (let o = 0; o + 4 <= d.length; o += 4) expect(u32(d, o) >= SETTINGS && u32(d, o) < SETTINGS + 28, `.data word ${hex(dv + o)}`).toBe(false);
    // save_validateSettings (EU 0x151DDF6C): one loop over 28 entries, four per round. Each entry that is below its
    // minimum or above its maximum gets its default. The instructions are pinned: the loop bound, and for each of the
    // four entries the two comparisons and the store of the default. The branches are shown by running the function
    // (below).
    const v = cp.byName.get('save_validateSettings')!;
    expect(v.at).toBe(0x151ddf6c);
    const text = (a: number) => cp.insn('other', a).replace(/\s+/g, ' ');
    const pins: [number, string, number?][] = [
      [0x151ddf7c, 'addiu $a2, $a2, 0x22C', MAXES],
      [0x151ddf80, 'addiu $a3, $a3, 0x1F4', DEFAULTS],
      [0x151ddf84, 'addiu $a1, $a1, 0x210', MINS],
      [0x151ddf88, 'addiu $v1, $v1, 0x1010', SETTINGS],
      [0x151ddf8c, 'move $v0, $zero'],
      [0x151ddf90, 'addiu $t0, $zero, 0x1C'], // 28 entries
      [0x151de038, 'addiu $v0, $v0, 0x4'],
      [0x151de03c, 'addiu $a1, $a1, 0x4'],
      [0x151de064, 'bne $v0, $t0, 0x151DDF94'],
      [0x151de068, 'addiu $v1, $v1, 0x4'],
      // the bases of the maximum and default loads: maxes + i and defaults + i ($v0 = i, a multiple of 4)
      [0x151ddf9c, 'addu $t3, $a2, $v0'],
      [0x151ddfa0, 'addu $t7, $a2, $v0'],
      [0x151ddfac, 'addu $t9, $a3, $v0'],
      [0x151ddfd0, 'addu $t5, $a3, $v0'],
      [0x151ddfd4, 'addu $t8, $a2, $v0'],
      [0x151ddfe0, 'addu $t1, $a3, $v0'],
      [0x151de004, 'addu $t4, $a2, $v0'],
      [0x151de008, 'addu $t6, $a3, $v0'],
    ];
    for (const [a, t, addr] of pins) {
      expect(text(a), hex(a)).toBe(t);
      if (addr !== undefined) expect(cp.otherLo.get(a), hex(a)).toBe(addr);
    }
    // Entry n of a round: the value (n($v1)), its minimum (n($a1)), `slt` value < minimum, its maximum, `slt`
    // maximum < value, then the default and its store to n($v1). [instruction, text]
    const rounds: [number, string][][] = [
      [[0x151ddf94, 'lb $a0, 0x0($v1)'], [0x151ddf98, 'lb $t6, 0x0($a1)'], [0x151ddfa4, 'slt $at, $a0, $t6'], [0x151ddfb0, 'lb $t8, 0x0($t7)'], [0x151ddfb4, 'slt $at, $t8, $a0'], [0x151ddfc0, 'lb $t1, 0x0($t9)'], [0x151ddfc4, 'sb $t1, 0x0($v1)']],
      [[0x151ddfc8, 'lb $a0, 0x1($v1)'], [0x151ddfcc, 'lb $t2, 0x1($a1)'], [0x151ddfd8, 'slt $at, $a0, $t2'], [0x151ddfe4, 'lb $t4, 0x1($t3)'], [0x151ddfe8, 'slt $at, $t4, $a0'], [0x151ddff4, 'lb $t6, 0x1($t5)'], [0x151ddff8, 'sb $t6, 0x1($v1)']],
      [[0x151ddffc, 'lb $a0, 0x2($v1)'], [0x151de000, 'lb $t7, 0x2($a1)'], [0x151de00c, 'slt $at, $a0, $t7'], [0x151de018, 'lb $t9, 0x2($t8)'], [0x151de01c, 'slt $at, $t9, $a0'], [0x151de028, 'lb $t2, 0x2($t1)'], [0x151de02c, 'sb $t2, 0x2($v1)']],
      [[0x151de030, 'lb $a0, 0x3($v1)'], [0x151de034, 'lb $t3, 0x3($a1)'], [0x151de040, 'slt $at, $a0, $t3'], [0x151de04c, 'lb $t5, 0x3($t4)'], [0x151de050, 'slt $at, $t5, $a0'], [0x151de05c, 'lb $t7, 0x3($t6)'], [0x151de060, 'sb $t7, 0x3($v1)']],
    ];
    for (const r of rounds) for (const [a, t] of r) expect(text(a), hex(a)).toBe(t);
    // the stores of the function are those four; it has no call and no other store, and it ends at 0x151DE074
    expect(byFn('save_validateSettings').map((x) => x.at)).toEqual(rounds.map((r) => r[6][0]));
    expect(text(0x151de06c)).toBe('jr $ra');
    for (let a = v.at; a < 0x151de074; a += 4) {
      const i = decode(cp.word('other', a), a);
      expect(i.flow === 'call' || i.flow === 'jalr', hex(a)).toBe(false);
      if (i.pair === 'store') expect(rounds.some((r) => r[6][0] === a), hex(a)).toBe(true);
    }
    // every default is inside its range, so after save_validateSettings all 28 entries are
    for (let k = 0; k < 28; k++) expect(s8(DEFAULTS + k) >= s8(MINS + k) && s8(DEFAULTS + k) <= s8(MAXES + k), `default of setting ${k}`).toBe(true);
    // The branches: run the EU function itself (test/mipsrun.ts) on the EU .data, for every byte value in every entry
    // and for mixed entries. It stores only defaults, only to gSettings, and leaves exactly the entries in range.
    // A load of any other memory, a read of a register that it did not set, or a call stops the run.
    const mins = Array.from({ length: 28 }, (_, k) => s8(MINS + k)), maxes = Array.from({ length: 28 }, (_, k) => s8(MAXES + k));
    const defaults = Array.from({ length: 28 }, (_, k) => s8(DEFAULTS + k));
    const validate = (settings: number[]) => {
      const m = new Machine({ view, read: (a) => (a >= dv && a < dv + d.length ? d[a - dv] : undefined) });
      m.setR(31, -1);
      settings.forEach((x, k) => m.poke(SETTINGS + k, 1, x & 0xff));
      m.run(v.at, (pc) => pc >>> 0 === 0xffffffff);
      expect(m.stores.every((s) => s.width === 1 && s.addr >= SETTINGS && s.addr < SETTINGS + 28 && (s.value << 24) >> 24 === defaults[s.addr - SETTINGS])).toBe(true);
      return Array.from({ length: 28 }, (_, k) => (m.load(SETTINGS + k, 1) << 24) >> 24);
    };
    const kept = (s: number[]) => s.map((x, k) => (x >= mins[k] && x <= maxes[k] ? x : defaults[k]));
    for (let x = -128; x < 128; x++) expect(validate(new Array(28).fill(x)), `all ${x}`).toEqual(kept(new Array(28).fill(x)));
    let seed = 12345;
    const rnd = () => ((seed = (Math.imul(seed, 1103515245) + 12345) | 0), ((seed >>> 16) & 0xff) - 128);
    for (let r = 0; r < 300; r++) {
      const s = Array.from({ length: 28 }, (_, k) => (r % 3 === 0 ? rnd() : mins[k] + (((rnd() + 128) % (maxes[k] - mins[k] + 3)) - 1)));
      expect(validate(s)).toEqual(kept(s));
    }
    // The EU settings screen (save_updateSettingsAndCodesPage) stores to gSettings[23], [24], [26] and [27] only, each
    // by its own %hi/%lo pair (no index).
    const screen = byFn('save_updateSettingsAndCodesPage');
    expect(screen.every((x) => !x.indexed && x.offsets.length === 1)).toBe(true);
    expect(screen.map((x) => x.offsets[0]).sort((a, b) => a - b)).toEqual([23, 24, 26, 27]);
    // None of those four settings has a value icon: the options whose kind is below -1 (the EU walk, as in the test
    // above) are other settings. So the settings screen cannot change a '#' argument.
    let off = 0;
    const valueIcons: number[] = [];
    for (let k = 0; k < 28; k++) {
      const kind = s8(0x800aba2c + off + 1);
      if (kind < -1) valueIcons.push(k);
      off += kind >= 0x79 ? 2 : kind < 0 ? 2 : s8(MAXES + k) + 2;
    }
    expect(valueIcons.length).toBeGreaterThan(0);
    expect(valueIcons.filter((k) => [23, 24, 26, 27].includes(k))).toEqual([]);
    expect(valueIcons).toEqual([9, 20, 21, 25]);
    // No store with a fixed offset goes to a setting that has a value icon. The stores that can reach one go through
    // a pointer that a loop or an index moves, in five functions: the copies of save_resetSettings and save_initMenu,
    // save_readSettings (which calls save_validateSettings after its copy), save_validateSettings, and the option
    // menu (its steps of the selected option, and the clamp that the walk test above pins).
    const reach = w.stores.filter((x) => x.indexed || x.offsets.some((o) => valueIcons.includes(o)));
    expect(reach.filter((x) => !x.indexed)).toEqual([]);
    expect([...new Set(reach.map((x) => x.fn))].sort()).toEqual(['save_drawOptionMenu', 'save_initMenu', 'save_readSettings', 'save_resetSettings', 'save_validateSettings']);
    // save_readSettings: both of its copies (the fill with -1 for a bad checksum, and the record) run on to the call of
    // save_validateSettings at 0x150074DC, whose delay slot holds its last store to gSettings (entry 16, kept)
    expect(text(0x15007490)).toBe('b 0x150074DC');
    expect(text(0x150074d4)).toBe('bne $v0, $a0, 0x150074B0');
    expect(text(0x150074dc)).toBe('jal 0x151DDF6C');
    expect(text(0x150074e0)).toBe('sb $a1, 0x10($a2)');
    expect(Math.max(...byFn('save_readSettings').map((x) => x.at))).toBe(0x150074e0);
  });

  it('pins the team colour icon of the EU team page', () => {
    // lb $v0 = gTeamColorIds[i]; $t0 = $v0 < 4 ? 0x59 : 0x4C; text_print("#", $v0 + $t0) after the cases 4, 5, 7, 8, 9
    for (const [a, text] of [
      [0x151e271c, 'lb $v0, 0x0($t7)'],
      [0x151e27c0, 'slti $at, $v0, 0x4'],
      [0x151e27c4, 'beqz $at, 0x151E27D4'],
      [0x151e27c8, 'addiu $a0, $a0, -0x4388'],
      [0x151e27cc, 'b 0x151E27D8'],
      [0x151e27d0, 'addiu $t0, $zero, 0x59'],
      [0x151e27d4, 'addiu $t0, $zero, 0x4C'],
      [0x151e27d8, 'jal 0x1504312C'],
      [0x151e27dc, 'addu $a1, $v0, $t0'],
    ] as const)
      expect(cp.insn('other', a).replace(/\s+/g, ' '), hex(a)).toBe(text);
    const [lo, hi] = EU_LEAVES[0x151e4ffc];
    const icons = Array.from({ length: hi - lo + 1 }, (_, k) => lo + k).map((c) => c + (c < 4 ? 0x59 : 0x4c));
    expect(Math.min(...icons) >= 1 && Math.max(...icons) <= 94).toBe(true);
  });

  it('maps the stop index through the same table in the EU save_initMenu, and has the US writers of it', () => {
    // displayedStop = D_800AB570[displayedStop] when gMenuState->menu == 1 (frontend.c save_initMenu)
    for (const [a, text, addr] of [
      [0x151e58b4, 'lb $t2, 0x3E($v0)'],
      [0x151e58b8, 'bne $t2, $at, 0x151E58D4'],
      [0x151e58c0, 'lb $t3, 0x2C($v0)'],
      [0x151e58cc, 'lbu $t4, -0x46B0($t4)', 0x800ab950],
      [0x151e58d0, 'sb $t4, 0x2C($v0)'],
    ] as const) {
      expect(cp.insn('other', a).replace(/\s+/g, ' '), hex(a)).toBe(text);
      if (addr !== undefined) expect(cp.otherLo.get(a)).toBe(addr);
    }
    // the EU table is the US one: 0..7 onto 0..7 (and 8, 9 onto themselves)
    const table = (ex: Explorer, a: number) => [...ex.game.data!.subarray(a - ex.game.dataVram!, a - ex.game.dataVram! + 10)];
    expect(table(eu, 0x800ab950)).toEqual(table(us, 0x800ab570));
    expect([...table(eu, 0x800ab950)].slice(0, 8).sort()).toEqual([0, 1, 2, 3, 4, 5, 6, 7]);
    expect(table(eu, 0x800ab950).slice(8)).toEqual([8, 9]);
    // The other writers of displayedStop are the US functions relinked (no change): every function with a byte store
    // at offset 0x2C is the same in both builds, and those of the menu are unchanged.
    const storers = (segs: typeof cp.us, fnAt: (a: number) => { f: { name: string } } | undefined) => {
      const out = new Set<string>();
      for (const s of segs)
        for (let o = 0; o + 4 <= s.code.length; o += 4) {
          const w = u32(s.code, o);
          if (w >>> 26 === 0x28 && (w & 0xffff) === 0x2c) out.add(fnAt(s.base + o)?.f.name ?? '?');
        }
      return [...out].sort();
    };
    expect(storers(cp.other, cp.otherFuncAt)).toEqual(storers(cp.us, cp.usFuncAt));
    for (const f of ['func_151DE85C', 'save_updateMenuCamera']) expect(unexplainedDiffs(cp, cp.byName.get(f)!, constant, {}), f).toEqual([]);
  });
});
