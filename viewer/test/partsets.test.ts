// Part sets and attachments (game/data/partsets, runtime/attachments.ts, formats/partsets): the table on every local
// ROM, every set resolved and posed on every local ROM, the parts of every level's characters (ECTS too),
// the cutscene schedule, and the character .glb with its parts.

import { readFileSync } from 'node:fs';
import { resolve } from 'node:path';
import { describe, expect, it } from 'vitest';
import type { Explorer } from '../src/core/explorer.ts';
import type { AnimClipValue } from '../src/formats/anim/index.ts';
import { evalBones } from '../src/formats/anim/character.ts';
import { activePartSets } from '../src/formats/cutscene/stage.ts';
import type { CutsceneValue } from '../src/formats/cutscene/index.ts';
import type { LevelScene } from '../src/formats/level/types.ts';
import type { DecodedModel } from '../src/formats/model/common.ts';
import { characterPartsGlb, setsOfModel } from '../src/formats/partsets/export.ts';
import { PART_SETS_ASSET, type PartSetsValue } from '../src/formats/partsets/index.ts';
import { partClipRef, poseParts, slotCount, type PartClip } from '../src/formats/partsets/pose.ts';
import { heldPropChoice } from '../src/gen/heldprop.ts';
import { childRoot, collapseHiddenBones, invertAffine, mulSlots, partMatrices, resolveParts, type ResolvedPart } from '../src/runtime/attachments.ts';
import { findPartSets } from '../src/runtime/partsets.ts';
import { ALL, explorer, hasRom } from './roms.ts';

const ident = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1];
const hex = (n: number) => `0x${n.toString(16).toUpperCase()}`;

describe('matrices (pure)', () => {
  const bone = [2, 0, 0, 0, 0, 2, 0, 0, 0, 0, 2, 0, 10, 20, 30, 1];
  const owner = new Float32Array(16 * 4);
  for (let s = 0; s < 4; s++) owner.set(s === 1 ? bone : ident, s * 16);
  const part = (o: Partial<ResolvedPart>): ResolvedPart => ({
    set: 1, index: 0, kind: 'attachment', model: 1, bone: 1, mode: 'bone', scale: [1, 1], rotZ: 0, local: ident, hiddenDLists: 0, shown: true, notes: [], hidesOwnerBones: 0,
    flags: 0, handler: 0, handlerName: 'none', translucent: false, def: {} as ResolvedPart['def'], ...o,
  });
  it('a `bone` part reads the owner matrices from its bone on (attach_getMatrices: ob_matrix_ptr + bone)', () => {
    const m = partMatrices(part({}), { owner, slots: 2 })!;
    expect([...m.subarray(0, 16)]).toEqual(bone);
    expect([...m.subarray(16, 32)]).toEqual(ident);
  });
  it('an `unscaled` part rescales the rows to length 1 and keeps the translation (unk16 == 4)', () => {
    const m = partMatrices(part({ mode: 'unscaled' }), { owner })!;
    expect([...m]).toEqual([1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 10, 20, 30, 1]);
  });
  it('a child object: scaled rows, normalized rows (unk101 & 4) or its own rotation at the bone (unk101 & 0x10)', () => {
    expect(childRoot(bone, 0, [1, 1], [0, 0, 0])).toEqual(bone);
    expect(childRoot(bone, 4, [0.5, 0.5], [0, 0, 0])).toEqual([0.5, 0, 0, 0, 0, 0.5, 0, 0, 0, 0, 0.5, 0, 10, 20, 30, 1]);
    expect(childRoot(bone, 0x10, [1, 1], [0, 0, 0]).slice(12)).toEqual([10, 20, 30, 1]);
  });
  it('a follower takes matrix parentMtx of an animated parent, else the parent\'s one matrix (attach_updateAll)', () => {
    const parent = new Float32Array(32);
    parent.set(ident, 0);
    parent.set(bone, 16);
    const f = part({ mode: 'follow', follows: { set: 2, mtx: 1, found: true }, anim: { bank: 0x0a, set: 1, id: 0, clock: 'owner', speed: 0, hold: true } });
    expect([...partMatrices(f, { owner, parent, parentAnimated: true })!].slice(12, 15)).toEqual([10, 20, 30]);
    expect([...partMatrices(f, { owner, parent, parentAnimated: false })!].slice(12, 15)).toEqual([0, 0, 0]);
  });
  it('a follower with a matrix of its own (flags & 4, unk16 == 4) is one matrix built on the parent\'s (attach_getMatrices: att->mtx first)', () => {
    const parent = new Float32Array(32);
    parent.set(ident, 0);
    parent.set(bone, 16);
    const def = { flags: 0, unk5: 4 } as ResolvedPart['def'];
    const m = partMatrices(part({ mode: 'follow', follows: { set: 2, mtx: 1, found: true }, def }), { owner, parent, parentAnimated: true, slots: 3 })!;
    expect([...m]).toEqual([1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 10, 20, 30, 1]);
  });
  it('bone_collapseMaskedBones zeroes the 3x3 part of the masked slots', () => {
    const c = collapseHiddenBones(owner, 2);
    expect([...c.subarray(16, 32)]).toEqual([0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 10, 20, 30, 1]);
    expect([...c.subarray(0, 16)]).toEqual(ident);
  });
  it('invertAffine and mulSlots', () => {
    const r = mulSlots(Float32Array.from(bone), invertAffine(bone));
    for (let i = 0; i < 16; i++) expect(r[i]).toBeCloseTo(ident[i], 6);
  });
});

describe('attach_hookHeldProp (generated from the C)', () => {
  it('gen.ts copied the switch: a Tediz in anim 0 plays prop anim 5 and binds D_800902D0', () => {
    const att = { model: 0x93, bone: 14, parentSet: 0, parentMtx: 0 } as Parameters<typeof heldPropChoice>[2];
    expect(heldPropChoice('us', { character_type: 0x5a, drawtype: 0, speed: 0, ygrav: 6, taskint1: 0 }, att, 0)).toEqual({ animId: 5, syncAll: true, remove: false });
    expect(att.seg6Id).toBe('D_800902D0');
  });
  it('the hand prop 0x8F follows Conker\'s anim (0xB9 -> 1, 0x34D -> 0xF0, others 0), in every version (US bank 09 ids)', () => {
    const att = () => ({ model: 0x8f, bone: 9, parentSet: 0, parentMtx: 0 });
    const owner = { character_type: 0, drawtype: 0, speed: 0, ygrav: 6, taskint1: 0 };
    for (const v of ['us', 'eu', 'debug', 'ects'] as const) {
      expect(heldPropChoice(v, owner, att(), 0xb9).animId).toBe(1);
      expect(heldPropChoice(v, owner, att(), 0x34d).animId).toBe(0xf0);
      expect(heldPropChoice(v, owner, att(), 5).animId).toBe(0);
    }
  });
  it('the hook does nothing to a prop without an AnimInstance (attach_hookHeldProp: att->anim == NULL returns 0)', () => {
    const table = { addr: 0, sets: [{ id: 1, addr: 0, parts: [{ model: 0x9b, bone: 3, handler: 5, type: 1, modelLoadFlags: 0, unk5: 0, unk6: 0, flags: 0, ownerStates: [0, 0, 0] as [number, number, number], parentSet: 0, parentMtx: 0 }] }] };
    // MODEL_SHC_SOLDIER moves model 0x9B to bone 0x12 when the prop has an AnimInstance.
    const [p] = resolveParts(table, [1], { type: 0x58, drawtype: 0, anim: 39 }).parts;
    expect(p.bone).toBe(3);
    expect(p.shown).toBe(true);
    table.sets[0].parts[0].type = 2;
    expect(resolveParts(table, [1], { type: 0x58, drawtype: 0, anim: 39 }).parts[0].bone).toBe(0x12);
    // debug and ECTS: the ROM's id goes through usModel (the US id) to the hook of their version
    for (const version of ['debug', 'ects'] as const) {
      expect(resolveParts(table, [1], { type: 0x58, drawtype: 0, anim: 39 }, { version, usModel: (m) => (m === 0x9a ? 0x9b : undefined) }).parts[0].bone).toBe(3);
      table.sets[0].parts[0].model = 0x9a;
      expect(resolveParts(table, [1], { type: 0x58, drawtype: 0, anim: 39 }, { version, usModel: (m) => (m === 0x9a ? 0x9b : undefined) }).parts[0].bone).toBe(0x12);
      table.sets[0].parts[0].model = 0x9b;
    }
  });
  it('the generated file is the C switch: one `case` per C case of the function', () => {
    const c = readFileSync(resolve(import.meta.dirname, '../../conker/src/game/Attach/Attachment/attachment.c'), 'utf8');
    const body = /s32 attach_hookHeldProp\(ModelAttachment \*att, Actor \*owner\) \{([\s\S]*?)\n\}\n/.exec(c)![1];
    const sw = body.slice(body.indexOf('switch (owner->character_type)'), body.indexOf('if (animId != -1)'));
    // the US function (a case under `#if VERSION >= VERSION_US` is in it; one under `#if VERSION < VERSION_US`, or in
    // the `#else` arm of a `#if VERSION >= VERSION_US`, is not)
    const ts = readFileSync(resolve(import.meta.dirname, '../src/gen/heldprop.ts'), 'utf8');
    const us = /^function heldPropChoiceUs\([\s\S]*?\n\}\n/m.exec(ts)![0];
    const notUs = [
      ...[...sw.matchAll(/^#if VERSION < VERSION_US\n([\s\S]*?)^#(?:else|endif)/gm)].map((m) => m[1]),
      ...[...sw.matchAll(/^#if VERSION >= VERSION_US\n(?:(?!^#endif)[\s\S])*?^#else\n([\s\S]*?)^#endif/gm)].map((m) => m[1]),
    ].join('');
    expect((us.match(/\bcase /g) ?? []).length).toBe((sw.match(/\bcase /g) ?? []).length - (notUs.match(/\bcase /g) ?? []).length);
  });
});

/** Loads what posing a list of parts needs, through the explorer. */
async function partInputs(ex: Explorer, data: PartSetsValue, parts: ResolvedPart[]) {
  const models = new Map<ResolvedPart, DecodedModel | null>();
  const clips = new Map<ResolvedPart, PartClip | null>();
  for (const p of parts) {
    const id = p.kind === 'child' ? data.childAssets[p.model] : data.attachAssets[p.model];
    models.set(p, id ? await ex.decode(id).then((d) => d.value as DecodedModel).catch(() => null) : null);
    const ref = partClipRef(data, p);
    const c = ref ? await ex.decode(ref.header).then((d) => d.value as AnimClipValue).catch(() => null) : null;
    clips.set(p, c ? { header: c.header, frames: c.frames, numFrames: c.numFrames, sine: c.sine } : null);
  }
  return {
    models,
    clips,
    model: (p: ResolvedPart) => {
      const m = models.get(p);
      return m ? { bones: evalBones(m.bones), slots: slotCount(m.mesh.matrixIds) } : undefined;
    },
    clip: (p: ResolvedPart) => clips.get(p) ?? undefined,
  };
}

const finite = (m: Float32Array | null) => !m || m.every(Number.isFinite);

for (const v of ALL) {
  describe.skipIf(!hasRom(v))(`part sets ${v}`, () => {
    it('gPartSets is where the version records it, and decodes', async () => {
      const ex = await explorer(v);
      const f = findPartSets(ex.game.data!, ex.version.dataVram)!;
      expect(f.addr).toBe(ex.version.symbols.gPartSets);
      const d = (await ex.decode(PART_SETS_ASSET)).value as PartSetsValue;
      expect(d.table.sets.length).toBe(f.count);
      // src: partsets.c: PartSet gPartSets[175] (US and EU)
      if (v === 'us' || v === 'eu') expect(d.table.sets.length).toBe(175);
      for (const s of d.table.sets) for (const p of s.parts) expect(p.type).toBeLessThanOrEqual(2);
    });

    it('every part set resolves, every part has its model, and poses to finite matrices', async () => {
      const ex = await explorer(v);
      const data = (await ex.decode(PART_SETS_ASSET)).value as PartSetsValue;
      // Every set on its users (spawn records and cutscenes), and every set on Conker in anim 0.
      const owners = new Map<number, Set<number>>();
      for (const u of data.uses) owners.set(u.set, (owners.get(u.set) ?? new Set()).add(u.type));
      let parts = 0;
      let shown = 0;
      let missingModels = 0;
      let posedCount = 0;
      for (const s of data.table.sets) {
        for (const type of new Set([0, ...(owners.get(s.id) ?? [])])) {
          // With the sets it follows, as the game has them on the owner.
          const parents = [...new Set(s.parts.map((p) => p.parentSet).filter((x) => x && x !== s.id))];
          const r = resolveParts(data.table, [...parents, s.id], { type, drawtype: data.drawTypes[type] ?? 0, anim: 0 }, { usModel: (m) => data.usIds[m] });
          expect(r.missing).toEqual([]);
          for (const p of r.parts) {
            if (p.set !== s.id) continue;
            parts++;
            if (p.shown) shown++;
            const asset = p.kind === 'child' ? data.childAssets[p.model] : data.attachAssets[p.model];
            if (!asset) missingModels++;
          }
          const inp = await partInputs(ex, data, r.parts);
          const owner = new Float32Array(48 * 16);
          for (let k = 0; k < 48; k++) owner.set([1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, k, 2 * k, -k, 1], k * 16);
          const posed = poseParts(r.parts, { owner, hiddenBones: r.ownerHiddenBones, ownerFrame: 3, ownerScale: [0.5, 0.5], age: () => 7, model: inp.model, clip: inp.clip });
          for (const pp of posed) expect(finite(pp.matrices), `set ${hex(s.id)} model ${hex(pp.part.model)}`).toBe(true);
          posedCount += posed.filter((pp) => pp.part.set === s.id && pp.matrices).length;
          // An animated part with its model and clip gets one matrix per bone of the model.
          for (const pp of posed) {
            const m = inp.models.get(pp.part);
            if (pp.matrices && pp.part.anim && m?.bones.length && inp.clips.get(pp.part)?.header.numBones === m.bones.length) {
              expect(pp.matrices.length / 16, `set ${hex(s.id)}`).toBeGreaterThanOrEqual(slotCount(m.mesh.matrixIds));
            }
          }
        }
      }
      console.log(`${v}: ${data.table.sets.length} sets, ${parts} parts resolved (${shown} shown in anim 0), ${missingModels} without a model asset, ${data.uses.length} uses, ${posedCount} posed`);
      expect(missingModels).toBe(0);
      // Every shown part poses (a follower whose parent set is there, a model that decodes).
      expect(posedCount).toBe(shown);
    });

    it('the parts of every level\'s characters: counts, and finite transforms when posed', async () => {
      const ex = await explorer(v);
      const data = (await ex.decode(PART_SETS_ASSET)).value as PartSetsValue;
      const rows: string[] = [];
      let total = 0;
      for (const a of [...ex.assets.values()].filter((x) => x.format === 'levelscene')) {
        const s = (await ex.decode(a.id)).value as LevelScene;
        const withSet = s.characters.filter((c) => c.asset && !c.skipped && c.partSet);
        // Every character with a part set has its parts, and the summary counts them.
        for (const c of withSet) expect(c.parts, `${a.id} ${c.typeName}`).toBeDefined();
        const sum = s.summary.parts;
        expect(sum.characters).toBe(withSet.length);
        expect(sum.attachments + sum.children).toBe(sum.shown);
        total += sum.shown;
        if (sum.characters) rows.push(`${s.level} ${s.levelName}: ${sum.characters} characters, ${sum.attachments} attachments, ${sum.children} child objects, ${sum.removed} removed`);
        if (v !== 'us' && v !== 'ects') continue;
        // Posed on the character's spawn pose in world space: finite.
        for (const c of withSet) {
          const m = (await ex.decode(c.asset!)).value as DecodedModel;
          const inp = await partInputs(ex, data, c.parts!.parts);
          const own = c.pose.matrices ?? Float32Array.from(m.bones.flatMap((b) => [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, ...b.world, 1]));
          const posed = poseParts(c.parts!.parts, { owner: mulSlots(own, c.matrix), hiddenBones: c.parts!.ownerHiddenBones, ownerFrame: 0, ownerScale: c.scale, age: () => 0, model: inp.model, clip: inp.clip });
          for (const pp of posed) {
            expect(finite(pp.matrices), `${a.id} ${c.typeName} ${hex(pp.part.model)}`).toBe(true);
            if (pp.part.shown && inp.models.get(pp.part)) expect(pp.matrices, `${a.id} ${c.typeName} ${hex(pp.part.model)}`).not.toBeNull();
          }
        }
      }
      console.log(`${v}: parts of the level characters\n${rows.join('\n')}\ntotal ${total} shown`);
      expect(total).toBeGreaterThan(0);
    });
  });
}

describe.skipIf(!hasRom('us'))('cutscenes and exports (US)', () => {
  it('W5 End Arena / 19: Conker takes the sword; its parts follow the hand prop of set 0x41', async () => {
    const ex = await explorer('us');
    const v = (await ex.decode('t/6/64/19')).value as CutsceneValue;
    const conker = v.stage.actors.find((a) => a.type === 0)!;
    const act = activePartSets(conker.partSets, 4300, v.timeline.startTime);
    expect(act.sets.sort((a, b) => a - b)).toEqual([0x40, 0x41, 0xa6]);
    expect(activePartSets(conker.partSets, 3300, v.timeline.startTime).sets).toEqual([0x85]);
    const data = (await ex.decode(PART_SETS_ASSET)).value as PartSetsValue;
    const r = resolveParts(data.table, act.sets, { type: 0, drawtype: data.drawTypes[0], anim: 781, cutscene: true }, { usModel: (m) => data.usIds[m] });
    const sword = r.parts.find((p) => p.set === 0xa6)!;
    expect(sword.mode).toBe('follow');
    expect(sword.follows).toEqual({ set: 0x41, mtx: 1, found: true });
    expect(sword.shown).toBe(true);
    // The hand props hide Conker's own hands (attach_applyOwnerEffects: 0x8F 0xE00, 0x90 0x70).
    expect(r.ownerHiddenBones).toBe(0xe70);
  });

  it('every cutscene part set event names a set of the table', async () => {
    const ex = await explorer('us');
    const data = (await ex.decode(PART_SETS_ASSET)).value as PartSetsValue;
    const sets = data.uses.filter((u) => u.kind === 'cutscene').map((u) => u.set);
    expect(sets.length).toBeGreaterThan(400);
    for (const s of sets) expect(data.table.sets[s - 1], hex(s)).toBeDefined();
  });

  it('the character .glb with its part sets: parts under their joints, finite', async () => {
    const ex = await explorer('us');
    const m = (await ex.decode('t/1/0')).value as DecodedModel;
    const data = (await ex.decode(PART_SETS_ASSET)).value as PartSetsValue;
    const sets = setsOfModel(data, 0, m);
    expect(sets).toContain(0x41);
    const [file] = await characterPartsGlb(ex, m, 0, 'conker');
    const b = file.data as Uint8Array;
    const dv = new DataView(b.buffer, b.byteOffset, b.byteLength);
    const jsonLen = dv.getUint32(12, true);
    const json = JSON.parse(new TextDecoder().decode(b.subarray(20, 20 + jsonLen)));
    expect(json.skins.length).toBe(1);
    const joints = new Set<number>(json.skins[0].joints);
    const holders = json.nodes.map((n: { extras?: { partSet?: number } }, i: number) => [n, i] as const).filter(([n]: readonly [{ extras?: { partSet?: number } }, number]) => n.extras?.partSet !== undefined);
    expect(holders.length).toBeGreaterThan(sets.length / 2);
    for (const [, i] of holders) {
      const parent = json.nodes.findIndex((n: { children?: number[] }) => n.children?.includes(i));
      expect(joints.has(parent)).toBe(true);
    }
    for (const a of json.accessors) for (const x of [...(a.min ?? []), ...(a.max ?? [])]) expect(Number.isFinite(x)).toBe(true);
    console.log(`Conker: ${sets.length} part sets, ${holders.length} part nodes, ${(b.length / 1024).toFixed(0)} KB`);
  });
});
