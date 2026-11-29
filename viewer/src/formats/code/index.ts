// Code assets: CPU code and data (init, init_data, game code, game .data, the debugger segment, IPL3)
// and the RSP microcode parts (fixed/ucode/*). The decoded value is a listing (types.ts) that the view
// renders lazily; analysis (function starts, %hi/%lo pairs, cross-references) runs once per ROM.
//
// Coverage: code assets keep the 'code' byte status in the coverage meter. `covered` lists the bytes
// shown as instructions (MIPS and placed RSP text), the RSP overlay tables, and the .data bytes inside
// the extent of a linker-map symbol (US only: a named symbol whose size the map gives). Bytes of a
// .data section before its first symbol, RSP data, and blobs with no known meaning are viewable (word
// or hex rows) but not covered.

import type { Asset } from '../../core/asset.ts';
import type { Range } from '../../core/bytes.ts';
import type { FormatModule } from '../../core/format.ts';
import { buildListing } from './analyze.ts';
import { Lister } from './render.ts';
import type { CodeListing } from './types.ts';

const CPU_IDS = new Set(['fixed/boot', 'fixed/init', 'fixed/init_data', 'game/code', 'game/data', 'fixed/debugger', 'game']);

export function covered(l: CodeListing): Range[] {
  const out: Range[] = [];
  // Map symbols (not made up, with an object file) clipped to the data regions.
  const syms = l.local.filter((s) => s.kind === 'data' && !s.synthetic && s.obj !== undefined && s.size > 0);
  for (const r of l.regions) {
    if (r.kind === 'data') {
      if (!r.known) continue;
      for (const s of syms) {
        const start = Math.max(r.start, s.offset);
        const end = Math.min(r.end, s.offset + s.size);
        if (end > start) out.push({ start, end });
      }
    } else if ((r.known && r.kind !== 'hex') || r.table) out.push({ start: r.start, end: r.end });
  }
  return merge(out);
}

/** Sorted, non-overlapping union of the ranges. */
function merge(rs: Range[]): Range[] {
  const s = [...rs].sort((a, b) => a.start - b.start);
  const out: Range[] = [];
  for (const r of s) {
    const last = out[out.length - 1];
    if (last && r.start <= last.end) last.end = Math.max(last.end, r.end);
    else out.push({ ...r });
  }
  return out;
}

const exportS = {
  id: 'asm',
  label: 'Disassembly .s',
  run(l: CodeListing, a: Asset) {
    const x = new Lister(l);
    const lines: string[] = [
      `/* ${a.label} (${a.id}) — Conker Explorer disassembly${l.mapped ? ', symbols from the decomp linker map' : ', no linker map for this version: symbol_addrs.<v>.txt names, others made up'} */`,
      '.set noat',
      '.set noreorder',
      '',
    ];
    for (let i = 0; i < x.rowCount; i++) lines.push(x.text(i));
    return [{ name: `${a.id.replace(/[^A-Za-z0-9._-]+/g, '_')}.s`, mime: 'text/plain', data: lines.join('\n') + '\n' }];
  },
};

export const code: FormatModule<CodeListing> = {
  id: 'code',
  label: 'MIPS code and data',
  category: 'code',
  match: (a) => CPU_IDS.has(a.id) && a.category === 'code',
  async decode(_b, a, ex) {
    const l = await buildListing(ex, a.id);
    return {
      value: l,
      covered: covered(l),
      warnings: l.stats.viewable !== l.bytes.length ? [`listing shows ${l.stats.viewable} of ${l.bytes.length} bytes`] : undefined,
    };
  },
  exporters: [exportS],
};

/** fixed/ucode/3.text <-> fixed/ucode/3.data (gUcodeRomTable entry 3), A.text <-> A.data, unref.text <-> unref.data. */
function otherHalf(id: string): string[] {
  const m = /^fixed\/ucode\/(\w+)\.(text|data)$/.exec(id);
  return m ? [`fixed/ucode/${m[1]}.${m[2] === 'text' ? 'data' : 'text'}`] : [];
}

export const ucode: FormatModule<CodeListing> = {
  id: 'ucode',
  label: 'RSP microcode',
  category: 'code',
  match: (a) => a.id.startsWith('fixed/ucode/'),
  async decode(_b, a, ex) {
    const l = await buildListing(ex, a.id);
    return {
      value: l,
      covered: covered(l),
      warnings: l.stats.viewable !== l.bytes.length ? [`listing shows ${l.stats.viewable} of ${l.bytes.length} bytes`] : undefined,
      links: otherHalf(a.id).filter((id) => ex.asset(id)).map((id) => ({ id, rel: 'the other half of this microcode' })),
    };
  },
  exporters: [exportS],
};
