// The model review sheet (scripts/model-sheet.ts): the facts and the page for every unnamed model id, on every local
// ROM. The renders need a browser and are not tested here. Nothing from the ROM is written.

import { mkdirSync, mkdtempSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join, resolve } from 'node:path';
import { describe, expect, it } from 'vitest';
import { isBlankPng } from '../scripts/model-sheet/blank.ts';
import { baseSpawnTables, collectFacts, reviewOrder, scanC, unnamedModelIds } from '../scripts/model-sheet/facts.ts';
import { encodePng } from '../src/core/png.ts';
import { renderCsv, renderHtml, summaryLine } from '../scripts/model-sheet/html.ts';
import { ALL, explorer, hasRom } from './roms.ts';

const C_ROOT = resolve(import.meta.dirname, '../../conker/src');

describe('model sheet: the C scan', () => {
  it('finds the character-type tests of an unnamed id', () => {
    const refs = scanC(C_ROOT, [0x1b, 0x68]).get(0x1b)!;
    // src: src/game/Actor/ActorMotion/actormotion.c tests (character_type == 0x1B) || (character_type == MODEL_FLASHLIGHT)
    expect(refs.some((r) => r.kind === 'test' && r.file.endsWith('actormotion.c'))).toBe(true);
    // src: partsets.c: 0x68 is a row entry of D_8009CDE8 = { MODEL_BUGA_THE_KNUT, 0x68 }.
    const rows = scanC(C_ROOT, [0x68]).get(0x68)!.filter((r) => r.kind === 'table').map((r) => r.file.split('/').pop());
    expect(rows).toContain('partsets.c');
  });

  it('follows a local copy of the type and switches with MODEL_ case labels', () => {
    const refs = scanC(C_ROOT, [0x24, 0x43, 0x48, 0x73, 0xad]);
    const at = (id: number, file: string) => refs.get(id)!.filter((r) => r.file.endsWith(file)).map((r) => `${r.func}:${r.kind}`);
    // src: tintedobject.c: `id = obj->character_type; ... if (id == 0x48)` (4 tests)
    expect(at(0x48, 'tintedobject.c').filter((x) => x.endsWith(':test')).length).toBeGreaterThanOrEqual(4);
    // src: modelload.c:model_saveTexCoords(s32 id): `if (id == 0x24)`; actormotion.c: `id = movement_obj[i].character_type`
    expect(at(0x24, 'modelload.c')).toContain('model_saveTexCoords:test');
    expect(at(0x24, 'actormotion.c').length).toBeGreaterThan(0);
    expect(at(0x43, 'actormotion.c').length).toBeGreaterThan(0);
    // src: twosidedemitter.c:effect_filterExcludedTargets: `u8 id = obj->character_type; if (... id == 0x73 ...)`
    expect(at(0x73, 'twosidedemitter.c')).toContain('effect_filterExcludedTargets:test');
    // src: blood.c:blood_spawnActorImpact: `mode = actor->character_type; switch (mode) { case MODEL_WASP: case 173:`
    expect(at(0xad, 'blood.c')).toContain('blood_spawnActorImpact:case');
  });

  it('reads each version of an #if whose branches share one closing brace', () => {
    // blood.c:blood_spawnDrip: `#if VERSION >= VERSION_US / if (a && b) { / #else / if (a) { / #endif` and one `}`.
    // Read as plain text, the two `{` leave the depth one too high, and the next function is not seen.
    const dir = mkdtempSync(join(tmpdir(), 'scanc-'));
    try {
      mkdirSync(join(dir, 'src'));
      mkdirSync(join(dir, 'include'));
      writeFileSync(join(dir, 'include/version.h'), '#define VERSION_ECTS 1\n#define VERSION_DEBUG 2\n#define VERSION_US 3\n#define VERSION_EU 4\n');
      writeFileSync(
        join(dir, 'src/twobranch.c'),
        [
          'void first(Actor *actor) {',
          '#if VERSION >= VERSION_US',
          '    if (actor != NULL && actor->energy > 0) {',
          '#else',
          '    if (actor != NULL) {',
          '#endif',
          '        actor->energy = 0;',
          '    }',
          '}',
          'void second(Actor *actor) {',
          '    switch (actor->character_type) {',
          '    case 0xAD:',
          '        return;',
          '    }',
          '}',
          '',
        ].join('\n'),
      );
      const refs = scanC(join(dir, 'src'), [0xad]).get(0xad)!;
      expect(refs.map((r) => `${r.func}:${r.kind}:${r.line}`)).toEqual(['second:case:12']);
    } finally {
      rmSync(dir, { recursive: true, force: true });
    }
  });
});

describe('model sheet: blank renders', () => {
  it('tells a plain background from a drawn picture', () => {
    const png = (draw: boolean) => {
      const w = 64;
      const rgba = new Uint8Array(w * w * 4).fill(230);
      if (draw) for (let i = 0; i < 400; i++) rgba.set([20, 40, 60, 255], (w * 20 + i) * 4);
      return encodePng(rgba, w, w);
    };
    expect(isBlankPng(png(false))).toBe(true);
    expect(isBlankPng(png(true))).toBe(false);
  });
});

for (const v of ALL) {
  describe.skipIf(!hasRom(v))(`model sheet: ${v}`, () => {
    it('collects the facts of every unnamed model id and renders the page', async () => {
      const ex = await explorer(v);
      const unnamed = unnamedModelIds(ex);
      // The US checks below also cover two named ids: 0x35 (a base spawn record) and 0x3D (an anim group row).
      const ids = v === 'us' ? [...unnamed, 0x35, 0x3d] : unnamed;
      const { facts, usage } = await collectFacts(ex, ids, C_ROOT);
      expect(facts.length).toBe(ids.length);
      const base = baseSpawnTables(ex)!;
      expect(base.common.map((r) => r.type)).toEqual([0, 0, 0, 0, 0x35]);
      expect(base.wmp.every((r) => r.type === 0)).toBe(true);
      if (v === 'us') {
        // 0x2A, 0x55, 0x62 and 0x68 have no name either, but no model in bank 01.
        expect(unnamed).toEqual([0x0b, 0x1b, 0x43, 0x48]);
        // Two models draw nothing: their one display list is G_ENDDL.
        expect(facts.filter((f) => !f.triangles).map((f) => f.id).sort((a, b) => a - b)).toEqual([0x0b, 0x48]);
        expect(usage.unresolvedTracks).toBeLessThanOrEqual(1);
        // basespawns.c: record 5 of the common base table is type 0x35, unique_id 5, in every non-WMP level; the
        // cutscene tracks with targetId 5 resolve to it (two of them in LEVEL_GENERIC_CUTSCENES).
        const f35 = facts.find((f) => f.id === 0x35)!;
        expect(f35.base).toEqual([expect.objectContaining({ table: 'common', uniqueIds: [5] })]);
        expect(f35.base[0].levels.length).toBeGreaterThan(40);
        const via5 = f35.cutscenes.flatMap((c) => c.targetIds.map((t, i) => (t === 5 && c.viaBase[i] ? `${c.level_name}/${c.cutscene}/${c.tracks[i]}` : ''))).filter(Boolean);
        expect(via5.length).toBe(5);
        expect(via5).toEqual(expect.arrayContaining(['LEVEL_GENERIC_CUTSCENES/1/2', 'LEVEL_GENERIC_CUTSCENES/3/2']));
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
