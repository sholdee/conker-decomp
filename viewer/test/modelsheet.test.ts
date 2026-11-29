// The model review sheet (scripts/model-sheet.ts): the facts and the page for every unnamed model id, on every local
// ROM. The renders need a browser and are not tested here. Nothing from the ROM is written.

import { resolve } from 'node:path';
import { describe, expect, it } from 'vitest';
import { collectFacts, reviewOrder, scanC, unnamedModelIds } from '../scripts/model-sheet/facts.ts';
import { renderCsv, renderHtml, summaryLine } from '../scripts/model-sheet/html.ts';
import { ALL, explorer, hasRom } from './roms.ts';

const C_ROOT = resolve(import.meta.dirname, '../../conker/src');

describe('model sheet: the C scan', () => {
  it('finds the character-type tests of an unnamed id', () => {
    const refs = scanC(C_ROOT, [0x1b, 0x3d]).get(0x1b)!;
    // src: src/game/Actor/ActorMotion/actormotion.c tests (character_type == 0x1B) || (character_type == 0x7E)
    expect(refs.some((r) => r.kind === 'test' && r.file.endsWith('actormotion.c'))).toBe(true);
    // 0x3D is a row entry of gModelAnimGroups (modelload.c) and of gCharacterTypeGroups (spawnpoint.c).
    const rows = scanC(C_ROOT, [0x3d]).get(0x3d)!.filter((r) => r.kind === 'table').map((r) => r.file.split('/').pop());
    expect(rows).toEqual(expect.arrayContaining(['modelload.c', 'spawnpoint.c']));
  });
});

for (const v of ALL) {
  describe.skipIf(!hasRom(v))(`model sheet: ${v}`, () => {
    it('collects the facts of every unnamed model id and renders the page', async () => {
      const ex = await explorer(v);
      const ids = unnamedModelIds(ex);
      const { facts, usage } = await collectFacts(ex, ids, C_ROOT);
      if (ex.version.id === 'ects') {
        // The ECTS banks are not mapped (formats/model/common.ts hasRetailBanks): no model decodes.
        expect(facts).toEqual([]);
        return;
      }
      expect(facts.length).toBe(ids.length);
      if (v === 'us') {
        expect(ids.length).toBe(47);
        // Two models draw nothing: their one display list is G_ENDDL.
        expect(facts.filter((f) => !f.triangles).map((f) => f.id).sort((a, b) => a - b)).toEqual([0x0b, 0x48]);
        expect(usage.unresolvedTracks).toBeLessThan(10);
        const f3d = facts.find((f) => f.id === 0x3d)!;
        expect(f3d.anim.leader).toBe(0x3a); // gModelAnimGroups: MODEL_FIRE_IMP, 0x3D
        expect(f3d.sameSkeleton).toContain(0x3a);
      }
      for (const f of facts) {
        expect(f.bounds.radius).toBeGreaterThan(0);
        if (f.eyeSlots || f.swapSlots) expect(f.head, f.hex).toBeDefined();
        expect(summaryLine(f)).not.toBe('');
      }
      const { order, cluster } = reviewOrder(facts);
      expect(new Set(order.map((f) => f.id))).toEqual(new Set(ids));
      const shots = new Map(order.map((f) => [f.id, [{ key: 'front', label: 'Front', hash: `#/a/${f.asset}` }]]));
      const html = renderHtml(order, cluster, shots, { version: ex.version.name, date: '2026-01-01', usage, total: ids.length });
      expect(html.match(/<section class="m"/g)?.length).toBe(order.length);
      expect(renderCsv(order, cluster, shots).trim().split('\n').length).toBe(order.length + 1);
    });
  });
}
