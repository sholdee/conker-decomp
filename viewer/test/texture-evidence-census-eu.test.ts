// The load census on EU (src/formats/texture/evidence/census.ts). The US proofs are about the US code; this test
// carries them to EU by pairing the two builds (test/codepair.ts): every US function of the linker map is found in
// the EU code, and every function of the load paths must be the US function relinked (calls to the EU copies of
// the callees, the EU addresses of the same data, texture ids moved past EU_POOL_INSERT), except the recorded
// EU_CODE_CHANGES, whose path-relevant instructions are checked one by one. Then the EU statuses must be the US ones,
// moved past the insert. Needs the US and EU ROMs. Holds no game data: ids, addresses, counts and code-derived names.

import { beforeAll, describe, expect, it } from 'vitest';
import { createHash } from 'node:crypto';
import { u32 } from '../src/core/bytes.ts';
import type { Explorer } from '../src/core/explorer.ts';
import { CALL_SITES, censusId, EU_CODE_CHANGES, EU_POOL_INSERT, numTextures, US_DIGITS_BEFORE_PLACE_VALUES } from '../src/formats/texture/evidence/census.ts';
import { findHudIcons, findPlaceValues } from '../src/formats/texture/hudtex.ts';
import { loadVerdict, textureIndex } from '../src/formats/texture/texinfo.ts';
import { decode } from '../src/n64/mips.ts';
import { callsTo, diffFunction, pairCode, usSymbol, usSymbols, type CodePairing, type Diff, type UsSym } from './codepair.ts';
import { explorer, hasRom } from './roms.ts';

const hex = (n: number) => `0x${(n >>> 0).toString(16).toUpperCase()}`;

/** A texture-id constant of the US code (a %hi/%lo of an absolute symbol below NUM_TEXTURES) in EU. */
const constant = (a: number) => (a < numTextures('us') ? censusId('eu', a) : a);

/** The functions whose callers are load paths: the loaders and the draw functions that call them with an id. */
const LOAD_CALLEES = [
  'texture_getAddress',
  'texture_resolveDl',
  'texture_getRomAddress',
  'hud_drawSprite',
  'hud_drawImagePanel',
  'sprite_loadTexture',
  'sprite_loadDescFrame',
  'sprite_drawImage',
  'particle_bindSegmentTexture',
  'text_parseFormat',
];

/**
 * The .data the census reads ids from or depends on, as US ranges: [name, first byte, size]. The unit
 * (texturetables.c) is read word by word on each ROM, so only its readers of an index (gCutsceneAttachTexIds) are listed.
 */
function censusData(syms: UsSym[], us: Explorer): [string, number, number][] {
  const s = (n: string, size?: number): [string, number, number] => [n, usSymbol(syms, n).vram, size ?? Math.max(4, usSymbol(syms, n).size)];
  const d = us.game.data!, dv = us.game.dataVram!;
  const icons = findHudIcons(d, (id) => id > 0 && id < numTextures('us'))!;
  const pv = findPlaceValues(d)!;
  return [
    s('gTextureRomSizes'),
    s('gExpansionPak', 1),
    s('gCutsceneAttachTexIds', 0x14),
    s('gHudSprite', 0x14),
    s('gHudDigitTextures', 0x28),
    s('gSkyTextureSets', 0x1c),
    s('gHudImagePanelSprite', 0x14),
    // gUvWobbleTexId (the dino arena's UV wobble texture) and the static D_800917BC[7] after it
    s('gUvWobbleTexId', 0x20),
    // gPlaceValues, then the function statics gMenuStopImages[6], gModeMenuPageImages[8], gModeMenuShownPage, gModeMenuListImages[5]
    ['gPlaceValues and the HUD menu statics', dv + pv, 0x74],
    ['gHudIcons', dv + icons.at, icons.count * 8],
  ];
}

let us: Explorer, eu: Explorer, cp: CodePairing, syms: UsSym[];
const ready = hasRom('us') && hasRom('eu');

describe.skipIf(!ready)('the load census on EU', () => {
  beforeAll(async () => {
    us = await explorer('us');
    eu = await explorer('eu');
    cp = pairCode(us, eu);
    syms = usSymbols();
  }, 120_000);

  it('EU pool: the US pool with two files inserted at 0x8B2', () => {
    const sha = (ex: Explorer, id: number) => createHash('sha1').update(ex.unpacked(`tex/${id}`)).digest('hex');
    expect(eu.version.texturePool.count).toBe(us.version.texturePool.count + EU_POOL_INSERT.count);
    expect(numTextures('eu')).toBe(eu.version.texturePool.count);
    let same = 0;
    for (const t of us.pool!.items) {
      if (t.empty) continue;
      expect(sha(eu, censusId('eu', t.index)), hex(t.index)).toBe(sha(us, t.index));
      same++;
    }
    expect(same).toBe(7760);
    // The inserted files are new: no US file holds their bytes.
    const usHashes = new Set(us.pool!.items.filter((t) => !t.empty).map((t) => sha(us, t.index)));
    for (let k = 0; k < EU_POOL_INSERT.count; k++) expect(usHashes.has(sha(eu, EU_POOL_INSERT.at + k))).toBe(false);
  });

  it('finds every US function in the EU code', () => {
    const by = (h: string) => cp.funcs.filter((m) => m.how === h).length;
    console.log(`US functions in EU: ${cp.funcs.length}: exact ${by('exact')}, repeated ${by('repeated')}, changed ${by('changed')}`);
    expect(cp.funcs.length).toBeGreaterThan(6000);
    expect(by('exact')).toBeGreaterThan(4900);
    // The address map of the pairs: one EU address per US address for the census's data.
    for (const [n, a, size] of censusData(syms, us))
      for (let x = a; x < a + size; x++) expect((cp.addrMap.get(x)?.size ?? 0) <= 1, `${n} ${hex(x)}`).toBe(true);
  });

  it('has the US call sites of the loaders and draw functions, function by function, and no pointer to them', () => {
    const count = (xs: string[]) => {
      const m: Record<string, number> = {};
      for (const x of xs) m[x] = (m[x] ?? 0) + 1;
      return m;
    };
    let loaderCalls = 0;
    for (const n of LOAD_CALLEES) {
      const f = cp.byName.get(n)!;
      expect(f, n).toBeDefined();
      const u = callsTo(cp.us, f.f.vram).map((a) => cp.usFuncAt(a)?.f.name ?? `? ${hex(a)}`);
      const e = callsTo(cp.other, f.at).map((a) => cp.otherFuncAt(a)?.f.name ?? `? ${hex(a)}`);
      expect(count(e), n).toEqual(count(u));
      if (n === 'texture_getAddress' || n === 'texture_resolveDl') loaderCalls += new Set(u).size;
      // No function pointer: no .data word and no %hi/%lo pair of either build builds the address.
      for (const [ex, at, lo] of [[us, f.f.vram, cp.usLo], [eu, f.at, cp.otherLo]] as const) {
        const d = ex.game.data!;
        let words = 0;
        for (let o = 0; o + 4 <= d.length; o += 4) if (u32(d, o) === at) words++;
        expect(words, `${n}: .data words`).toBe(0);
        expect([...lo.values()].filter((a) => a === at).length, `${n}: code pairs`).toBe(0);
      }
    }
    // CALL_SITES lists the C calls by file; the functions with a call are these.
    expect(loaderCalls).toBeGreaterThanOrEqual(CALL_SITES.length);
  });

  it('the functions of the load paths are the US functions relinked, except EU_CODE_CHANGES', () => {
    const fns = new Set<string>();
    for (const n of LOAD_CALLEES) {
      fns.add(n);
      for (const a of callsTo(cp.us, cp.byName.get(n)!.f.vram)) fns.add(cp.usFuncAt(a)!.f.name);
    }
    for (const [, a, size] of censusData(syms, us))
      for (const [pc, x] of cp.usLo) if (x >= a && x < a + size) fns.add(cp.usFuncAt(pc)?.f.name ?? `? ${hex(pc)}`);
    const unexplained = (d: Diff) => d.kind === 'other' || (d.kind !== 'frame' && !d.ok);
    const changed: Record<string, number> = {};
    for (const n of fns) {
      const m = cp.byName.get(n);
      expect(m, n).toBeDefined();
      const k = diffFunction(cp, m!, constant).filter(unexplained).length;
      if (k) changed[n] = k;
    }
    console.log(`load-path functions: ${fns.size}, EU code changes in ${Object.keys(changed).length}: ${JSON.stringify(changed)}`);
    expect(changed).toEqual(Object.fromEntries(EU_CODE_CHANGES.map((c) => [c.fn, c.differ])));
  });

  it('moves every link-time texture id of the code past the pool insert', () => {
    // Every %hi/%lo pair of an absolute symbol below 0x8000 (texture_getAddress((s32)AssetSym_07FB), the gHudSprite.texId
    // stores, the comparisons with AssetSym_1647 ...), by function: the EU code has the same, moved past EU_POOL_INSERT.
    const byFn = (lo: Map<number, number>, at: (a: number) => { f: { name: string } } | undefined, map: (x: number) => number) => {
      const m = new Map<string, number[]>();
      for (const [pc, a] of lo) if (a < 0x8000) (m.get(at(pc)?.f.name ?? `? ${hex(pc)}`) ?? m.set(at(pc)?.f.name ?? `? ${hex(pc)}`, []).get(at(pc)?.f.name ?? `? ${hex(pc)}`)!).push(map(a));
      for (const v of m.values()) v.sort((a, b) => a - b);
      return Object.fromEntries([...m].sort());
    };
    const u = byFn(cp.usLo, cp.usFuncAt, constant), e = byFn(cp.otherLo, cp.otherFuncAt, (x) => x);
    expect(e).toEqual(u);
    expect(Object.values(u).flat().length).toBe(53);
  });

  it('reads the census tables where the EU code builds their addresses, from the same functions', () => {
    const d = eu.game.data!, dv = eu.game.dataVram!;
    for (const [n, a, size] of censusData(syms, us)) {
      // The EU range: the addrMap image of the US first byte (the tables do not change size).
      const at = [...(cp.addrMap.get(a) ?? [])][0] ?? [...(cp.addrMap.get(a + 4) ?? [])].map((x) => x - 4)[0];
      expect(at, n).toBeDefined();
      const refs = (lo: Map<number, number>, fnAt: (pc: number) => { f: { name: string } } | undefined, from: number) => {
        const m: Record<string, number> = {};
        for (const [pc, x] of lo) if (x >= from && x < from + size) m[fnAt(pc)?.f.name ?? `? ${hex(pc)}`] = (m[fnAt(pc)?.f.name ?? `? ${hex(pc)}`] ?? 0) + 1;
        return m;
      };
      expect(refs(cp.otherLo, cp.otherFuncAt, at), n).toEqual(refs(cp.usLo, cp.usFuncAt, a));
      // and what the census reads on EU is that range
      if (n === 'gSkyTextureSets') expect(dv + eu.dataSymbol('gSkyTextureSets')!).toBe(at);
      if (n === 'gHudDigitTextures') expect(dv + findPlaceValues(d)! - US_DIGITS_BEFORE_PLACE_VALUES).toBe(at);
      if (n.startsWith('gPlaceValues')) expect(dv + findPlaceValues(d)!).toBe(at);
      if (n === 'gHudIcons') {
        const icons = findHudIcons(d, (id) => id > 0 && id < numTextures('eu'))!;
        expect(dv + icons.at).toBe(at);
        // EU has two more icons (gHudIcons[92], [93]: the two inserted textures)
        expect(icons.count).toBe(94);
        expect([u32(d, icons.at + 92 * 8 + 4), u32(d, icons.at + 93 * 8 + 4)]).toEqual([0x8b3, 0x8b2]);
      }
      if (n === 'gCutsceneAttachTexIds') expect(at - dv).toBe(readUnitAt(eu) + (0x80090214 - 0x80090150));
    }
  });

  it('only ever clears gExpansionPak on EU too', () => {
    const a = usSymbol(syms, 'gExpansionPak').vram;
    const at = [...cp.addrMap.get(a)!][0];
    const stores = (segs: typeof cp.us, lo: Map<number, number>, x: number) =>
      [...lo]
        .filter(([, y]) => y === x)
        .map(([pc]) => {
          const s = segs.find((g) => pc >= g.base && pc < g.base + g.code.length)!;
          return decode(u32(s.code, pc - s.base), pc);
        })
        .filter((i) => i.pair === 'store')
        .map((i) => `${i.op} ${i.rt}`);
    expect(stores(cp.us, cp.usLo, a)).toEqual(['sb 0']);
    expect(stores(cp.other, cp.otherLo, at)).toEqual(['sb 0']);
    for (const ex of [eu]) {
      const d = ex.game.data!;
      let words = 0;
      for (let o = 0; o + 4 <= d.length; o += 4) if (u32(d, o) === at) words++;
      expect(words).toBe(0);
    }
  });

  it("passes the '#' icon index from the same calls, and six EU-only constants within the EU table", () => {
    // A '#' format: a %hi/%lo of a word-aligned "#\0" string. Count the sites by function in both builds.
    const isHash = (ex: Explorer, segs: typeof cp.us, a: number) => {
      if (a & 3) return false;
      for (const s of segs) if (a >= s.base && a + 1 < s.base + s.code.length) return s.code[a - s.base] === 0x23 && s.code[a - s.base + 1] === 0;
      const d = ex.game.data!, dv = ex.game.dataVram!;
      return a >= dv && a + 1 < dv + d.length && d[a - dv] === 0x23 && d[a - dv + 1] === 0;
    };
    const sites = (ex: Explorer, segs: typeof cp.us, lo: Map<number, number>, fnAt: (pc: number) => { f: { name: string } } | undefined) => {
      const m: Record<string, number[]> = {};
      for (const [pc, a] of lo) if (isHash(ex, segs, a)) (m[fnAt(pc)?.f.name ?? `? ${hex(pc)}`] ??= []).push(pc);
      return m;
    };
    const u = sites(us, cp.us, cp.usLo, cp.usFuncAt), e = sites(eu, cp.other, cp.otherLo, cp.otherFuncAt);
    const n = (m: Record<string, number[]>) => Object.fromEntries(Object.entries(m).map(([k, v]) => [k, v.length]).sort());
    expect(n(e)).toEqual({ ...n(u), save_updateSettingsAndCodesPage: (u.save_updateSettingsAndCodesPage?.length ?? 0) + 6 });
    // The EU-only sites: text_printAt(x, y, flags, "#", icon) with icon a constant stored at 0x10($sp) just before.
    const f = cp.byName.get('save_updateSettingsAndCodesPage')!;
    const paired = new Set(cp.pairs(f).filter((p) => p.from !== undefined).map((p) => p.to));
    const icons: number[] = [];
    for (const pc of e.save_updateSettingsAndCodesPage) {
      if (paired.has(pc)) continue;
      const li = decode(cp.word('other', pc - 8), pc - 8), sw = decode(cp.word('other', pc - 4), pc - 4);
      expect(li.op === 'addiu' && li.rs === 0 && sw.op === 'sw' && sw.rt === li.rt && sw.rs === 29 && sw.simm === 0x10, hex(pc)).toBe(true);
      icons.push(li.simm);
    }
    expect(icons.sort((a, b) => a - b)).toEqual([0x1a, 0x3b, 0x3c, 0x3e, 0x5d, 0x5e]);
    // text_parseFormat reads gHudIcons[icon - 1]: 94 entries on EU.
    expect(Math.max(...icons)).toBeLessThanOrEqual(94);
  });

  it('writes gHudClockTime from the US functions, and calls script_command from the US functions (CLOCK_NOT_NEGATIVE)', () => {
    // The clock proof (census.ts CLOCK_NOT_NEGATIVE) is about the code that writes gHudClockTime and the command classes
    // that the C passes to script_command. The scripts and cutscenes are checked on both ROMs in the census test.
    const a = usSymbol(syms, 'gHudClockTime').vram;
    const at = [...(cp.addrMap.get(a) ?? [])][0];
    expect(at).toBeDefined();
    const refs = (lo: Map<number, number>, fnAt: (pc: number) => { f: { name: string } } | undefined, x0: number) => {
      const m: Record<string, number> = {};
      for (const [pc, x] of lo) if (x === x0) m[fnAt(pc)?.f.name ?? `? ${hex(pc)}`] = (m[fnAt(pc)?.f.name ?? `? ${hex(pc)}`] ?? 0) + 1;
      return m;
    };
    const u = refs(cp.usLo, cp.usFuncAt, a);
    expect(u).toEqual({ cutscene_handleEvent1: 1, hud_drawClock: 1, script_miscCommand: 1 });
    expect(refs(cp.otherLo, cp.otherFuncAt, at!)).toEqual(u);
    const sc = cp.byName.get('script_command')!;
    const callers = new Set(callsTo(cp.us, sc.f.vram).map((pc) => cp.usFuncAt(pc)!.f.name));
    expect(callers.size).toBe(21);
    const unexplained = (d: Diff) => d.kind === 'other' || (d.kind !== 'frame' && !d.ok);
    const changed: Record<string, number> = {};
    for (const n of new Set([...Object.keys(u), ...callers])) {
      const k = diffFunction(cp, cp.byName.get(n)!, constant).filter(unexplained).length;
      if (k) changed[n] = k;
    }
    // cutscene_handleEvent1 and hud_drawClock: EU_CODE_CHANGES (PAL times). effect_levelHook12: the camera mode masks
    // set after its script_query of zone 0x4044 differ (0x20001010 and 0xDFFFEFEF become 0x1010 and ~0x1011); its two
    // script_command(0, 0x4044, ...) calls (class 4) are unchanged. Every other writer and caller is the US function relinked.
    expect(changed).toEqual({ cutscene_handleEvent1: 83, hud_drawClock: 2, effect_levelHook12: 14 });
  });

  it('cutscene_handleEvent1 keeps the instructions around its gCutsceneAttachTexIds loads', () => {
    const m = cp.byName.get('cutscene_handleEvent1')!;
    const a = usSymbol(syms, 'gCutsceneAttachTexIds').vram;
    const loads = [...cp.usLo].filter(([pc, x]) => x === a && pc >= m.f.vram && pc < m.f.vram + m.f.size).map(([pc]) => pc);
    expect(loads.length).toBe(2);
    const bad = new Set(diffFunction(cp, m, constant).filter((d) => d.kind === 'other' || (d.kind !== 'frame' && !d.ok)).map((d) => d.from));
    const paired = new Map(cp.pairs(m).filter((p) => p.from !== undefined).map((p) => [p.from!, p.to]));
    // 12 instructions before (the event's u.partSet fields, the index * 4) and 8 after (the seg6Id / seg7Id store)
    for (const pc of loads)
      for (let x = pc - 48; x <= pc + 32; x += 4) {
        expect(paired.get(x), hex(x)).toBeDefined();
        expect(bad.has(x), hex(x)).toBe(false);
      }
  });

  it('hud_drawMenuOverlay makes the same calls and reads the same stop table', () => {
    const m = cp.byName.get('hud_drawMenuOverlay')!;
    const calls = (segs: typeof cp.us, from: number, size: number, name: (t: number) => string) => {
      const out: string[] = [];
      for (let x = from; x < from + size; x += 4) {
        const s = segs.find((g) => x >= g.base && x < g.base + g.code.length)!;
        const w = u32(s.code, x - s.base);
        if (w >>> 26 === 3) out.push(name((((w & 0x3ffffff) << 2) | (x & 0xf0000000)) >>> 0));
      }
      return out;
    };
    const usName = (t: number) => cp.usFuncAt(t)?.f.name ?? hex(t);
    const euName = (t: number) => cp.otherFuncAt(t)?.f.name ?? hex(t);
    expect(calls(cp.other, m.at, m.size, euName)).toEqual(calls(cp.us, m.f.vram, m.f.size, usName));
    expect(calls(cp.us, m.f.vram, m.f.size, usName)).toEqual(['hud_drawModeMenuOverlay', 'hud_updateCodeEntry', 'hud_drawSprite', 'hud_drawImagePanel']);
    // gMenuStopImages: the table after gPlaceValues + 0x20, in both builds
    const pvU = us.game.dataVram! + findPlaceValues(us.game.data!)!, pvE = eu.game.dataVram! + findPlaceValues(eu.game.data!)!;
    const reads = (lo: Map<number, number>, from: number, size: number, t: number) => [...lo].filter(([pc, x]) => pc >= from && pc < from + size && x === t).length;
    expect(reads(cp.usLo, m.f.vram, m.f.size, pvU + 0x20)).toBe(1);
    expect(reads(cp.otherLo, m.at, m.size, pvE + 0x20)).toBe(1);
  });

  it('gives EU the never-loaded statuses of US, moved past the pool insert', () => {
    const never = (ex: Explorer, map: (id: number) => number) => {
      const out: number[] = [];
      for (const e of textureIndex(ex).entries.values()) if (e.load?.length && loadVerdict(e.load).status === 'never-loaded') out.push(map(e.index));
      return out.sort((a, b) => a - b);
    };
    const u = never(us, (id) => censusId('eu', id)), e = never(eu, (id) => id);
    expect(e).toEqual(u);
    expect(e.length).toBe(980);
    // and the same counted weak readings and identified dead data
    const summary = (ex: Explorer) => {
      const s = { counted: 0, uncounted: 0, guess: 0, dead: 0 };
      for (const x of textureIndex(ex).entries.values()) {
        if (x.unused) s.counted++;
        if (x.uncounted) s.uncounted++;
        if (x.guess) s.guess++;
        if ((x.guess || x.uncounted) && x.load?.length && loadVerdict(x.load).notDrawn) s.dead++;
      }
      return s;
    };
    expect(summary(eu)).toEqual(summary(us));
  });
});

function readUnitAt(ex: Explorer): number {
  // src/runtime/tables.ts: the offset of gLevelAssetList4 in this ROM's .data
  return ex.dataSymbol('gLevelAssetList4')!;
}
