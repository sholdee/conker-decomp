// gPartSets: the part sets of the actor code, read from the game's .data. A part set is a list of PartDefs; each part
// is a child object (a bank 01 character model that follows a bone of its parent) or an attachment (a bank 09 model
// drawn with a bone matrix of its owner). docs/formats/models.md, "Part sets and attachments".
//
// src: src/game/Collision/PartSets/partsets.c (gPartSets[175] in .data, the PartDef lists in .rodata)
// src: include/conker/collision.h:PartDef, PartSet
// src: src/game/Collision/Spawn/spawn.c:collision_createPartSet (setId is 1-based: gPartSets[setId - 1])
//
// The table is read from each ROM, never copied from the C: the prototypes number their bank 09 models and their
// sets differently. US takes the address from the linker map (gen.ts SYMBOLS); the other versions record theirs in
// versions.ts `symbols`, found by findPartSets (test/versions.test.ts repeats the search).

import { u16, u32 } from '../core/bytes.ts';

/** One 0x10-byte PartDef. Field names as in include/conker/collision.h. */
export interface PartDef {
  /** +0x00: the model id: bank 01 (CharacterType) for a child object, bank 09 for an attachment. */
  model: number;
  /** +0x01: the owner's matrix slot (Actor.ob_matrix_ptr index) the part follows. */
  bone: number;
  /** +0x02: child object: its Actor.type (enum ActorType); attachment: ModelAttachment.handler (gAttachHooks). */
  handler: number;
  /** +0x03: 0 child object (collision_createChildObject), 1 attachment, 2 attachment with an AnimInstance (bank 0A set unk6). */
  type: number;
  /** +0x04: child: Actor.modelLoadFlags; attachment: ModelAttachment.unk15 (never read). */
  modelLoadFlags: number;
  /** +0x05: child: inheritScale (Actor.unk101); attachment: ModelAttachment.unk16 (4: own matrix rescaled to `scale`). */
  unk5: number;
  /** +0x06: child: the anim it plays; type 2: the bank 0A animation set (ModelAttachment.animBank). */
  unk6: number;
  /** +0x07: ModelAttachment.flags (1 lit, 2 translucent pass, 4 own matrix, 8 duplicates allowed, 0x10 shared vertices). */
  flags: number;
  /** +0x08: ModelAttachment.ownerStates: when [0] is set, kept only while the owner plays one of these anim ids. */
  ownerStates: [number, number, number];
  /** +0x0E: ModelAttachment.parentSet: nonzero, it follows a matrix of that set's first attachment. */
  parentSet: number;
  /** +0x0F: ModelAttachment.parentMtx: the matrix of the parent set it follows. */
  parentMtx: number;
}

export interface PartSet {
  /** The 1-based id that SpawnRecord.partSet, collision_createPartSet and the cutscene events use. */
  id: number;
  /** VRAM of its PartDef list. */
  addr: number;
  parts: PartDef[];
}

export interface PartSetTable {
  /** VRAM of gPartSets. */
  addr: number;
  /** sets[id - 1]. */
  sets: PartSet[];
}

/** True when the 8 bytes at `o` are a PartSet {const PartDef *parts; u8 count;} whose parts look like PartDefs. */
function plausibleSet(d: Uint8Array, vram: number, o: number): boolean {
  if (o < 0 || o + 8 > d.length) return false;
  const p = u32(d, o) - vram;
  const n = d[o + 4];
  if (n < 1 || n > 4 || d[o + 5] | d[o + 6] | d[o + 7]) return false;
  if (p < 0 || p & 3 || p + n * 16 > d.length) return false;
  for (let i = 0; i < n; i++) if (d[p + i * 16 + 3] > 2) return false;
  return true;
}

function readPart(d: Uint8Array, o: number): PartDef {
  return {
    model: d[o],
    bone: d[o + 1],
    handler: d[o + 2],
    type: d[o + 3],
    modelLoadFlags: d[o + 4],
    unk5: d[o + 5],
    unk6: d[o + 6],
    flags: d[o + 7],
    ownerStates: [u16(d, o + 8), u16(d, o + 10), u16(d, o + 12)],
    parentSet: d[o + 14],
    parentMtx: d[o + 15],
  };
}

/**
 * Reads gPartSets at VRAM `addr` of the .data blob `d` (loaded at `vram`). The C declares 175 sets (US and EU); the
 * prototypes have fewer, so the table runs while its records are part sets (at most `max`).
 */
export function readPartSets(d: Uint8Array, vram: number, addr: number, max = 255): PartSetTable {
  const at = addr - vram;
  if (!plausibleSet(d, vram, at)) throw new Error(`no part set table at 0x${addr.toString(16)}`);
  const sets: PartSet[] = [];
  for (let i = 0; i < max && plausibleSet(d, vram, at + i * 8); i++) {
    const p = u32(d, at + i * 8);
    const n = d[at + i * 8 + 4];
    const parts: PartDef[] = [];
    for (let k = 0; k < n; k++) parts.push(readPart(d, p - vram + k * 16));
    sets.push({ id: i + 1, addr: p, parts });
  }
  return { addr, sets };
}

/**
 * Finds gPartSets in a .data blob by its shape: the longest run of 8-byte PartSet records (a pointer into the blob, a
 * count of 1 to 4, three zero bytes) whose PartDefs have a type of 0 to 2. On the local ROMs this finds one table each
 * (US 0x80086CC4 with 175 sets, EU 0x80087064 with 175, debug 0x8005F344 with 174, ECTS 0x8006CCC4 with 157).
 */
export function findPartSets(d: Uint8Array, vram: number): { addr: number; count: number } | undefined {
  let best = { at: -1, n: 0 };
  for (let o = 0; o + 8 <= d.length; o += 4) {
    if (!plausibleSet(d, vram, o)) continue;
    let n = 0;
    while (plausibleSet(d, vram, o + n * 8)) n++;
    if (n > best.n) best = { at: o, n };
    o += n * 8 - 4;
  }
  return best.n >= 32 ? { addr: best.at + vram, count: best.n } : undefined;
}
