// Runs the display-list interpreter over every display list of every model in retail banks 01, 03, 04
// and 09 (and decodes bank 11) on every local ROM (the prototypes number the banks differently: asset.bank).
// Snapshots hold SHA-1 hashes of interpreter output only.

import { createHash } from 'node:crypto';
import { describe, expect, it } from 'vitest';
import type { Decoded } from '../src/core/asset.ts';
import { mergeRanges, rangeBytes, type Range } from '../src/core/bytes.ts';
import { readSections, type DecodedModel } from '../src/formats/model/common.ts';
import { RENDER_MODE_TABLES } from '../src/gen/rendermodes.ts';
import { buildShader } from '../src/n64/combiner.ts';
import type { DlResult } from '../src/n64/dl.ts';
import { ALL, explorer, hasRom } from './roms.ts';

const MODEL_FORMATS = new Set(['model', 'modelasset', 'levelmodels', 'attachmodel', 'swarmmodel']);
const BANKS = new Set([0x01, 0x03, 0x04, 0x09, 0x11]);

function meshHash(m: DlResult): string {
  const h = createHash('sha1');
  for (const a of [m.positions, m.normals, m.colors, m.uvs, m.matrixIds]) h.update(new Uint8Array(a.buffer, a.byteOffset, a.byteLength));
  for (const g of m.groups) {
    h.update(`${g.part}:${g.material}:`);
    h.update(new Uint8Array(g.indices.buffer, g.indices.byteOffset, g.indices.byteLength));
  }
  h.update(JSON.stringify(m.materials));
  h.update(JSON.stringify(m.images));
  return h.digest('hex');
}

interface Summary {
  assets: number;
  errors: string[];
  unknownOps: Record<string, number>;
  dropped: number;
  badIndex: string[];
  nan: string[];
  shader: string[];
  uncovered: Record<string, number>;
  byFormat: Record<string, number>;
  triangles: number;
  normalsOutside: string[];
}

const inside = (ranges: Range[], start: number, end: number) => ranges.every((r) => r.start >= start && r.end <= end);

async function sweep(v: (typeof ALL)[number]): Promise<Summary> {
  const ex = await explorer(v);
  const s: Summary = { assets: 0, errors: [], unknownOps: {}, dropped: 0, badIndex: [], nan: [], shader: [], uncovered: {}, byFormat: {}, triangles: 0, normalsOutside: [] };
  for (const a of ex.assets.values()) {
    if (!a.path || typeof a.bank !== 'number' || !BANKS.has(a.bank)) continue;
    s.assets++;
    s.byFormat[a.format] = (s.byFormat[a.format] ?? 0) + 1;
    let d: Decoded;
    let bytes: Uint8Array;
    try {
      bytes = ex.unpacked(a);
      // Straight through the format module: Explorer.decode() would keep every mesh in its cache.
      d = await ex.format(a.format)!.decode(bytes, a, ex);
    } catch (e) {
      s.errors.push(`${a.id}: ${(e as Error).message}`);
      continue;
    }
    const rest = bytes.length - rangeBytes([...d.covered, ...(d.padding ?? [])]);
    if (rest && a.format !== 'raw') s.uncovered[a.id] = rest;
    if (!MODEL_FORMATS.has(a.format)) continue;
    const m = (d.value as DecodedModel).mesh;
    s.triangles += m.stats.triangles;
    s.dropped += m.stats.dropped;
    for (const [k, n] of Object.entries(m.stats.unknownOps)) s.unknownOps[k] = (s.unknownOps[k] ?? 0) + n;
    for (const g of m.groups) {
      if (g.indices.length % 3) s.badIndex.push(a.id);
      for (let i = 0; i < g.indices.length; i++)
        if (g.indices[i] >= m.vertexCount) {
          s.badIndex.push(a.id);
          break;
        }
    }
    for (const arr of [m.positions, m.normals, m.uvs])
      for (let i = 0; i < arr.length; i++)
        if (!Number.isFinite(arr[i])) {
          s.nan.push(a.id);
          break;
        }
    if (m.positions.length !== m.vertexCount * 3 || m.colors.length !== m.vertexCount * 4 || m.uvs.length !== m.vertexCount * 2) s.badIndex.push(a.id + ' (buffer sizes)');
    // Every material must turn into a shader.
    for (const mat of m.materials) {
      try {
        const sh = buildShader(mat);
        if (!sh.fragment.includes('void main') || /undefined|NaN/.test(sh.fragment + sh.vertex)) s.shader.push(a.id);
      } catch (e) {
        s.shader.push(`${a.id}: ${(e as Error).message}`);
      }
    }
    // Where a file has a normals section, every G_MOVEMEM 14 address must fall inside it. (The 64-byte
    // move of the last block may run past a section that ends early.)
    const normals = mergeRanges(m.ranges['file#normals'] ?? []);
    if (normals.length) {
      let sec: { offset: number; size: number } | undefined;
      if (a.format === 'model') sec = readSections(bytes, 0, 7)[4];
      else if (a.format === 'attachmodel') sec = readSections(bytes, 0, 3)[2];
      else if (a.format === 'modelasset') sec = readSections(bytes, 0, 5)[1];
      if (sec?.size && !inside(normals, sec.offset, sec.offset + sec.size + 64)) s.normalsOutside.push(a.id);
      if (a.format !== 'modelasset' && a.format !== 'levelmodels' && !sec?.size) s.normalsOutside.push(a.id + ' (no section)');
    }
  }
  return s;
}

for (const v of ALL) {
  describe.skipIf(!hasRom(v))(`models ${v}`, () => {
    it('interprets every display list of banks 01, 03, 04 and 09', async () => {
      const s = await sweep(v);
      const uncovered = Object.values(s.uncovered).reduce((x, y) => x + y, 0);
      console.log(
        `${v}: ${s.assets} assets ${JSON.stringify(s.byFormat)}, ${s.triangles} triangles, errors ${s.errors.length}, ` +
          `unknown ops ${JSON.stringify(s.unknownOps)}, dropped triangles ${s.dropped}, uncovered bytes ${uncovered} in ${Object.keys(s.uncovered).length} assets`,
      );
      expect(s.errors).toEqual([]);
      expect(s.unknownOps).toEqual({});
      expect(s.dropped).toBe(0);
      expect(s.badIndex).toEqual([]);
      expect(s.nan).toEqual([]);
      expect(s.shader).toEqual([]);
      expect(s.normalsOutside).toEqual([]);
      expect(s.triangles).toBeGreaterThan(200_000);
      expect(s.byFormat.raw ?? 0).toBe(0);
      // The bank 09 ids of the prototypes are shifted; the layouts still find every file.
      expect(s.byFormat.anchorset).toBe(v === 'ects' ? 15 : 21);
      expect(s.byFormat.swarmmodel).toBe(11);
      // Every byte is accounted for on US, EU and debug: the last two blocks (t/4/34, t/4/58) are normals that no
      // display list loads, and a stale copy of normals (see docs/formats/models.md). ECTS still has a few
      // level files with blocks no display list reads (docs/formats/models.md).
      const ex = await explorer(v);
      if (v === 'ects') {
        const allowed = [4, 34, 57, 58, 60, 61].map((l) => ex.retailId([0x04, l])!);
        for (const id of Object.keys(s.uncovered)) expect(allowed).toContain(id);
        expect(uncovered).toBeLessThanOrEqual(128 + 1792 + 5248 + 5952 + 17664 + 4480);
      } else {
        expect(Object.keys(s.uncovered).sort()).toEqual([]);
        expect(uncovered).toBe(0);
      }
    }, 300_000);

    it('gives world objects (retail bank 03) and effects (bank 09) their own render mode tables', async () => {
      // src: src/game/Gfx/WorldObject/worldobject.c (gWorldObjectOpaRenderModes) vs the effect draw (gEffectOpaRenderModes);
      // matched by the retail bank, since ECTS keeps bank 03 at physical bank 04.
      const ex = await explorer(v);
      const seen: Record<string, Record<string, number>> = {};
      for (const a of ex.assets.values()) {
        if (a.format !== 'modelasset') continue;
        const t = ((await ex.decode(a)) as Decoded<DecodedModel>).value.renderModeTables[0];
        const k = String(a.bank);
        (seen[k] ??= {})[t] = (seen[k][t] ?? 0) + 1;
      }
      expect(Object.keys(seen).sort()).toEqual(['3', '9']);
      expect(Object.keys(seen['3'])).toEqual(['gWorldObjectOpaRenderModes']);
      expect(Object.keys(seen['9'])).toEqual(['gEffectOpaRenderModes']);
    });

    it('has the render mode tables of views.c in its game data', async () => {
      const ex = await explorer(v);
      const data = ex.game.data!;
      const missing: string[] = [];
      for (const [name, table] of Object.entries(RENDER_MODE_TABLES)) {
        const want = new Uint8Array(24 * 16);
        const dv = new DataView(want.buffer);
        table.forEach(([h, l], i) => {
          dv.setUint32(i * 16, (0xef000000 | h) >>> 0);
          dv.setUint32(i * 16 + 4, l);
          dv.setUint32(i * 16 + 8, 0xdf000000);
        });
        let found = false;
        outer: for (let o = 0; o + want.length <= data.length; o += 8) {
          for (let k = 0; k < want.length; k++) if (data[o + k] !== want[k]) continue outer;
          found = true;
          break;
        }
        if (!found) missing.push(name);
      }
      // The ECTS .data has no copy of the two NoZ effect tables.
      expect(missing).toEqual(v === 'ects' ? ['gEffectXluNoZRenderModes', 'gEffectOpaNoZRenderModes'] : []);
    });

    if (v === 'us') {
      it('matches the interpreter output snapshot', async () => {
        const ex = await explorer(v);
        const out: Record<string, string> = {};
        for (const id of ['t/1/0', 't/1/7', 't/1/40', 't/3/1', 't/4/1', 't/9/13', 't/9/131', 't/9/175', 't/9/200']) {
          const d = (await ex.decode(id)) as Decoded<DecodedModel>;
          const m = d.value.mesh;
          out[id] = `${m.vertexCount} vertices, ${m.stats.triangles} triangles, ${m.materials.length} materials, ${m.images.length} images, sha1 ${meshHash(m)}`;
        }
        expect(out).toMatchSnapshot();
      });

    }

    it('links models to textures and definitions', async () => {
      const ex = await explorer(v);
      const model = ex.retailId([0x01, 0])!;
      const defId = ex.retailId([0x11, 0])!;
      const d = (await ex.decode(model)) as Decoded<DecodedModel>;
      expect(d.links!.some((l) => l.id === defId)).toBe(true);
      expect(d.links!.filter((l) => l.id.startsWith('tex/')).length).toBeGreaterThan(20);
      expect(d.value.bones.length).toBe(28);
      // Every runtime slot of Conker's model has a default from the model definition.
      expect(d.value.mesh.slots.every((x) => x.resolved)).toBe(true);
      expect(d.value.images.every((i) => i !== null)).toBe(true);
      const def = await ex.decode(defId);
      expect(def.links).toEqual([{ id: model, rel: 'model' }]);
    });
  });
}
