// Turns listing rows into text: used by the view (one visible row at a time) and by the .s exporter.
// Pure: no DOM.

import { u32 } from '../../core/bytes.ts';
import { decode, formatOps, hex32, type Tok as MipsTok } from '../../n64/mips.ts';
import { decode as decodeRsp, formatRspOps } from '../../n64/rsp.ts';
import { R, upper, type CodeListing, type Region } from './types.ts';

export interface Tok {
  s: string;
  /** Address the token names (click: go there). */
  ref?: number;
  /** Colour class. */
  c?: 'mn' | 'sym' | 'lbl' | 'cmt' | 'dir' | 'str' | 'bad' | 'hdr';
}

export interface Line {
  kind: number;
  /** Address column (VRAM / IMEM / DMEM / offset). */
  addr: string;
  /** ROM offset column, when the asset is stored raw. */
  rom?: string;
  /** Raw bytes column. */
  raw?: string;
  text: Tok[];
  comment?: Tok[];
  indent: number;
}

export const hex8 = (n: number) => hex32(n);
const hx = (n: number) => '0x' + (n >>> 0).toString(16).toUpperCase();

export class Lister {
  readonly l: CodeListing;
  private labelSet: Set<number>;
  private regionStarts: number[];
  constructor(l: CodeListing) {
    this.l = l;
    this.labelSet = new Set(l.labels);
    this.regionStarts = l.regions.map((r) => r.start);
  }

  get rowCount(): number {
    return this.l.rows.length / 3;
  }
  kind(i: number) {
    return this.l.rows[i * 3];
  }
  offset(i: number) {
    return this.l.rows[i * 3 + 1];
  }
  extra(i: number) {
    return this.l.rows[i * 3 + 2];
  }

  regionAt(off: number): Region {
    const k = Math.max(0, upper(this.regionStarts, off) - 1);
    return this.l.regions[k];
  }

  /** Display address of a byte offset (-1 when not known). */
  addrOf(off: number): number {
    const r = this.regionAt(off);
    return r.vram < 0 ? -1 : (r.vram + off - r.start) >>> 0;
  }
  /** CPU address of a byte offset (for symbols), or -1. */
  cpuOf(off: number): number {
    const r = this.regionAt(off);
    const c = r.cpu ?? (r.kind === 'rsp' || r.kind === 'hex' ? -1 : r.vram);
    return c < 0 ? -1 : (c + off - r.start) >>> 0;
  }

  /** Symbol index whose extent holds `a`, or -1. */
  symAt(a: number): number {
    const s = this.l.sym;
    let k = upper(s.addrs, a) - 1;
    if (k < 0) return -1;
    while (k > 0 && s.addrs[k - 1] === s.addrs[k]) k--; // the first of several names at one address
    return a < s.addrs[k] + Math.max(1, s.sizes[k]) ? k : -1;
  }

  /** `sym` or `sym + 0x10` for an address, or undefined. Aliased views name the primary symbol. */
  nameOf(a: number): string | undefined {
    a >>>= 0;
    const k = this.symAt(a);
    if (k < 0) {
      const al = this.aliasOf(a);
      if (!al) return undefined;
      const n = this.nameOf(a - al);
      return n && `${n} ${al < 0 ? '-' : '+'} ${hx(Math.abs(al))}`;
    }
    const d = a - this.l.sym.addrs[k];
    return d ? `${this.l.sym.names[k]} + ${hx(d)}` : this.l.sym.names[k];
  }

  /** The alias distance when `a` is in a second view of a segment (KSEG0 / TLB), else 0. */
  aliasOf(a: number): number {
    for (const s of this.l.segs) if (s.alias && a >= s.vram && a < s.vram + s.size) return s.alias;
    return 0;
  }

  /** Name for a branch/jump/call target. */
  targetName(a: number): string | undefined {
    if (this.labelSet.has(a)) return `.L${hex8(a)}`;
    const k = this.symAt(a);
    if (k >= 0 && this.l.sym.addrs[k] === a) return this.l.sym.names[k];
    return undefined;
  }

  pairAt(off: number): number | undefined {
    const p = this.l.pairs;
    const k = upper(p.at, off) - 1;
    return k >= 0 && p.at[k] === off ? p.addr[k] : undefined;
  }

  /** Row index of the first row at or after `off` that shows bytes (or the sym header there). */
  rowOfOffset(off: number): number {
    const rows = this.l.rows;
    let lo = 0;
    let hi = this.rowCount;
    while (lo < hi) {
      const m = (lo + hi) >> 1;
      if (rows[m * 3 + 1] < off) lo = m + 1;
      else hi = m;
    }
    // Step back to a row that covers `off` when it sits inside a multi-byte row.
    if (lo > 0 && (lo >= this.rowCount || rows[lo * 3 + 1] > off)) lo--;
    return lo;
  }

  /** Byte offset of a VRAM in this asset (CPU or RSP address), or -1. */
  offsetOfAddr(a: number): number {
    for (const r of this.l.regions) {
      const c = r.cpu ?? (r.kind === 'rsp' || r.kind === 'hex' ? -1 : r.vram);
      if (c >= 0 && a >= c && a < c + r.end - r.start) return r.start + a - c;
      if (r.vram >= 0 && a >= r.vram && a < r.vram + r.end - r.start) return r.start + a - r.vram;
    }
    return -1;
  }

  /** Cross-references to [a, a + size). */
  xrefsTo(a: number, size: number): { from: number; kind: number; to: number }[] {
    const x = this.l.xref;
    const out = [];
    for (let k = upper(x.to, a - 1); k < x.to.length && x.to[k] < a + Math.max(1, size); k++) out.push({ from: x.from[k], kind: x.kind[k], to: x.to[k] });
    return out;
  }

  private addrCol(off: number): string {
    const a = this.addrOf(off);
    if (a >= 0) return hex8(a);
    return '+' + (off - this.regionAt(off).start).toString(16).toUpperCase().padStart(7, '0');
  }

  line(i: number): Line {
    const k = this.kind(i);
    const off = this.offset(i);
    const ex = this.extra(i);
    const l = this.l;
    const rom = l.romBase !== undefined ? (l.romBase + off).toString(16).toUpperCase().padStart(6, '0') : undefined;
    const base: Line = { kind: k, addr: '', text: [], indent: 4 };
    switch (k) {
      case R.REGION: {
        const r = l.regions[ex];
        const where = r.vram >= 0 ? ` @ ${hex8(r.vram)}` : '';
        return { ...base, indent: 0, text: [{ s: `# ${r.label}${where} · ${hx(r.end - r.start)} bytes${r.note ? ` · ${r.note}` : ''}`, c: 'hdr' }] };
      }
      case R.OBJ: {
        const o = l.objs[ex];
        return { ...base, indent: 0, text: [{ s: `# ${o.path} (${o.section}, ${hx(o.size)} bytes)`, c: 'cmt' }] };
      }
      case R.SYM: {
        const s = l.local[ex];
        const refs = this.xrefsTo(s.vram, s.kind === 'func' ? 1 : s.size).length;
        return {
          ...base,
          indent: 0,
          addr: this.addrCol(off),
          text: [{ s: s.kind === 'func' ? 'glabel ' : 'dlabel ', c: 'dir' }, { s: s.name, c: 'sym', ref: s.vram }],
          comment: [{ s: `# ${hx(s.size)} bytes${refs ? ` · ${refs} ref${refs > 1 ? 's' : ''}` : ''}${s.links ? ` · ${s.links.length} linked asset${s.links.length > 1 ? 's' : ''}` : ''}`, c: 'cmt' }],
        };
      }
      case R.LABEL: {
        const a = this.addrOf(off);
        return { ...base, indent: 2, addr: this.addrCol(off), text: [{ s: `.L${hex8(a)}:`, c: 'lbl' }] };
      }
      case R.BLANK:
        return { ...base, indent: 0 };
      case R.INSN:
      case R.RSP: {
        const w = u32(l.bytes, off);
        const a = this.addrOf(off);
        const pc = a >= 0 ? a : 0x04001000;
        const insn = k === R.INSN ? decode(w, pc) : decodeRsp(w, pc);
        const pair = k === R.INSN ? this.pairAt(off) : undefined;
        const ctx = { target: (t: number) => this.targetName(t), pairAddr: pair, sym: (t: number) => this.nameOf(t) };
        const ops: MipsTok[] = k === R.INSN ? formatOps(insn, ctx) : formatRspOps(insn, ctx);
        const text: Tok[] = [{ s: insn.op.padEnd(10), c: insn.op === 'invalid' ? 'bad' : 'mn' }];
        for (const t of ops) text.push({ s: t.s, ref: t.ref, c: t.ref !== undefined ? (t.s.startsWith('.L') ? 'lbl' : 'sym') : undefined });
        let comment: Tok[] | undefined;
        if (insn.op === 'invalid') comment = [{ s: `# .word 0x${hex8(w)}`, c: 'cmt' }];
        else if (pair !== undefined && !this.nameOf(pair)) comment = [{ s: `# ${hex8(pair)}`, c: 'cmt' }];
        // Delay slots get one more space of indent, as in the decomp's .s files.
        const r = this.regionAt(off);
        let slot = false;
        if (off - 4 >= r.start) {
          const p = u32(l.bytes, off - 4);
          const prev = k === R.INSN ? decode(p, pc - 4) : decodeRsp(p, pc - 4);
          slot = prev.flow !== 'none';
        }
        return { ...base, indent: slot ? 5 : 4, addr: this.addrCol(off), rom, raw: hex8(w), text, comment };
      }
      case R.WORD: {
        const w = u32(l.bytes, off);
        const name = w >= 0x04000000 ? this.targetName(w) ?? (this.isPointer(w) ? this.nameOf(w) : undefined) : undefined;
        const text: Tok[] = [{ s: '.word'.padEnd(10), c: 'dir' }, name ? { s: name, ref: w, c: 'sym' } : { s: hx(w) }];
        const comment = name ? undefined : wordComment(w);
        return { ...base, addr: this.addrCol(off), rom, raw: hex8(w), text, comment: comment ? [{ s: comment, c: 'cmt' }] : undefined };
      }
      case R.BYTES: {
        const b = [...l.bytes.subarray(off, off + ex)];
        return { ...base, addr: this.addrCol(off), rom, raw: b.map((x) => x.toString(16).padStart(2, '0').toUpperCase()).join(''), text: [{ s: '.byte'.padEnd(10), c: 'dir' }, { s: b.map((x) => hx(x)).join(', ') }] };
      }
      case R.FILL:
        return { ...base, addr: this.addrCol(off), rom, text: [{ s: '.space'.padEnd(10), c: 'dir' }, { s: hx(ex) }], comment: [{ s: '# zero fill', c: 'cmt' }] };
      case R.STR: {
        const b = l.bytes.subarray(off, off + ex);
        let e = 0;
        while (e < b.length && b[e]) e++;
        const s = JSON.stringify(String.fromCharCode(...b.subarray(0, e)));
        const pad = ex - e - 1;
        return { ...base, addr: this.addrCol(off), rom, text: [{ s: '.asciz'.padEnd(10), c: 'dir' }, { s, c: 'str' }], comment: pad ? [{ s: `# + ${pad} pad`, c: 'cmt' }] : undefined };
      }
      case R.OVL: {
        // {u32 textOffset; u16 sizeMinus1; u16 imem} (n64/overlay.ts)
        const off0 = u32(l.bytes, off);
        const w1 = u32(l.bytes, off + 4);
        const size = (w1 >>> 16) + 1;
        return {
          ...base, addr: this.addrCol(off), rom, raw: hex8(off0),
          text: [{ s: '.word'.padEnd(10), c: 'dir' }, { s: `${hx(off0)}, ${hx(w1)}` }],
          comment: [{ s: `# text +${hx(off0)} (${hx(size)} bytes) -> IMEM ${hex8(0x04000000 | (w1 & 0xffff))}`, c: 'cmt' }],
        };
      }
      case R.HEX: {
        const b = l.bytes.subarray(off, off + ex);
        const words: string[] = [];
        for (let j = 0; j < b.length; j += 4) words.push([...b.subarray(j, j + 4)].map((x) => x.toString(16).padStart(2, '0').toUpperCase()).join(''));
        const asc = [...b].map((x) => (x >= 0x20 && x < 0x7f ? String.fromCharCode(x) : '·')).join('');
        return { ...base, addr: this.addrCol(off), rom, text: [{ s: '.word'.padEnd(10), c: 'dir' }, { s: words.map((w) => '0x' + w).join(', ') }], comment: [{ s: `# ${asc}`, c: 'cmt' }] };
      }
    }
    return base;
  }

  private isPointer(w: number): boolean {
    return this.l.segs.some((s) => w >= s.vram && w < s.vram + s.size);
  }

  /** Plain text of a row, in the style of the decomp's .s files. */
  text(i: number): string {
    const ln = this.line(i);
    const body = ln.text.map((t) => t.s).join('').trimEnd();
    const cmt = ln.comment ? ln.comment.map((t) => t.s).join('') : '';
    if (ln.kind === R.INSN || ln.kind === R.RSP || ln.kind === R.WORD || ln.kind === R.BYTES || ln.kind === R.HEX || ln.kind === R.STR || ln.kind === R.FILL || ln.kind === R.OVL) {
      const tag = `/* ${ln.rom ? ln.rom + ' ' : ''}${ln.addr}${ln.raw ? ' ' + ln.raw : ''} */`;
      return `    ${tag}  ${body}${cmt ? '  ' + cmt.replace(/^# /, '/* ') + ' */' : ''}`;
    }
    if (ln.kind === R.SYM) return `${body}${cmt ? '  ' + cmt.replace(/^# /, '/* ') + ' */' : ''}`;
    if (ln.kind === R.LABEL) return `  ${body}`;
    if (ln.kind === R.BLANK) return '';
    return body.replace(/^# (.*)$/, '/* $1 */');
  }
}

/** A comment for a data word: float value when it looks like one, ASCII when printable. */
export function wordComment(w: number): string | undefined {
  if (w === 0) return undefined;
  const bytes = [w >>> 24, (w >>> 16) & 255, (w >>> 8) & 255, w & 255];
  if (bytes.every((b) => b >= 0x20 && b < 0x7f)) return `# "${String.fromCharCode(...bytes)}"`;
  const e = (w >>> 23) & 0xff;
  if (e >= 0x60 && e <= 0x9f) {
    const f = new DataView(new Uint32Array([w]).buffer).getFloat32(0, true);
    if (Number.isFinite(f)) return `# ${Number(f.toPrecision(7))}f`;
  }
  return undefined;
}
