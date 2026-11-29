import { describe, expect, it } from 'vitest';
import { detectByteOrder, toBigEndian } from '../src/core/rom.ts';
import { allNodes, BANK_DEPTH, looksLikeTable, walkTables } from '../src/core/romtable.ts';
import { Explorer } from '../src/core/explorer.ts';
import type { Asset } from '../src/core/asset.ts';
import type { FormatModule } from '../src/core/format.ts';
import { FORMATS } from '../src/formats/index.ts';
import { ALL, explorer, hasRom, rom } from './roms.ts';

describe('byte order', () => {
  it('normalizes v64 and n64', () => {
    const z = new Uint8Array([0x80, 0x37, 0x12, 0x40, 1, 2, 3, 4]);
    const v = new Uint8Array([0x37, 0x80, 0x40, 0x12, 2, 1, 4, 3]);
    const n = new Uint8Array([0x40, 0x12, 0x37, 0x80, 4, 3, 2, 1]);
    expect(detectByteOrder(v)).toBe('v64');
    expect(detectByteOrder(n)).toBe('n64');
    expect(toBigEndian(v, 'v64')).toEqual(z);
    expect(toBigEndian(n, 'n64')).toEqual(z);
  });
});

for (const v of ALL) {
  describe.skipIf(!hasRom(v))(`ROM ${v}`, () => {
    it('is identified by SHA-1', async () => {
      expect((await rom(v)).version.id).toBe(v);
    });

    it('indexes without issues', async () => {
      const ex = await explorer(v);
      expect(ex.issues).toEqual([]);
      expect(ex.assets.size).toBeGreaterThan(1000);
    });

    it('has no overlapping assets', async () => {
      const ex = await explorer(v);
      // Derived assets (FormatModule.derive) lie inside their parent by design.
      const rs = [...ex.assets.values()].filter((a) => !a.parent).map((a) => a.rom).filter((r) => r.end > r.start).sort((a, b) => a.start - b.start);
      for (let i = 1; i < rs.length; i++) expect(rs[i].start, `overlap at ${rs[i].start.toString(16)}`).toBeGreaterThanOrEqual(rs[i - 1].end);
    });

    it('decompresses every compressed asset', async () => {
      const ex = await explorer(v);
      let n = 0;
      for (const a of ex.assets.values()) if (a.compressed) { ex.unpacked(a); n++; }
      expect(n).toBeGreaterThan(1000);
    });

    if (v === 'us' || v === 'eu') {
      it('pinned bank depths agree with the structural walk', async () => {
        const r = await rom(v);
        const pinned = walkTables(r.bytes, r.version.rootTable, { depth: BANK_DEPTH });
        const guessed = walkTables(r.bytes, r.version.rootTable);
        const shape = (t: ReturnType<typeof walkTables>) => [...allNodes(t)].map((n) => `${n.path.join('/')}:${n.isTable ? 'T' : 'L'}`);
        expect(shape(guessed)).toEqual(shape(pinned));
        void looksLikeTable;
      });
    }
  });
}

describe.skipIf(!hasRom('us'))('derived assets (FormatModule.derive) rules', () => {
  it('records issues for a compressed parent and a duplicate id instead of throwing', async () => {
    const r = await rom('us');
    const base = await explorer('us');
    const plain = [...base.assets.values()].find((a) => a.id.startsWith('fixed/') && a.rom.end - a.rom.start >= 16)!;
    const packed = [...base.assets.values()].find((a) => a.compressed)!;
    const kid = (id: string, p: Asset): Asset => ({ id, label: id, category: p.category, format: 'raw', rom: { start: p.rom.start, end: p.rom.start + 8 }, compressed: false });
    const probe: FormatModule = {
      id: 'probe',
      label: 'probe',
      match: (a) => a.id === plain.id || a.id === packed.id,
      decode: () => ({ value: null, covered: [] }),
      derive: (a) => (a.id === plain.id ? [kid('probe/1', a), kid('probe/1', a), kid(plain.id, a)] : [kid('probe/z', a)]),
    };
    const ex = new Explorer(r, [probe, ...FORMATS]);
    expect(ex.children(plain.id)).toEqual(['probe/1']);
    expect(ex.children(packed.id)).toEqual([]);
    expect(ex.asset('probe/z')).toBeUndefined();
    expect([...ex.issues].sort()).toEqual([
      `${plain.id}: derived asset probe/1: duplicate asset id`,
      `${plain.id}: derived asset ${plain.id}: duplicate asset id`,
      `${packed.id}: derive skipped: the parent is compressed`,
    ].sort());
  });
});
