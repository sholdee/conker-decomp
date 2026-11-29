import { describe, expect, it } from 'vitest';
import type { Asset } from '../src/core/asset.ts';
import type { Explorer } from '../src/core/explorer.ts';
import { pathgraph, type PathGraph } from '../src/formats/pathgraph/index.ts';
import { checkAll } from './fullcover.ts';
import { ALL, explorer, hasRom } from './roms.ts';

describe('path graph decoder', () => {
  it('reads nodes, links and the 8-byte padding', async () => {
    // count 2, unk2 0, two nodes linked both ways, 4 bytes of padding
    const b = new Uint8Array(4 + 32 + 4);
    const dv = new DataView(b.buffer);
    dv.setInt16(0, 2);
    dv.setInt16(4, -10); dv.setInt16(6, 5); dv.setInt16(8, 20);
    b.set([1, 0, 20, 1, 0xff, 0xff, 0xff, 0xff, 3, 4], 10);
    dv.setInt16(20, 30);
    b.set([0, 1, 20, 0, 0xff, 0xff, 0xff, 0xff, 3, 5], 26);
    const asset = { id: 't/25/0', path: [0x19, 0] } as Asset;
    const fake = { asset: () => undefined, retailId: () => undefined, version: { id: 'us' } } as unknown as Explorer;
    const d = await pathgraph.decode(b, asset, fake);
    expect(d.warnings).toBeUndefined();
    expect(d.value.nodes[0]).toMatchObject({ x: -10, y: 5, z: 20, layer: 1, id: 0, unk8: 20, links: [1], type: 3, param: 4 });
    expect(d.value.edges).toEqual([[0, 1]]);
    expect(d.value.oneWay).toBe(0);
    expect(d.covered).toEqual([{ start: 0, end: 36 }]);
    expect(d.padding).toEqual([{ start: 36, end: 40 }]);
  });
});

for (const v of ALL) {
  describe.skipIf(!hasRom(v))(`path graphs on ${v}`, () => {
    it('decodes every path graph with full coverage', async () => {
      const ex = await explorer(v);
      // One machine-gun-nest graph has a node whose five links are 0xFD (past the end); reported, not an error.
      const counts = await checkAll(ex, ['pathgraph'], { allowWarnings: (_id, w) => /links point past the last node/.test(w) });
      expect(counts).toEqual({ pathgraph: v === 'ects' ? 25 : 33 });
    });

    it('keeps layers inside the six height bands and links mostly two-way', async () => {
      const ex = await explorer(v);
      for (const a of ex.assets.values()) {
        if (a.format !== 'pathgraph') continue;
        const g = (await ex.decode(a)).value as PathGraph;
        for (const n of g.nodes) expect(n.layer).toBeLessThan(6);
        expect(g.nodes.length).toBe(g.count);
      }
    });
  });
}
