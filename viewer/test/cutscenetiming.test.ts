// The tick rate of the cutscene files on every version, read from each build's code (open-questions.md C1, answered;
// cutscene.md "Clock"). The cutscene clock gCutsceneTimes adds gRawFrameTicks, the VI retraces since the last frame
// (sequence.c:cutscene_advanceTime, mainloop.c:game_updateFrameTiming, scheduler.c:sched_startGfxTask).
// - US, debug and ECTS set an NTSC (or MPAL) VI mode: 60 retraces a second, and the times in the files are retraces.
// - EU sets a PAL mode (50 retraces a second) and counts the retraces as US does, so its clock counts 50 a second.
//   But the EU cutscene code converts: the file times x 50 / 60 into the clock, the clock x 60 / 50 back to file
//   times. So the file times are 1/60 s on EU too, and TICKS_PER_SECOND (60) holds for every version.
// Needs the ROMs; each part skips a missing one. Holds no game data: addresses, instruction words and constants.

import { beforeAll, describe, expect, it } from 'vitest';
import { u32 } from '../src/core/bytes.ts';
import { maskWord } from '../src/core/codemap.ts';
import { maskCode, matchFunction } from '../src/core/codesig.ts';
import type { Explorer } from '../src/core/explorer.ts';
import { TICKS_PER_SECOND } from '../src/formats/cutscene/timeline.ts';
import { decode } from '../src/n64/mips.ts';
import { protoView } from './iconargs.ts';
import { codeSegs, diffFunction, pairCode, unexplainedDiffs, usSymbol, usSymbols, type CodePairing, type Seg, type UsSym } from './codepair.ts';
import { explorer, hasRom } from './roms.ts';

const hex = (n: number) => `0x${(n >>> 0).toString(16).toUpperCase()}`;

const wordAt = (segs: Seg[], a: number): number => {
  const s = segs.find((x) => a >= x.base && a < x.base + x.code.length);
  if (!s) throw new Error(`no code at ${hex(a)}`);
  return u32(s.code, a - s.base);
};

/** A register's value before `pc`, as a constant or as m x (the value an earlier instruction made): the shift-and-add
 *  chains IDO builds for a multiplication by a constant. It follows the last write before pc in address order (the
 *  chains below are straight-line code). */
type Lin = { k: number } | { m: number; seed: number };
function lin(segs: Seg[], from: number, pc: number, r: number): Lin | undefined {
  if (r === 0) return { k: 0 };
  for (let a = pc - 4; a >= from; a -= 4) {
    const w = wordAt(segs, a);
    const op = w >>> 26, rs = (w >>> 21) & 31, rt = (w >>> 16) & 31, sa = (w >>> 6) & 31, fn = w & 63;
    if (decode(w, a).writes !== r) continue;
    if (op === 0 && fn === 0) {
      const x = lin(segs, from, a, rt);
      return x && ('m' in x ? { m: x.m * 2 ** sa, seed: x.seed } : { k: x.k * 2 ** sa });
    }
    if (op === 0 && (fn === 0x21 || fn === 0x23 || fn === 0x25)) {
      // addu, subu; or rd, rs, $zero is a move
      const x = lin(segs, from, a, rs), y = lin(segs, from, a, rt);
      if (!x || !y) return undefined;
      const sign = fn === 0x23 ? -1 : 1;
      if ('k' in y && y.k === 0) return x;
      if ('k' in x && x.k === 0 && fn !== 0x23) return y;
      if ('m' in x && 'm' in y && x.seed === y.seed && fn !== 0x25) return { m: x.m + sign * y.m, seed: x.seed };
      return undefined;
    }
    if (op === 9 && rs === 0) return { k: (w << 16) >> 16 }; // addiu r, $zero, k
    if (op === 0 && fn === 0x12) {
      // mflo after mult / multu by a constant
      for (let b = a - 4; b >= from; b -= 4) {
        const v = wordAt(segs, b);
        if (v >>> 26 !== 0 || ((v & 63) !== 0x18 && (v & 63) !== 0x19)) continue;
        const x = lin(segs, from, b, (v >>> 21) & 31), y = lin(segs, from, b, (v >>> 16) & 31);
        if (x && y && 'm' in x && 'k' in y) return { m: x.m * y.k, seed: x.seed };
        if (x && y && 'k' in x && 'm' in y) return { m: x.k * y.m, seed: y.seed };
        break;
      }
    }
    return { m: 1, seed: a };
  }
  return { m: 1, seed: -1 - r }; // the register's value at `from`
}

/** Every div / divu of [start, end) whose dividend is m x a value and whose divisor is a constant k: [m, k]. */
function scalings(segs: Seg[], start: number, end: number): [number, number][] {
  const out: [number, number][] = [];
  for (let a = start; a < end; a += 4) {
    const w = wordAt(segs, a);
    if (w >>> 26 !== 0 || ((w & 63) !== 0x1a && (w & 63) !== 0x1b)) continue;
    const x = lin(segs, start, a, (w >>> 21) & 31), y = lin(segs, start, a, (w >>> 16) & 31);
    if (x && 'm' in x && y && 'k' in y) out.push([x.m, y.k]);
  }
  return out;
}

/** The type byte and the vSync register (lines per frame) of an OSViMode, in the init data or the game data. */
function viMode(ex: Explorer, vram: number): { type: number; vSync: number } {
  const initData = ex.version.fixed.find((r) => r.id === 'init_data')!;
  const gd = ex.game.data!, gv = ex.game.dataVram!;
  // init data: VRAM 0x80000000 + its ROM offset (core/versions.ts bootRegions)
  const [bytes, at] = vram >= gv && vram < gv + gd.length ? [gd, vram - gv] : [ex.rom, vram - 0x80000000];
  if (bytes === ex.rom) expect(at >= initData.start && at + 0x50 <= initData.end, hex(vram)).toBe(true);
  // OSViMode: u8 type, then comRegs { ctrl, width, burst, vSync, ... } (include/2.0L/PR/os_vi.h)
  return { type: bytes[at], vSync: u32(bytes, at + 0x10) };
}
const OS_VI_NTSC_LPN1 = 0, OS_VI_PAL_LPN1 = 14, OS_VI_MPAL_LPN1 = 28;
const NTSC_LINES = 525, PAL_LINES = 625;

/** A call `jal target` at `at`: the target, and the constant each argument register gets in the 4 instructions before
 *  it or in its delay slot (`addiu rX, $zero, k` or `move rX, $zero`). */
function call(segs: Seg[], at: number): { target: number; args: Record<number, number> } {
  const w = wordAt(segs, at);
  expect(w >>> 26, hex(at)).toBe(3);
  let args: Record<number, number> = {};
  for (let a = at - 16; a <= at + 4; a += a === at - 4 ? 8 : 4) {
    const x = wordAt(segs, a);
    const op = x >>> 26, rs = (x >>> 21) & 31, rt = (x >>> 16) & 31;
    if (op === 3 && a < at) {
      // an earlier call: what came before it, and its delay slot, are its own arguments
      args = {};
      a += 4;
      continue;
    }
    const r = decode(x, a).writes;
    if (r < 4 || r > 7) continue;
    if (op === 9 && rs === 0) args[r] = (x << 16) >> 16;
    else if (op === 0 && (x & 63) === 0x25 && rt === 0 && rs === 0) args[r] = 0;
    else delete args[r];
  }
  return { target: (((w & 0x3ffffff) << 2) | (at & 0xf0000000)) >>> 0, args };
}

/** The masked words of a US function equal those at `at` in the other build: the same code, relinked. */
const sameCode = (us: Seg[], f: UsSym, other: Seg[], at: number): boolean => {
  for (let k = 0; k < f.size; k += 4) if (maskWord(wordAt(us, f.vram + k)) !== maskWord(wordAt(other, at + k))) return false;
  return true;
};

let us: Explorer, syms: UsSym[];
const sym = (n: string) => usSymbol(syms, n);

describe.skipIf(!hasRom('us'))('the US cutscene clock (the decomp)', () => {
  beforeAll(async () => {
    us = await explorer('us');
    syms = usSymbols();
  }, 120_000);

  it('runs the VI at 60 retraces a second and counts each retrace', () => {
    // screeninit.c:boot_initScreen: osViSetMode(osTvType == 2 ? &gViModeMpal : &gViModeNtsc)
    expect(viMode(us, sym('gViModeNtsc').vram)).toEqual({ type: OS_VI_NTSC_LPN1, vSync: NTSC_LINES });
    expect(viMode(us, sym('gViModeMpal').vram)).toEqual({ type: OS_VI_MPAL_LPN1, vSync: NTSC_LINES });
    // schedinit.c:sched_init: osViSetEvent(&gSchedInterruptQueue, 0, 1): one message every retrace
    const segs = codeSegs(us);
    const f = sym('sched_init');
    const calls: number[] = [];
    for (let a = f.vram; a < f.vram + f.size; a += 4) if (wordAt(segs, a) >>> 26 === 3 && call(segs, a).target === sym('osViSetEvent').vram) calls.push(a);
    expect(calls.map((a) => call(segs, a).args)).toEqual([{ 5: 0, 6: 1 }]);
    expect(TICKS_PER_SECOND).toBe(60);
  });
});

describe.skipIf(!hasRom('us') || !hasRom('eu'))('the EU cutscene clock, read from the EU code', () => {
  let eu: Explorer, cp: CodePairing;
  const range = (n: string): [number, number] => [cp.byName.get(n)!.at, cp.byName.get(n)!.at + cp.byName.get(n)!.size];
  const euAddr = (usName: string) => {
    const s = [...(cp.addrMap.get(sym(usName).vram) ?? [])];
    expect(s, usName).toHaveLength(1);
    return s[0];
  };
  beforeAll(async () => {
    us = await explorer('us');
    eu = await explorer('eu');
    syms = usSymbols();
    cp = pairCode(us, eu);
  }, 120_000);

  it('sets a PAL VI mode (50 retraces a second) and asks for one message every retrace', () => {
    const segs = cp.other;
    // EU moved the VI setup from sched_init and boot_initScreen into boot_mainThread (its two branches). The callees are
    // the US libultra functions relinked: osViSetMode at 0x10022FE0, osViSetEvent at 0x100230C0.
    expect(sameCode(cp.us, sym('osViSetMode'), segs, 0x10022fe0)).toBe(true);
    expect(sameCode(cp.us, sym('osViSetEvent'), segs, 0x100230c0)).toBe(true);
    const queue = euAddr('gSchedInterruptQueue');
    for (const [setMode, setEvent] of [[0x100011c4, 0x100011e0], [0x100012f8, 0x10001314]]) {
      expect(call(segs, setMode).target).toBe(0x10022fe0);
      expect(cp.otherLo.get(setMode + 4)).toBe(0x8002af20); // a0 = the EU mode (its lui is at setMode - 4)
      expect(call(segs, setEvent)).toEqual({ target: 0x100230c0, args: { 5: 0, 6: 1 } });
      expect(cp.otherLo.get(setEvent - 8)).toBe(queue);
    }
    expect(viMode(eu, 0x8002af20)).toEqual({ type: OS_VI_PAL_LPN1, vSync: PAL_LINES });
  });

  it('counts the retraces as US does, so gCutsceneTimes counts 50 a second', () => {
    // sched_threadMain, the retrace message: gSchedRetraceCount++ (below 0xFF): the US instructions, relinked
    // (US 0x10004AE8, EU 0x10004D8C: lbu $v0, count; li $at, 0xFF; beq $v0, $at; slti $at, $v0, 0xFF; beqz; addiu rX, $v0, 1; sb rX, count)
    const eu0 = 0x10004d8c;
    const ins = (k: number) => decode(wordAt(cp.other, eu0 + k), eu0 + k);
    expect(cp.usLo.get(0x10004aec)).toBe(sym('gSchedRetraceCount').vram);
    expect(cp.otherLo.get(eu0 + 4)).toBe(euAddr('gSchedRetraceCount'));
    expect(ins(4)).toMatchObject({ op: 'lbu', rt: 2 });
    expect(ins(8)).toMatchObject({ op: 'addiu', rs: 0, rt: 1, simm: 0xff });
    expect(ins(0x14)).toMatchObject({ op: 'slti', rs: 2, rt: 1, simm: 0xff });
    expect(ins(0x1c)).toMatchObject({ op: 'addiu', rs: 2, simm: 1 });
    expect(ins(0x24)).toMatchObject({ op: 'sb', rt: ins(0x1c).rt });
    expect(cp.otherLo.get(eu0 + 0x24)).toBe(euAddr('gSchedRetraceCount'));
    // sched_startGfxTask (gFrameTicks = gSchedRetraceCount) and cutscene_advanceTime (gCutsceneTimes += gRawFrameTicks):
    // the US functions relinked. advanceTime's one difference is gCutscenePrevTimes, moved as gCutsceneTimes is.
    const bad = (n: string) => diffFunction(cp, cp.byName.get(n)!, (x) => x).filter((d) => d.kind === 'other' || (d.kind !== 'frame' && !d.ok));
    expect(bad('sched_startGfxTask')).toEqual([]);
    const adv = bad('cutscene_advanceTime');
    expect(adv.map((d) => [cp.usLo.get(d.from!), cp.otherLo.get(d.to!)])).toEqual([[sym('gCutscenePrevTimes').vram, sym('gCutscenePrevTimes').vram + 0x420]]);
    expect(euAddr('gCutsceneTimes')).toBe(sym('gCutsceneTimes').vram + 0x420);
    // game_updateFrameTiming: gRawFrameTicks = gFrameTicks, unscaled, before anything else (EU 0x15019EF4)
    const [f0] = range('game_updateFrameTiming');
    expect(f0).toBe(0x15019ed0);
    expect(cp.otherLo.get(f0 + 8)).toBe(euAddr('gFrameTicks'));
    expect(cp.otherLo.get(f0 + 0x24)).toBe(euAddr('gRawFrameTicks'));
    expect(decode(wordAt(cp.other, f0 + 0x24), f0 + 0x24)).toMatchObject({ op: 'sw', rt: decode(wordAt(cp.other, f0 + 0x18), f0 + 0x18).rt });
  });

  it('rescales the game steps, but not gRawFrameTicks, to the PAL rate', () => {
    // US: gStepTicks = (gStepTicks & 1) + ticks; gFrameSteps = gStepTicks >> 1 (half a step a retrace).
    // EU: gStepTicks (u16) = (gStepTicks & 0x3FF) + ticks x 614; gFrameSteps = gStepTicks >> 10 (0.6 steps a retrace:
    // 30 steps a second at 50 retraces). And gFrameDeltaInv = 1 / gFrameDelta / 1.2f.
    const segs = cp.other;
    expect(decode(wordAt(segs, 0x1501a050), 0x1501a050)).toMatchObject({ op: 'andi' });
    expect(wordAt(segs, 0x1501a050) & 0xffff).toBe(0x3ff);
    const add = wordAt(segs, 0x1501a054); // addu t5, t3, t4
    expect(lin(segs, 0x1501a028, 0x1501a054, (add >>> 16) & 31)).toMatchObject({ m: 614 });
    expect(cp.otherLo.get(0x1501a01c)).toBe(euAddr('gStepTicks')); // $v0, the base of the lhu and the sh
    expect(decode(wordAt(segs, 0x1501a03c), 0x1501a03c)).toMatchObject({ op: 'lhu', rs: 2 });
    expect(decode(wordAt(segs, 0x1501a060), 0x1501a060)).toMatchObject({ op: 'sh', rs: 2, rt: (add >>> 11) & 31 });
    expect(wordAt(segs, 0x1501a064)).toBe(0x000e7a83); // sra t7, t6, 10
    expect(cp.otherLo.get(0x1501a06c)).toBe(euAddr('gFrameSteps'));
    expect(cp.otherLo.get(0x1501a098)).toBe(0x80096c80);
    const d = eu.game.data!, dv = eu.game.dataVram!;
    expect(u32(d, 0x80096c80 - dv)).toBe(0x3f99999a); // 1.2f
    expect(cp.otherLo.get(0x1501a0a4)).toBe(euAddr('gFrameDeltaInv'));
  });

  it('converts between the file times (1/60 s) and the clock (1/50 s)', () => {
    const s = (n: string) => scalings(cp.other, ...range(n));
    // cutscene_computeEndTime: gCutsceneEndTimes[scene] = (the end time of the file) x 50 / 60 on each of its three
    // paths, and the new EU word 0x800C3A68 keeps the file's value
    expect(s('cutscene_computeEndTime')).toEqual([[50, 60], [50, 60], [50, 60]]);
    // cutscene_dispatchEvents and cutscene_evalTracks: the clock x 60 / 50 (the previous and the current time; at or past
    // the end, 0x800C3A68), then the file's event times and keys are compared with it. dispatchEvents passes an
    // event's time back on the clock, x 256 (8 fraction bits) x 50 / 60, to the mode-1 event queue.
    expect(s('cutscene_dispatchEvents')).toEqual([[60, 50], [60, 50], [12800, 60]]);
    expect(s('cutscene_evalTracks')).toEqual([[60, 50]]);
    // cutscene_findEvent: the time it returns (a span end, on the clock) is the file time x 50 / 60
    expect(s('cutscene_findEvent')).toEqual([[50, 60], [50, 60]]);
    for (const n of ['cutscene_computeEndTime', 'cutscene_dispatchEvents', 'cutscene_evalTracks', 'cutscene_findEvent'])
      expect(scalings(cp.us, sym(n).vram, sym(n).vram + sym(n).size), n).toEqual([]);
    const end = euAddr('gCutsceneEndTimes');
    expect(end).toBe(0x800c3a60);
    const fileEnd = (n: string) => [...cp.otherLo].filter(([pc, x]) => x === 0x800c3a68 && pc >= range(n)[0] && pc < range(n)[1]).length;
    expect([fileEnd('cutscene_computeEndTime'), fileEnd('cutscene_dispatchEvents'), fileEnd('cutscene_evalTracks')]).toEqual([1, 1, 1]);
  });

  it('gives the cutscene commands and waits on the clock in PAL frames', () => {
    // seqevents.c:cutscene_handleEvent1: 0x7A gCutsceneEndTransitionTime = unk5 x 60 (US) / x 50 (EU), on the clock;
    // 0x81 gHudClockTime = unk6 x 30 / x 25 (the HUD clock counts frames of 2 retraces)
    const [h0, h1] = range('cutscene_handleEvent1');
    const stored = (addr: number) =>
      [...cp.otherLo]
        .filter(([pc, x]) => x === addr && pc >= h0 && pc < h1 && wordAt(cp.other, pc) >>> 26 === 0x2b)
        .map(([pc]) => lin(cp.other, h0, pc, (wordAt(cp.other, pc) >>> 16) & 31));
    expect(stored(euAddr('gCutsceneEndTransitionTime'))).toEqual([expect.objectContaining({ m: 50 })]);
    expect(stored(euAddr('gHudClockTime'))).toEqual([expect.objectContaining({ m: 25 })]);
    // Constants compared with or added to gCutsceneTimes, x 5 / 6; the MP3 fade (handleEvent2) and the lip-sync cue
    // length (face_processMessages: samples per tick) at 50 ticks a second
    const rules: Record<string, [number, number][]> = {
      // gCutsceneTimes[0] >= 301 (US) / 251 (EU); gCutsceneTimes + 30 / 25 < gCutsceneEndTimes
      cutscene_canSkip: [[301, 251], [30, 25]],
      // gCutsceneEndTimes - gCutsceneTimes < 91 / 76; gCutsceneSkipFadeTimer = 30 / 25
      cutscene_updateSkip: [[91, 76], [30, 25]],
      cutscene_skip: [[30, 25]],
      cutscene_finish: [[30, 25]],
      cutscene_updateSound: [[30, 25]],
      cutscene_handleEvent2: [[60, 50]],
      face_processMessages: [[367, 441], [20, 16]],
    };
    for (const [n, imm] of Object.entries(rules)) {
      const m = cp.byName.get(n)!;
      const left = unexplainedDiffs(cp, m, (x) => x, { imm, reloc: [[sym('gCutscenePrevTimes').vram, sym('gCutscenePrevTimes').vram + 0x420]] });
      expect(left, n).toEqual([]);
      expect(unexplainedDiffs(cp, m, (x) => x, {}).length, n).toBeGreaterThan(0);
    }
  });
});

describe.each(['debug', 'ects'] as const)('the %s cutscene clock, read from its code', (v) => {
  // The prototypes keep libultra and the scheduler in the game code. Their addresses, found by signature:
  const P = {
    // count: where the retrace case and sched_startGfxTask build the address of gSchedRetraceCount (ECTS keeps it in $fp)
    debug: { setMode: 0x1501c4f8, modes: 0x8005b5dc, setEvent: 0x1501728c, frameTicks: 0x1508ebc4, retrace: 0x1508e444, count: [0x1508e448, 0x1508eb90] },
    ects: { setMode: 0x1501a370, modes: 0x8006941c, setEvent: 0x15015374, frameTicks: 0x1508a778, retrace: 0x1508a288, count: [0x1508a1a0, 0x1508a744] },
  }[v];
  let p: Explorer, segs: Seg[];
  const ready = hasRom('us') && hasRom(v);
  beforeAll(async () => {
    if (!ready) return;
    us = await explorer('us');
    p = await explorer(v);
    syms = usSymbols();
    segs = codeSegs(p);
  }, 120_000);

  it.skipIf(!ready)('sets an NTSC VI mode and asks for one message every retrace', () => {
    const usSegs = codeSegs(us);
    const setMode = call(segs, P.setMode), setEvent = call(segs, P.setEvent);
    expect(sameCode(usSegs, sym('osViSetMode'), segs, setMode.target)).toBe(true);
    expect(sameCode(usSegs, sym('osViSetEvent'), segs, setEvent.target)).toBe(true);
    expect(setEvent.args).toEqual({ 5: 0, 6: 1 });
    // osViSetMode(table[i]): every entry of the table is one mode, NTSC
    const d = p.game.data!, dv = p.game.dataVram!;
    const lw = wordAt(segs, P.setMode + 4), lui = wordAt(segs, P.setMode - 12);
    expect(((lui & 0xffff) * 0x10000 + ((lw << 16) >> 16)) >>> 0).toBe(P.modes);
    const entries = [0, 4, 8, 12, 16].map((k) => u32(d, P.modes - dv + k));
    expect(entries.slice(0, 4).every((e) => e === entries[0]) && entries[4] === 0).toBe(true);
    expect(viMode(p, entries[0])).toEqual({ type: OS_VI_NTSC_LPN1, vSync: NTSC_LINES });
  });

  it.skipIf(!ready)('counts the retraces and uses the US cutscene clock', () => {
    // game_updateFrameTiming: the US code (all but one %lo half line up); its first load is gFrameTicks
    const usc = codeSegs(us).map((s) => maskCode(s.code, s.base))[1], pc = maskCode(p.game.code, 0x15000000);
    const f = sym('game_updateFrameTiming');
    const m = matchFunction(usc, f.vram, f.size, pc)!;
    expect(m.equal).toBeGreaterThanOrEqual(m.length - 1);
    const frameTicks = pc.resolved[(m.vram - pc.vram + 8) >> 2];
    // the scheduler: gFrameTicks = gSchedRetraceCount (reset to 2 at 255 or at 11 and more), and the retrace case adds 1
    const st = wordAt(segs, P.frameTicks);
    expect(decode(st, P.frameTicks).op).toBe('sw');
    expect(((wordAt(segs, P.frameTicks - 4) & 0xffff) * 0x10000 + ((st << 16) >> 16)) >>> 0).toBe(frameTicks);
    expect(decode(wordAt(segs, P.retrace + 0x14), P.retrace + 0x14)).toMatchObject({ op: 'addiu', rs: 2, simm: 1 });
    const count = pc.resolved[(P.count[0] - pc.vram) >> 2];
    expect(count).toBeGreaterThan(0);
    expect(pc.resolved[(P.count[1] - pc.vram) >> 2]).toBe(count);
    // the cutscene functions convert nothing
    const view = protoView(p);
    for (const n of ['cutscene_advanceTime', 'cutscene_computeEndTime', 'cutscene_dispatchEvents', 'cutscene_evalTracks', 'cutscene_findEvent']) {
      const g = sym(n);
      // the function that holds the match; at least the US size (the ranges from the code end at an early return)
      const x = view.fnAt(matchFunction(usc, g.vram, g.size, pc)!.vram)!;
      expect(scalings(segs, x.start, Math.max(x.end, x.start + g.size)), n).toEqual([]);
    }
  });
});
