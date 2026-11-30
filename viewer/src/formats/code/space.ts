// The code address space of one ROM: which asset holds each VRAM range, the regions of each code asset,
// and the symbol table (US: the decomp's linker map, scripts/gen.ts -> src/gen/map.us.ts).
//
// Layout sources:
//   init        VRAM 0x10001000 in every version (versions.ts initVram, conker.<ver>.yaml `init`; the TLB
//               maps it, boot_mapCodeSegment), plus its KSEG0 view at 0x80001000
//   init_data   VRAM 0x80000000 + ROM offset (conker.us.yaml: "IPL3 loads ROM offset X to 0x80000000 + X")
//   init .bss   cleared by boot_romEntry (src/init/Boot/EntryPoint/entrypoint.s): start in $t0, size in $t1
//   game code   VRAM 0x15000000 (GAME_CODE_VRAM, paged in by pagefault.s)
//   game .data  game_data_VRAM (versions.ts, from conker.<ver>.yaml). Fallback: init .bss end + 0xFE0
//               (gPageSlots) + 0x3E000 (gAudioHeapMemory), per undefined_syms.us.txt, kept only when the game
//               code's %hi/%lo pairs build the address of gUcodeRomTable there
//   debugger    VRAM 0x16000000 (debugger_VRAM)
//   IPL3        runs from SP DMEM at 0xA4000040

import { u32 } from '../../core/bytes.ts';
import type { Explorer } from '../../core/explorer.ts';
import { GAME_CODE_VRAM } from '../../core/gamecode.ts';
import { decode } from '../../n64/mips.ts';
import { pairTargets } from './pairs.ts';
import { findOverlayTable, placeText, type OverlayTable } from '../../n64/overlay.ts';
import { DMEM } from '../../n64/rsp.ts';
import type { ObjInfo, Region, Segment } from './types.ts';

export const DEBUGGER_VRAM = 0x16000000;
export const IPL3_VRAM = 0xa4000040;
/** The audio microcode block at the start of init_data: rspboot then aspMain text (undefined_syms.us.txt). */
export const RSPBOOT_SIZE = 0xd0; // rspbootTextEnd = rspbootTextStart + 0xD0
export const UCODE_BLOCK_SIZE = 0x1a00; // D_1002AAD0 = D_800290D0 + 0x1A00: the end of the microcode block
/** gAudioUcodeData (the audio microcode data, audiomgr.c) is the last 0xB50 bytes of init_data (linker map). */
export const ASP_DATA_SIZE = 0xb50;
export const SP_UCODE_DATA_SIZE = 0x800; // libultra sptask.h: what the audio task DMAs to DMEM

/** One code asset's plan: where its bytes come from and how they split into regions. */
export interface AssetPlan {
  id: string;
  bytes: Uint8Array;
  romBase?: number;
  regions: Region[];
}

/** The symbol table of a version (US: the linker map; others: symbol_addrs.<v>.txt; the analysis adds made-up names). */
export interface SymTable {
  addrs: number[];
  sizes: number[];
  names: string[];
  funcs: boolean[];
  sections: { kind: number; vram: number; size: number; obj: number }[];
  objects: string[];
}

export interface Space {
  version: string;
  mapped: boolean;
  segs: Segment[];
  plans: Map<string, AssetPlan>;
  table: SymTable;
  /** VRAM ranges that hold code (for function starts and jump tables). */
  code: { id: string; vram: number; size: number }[];
}

const SECTION_NAMES = ['.text', '.data', '.rodata', '.bss'];

export function objInfo(t: SymTable, i: number): ObjInfo {
  const s = t.sections[i];
  return { path: t.objects[s.obj], section: SECTION_NAMES[s.kind], vram: s.vram, size: s.size };
}

async function loadUsMap(): Promise<SymTable> {
  const m = await import('../../gen/map.us.ts');
  const t: SymTable = { addrs: [], sizes: [], names: m.MAP_NAMES.split(' '), funcs: [], sections: [], objects: m.MAP_OBJECTS };
  let v = 0;
  for (let i = 0; i < m.MAP_SECTIONS.length; i += 4) {
    v += m.MAP_SECTIONS[i + 1];
    t.sections.push({ kind: m.MAP_SECTIONS[i], vram: v, size: m.MAP_SECTIONS[i + 2], obj: m.MAP_SECTIONS[i + 3] });
  }
  v = 0;
  for (let i = 0; i < m.MAP_SYMBOLS.length; i += 2) {
    v += m.MAP_SYMBOLS[i];
    t.addrs.push(v);
    t.sizes.push(m.MAP_SYMBOLS[i + 1]);
  }
  let k = 0;
  for (const a of t.addrs) {
    while (k + 1 < t.sections.length && t.sections[k].vram + t.sections[k].size <= a) k++;
    t.funcs.push(t.sections[k].kind === 0);
  }
  return t;
}

/**
 * Versions without a map: the names and addresses in the decomp's symbol_addrs.<v>.txt
 * (scripts/gen.ts -> src/gen/syms.other.ts). A symbol inside a code range is a function.
 */
async function addSymbolAddrs(t: SymTable, version: string, code: Space['code']) {
  const { OTHER_SYMS } = await import('../../gen/syms.other.ts');
  const e = OTHER_SYMS[version];
  if (!e) return;
  const names = e.names ? e.names.split(' ') : [];
  for (let i = 0; i < names.length; i++) {
    const a = e.addrs[i];
    t.addrs.push(a);
    t.sizes.push(0);
    t.names.push(names[i]);
    t.funcs.push(code.some((c) => a >= c.vram && a < c.vram + c.size));
  }
}

/** Index of the section containing `a`, or -1. */
export function sectionAt(t: SymTable, a: number): number {
  let lo = 0;
  let hi = t.sections.length - 1;
  while (lo <= hi) {
    const mid = (lo + hi) >> 1;
    const s = t.sections[mid];
    if (a < s.vram) hi = mid - 1;
    else if (a >= s.vram + s.size) lo = mid + 1;
    else return mid;
  }
  return -1;
}

/** boot_romEntry's .bss clear: `lui/addiu $t0` = start, `lui/ori $t1` (or `ori`) = size. */
export function entryBss(rom: Uint8Array): { start: number; size: number } {
  // src: src/init/Boot/EntryPoint/entrypoint.s:boot_romEntry
  const regs = new Array(32).fill(0);
  for (let o = 0x1000; o < 0x1010; o += 4) {
    const i = decode(u32(rom, o), 0x80000000 + o);
    if (i.op === 'lui') regs[i.rt] = ((i.word & 0xffff) << 16) >>> 0;
    else if (i.op === 'addiu') regs[i.rt] = (regs[i.rs] + i.simm) >>> 0;
    else if (i.op === 'ori') regs[i.rt] = (regs[i.rs] | (i.word & 0xffff)) >>> 0;
  }
  return { start: regs[8], size: regs[9] };
}

/** Offset just past the last `jr $ra` + delay slot, rounded up to `align` (end of a .text). */
function textEnd(b: Uint8Array, align: number): number {
  for (let o = b.length - 4; o >= 0; o -= 4) if (u32(b, o) === 0x03e00008) return Math.min(b.length, (o + 8 + align - 1) & -align);
  return b.length;
}

const cache = new WeakMap<Explorer, Promise<Space>>();

export function codeSpace(ex: Explorer): Promise<Space> {
  let p = cache.get(ex);
  if (!p) cache.set(ex, (p = buildSpace(ex)));
  return p;
}

async function buildSpace(ex: Explorer): Promise<Space> {
  const v = ex.version;
  const mapped = v.id === 'us';
  const table: SymTable = mapped ? await loadUsMap() : { addrs: [], sizes: [], names: [], funcs: [], sections: [], objects: [] };
  const segs: Segment[] = [];
  const plans = new Map<string, AssetPlan>();
  const code: Space['code'] = [];
  const fixed = (id: string) => v.fixed.find((r) => r.id === id);
  const plan = (id: string, bytes: Uint8Array, regions: Region[], romBase?: number) => {
    if (ex.asset(id)) plans.set(id, { id, bytes, regions, romBase });
  };
  const seg = (id: string, label: string, vram: number, size: number, alias?: number) => segs.push({ id, label, vram, size, alias });

  // IPL3 (Nintendo's boot code: no symbols).
  const boot = fixed('boot');
  if (boot) {
    plan('fixed/boot', ex.rom.subarray(boot.start, boot.end), [
      { kind: 'mips', start: 0, end: boot.end - boot.start, vram: IPL3_VRAM, label: 'IPL3 (runs from SP DMEM)', known: true },
    ], boot.start);
    seg('fixed/boot', 'IPL3', IPL3_VRAM, boot.end - boot.start);
  }

  // init code.
  const init = fixed('init');
  if (init) {
    const vram = v.initVram; // conker.<ver>.yaml init vram
    const len = init.end - init.start;
    plan('fixed/init', ex.rom.subarray(init.start, init.end), [
      { kind: 'mips', start: 0, end: len, vram, label: 'init .text', known: true, src: 'src/init/Boot/EntryPoint/entrypoint.s:boot_romEntry' },
    ], init.start);
    seg('fixed/init', 'init', vram, len);
    // boot_romEntry jumps to `boot_mapCodeSegment + 0x70000000`, the KSEG0 view, before the TLB is set up.
    seg('fixed/init', 'init (KSEG0 view)', 0x80001000, len, 0x80001000 - vram);
    code.push({ id: 'fixed/init', vram, size: len });
  }

  // init_data: the audio microcode (rspboot + aspMain text), the init .data/.rodata, aspMain's data. The
  // fixed regions split this block into four assets (core/versions.ts bootRegions): fixed/rspboot,
  // fixed/audio_ucode, fixed/init_data (the .data/.rodata between them) and fixed/audio_ucode_data. The
  // plan is built over the whole block, then each region goes to the asset that holds it.
  const rboot = fixed('rspboot');
  const adata = fixed('audio_ucode_data');
  const idata = fixed('init_data');
  let initBssEnd: number | undefined;
  if (idata) {
    const blockStart = rboot?.start ?? idata.start;
    const blockEnd = adata?.end ?? idata.end;
    const bytes = ex.rom.subarray(blockStart, blockEnd);
    const len = bytes.length;
    const vram = 0x80000000 + blockStart;
    const aspData = len - ASP_DATA_SIZE;
    const regions: Region[] = [];
    const src = 'src/init/Audio/AudioMgr/audiomgr.c:audio_handleFrame';
    regions.push({ kind: 'rsp', start: 0, end: RSPBOOT_SIZE, vram: 0x04001000, label: 'rspboot (ucode_boot of every task)', known: true, src: 'src/libultra/io/sptask.c:osSpTaskLoad' });
    const aspText = bytes.subarray(RSPBOOT_SIZE, UCODE_BLOCK_SIZE);
    const aspTable = findOverlayTable(bytes.subarray(aspData, aspData + SP_UCODE_DATA_SIZE), aspText.length);
    for (const p of placeText(aspText.length, aspTable)) {
      regions.push({
        kind: 'rsp', start: RSPBOOT_SIZE + p.offset, end: RSPBOOT_SIZE + p.offset + p.size, vram: p.imem,
        label: `audio microcode text +0x${p.offset.toString(16).toUpperCase()}${p.imem < 0 ? ' (IMEM address not known)' : ''}`, known: true, src,
      });
    }
    regions.push({ kind: 'data', start: UCODE_BLOCK_SIZE, end: aspData, vram: vram + UCODE_BLOCK_SIZE, label: 'init .data / .rodata', known: mapped });
    regions.push(...rspData(aspData, SP_UCODE_DATA_SIZE, aspTable, 'audio microcode data (gAudioUcodeData: the DMEM image, SP_UCODE_DATA_SIZE bytes)', true, src));
    // Shown as hex like the rest of gAudioUcodeData: its contents are not decoded.
    regions.push({ kind: 'hex', start: aspData + SP_UCODE_DATA_SIZE, end: len, vram: vram + aspData + SP_UCODE_DATA_SIZE, label: 'rest of gAudioUcodeData (not part of the DMA; meaning not known)', known: false });
    for (const r of regions) r.cpu = vram + r.start;
    // One plan per asset: the regions inside it, made relative to its start.
    const parts = rboot && adata
      ? (['rspboot', 'audio_ucode', 'init_data', 'audio_ucode_data'].map((id) => ({ id, r: fixed(id)! })))
      : [{ id: 'init_data', r: idata }];
    for (const { id, r } of parts) {
      const off = r.start - blockStart;
      const end = r.end - blockStart;
      const mine = regions
        .filter((q) => q.start < end && q.end > off)
        .map((q) => ({ ...q, start: Math.max(q.start, off) - off, end: Math.min(q.end, end) - off }));
      plan(`fixed/${id}`, bytes.subarray(off, end), mine, r.start);
      seg(`fixed/${id}`, id, 0x80000000 + r.start, end - off);
      // undefined_syms.us.txt: rspbootTextStart = D_800290D0 - 0x70000000 (the TLB view of init_data).
      seg(`fixed/${id}`, `${id} (TLB view)`, 0x10000000 + r.start, end - off, -0x70000000);
    }
    const bss = entryBss(ex.rom);
    if (bss.start === vram + len && bss.size > 0 && bss.size < 0x100000) {
      seg('', 'init .bss', bss.start, bss.size);
      initBssEnd = bss.start + bss.size;
    }
  }

  // RSP microcode parts: each text is placed in IMEM by the overlay table in its data (the other half).
  if (ex.ucode) {
    const uc = fixed('ucode')!;
    const blob = ex.rom.subarray(uc.start, uc.end);
    const half = (key: string | undefined, kind: 'text' | 'data') => ex.ucode!.parts.find((q) => q.ucode === key && q.kind === kind);
    for (const p of ex.ucode.parts) {
      const bytes = blob.subarray(p.range.start, p.range.end);
      const id = `fixed/ucode/${p.id}`;
      const src = p.entry !== undefined ? 'src/game/Cutscene/Sequence/sequence.c:cutscene_loadMicrocodes' : undefined;
      const known = p.ucode !== 'unref';
      if (p.kind === 'data') {
        const t = half(p.ucode, 'text');
        const table = t?.textLen !== undefined && known ? findOverlayTable(bytes, t.textLen) : undefined;
        plan(id, bytes, rspData(0, bytes.length, table, p.label, known, src), uc.start + p.range.start);
        continue;
      }
      const regions: Region[] = [];
      const tlen = p.textLen ?? bytes.length;
      const d = half(p.ucode, 'data');
      const table = d && known ? findOverlayTable(blob.subarray(d.range.start, d.range.end), tlen) : undefined;
      for (const q of placeText(tlen, table)) {
        regions.push({ kind: 'rsp', start: q.offset, end: q.offset + q.size, vram: q.imem, label: `text +0x${q.offset.toString(16).toUpperCase()}${q.imem < 0 ? ' (IMEM address not known)' : ''}`, known, src });
      }
      if (tlen < bytes.length) {
        // The next text starts 16-byte aligned (core/ucode.ts splitUnref): the gap is padding only if it is zero.
        const zero = bytes.subarray(tlen).every((b) => b === 0);
        regions.push({ kind: 'hex', start: tlen, end: bytes.length, vram: -1, label: zero ? 'zero padding (16-byte alignment)' : 'bytes before the next text (not zero: meaning not known)', known: false });
      }
      plan(id, bytes, tidy(regions, bytes), uc.start + p.range.start);
    }
  }

  // Game code block.
  const g = ex.game;
  let gameText = g.code.length;
  if (ex.asset('game/code')) {
    plan('game/code', g.code, [{ kind: 'mips', start: 0, end: g.code.length, vram: GAME_CODE_VRAM, label: 'game .text', known: true }]);
    seg('game/code', 'game code', GAME_CODE_VRAM, g.code.length);
    code.push({ id: 'game/code', vram: GAME_CODE_VRAM, size: g.code.length });
  } else if (ex.asset('game') && v.gameRaw) {
    // ECTS: code and data stored flat; .text ends after the last `jr $ra` (16-byte aligned).
    gameText = textEnd(g.code, 16);
    plan('game', g.code, [
      { kind: 'mips', start: 0, end: gameText, vram: GAME_CODE_VRAM, label: 'game .text (end found by the last jr $ra)', known: true },
      { kind: 'data', start: gameText, end: g.code.length, vram: -1, label: 'game .data / .rodata (VRAM not known)', known: false },
    ], v.gameRaw.start);
    seg('game', 'game code', GAME_CODE_VRAM, gameText);
    code.push({ id: 'game', vram: GAME_CODE_VRAM, size: gameText });
  }
  if (g.data && ex.asset('game/data')) {
    // versions.ts gives game_data_VRAM (conker.<ver>.yaml). Otherwise derive it from the boot .bss and
    // accept it only when a %hi/%lo pair in the game code builds the address of gUcodeRomTable there
    // (cutscene_loadMicrocodes reads it; an offset by even one word would miss).
    let dv = v.dataVram ?? g.dataVram;
    if (dv === undefined && initBssEnd !== undefined && ex.ucode) {
      const cand = (initBssEnd + 0xfe0 + 0x3e000) >>> 0;
      if (pairTargets(g.code, 0, gameText, GAME_CODE_VRAM).has(cand + ex.ucode.tableAt)) dv = cand;
    }
    plan('game/data', g.data, [{ kind: 'data', start: 0, end: g.data.length, vram: dv ?? -1, label: dv === undefined ? 'game .data / .rodata (VRAM not known)' : 'game .data / .rodata', known: mapped }]);
    if (dv !== undefined) {
      seg('game/data', 'game .data', dv, g.data.length);
      // Without a map the .bss size is not known: name references up to the end of 4 MB of RDRAM.
      const end = dv + g.data.length;
      if (!mapped && end < 0x80400000) seg('', 'after game .data (.bss / heap; extent not known)', end, 0x80400000 - end);
    }
  }

  // Debugger segment.
  const dbg = ex.asset('fixed/debugger');
  if (dbg) {
    const bytes = ex.stored(dbg);
    let te = textEnd(bytes, 8);
    if (mapped) {
      const s = table.sections.filter((x) => x.vram >= DEBUGGER_VRAM && x.vram < DEBUGGER_VRAM + bytes.length);
      const texts = s.filter((x) => x.kind === 0);
      if (texts.length) te = Math.max(...texts.map((x) => x.vram + x.size)) - DEBUGGER_VRAM;
      te = (te + 7) & ~7; // debugger_TEXT_END = ALIGN(., 0x8)
    }
    plan('fixed/debugger', bytes, [
      { kind: 'mips', start: 0, end: te, vram: DEBUGGER_VRAM, label: 'debugger .text', known: true },
      { kind: 'data', start: te, end: bytes.length, vram: DEBUGGER_VRAM + te, label: 'debugger .data / .rodata', known: mapped },
    ], dbg.rom.start);
    seg('fixed/debugger', 'debugger', DEBUGGER_VRAM, bytes.length);
    code.push({ id: 'fixed/debugger', vram: DEBUGGER_VRAM, size: te });
  }

  // .bss ranges from the map (no asset): symbols there still get names.
  if (mapped) {
    for (const s of table.sections) if (s.kind === 3 && !segs.some((x) => x.vram <= s.vram && s.vram < x.vram + x.size)) seg('', '.bss', s.vram, s.size);
  }
  segs.sort((a, b) => a.vram - b.vram);
  if (!mapped) await addSymbolAddrs(table, v.id, code);
  return { version: v.id, mapped, segs, plans, table, code };
}

/**
 * Regions of an RSP data part [start, start + size) (a DMEM image at DMEM 0): hex, with the overlay
 * table entries (general N64 microcode convention, n64/overlay.ts) shown as a named table.
 */
function rspData(start: number, size: number, table: OverlayTable | undefined, label: string, known: boolean, src?: string): Region[] {
  const out: Region[] = [];
  const pos = (table?.entries ?? []).map((e) => e.pos! + start).sort((a, b) => a - b);
  let at = start;
  let k = 0;
  while (k < pos.length) {
    let e = k;
    while (e + 1 < pos.length && pos[e + 1] === pos[e] + 8) e++;
    const t0 = pos[k];
    const t1 = pos[e] + 8;
    if (t0 > at) out.push({ kind: 'hex', start: at, end: t0, vram: DMEM + at - start, label, known, src });
    out.push({ kind: 'hex', table: 'overlay', start: t0, end: t1, vram: DMEM + t0 - start, label: `overlay table (${e - k + 1} entr${e > k ? 'ies' : 'y'}: text offset, size - 1, IMEM address)`, known: true, src });
    at = t1;
    k = e + 1;
  }
  if (at < start + size) out.push({ kind: 'hex', start: at, end: start + size, vram: DMEM + at - start, label, known, src });
  return out;
}

/** Unplaced RSP pieces that are only zeros are padding after the last overlay piece: show them as hex. */
function tidy(regions: Region[], bytes: Uint8Array): Region[] {
  return regions.map((r) =>
    r.kind === 'rsp' && r.vram < 0 && bytes.subarray(r.start, r.end).every((b) => b === 0)
      ? { kind: 'hex', start: r.start, end: r.end, vram: -1, label: 'zero padding after the last overlay piece', known: false }
      : r,
  );
}

/** The segment holding `a` (first match), or undefined. */
export function segmentAt(segs: Segment[], a: number): Segment | undefined {
  for (const s of segs) if (a >= s.vram && a < s.vram + s.size) return s;
  return undefined;
}
