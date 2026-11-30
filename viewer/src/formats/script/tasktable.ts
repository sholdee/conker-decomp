// Bank 0x08: the task tables (the chapter / scene select lists of the front end). Bank 0x08 holds one table
// (t/8/0) with one file per menu category (gMenuListCategory); each file is itself a RomTableEntry table.
//
// src: src/game/Script/TaskTable/tasktable.c:script_loadResourceTable -
//      gResourceTable = rom_loadPathTable(0, 0, &count, 3, 8, 0, category): the entries are relocated
//      (rom_relocateTable, count 0 = until bit 31 of info); slot 0 is replaced by the slot count; slots 1..
//      point at resource blocks. Each block starts with a RelocPair list {s32 offset; u32 flags;} (bit 31 of
//      flags ends it); each offset is made a pointer into the block and flags masked to 28 bits. The block is
//      then read as LoadedResource {s16 *unk0; u32 unk4; s16 *dependencies; u32 dependencyCount}, with
//      dependencyCount stored as a byte size (halved on load).
// src: tasktable.c:script_areResourceDepsLoaded - the row is selectable when every dependency's done bit is set;
//      it returns dependencies[0] and unk0[0].
// src: src/game/Save/FrontEnd/frontend.c:save_startListSelection - dependencies[0] is the task to start
//      (its level and spawn point from gTaskManifest), unk0[0] the score set as player stat 9 and gSavedScore.
// What slot 0 holds in the file is not read by the game (slot 0's info is overwritten): it is a NUL-terminated
// string, the category's title.

import { s16, s32, u32, isFill, type Range } from '../../core/bytes.ts';

export interface RelocPair {
  /** Offset from the block start. */
  offset: number;
  /** flags & 0x0FFFFFFF: the byte size of what offset points at. */
  size: number;
  last: boolean;
}

export interface SceneBlock {
  slot: number;
  /** Block offset and stored size in the file. */
  offset: number;
  size: number;
  pairs: RelocPair[];
  /** ECTS only: the scene name its first fixup points at (game text). */
  name?: string;
  /** LoadedResource.unk0 list (pair 0): unk0[0] is the starting score. */
  unk0: number[];
  /** LoadedResource.dependencies (pair 1): task ids; dependencies[0] is the scene's start task. */
  dependencies: number[];
}

export interface TaskTableFile {
  category: number;
  /** Slot 0's string (the category title; game text). */
  title?: string;
  slots: number;
  scenes: SceneBlock[];
  covered: Range[];
  padding: Range[];
  warnings: string[];
}

export function readTaskTable(b: Uint8Array, category: number): TaskTableFile {
  const warnings: string[] = [];
  const covered: Range[] = [];
  const padding: Range[] = [];
  // src: src/game/Rom/RomTable/romtable.c:rom_relocateTable (count 0: until bit 31 of info)
  let n = 0;
  while (n * 8 + 8 <= b.length) {
    n++;
    if (u32(b, n * 8 - 4) & 0x80000000) break;
  }
  if (n === 0) throw new Error('empty task table');
  covered.push({ start: 0, end: n * 8 });
  const entry = (i: number) => {
    const off = s32(b, i * 8);
    const size = u32(b, i * 8 + 4) & 0x0fffffff;
    return off === -1 || size === 0 ? undefined : { off, size };
  };
  let title: string | undefined;
  const e0 = entry(0);
  if (e0) {
    let t = '';
    for (let i = e0.off; i < e0.off + e0.size && b[i]; i++) t += String.fromCharCode(b[i]);
    title = t;
    covered.push({ start: e0.off, end: e0.off + e0.size });
  }
  const scenes: SceneBlock[] = [];
  for (let i = 1; i < n; i++) {
    const e = entry(i);
    if (!e) continue;
    if (e.off + e.size > b.length) {
      warnings.push(`slot ${i}: block runs past the file`);
      continue;
    }
    const pairs: RelocPair[] = [];
    // src: tasktable.c:script_loadResourceTable - the do/while over RelocPairs until RELOC_LAST
    for (let p = e.off; p + 8 <= e.off + e.size; p += 8) {
      const flags = u32(b, p + 4);
      pairs.push({ offset: s32(b, p), size: flags & 0x0fffffff, last: (flags & 0x80000000) !== 0 });
      if (flags & 0x80000000) break;
    }
    if (!pairs.length || !pairs[pairs.length - 1].last) warnings.push(`slot ${i}: fixup list has no last entry`);
    covered.push({ start: e.off, end: e.off + pairs.length * 8 });
    const lists = pairs.map((p) => {
      const at = e.off + p.offset;
      const out: number[] = [];
      if (at < e.off || at + p.size > e.off + e.size) {
        warnings.push(`slot ${i}: list at +0x${p.offset.toString(16)} is outside the block`);
        return out;
      }
      for (let o = at; o + 2 <= at + p.size; o += 2) out.push(s16(b, o));
      covered.push({ start: at, end: at + p.size });
      return out;
    });
    if (pairs.length < 2) warnings.push(`slot ${i}: ${pairs.length} fixups, LoadedResource needs 2`);
    // ECTS blocks have three fixups: a NUL-terminated scene name first, then unk0 and dependencies.
    let name: string | undefined;
    if (pairs.length === 3) {
      name = '';
      for (let o = e.off + pairs[0].offset; o < e.off + pairs[0].offset + pairs[0].size && b[o]; o++) name += String.fromCharCode(b[o]);
      lists.shift();
    } else if (pairs.length > 3) warnings.push(`slot ${i}: ${pairs.length} fixups`);
    scenes.push({ slot: i, offset: e.off, size: e.size, pairs, name, unk0: lists[0] ?? [], dependencies: (lists[1] ?? []).map((x) => x & 0xffff) });
  }
  // Gaps between blocks: 8-byte alignment fill.
  const sorted = [...covered].sort((x, y) => x.start - y.start);
  let at = 0;
  for (const r of sorted) {
    if (r.start > at) {
      if (isFill(b, at, r.start, 0)) padding.push({ start: at, end: r.start });
      else warnings.push(`bytes 0x${at.toString(16)}-0x${r.start.toString(16)} are not referenced and not zero`);
    }
    at = Math.max(at, r.end);
  }
  if (at < b.length) {
    if (isFill(b, at, b.length, 0)) padding.push({ start: at, end: b.length });
    else warnings.push(`${b.length - at} trailing bytes are not referenced`);
  }
  return { category, title, slots: n, scenes, covered, padding, warnings };
}
