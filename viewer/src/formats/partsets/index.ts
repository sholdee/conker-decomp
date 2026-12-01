// gPartSets as an asset (`game/data/partsets`, core/dataassets.ts): the decoded table, where the ROM gives each set
// to a character (spawn records, cutscene events), and the asset ids the viewers need to draw the parts (the bank 09
// and bank 01 models, the bank 0A clips of the animated attachments, the child objects' clips). The resolver itself
// (runtime/attachments.ts) is pure and runs where the owner's state is known: the model view, the level scene and the
// cutscene playback. docs/formats/models.md, "Part sets and attachments".
//
// src: src/game/Collision/PartSets/partsets.c (gPartSets)
// src: src/game/Collision/Spawn/spawn.c:collision_spawnObject (spawn->partSet), collision_createPartSet
// src: src/game/Cutscene/SeqEvents/seqevents.c (event type 0xD: create, remove, seg6Id, seg7Id)
// src: src/game/Event/TimedEvent/timedevent.c:event_createPartSet, event_removePartSet (anim events)

import type { VersionId } from '../../core/versions.ts';
import type { Explorer } from '../../core/explorer.ts';
import type { FormatModule } from '../../core/format.ts';
import { US_SYMBOLS } from '../../gen/symbols.us.ts';
import { PART_SET_ID } from '../../gen/names.ts';
import { readPartSets, type PartSetTable } from '../../runtime/partsets.ts';
import { textureWord } from '../../runtime/tables.ts';
import { characterAnims } from '../anim/character.ts';
import { usBank09Id } from '../anim/instance.ts';
import { characterSkeleton } from '../anim/skeleton.ts';
import { parseSeqFile } from '../cutscene/seqfile.ts';
import { levelSpawnRecords } from '../cutscene/stage.ts';
import { baseSpawnRecords, playerCharacterType } from '../level/assemble.ts';
import { timeEvents } from '../cutscene/timeline.ts';
import { readSections } from '../model/common.ts';
import { gameTables } from '../model/runtime.ts';

/** Where the ROM gives a part set to a character. */
export interface PartSetUse {
  set: number;
  /** The owner's CharacterType. */
  type: number;
  /** spawn: SpawnRecord.partSet (collision_spawnObject); cutscene: event type 0xD action 0 on the owner's track. */
  kind: 'spawn' | 'cutscene';
  level: number;
  /** Spawn record index (in the level's bank 0x0E file; -1 base records), or the cutscene asset. */
  record?: number;
  cutscene?: string;
  /** Cutscene ticks of the create event. */
  time?: number;
}

/** A clip of a part's animation: the header and frames entries. */
export interface PartClipRef {
  header: string;
  frames: string;
}

export interface PartSetsValue {
  table: PartSetTable;
  /** enum PartSetId names, by id. */
  names: Record<number, string>;
  uses: PartSetUse[];
  /** Bank 09 model -> asset id, and -> its US id (for the hooks and runtime/attach.ts). */
  attachAssets: Record<number, string>;
  usIds: Record<number, number>;
  /** The ROM's version, for the hooks whose C differs by version (runtime/attachments.ts ResolveOptions). */
  version: VersionId;
  /** Bank 01 CharacterType of a child object -> its model asset. */
  childAssets: Record<number, string>;
  /** Bank 0A animation set -> its clips by anim id ([0x0A][set][id * 2] and [id * 2 + 1]). */
  animSets: Record<number, (PartClipRef | null)[]>;
  /** A child object's CharacterType -> its anim id (PartDef.unk6) -> the clip of its own anim table. */
  childClips: Record<number, Record<number, PartClipRef | null>>;
  /** CharacterType -> ModelDef.drawType (bank 0x11 +0x12), the Actor.drawtype collision_applyModelDefaults sets. */
  drawTypes: Record<number, number>;
  /** The .data words the hooks bind to segment 6, as texture ids of this ROM. */
  words: Record<string, number | undefined>;
}

/** The asset id of the part set table, for client.decode. */
export const PART_SETS_ASSET = 'game/data/partsets';

/** ModelDef.drawType of every character model. src: include/structs.h:ModelDef (drawType at 0x12) */
export function drawTypes(ex: Explorer): Record<number, number> {
  return ex.memo('partsets:drawTypes', (ex) => {
    const out: Record<number, number> = {};
    for (let t = 0; t < 0xff; t++) {
      const a = ex.retailAsset([0x11, t]);
      if (!a) continue;
      try {
        const b = ex.unpacked(a);
        const o = readSections(b, 0, 2)[0].offset;
        if (o + 0x13 <= b.length) out[t] = b[o + 0x12];
      } catch {
        // no definition
      }
    }
    return out;
  });
}

/** The part sets of the spawn records and the cutscenes of every level. */
function partSetUses(ex: Explorer): PartSetUse[] {
  const uses: PartSetUse[] = [];
  const levels = new Set<number>();
  for (let l = 0; l < 0x50; l++) if (ex.retailAsset([0x0e, l])) levels.add(l);
  for (const level of levels) {
    for (const r of levelSpawnRecords(ex, level)) if (r.partSet && r.type !== 0xff) uses.push({ set: r.partSet, type: r.type, kind: 'spawn', level, record: r.index });
  }
  for (const a of ex.assets.values()) {
    if (a.format !== 'cutscene' || !a.path || a.path.length !== 3 || a.bank !== 0x06) continue;
    const level = a.path[1];
    let file;
    try {
      file = parseSeqFile(ex.unpacked(a)).file;
    } catch {
      continue;
    }
    const base = baseSpawnRecords(ex, level).records;
    const records = [...base, ...levelSpawnRecords(ex, level)];
    file.infos.forEach((info, track) => {
      if (info.type !== 2) return;
      const list = file.events[track];
      if (!list) return;
      const slot = info.targetId ? records.findIndex((r) => r.unique_id === info.targetId) : -1;
      if (slot < 0) return;
      const type = slot === 0 && base.length ? playerCharacterType(level) : records[slot].type;
      if (type === 0xff) return;
      for (const e of timeEvents(list)) {
        // src: seqevents.c: event->type == 0xD, u.partSet.action 0: collision_createPartSet(obj, value + 1, 1.0f, 0)
        if (e.type === 0xd && e.a4 === 0) uses.push({ set: e.value + 1, type, kind: 'cutscene', level, cutscene: a.id, time: e.time });
      }
    });
  }
  return uses;
}

export function decodePartSets(ex: Explorer): PartSetsValue {
  const d = ex.game.data;
  const vram = ex.version.symbols.gPartSets;
  if (!d || vram === undefined) throw new Error('this version has no known gPartSets address');
  const table = readPartSets(d, ex.version.dataVram, vram);
  const attachAssets: Record<number, string> = {};
  const usIds: Record<number, number> = {};
  const childAssets: Record<number, string> = {};
  const animSets: Record<number, (PartClipRef | null)[]> = {};
  const childClips: Record<number, Record<number, PartClipRef | null>> = {};
  for (const s of table.sets) {
    for (const p of s.parts) {
      if (p.type === 0) {
        const a = ex.retailAsset([0x01, p.model]);
        if (a) childAssets[p.model] = a.id;
        // collision_createChildObject -> collision_allocAnimState(obj, anim, ...): anim unk6 of the child's own table.
        const sk = characterSkeleton(ex, p.model);
        const list = sk ? characterAnims(ex, p.model, sk.bones.length) : undefined;
        const c = list?.anims.find((x) => x.anim === p.unk6);
        (childClips[p.model] ??= {})[p.unk6] = c ? { header: c.header, frames: c.frames } : null;
        continue;
      }
      const a = ex.retailAsset([0x09, p.model]);
      if (a) attachAssets[p.model] = a.id;
      const us = usBank09Id(ex, p.model);
      if (us !== undefined) usIds[p.model] = us;
      if (p.type === 2 && !animSets[p.unk6]) {
        // anim_play: [0x0A][set][anim * 2] is the header, + 1 the frames (actor_startAnimState, kind 10).
        const clips: (PartClipRef | null)[] = [];
        const node = ex.retailNode([0x0a, p.unk6]);
        const n = node?.children?.length ?? 0;
        for (let i = 0; i + 1 < n; i += 2) {
          const h = ex.retailAsset([0x0a, p.unk6, i]);
          const f = ex.retailAsset([0x0a, p.unk6, i + 1]);
          clips.push(h && f ? { header: h.id, frames: f.id } : null);
        }
        animSets[p.unk6] = clips;
      }
    }
  }
  const t = gameTables(ex);
  const words: Record<string, number | undefined> = {};
  for (const w of ['D_800902D0', 'D_800902D4'] as const) words[w] = textureWord(t, US_SYMBOLS[w]);
  // The cutscene events' table (seqevents.c: att->seg6Id / seg7Id = gCutsceneAttachTexIds[texture]); [5] and [6] run into
  // gAttachCashLowTexId and gAttachCashHighTexId (runtime.md).
  for (let i = 0; i < 7; i++) words[`gCutsceneAttachTexIds[${i}]`] = textureWord(t, US_SYMBOLS.gCutsceneAttachTexIds + i * 4);
  const names: Record<number, string> = {};
  for (const [k, v] of Object.entries(PART_SET_ID)) names[Number(k)] = v;
  return { table, names, uses: partSetUses(ex), attachAssets, usIds, version: ex.version.id, childAssets, animSets, childClips, drawTypes: drawTypes(ex), words };
}

export const partsets: FormatModule<PartSetsValue> = {
  id: 'partsets',
  label: 'Part sets (gPartSets)',
  category: 'data',
  match: (a) => a.id === PART_SETS_ASSET,
  decode(b, _a, ex) {
    const value = ex.memo('partsets:value', (ex) => decodePartSets(ex));
    // The asset is gPartSets itself (8 bytes per set); the PartDef lists it points to are in .rodata.
    const n = Math.min(b.length, value.table.sets.length * 8);
    const links = [...new Set([...Object.values(value.attachAssets), ...Object.values(value.childAssets)])].map((id) => ({ id, rel: 'part model' }));
    return { value, covered: [{ start: 0, end: n }], links };
  },
  exporters: [
    {
      id: 'json',
      label: 'Part sets (JSON)',
      run: (v) => [{ name: 'partsets.json', mime: 'application/json', data: JSON.stringify({ format: 'conker-explorer part sets v1', table: v.table, names: v.names, uses: v.uses }, null, 1) }],
    },
  ],
};
