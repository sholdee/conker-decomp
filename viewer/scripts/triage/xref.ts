// Cross-references the decomp's build: lists every relocation in the .o files of conker/build that names one of
// the given symbols, with the instruction at the site (lui / lw / sw / addiu ...: a load, a store or an address;
// "reloc4" is a jal, "reloc2 in .data" a pointer in data). It answers "who writes X" and "who calls Y" for code that
// the C does not show by name (hasm, nonmatching asm). An access through a neighbouring symbol plus an offset, or
// to a file-static variable through its section, is not found: check the map and the C for those.
// It reads the decomp's own objects, not the ROM. Build them first (make in the repository root).
// Usage (in viewer/): node scripts/triage/xref.ts ../conker/build SYMBOL [SYMBOL ...]
import { readFileSync, readdirSync, statSync } from 'node:fs';
import { join } from 'node:path';

const [dir, ...syms] = process.argv.slice(2);
const want = new Set(syms);
function walk(d: string, out: string[]) {
  for (const n of readdirSync(d)) {
    const p = join(d, n);
    const s = statSync(p);
    if (s.isDirectory()) walk(p, out);
    else if (n.endsWith('.o')) out.push(p);
  }
}
const files: string[] = [];
walk(dir, files);
const OPS: Record<number, string> = { 0x20: 'lb', 0x24: 'lbu', 0x21: 'lh', 0x25: 'lhu', 0x23: 'lw', 0x28: 'sb', 0x29: 'sh', 0x2b: 'sw', 0x09: 'addiu', 0x31: 'lwc1', 0x39: 'swc1', 0x0f: 'lui', 0x35: 'ldc1', 0x3d: 'sdc1' };
for (const f of files) {
  const b = readFileSync(f);
  if (b.readUInt32BE(0) !== 0x7f454c46) continue;
  const shoff = b.readUInt32BE(0x20), shentsize = b.readUInt16BE(0x2e), shnum = b.readUInt16BE(0x30), shstrndx = b.readUInt16BE(0x32);
  const sh = (i: number) => { const o = shoff + i * shentsize; return { name: b.readUInt32BE(o), type: b.readUInt32BE(o + 4), off: b.readUInt32BE(o + 16), size: b.readUInt32BE(o + 20), link: b.readUInt32BE(o + 24), info: b.readUInt32BE(o + 28), entsize: b.readUInt32BE(o + 36) }; };
  const secs = Array.from({ length: shnum }, (_, i) => sh(i));
  const shstr = secs[shstrndx];
  const str = (base: number, o: number) => { let e = base + o; while (b[e]) e++; return b.toString('latin1', base + o, e); };
  const secName = (s: { name: number }) => str(shstr.off, s.name);
  const symtab = secs.find((s) => s.type === 2);
  if (!symtab) continue;
  const strtab = secs[symtab.link];
  const symName = (i: number) => str(strtab.off, b.readUInt32BE(symtab.off + i * 16));
  for (const s of secs) {
    if (s.type !== 9) continue; // SHT_REL
    const target = secs[s.info];
    const tname = secName(target);
    for (let o = s.off; o < s.off + s.size; o += 8) {
      const r_off = b.readUInt32BE(o), r_info = b.readUInt32BE(o + 4);
      const sym = r_info >>> 8, type = r_info & 0xff;
      const n = symName(sym);
      if (!want.has(n)) continue;
      let kind = '';
      if (tname === '.text' && (type === 6 || type === 7 || type === 5)) {
        const ins = b.readUInt32BE(target.off + r_off);
        kind = OPS[ins >>> 26] ?? `op${(ins >>> 26).toString(16)}`;
      } else kind = `reloc${type} in ${tname}`;
      console.log(`${n}\t${f.slice(dir.length + 1)}\t+0x${r_off.toString(16)}\t${kind}`);
    }
  }
}
