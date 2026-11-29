// Code analysis over every code asset of a ROM (cached per Explorer), and the per-asset listing.
//   1. function starts: the linker map (US), else jal targets + region starts + `addiu $sp, -N` after a return
//   2. labels: branch targets, and data words that point inside a function (jump tables)
//   3. %hi/%lo pairs (pairs.ts): lui + addiu/load/store on the same register, also through IDO's
//      `addu $at, $at, $tN` index form (reset at function starts and after unconditional jumps), kept
//      when the address lands in a known segment
//   4. cross-references: calls, jumps, %hi/%lo pairs and data words, by target
// The listing is a flat row table (types.ts: R) the view renders lazily; every byte is on some row.

import { u32 } from '../../core/bytes.ts';
import type { Explorer } from '../../core/explorer.ts';
import { decode } from '../../n64/mips.ts';
import { decode as decodeRsp } from '../../n64/rsp.ts';
import { scanPairs } from './pairs.ts';
import { codeSpace, objInfo, sectionAt, segmentAt, type Space } from './space.ts';
import { R, upper, type CodeListing, type LocalSym, type ObjInfo, type Region } from './types.ts';

interface Global {
  space: Space;
  /** Sorted symbol table: map symbols (US) or symbol_addrs.<v>.txt names, plus names made up for the rest. */
  addrs: Uint32Array;
  sizes: Uint32Array;
  names: string[];
  funcs: Uint8Array;
  synthetic: Uint8Array;
  labels: Set<number>;
  pairs: Map<string, { at: number[]; addr: number[] }>;
  refs: { from: number[]; to: number[]; kind: number[] };
}

const cache = new WeakMap<Explorer, Promise<Global>>();

export function analyzeAll(ex: Explorer): Promise<Global> {
  let p = cache.get(ex);
  if (!p) cache.set(ex, (p = codeSpace(ex).then((s) => buildGlobal(s))));
  return p;
}

const hex8 = (n: number) => (n >>> 0).toString(16).toUpperCase().padStart(8, '0');

function buildGlobal(space: Space): Global {
  const { segs, plans, table } = space;
  const mips: { id: string; r: Region; b: Uint8Array }[] = [];
  const datas: { id: string; r: Region; b: Uint8Array }[] = [];
  for (const p of plans.values()) {
    for (const r of p.regions) {
      if (r.kind === 'mips' && r.vram >= 0) mips.push({ id: p.id, r, b: p.bytes });
      if (r.kind === 'data' && r.vram >= 0) datas.push({ id: p.id, r, b: p.bytes });
    }
  }
  const inCode = (a: number) => space.code.some((c) => a >= c.vram && a < c.vram + c.size);

  // 1 + 2: control flow.
  const funcs = new Set<number>();
  const labels = new Set<number>();
  // Map functions (US) and symbol_addrs.<v>.txt functions (other versions).
  for (let i = 0; i < table.addrs.length; i++) if (table.funcs[i]) funcs.add(table.addrs[i]);
  for (const { r, b } of mips) {
    if (!space.mapped) funcs.add(r.vram);
    let retAt = -1;
    for (let o = r.start; o + 4 <= r.end; o += 4) {
      const pc = r.vram + o - r.start;
      const w = u32(b, o);
      const op = w >>> 26;
      if (!space.mapped) {
        // A new function after a return: the first non-nop past the delay slot is `addiu $sp, $sp, -N`.
        if (w === 0x03e00008) retAt = o;
        else if (retAt >= 0 && o >= retAt + 8 && w !== 0) {
          if ((w & 0xffff8000) === 0x27bd8000) funcs.add(pc);
          retAt = -1;
        }
      }
      if (op === 3) {
        const t = ((pc + 4) & 0xf0000000) | ((w & 0x3ffffff) << 2);
        if (!space.mapped && inCode(t >>> 0)) funcs.add(t >>> 0);
      } else if (op === 2 || op === 1 || (op >= 4 && op <= 7) || (op >= 0x14 && op <= 0x17) || (op === 0x11 && ((w >>> 21) & 31) === 8)) {
        const i = decode(w, pc);
        if (i.target !== undefined && i.flow !== 'call') labels.add(i.target);
      }
    }
  }

  // 3: %hi/%lo pairs, calls and jumps.
  const pairs = new Map<string, { at: number[]; addr: number[] }>();
  const refs = { from: [] as number[], to: [] as number[], kind: [] as number[] };
  const ref = (from: number, to: number, kind: number) => {
    refs.from.push(from >>> 0);
    refs.to.push(to >>> 0);
    refs.kind.push(kind);
  };
  for (const { id, r, b } of mips) {
    const pp = pairs.get(id) ?? { at: [], addr: [] };
    pairs.set(id, pp);
    const done = new Set<number>();
    scanPairs(b, r.start, r.end, r.vram, {
      funcStart: (pc) => funcs.has(pc),
      insn: (i, pc) => {
        if (i.flow === 'call' && i.target !== undefined) ref(pc, i.target, 0);
        else if (i.flow === 'jump' && i.target !== undefined && funcs.has(i.target)) ref(pc, i.target, 1);
      },
      pair: (luiOff, o, addr, pc) => {
        // An end address (gPageSlots = init .bss end) counts too.
        if (!segmentAt(segs, addr) && !segmentAt(segs, addr - 1)) return;
        if (!done.has(luiOff)) {
          done.add(luiOff);
          pp.at.push(luiOff);
          pp.addr.push(addr);
        }
        pp.at.push(o);
        pp.addr.push(addr);
        ref(pc, addr, 2);
      },
    });
    // Pairs were pushed out of order (a lui before its lo): sort by offset.
    const ord = pp.at.map((_, k) => k).sort((x, y) => pp.at[x] - pp.at[y]);
    pairs.set(id, { at: ord.map((k) => pp.at[k]), addr: ord.map((k) => pp.addr[k]) });
  }

  // Data words that point at symbols or into code (jump tables become labels).
  const symStart = new Set<number>(table.addrs);
  for (const { r, b } of datas) {
    for (let o = (r.start + 3) & ~3; o + 4 <= r.end; o += 4) {
      const w = u32(b, o);
      if (w < 0x04000000 || !segmentAt(segs, w)) continue;
      const code = inCode(w) && (w & 3) === 0;
      if (!(code || symStart.has(w) || !space.mapped)) continue;
      ref(r.vram + o - r.start, w, 3);
      if (code && !funcs.has(w)) labels.add(w);
    }
  }

  // Symbol table: map symbols + made-up names for function starts and referenced data with none.
  const names = new Map<number, { name: string; func: boolean; synthetic: boolean }[]>();
  for (let i = 0; i < table.addrs.length; i++) {
    const l = names.get(table.addrs[i]) ?? [];
    l.push({ name: table.names[i], func: table.funcs[i], synthetic: false });
    names.set(table.addrs[i], l);
  }
  const covered = (a: number) => {
    // Inside a map symbol's extent?
    if (!space.mapped) return false;
    const k = upper(table.addrs, a) - 1;
    return k >= 0 && a < table.addrs[k] + Math.max(1, table.sizes[k]);
  };
  for (const f of funcs) if (!names.has(f)) names.set(f, [{ name: `func_${hex8(f)}`, func: true, synthetic: true }]);
  if (!space.mapped) {
    for (let k = 0; k < refs.to.length; k++) {
      const t = refs.to[k];
      if (refs.kind[k] >= 2 && !names.has(t) && !inCode(t)) names.set(t, [{ name: `D_${hex8(t)}`, func: false, synthetic: true }]);
    }
  } else {
    // US: name referenced addresses that sit in a section but before its first symbol (static data).
    for (let k = 0; k < refs.to.length; k++) {
      const t = refs.to[k];
      if (refs.kind[k] >= 2 && !names.has(t) && !covered(t) && sectionAt(table, t) >= 0) names.set(t, [{ name: `D_${hex8(t)}`, func: false, synthetic: true }]);
    }
  }
  const sorted = [...names.keys()].sort((a, b) => a - b);
  const flat: { a: number; n: string; f: boolean; s: boolean }[] = [];
  for (const a of sorted) for (const e of names.get(a)!) flat.push({ a, n: e.name, f: e.func, s: e.synthetic });
  const addrs = new Uint32Array(flat.length);
  const sizes = new Uint32Array(flat.length);
  const fn = new Uint8Array(flat.length);
  const syn = new Uint8Array(flat.length);
  const mapSize = new Map<number, number>();
  if (space.mapped) for (let i = 0; i < table.addrs.length; i++) mapSize.set(table.addrs[i], table.sizes[i]);
  for (let k = 0; k < flat.length; k++) {
    const e = flat[k];
    addrs[k] = e.a;
    fn[k] = e.f ? 1 : 0;
    syn[k] = e.s ? 1 : 0;
    let next = e.a;
    for (let j = k + 1; j < flat.length; j++) if (flat[j].a > e.a) { next = flat[j].a; break; }
    const seg = segmentAt(segs, e.a);
    const segEnd = seg ? seg.vram + seg.size : e.a;
    let size = next > e.a ? Math.min(next, segEnd) - e.a : segEnd - e.a;
    if (!e.s && mapSize.has(e.a)) size = mapSize.get(e.a)!;
    else if (space.mapped) {
      const si = sectionAt(table, e.a);
      if (si >= 0) size = Math.min(size, table.sections[si].vram + table.sections[si].size - e.a);
    }
    sizes[k] = Math.max(0, size);
  }
  return { space, addrs, sizes, names: flat.map((e) => e.n), funcs: fn, synthetic: syn, labels, pairs, refs };
}

/** The word at CPU address `a` in a code asset's bytes (primary segments only), or undefined. */
function wordAt(space: Space, a: number): number | undefined {
  for (const sg of space.segs) {
    if (!sg.id || sg.alias !== undefined || a < sg.vram || a + 4 > sg.vram + sg.size) continue;
    const p = space.plans.get(sg.id);
    if (p && a - sg.vram + 4 <= p.bytes.length) return u32(p.bytes, a - sg.vram);
  }
  return undefined;
}

/** Assets that a data symbol is, or indexes (shown as links in the code view). */
function symbolLinks(ex: Explorer, space: Space, name: string, vram: number): { id: string; rel: string }[] | undefined {
  const out: { id: string; rel: string }[] = [];
  const add = (id: string, rel: string) => id && ex.asset(id) && out.push({ id, rel });
  switch (name) {
    case 'gTextureRomSizes':
      // src: src/game/Level/LevelModels/levelmodels.c (const u16 gTextureRomSizes[NUM_TEXTURES]: the
      // stored size of each pool texture; the pool offset of texture i is the sum of the sizes before it)
      for (const t of ex.pool?.items ?? []) if (!t.empty) add(`tex/${t.index}`, `gTextureRomSizes[${t.index}]: its stored size`);
      break;
    case 'gParticleTexInfos':
      // src: src/game/Swarm/SwarmReset/swarmreset.c (ParticleTexInfo gParticleTexInfos[69]);
      // src/game/Sprite/LevelSpriteSetup/levelspritesetup.c: entry id describes rom_findPath(&size, 2, 0, id)
      for (let i = 0; i < 69; i++) add(ex.retailId([0x00, i]) ?? '', `gParticleTexInfos[${i}] describes this texture (path [0, ${i}])`);
      break;
    case 'gUcodeRomTable':
      // src: src/game/Cutscene/Sequence/sequence.c:cutscene_loadMicrocodes
      for (const p of ex.ucode?.parts ?? []) if (p.entry !== undefined) add(`fixed/ucode/${p.id}`, `gUcodeRomTable[${p.entry}] ${p.kind}`);
      break;
    case 'gRomFiles':
      // src: src/init/Boot/BootMain/bootmain.c (RomFile gRomFiles[2] = { {start, end}, ... });
      // src/game/Prop/PropMover/propmover.c reads gRomFiles[file]. Link the assets inside each range.
      for (let k = 0; k < 2; k++) {
        const start = wordAt(space, vram + k * 8);
        const end = wordAt(space, vram + k * 8 + 4);
        if (start === undefined || end === undefined || end <= start) continue;
        for (const a of ex.assets.values()) if (a.rom && a.rom.start >= start && a.rom.end <= end && a.rom.end > a.rom.start && !a.path) out.push({ id: a.id, rel: `inside gRomFiles[${k}] (ROM 0x${start.toString(16).toUpperCase()}-0x${end.toString(16).toUpperCase()})` });
      }
      break;
  }
  for (const id of assetNames(ex).get(name) ?? []) out.push({ id, rel: 'asset named by this symbol' });
  return out.length ? out : undefined;
}

const namesCache = new WeakMap<Explorer, Map<string, string[]>>();
/** Asset ids by Asset.name (built once per ROM). */
function assetNames(ex: Explorer): Map<string, string[]> {
  let m = namesCache.get(ex);
  if (!m) {
    m = new Map();
    for (const a of ex.assets.values()) if (a.name) (m.get(a.name) ?? m.set(a.name, []).get(a.name)!).push(a.id);
    namesCache.set(ex, m);
  }
  return m;
}

/** Builds the listing of one code asset. */
export async function buildListing(ex: Explorer, id: string): Promise<CodeListing> {
  const g = await analyzeAll(ex);
  const { space } = g;
  const plan = space.plans.get(id);
  if (!plan) throw new Error(`no code plan for ${id}`);
  const bytes = plan.bytes;
  const table = space.table;
  const rows: number[] = [];
  const row = (k: number, off: number, extra = 0) => rows.push(k, off, extra);
  const local: LocalSym[] = [];
  const objs: ObjInfo[] = [];
  const objOf = new Map<number, number>();
  const labelsHere: number[] = [];
  const stats = { rows: 0, insns: 0, rsp: 0, words: 0, symbols: 0, viewable: 0 };
  const cpuRanges: { lo: number; hi: number }[] = [];

  plan.regions.forEach((r, ri) => {
    row(R.REGION, r.start, ri);
    const cpu = r.cpu ?? r.vram;
    const hasCpu = cpu >= 0 && r.kind !== 'hex' && (r.kind !== 'rsp' || r.cpu !== undefined);
    if (hasCpu) cpuRanges.push({ lo: cpu, hi: cpu + r.end - r.start });
    // Boundaries inside this region: input sections (OBJ) and symbols (SYM), by offset.
    const bounds = new Map<number, { obj?: number; syms: number[] }>();
    if (hasCpu) {
      const lo = cpu;
      const hi = cpu + r.end - r.start;
      if (space.mapped) {
        let si = sectionAt(table, lo);
        if (si < 0) si = table.sections.findIndex((s) => s.vram >= lo);
        for (let k = Math.max(0, si); k >= 0 && k < table.sections.length && table.sections[k].vram < hi; k++) {
          const s = table.sections[k];
          if (s.kind === 3) continue;
          let oi = objOf.get(k);
          if (oi === undefined) objOf.set(k, (oi = objs.push(objInfo(table, k)) - 1));
          // A section that began in the previous region was announced there.
          if (s.vram < lo && ri > 0 && (plan.regions[ri - 1].cpu ?? plan.regions[ri - 1].vram) >= 0) continue;
          const off = Math.max(s.vram, lo) - lo + r.start;
          const b = bounds.get(off) ?? { syms: [] };
          b.obj = oi;
          bounds.set(off, b);
        }
      }
      for (let k = upper(g.addrs, lo - 1); k < g.addrs.length && g.addrs[k] < hi; k++) {
        const off = g.addrs[k] - lo + r.start;
        if (r.kind === 'mips' && off % 4) continue;
        const b = bounds.get(off) ?? { syms: [] };
        const si = sectionAt(table, g.addrs[k]);
        b.syms.push(
          local.push({
            name: g.names[k],
            vram: g.addrs[k],
            size: g.sizes[k],
            offset: off,
            kind: g.funcs[k] ? 'func' : 'data',
            obj: space.mapped && si >= 0 ? objOf.get(si) : undefined,
            links: g.funcs[k] ? undefined : symbolLinks(ex, space, g.names[k], g.addrs[k]),
            synthetic: g.synthetic[k] ? true : undefined,
          }) - 1,
        );
        bounds.set(off, b);
      }
    }
    const emitBounds = (off: number) => {
      const b = bounds.get(off);
      if (!b) return false;
      if (b.obj !== undefined) row(R.OBJ, off, b.obj);
      for (const s of b.syms) {
        row(R.BLANK, off);
        row(R.SYM, off, s);
      }
      return b.syms.length > 0;
    };
    const boundOffs = [...bounds.keys()].sort((a, b) => a - b);
    const nextBound = (off: number) => {
      const k = upper(boundOffs, off);
      return k < boundOffs.length ? boundOffs[k] : r.end;
    };

    if (r.kind === 'mips') {
      for (let o = r.start; o + 4 <= r.end; o += 4) {
        const isSym = emitBounds(o);
        const pc = (r.vram + o - r.start) >>> 0;
        if (!isSym && g.labels.has(pc)) {
          row(R.LABEL, o);
          labelsHere.push(pc);
        }
        row(R.INSN, o);
        stats.insns++;
      }
      if ((r.end - r.start) % 4) row(R.BYTES, r.end - ((r.end - r.start) % 4), (r.end - r.start) % 4);
    } else if (r.kind === 'rsp') {
      // Local labels: branch/jump targets inside this piece.
      const targets = new Set<number>();
      const base = r.vram >= 0 ? r.vram : 0x04001000;
      for (let o = r.start; o + 4 <= r.end; o += 4) {
        const i = decodeRsp(u32(bytes, o), base + o - r.start);
        if (i.target !== undefined && i.flow !== 'call') targets.add(i.target);
        if (i.target !== undefined && i.flow === 'call') targets.add(i.target);
      }
      for (let o = r.start; o + 4 <= r.end; o += 4) {
        const isSym = emitBounds(o);
        const pc = base + o - r.start;
        if (!isSym && r.vram >= 0 && targets.has(pc)) {
          row(R.LABEL, o);
          labelsHere.push(pc);
        }
        row(R.RSP, o, ri);
        stats.rsp++;
      }
      if ((r.end - r.start) % 4) row(R.BYTES, r.end - ((r.end - r.start) % 4), (r.end - r.start) % 4);
    } else if (r.kind === 'hex' && r.table === 'overlay') {
      for (let o = r.start; o < r.end; o += 8) row(R.OVL, o, Math.min(8, r.end - o));
    } else if (r.kind === 'hex') {
      let o = r.start;
      while (o < r.end) {
        emitBounds(o);
        let z = o;
        while (z < r.end && bytes[z] === 0) z++;
        const run = ((z - o) & ~15);
        if (run >= 32) {
          row(R.FILL, o, run);
          o += run;
          continue;
        }
        const n = Math.min(16, r.end - o);
        row(R.HEX, o, n);
        o += n;
      }
    } else {
      // data: per symbol piece, strings, zero fill and words.
      let o = r.start;
      while (o < r.end) {
        const isSym = emitBounds(o);
        const stop = nextBound(o);
        if (o % 4) {
          const n = Math.min(stop, (o + 3) & ~3) - o;
          row(R.BYTES, o, n);
          o += n;
          continue;
        }
        if (stop - o < 4) {
          row(R.BYTES, o, stop - o);
          o = stop;
          continue;
        }
        const s = stringAt(bytes, o, stop, isSym);
        if (s) {
          row(R.STR, o, s);
          o += s;
          continue;
        }
        let z = o;
        while (z < stop && bytes[z] === 0) z++;
        const run = (z - o) & ~3;
        if (run >= 16) {
          row(R.FILL, o, run);
          o += run;
          continue;
        }
        row(R.WORD, o);
        stats.words++;
        o += 4;
      }
    }
  });

  // Cross-references whose target is in this asset.
  const inAsset = (a: number) => cpuRanges.some((c) => a >= c.lo && a < c.hi);
  const xs: number[] = [];
  for (let k = 0; k < g.refs.to.length; k++) if (inAsset(g.refs.to[k])) xs.push(k);
  xs.sort((x, y) => g.refs.to[x] - g.refs.to[y] || g.refs.from[x] - g.refs.from[y]);
  const pp = g.pairs.get(id) ?? { at: [], addr: [] };

  const rowArr = new Uint32Array(rows);
  for (let k = 0; k < rowArr.length; k += 3) stats.viewable += rowExtent(rowArr[k], rowArr[k + 2]);
  stats.rows = rowArr.length / 3;
  stats.symbols = local.length;
  return {
    version: space.version,
    bytes: bytes.slice(),
    romBase: plan.romBase,
    regions: plan.regions,
    rows: rowArr,
    local,
    objs,
    sym: { addrs: g.addrs, sizes: g.sizes, names: g.names, funcs: g.funcs },
    segs: space.segs,
    pairs: { at: new Uint32Array(pp.at), addr: new Uint32Array(pp.addr) },
    labels: new Uint32Array([...new Set(labelsHere)].sort((a, b) => a - b)),
    xref: {
      to: new Uint32Array(xs.map((k) => g.refs.to[k])),
      from: new Uint32Array(xs.map((k) => g.refs.from[k])),
      kind: new Uint8Array(xs.map((k) => g.refs.kind[k])),
    },
    stats,
    mapped: space.mapped,
  };
}

/** Bytes a row stands for. */
export function rowExtent(kind: number, extra: number): number {
  switch (kind) {
    case R.INSN:
    case R.RSP:
    case R.WORD:
      return 4;
    case R.BYTES:
    case R.FILL:
    case R.HEX:
    case R.STR:
    case R.OVL:
      return extra;
    default:
      return 0;
  }
}

/**
 * A printable NUL-terminated string starting at `o` (4-aligned) and ending before `stop`, padded with
 * zeros to the next word: returns its length including the padding, or 0. Needs 4+ characters, or a
 * symbol starting here.
 */
function stringAt(b: Uint8Array, o: number, stop: number, isSym: boolean): number {
  let e = o;
  while (e < stop && ((b[e] >= 0x20 && b[e] < 0x7f) || b[e] === 0x0a || b[e] === 0x09)) e++;
  if (e >= stop || b[e] !== 0) return 0;
  const n = e - o;
  if (n < 4 && !(isSym && n >= 1)) return 0;
  let end = e + 1;
  while (end % 4 && end < stop && b[end] === 0) end++;
  if (end % 4 && end !== stop) return 0;
  return end - o;
}
